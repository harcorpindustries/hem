/*
 * Expressions with units, and variables (cad/expr.h). A recursive-descent parser that
 * evaluates as it parses; the same parser, in "names" mode, lists the variables an expression
 * uses without checking dimensions or values (for the dependency graph).
 */
#include "cad/expr.h"

#include "doc/graph.h"
#include "io/parse_num.h"

#include <ctype.h>
#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI       3.14159265358979323846
#define MAX_ARGS 16
#define MAX_DIM  32 /* largest |exponent| of a dimension */

typedef struct P {
    const char *s;
    size_t pos, len;
    int depth;
    HemExprLookup lookup;
    void *ctx;
    int names_only; /* list names: no checks, no lookups */
    void (*visit)(void *ctx, const char *name);
    char *err;
    size_t err_size;
    int failed;
} P;

/* Record the first error, at 1-based byte position at + 1. */
static int fail(P *p, size_t at, const char *fmt, ...) {
    if (!p->failed) {
        p->failed = 1;
        if (p->err && p->err_size) {
            const int w = snprintf(p->err, p->err_size, "at %zu: ", at + 1);
            if (w > 0 && (size_t)w < p->err_size) {
                va_list ap;
                va_start(ap, fmt);
                vsnprintf(p->err + w, p->err_size - (size_t)w, fmt, ap);
                va_end(ap);
            }
        }
    }
    return -1;
}

static void skip_ws(P *p) {
    while (p->pos < p->len && (p->s[p->pos] == ' ' || p->s[p->pos] == '\t')) {
        ++p->pos;
    }
}

static int peek(P *p) {
    skip_ws(p);
    return p->pos < p->len ? (unsigned char)p->s[p->pos] : 0;
}

static int is_name_start(int c) {
    return isalpha(c) || c == '_';
}

static int is_name_char(int c) {
    return isalnum(c) || c == '_';
}

/* ------------------------------------------------------------------ dimensions */

const char *hem_dim_name(const int dim[2], char *buf, size_t size) {
    if (dim[1] == 0) {
        static const char *const lengths[] = {"a number", "a length", "an area", "a volume"};
        if (dim[0] >= 0 && dim[0] <= 3) {
            snprintf(buf, size, "%s", lengths[dim[0]]);
            return buf;
        }
    } else if (dim[0] == 0 && dim[1] == 1) {
        snprintf(buf, size, "an angle");
        return buf;
    }
    snprintf(buf, size, "a quantity in m^%d rad^%d", dim[0], dim[1]);
    return buf;
}

void hem_quantity_format(const HemQuantity *q, char *buf, size_t size) {
    char unit[48] = "";
    size_t used = 0;
    static const char *const base[2] = {"m", "rad"};
    for (int k = 0; k < 2; ++k) {
        if (q->dim[k] == 0 || used >= sizeof unit) {
            continue;
        }
        const int w = q->dim[k] == 1
                          ? snprintf(unit + used, sizeof unit - used, " %s", base[k])
                          : snprintf(unit + used, sizeof unit - used, " %s^%d", base[k], q->dim[k]);
        if (w > 0) {
            used += (size_t)w;
        }
    }
    snprintf(buf, size, "%.10g%s", q->value, unit);
}

static int same_dim(const HemQuantity *a, const HemQuantity *b) {
    return a->dim[0] == b->dim[0] && a->dim[1] == b->dim[1];
}

static int is_number(const HemQuantity *a) {
    return a->dim[0] == 0 && a->dim[1] == 0;
}

static int is_angle(const HemQuantity *a) {
    return a->dim[0] == 0 && a->dim[1] == 1;
}

/* The result must be finite. */
static int finite_or_fail(P *p, size_t at, double v) {
    if (!p->names_only && !isfinite(v)) {
        return fail(p, at, "the result is not a finite number");
    }
    return 0;
}

/* ------------------------------------------------------------------ units */

typedef struct Unit {
    const char *name;
    double scale;
    int dim[2];
} Unit;

static const Unit k_units[] = {
    {"nm", 1e-9, {1, 0}}, {"um", 1e-6, {1, 0}},        {"\xc2\xb5m", 1e-6, {1, 0}},
    {"mm", 1e-3, {1, 0}}, {"cm", 1e-2, {1, 0}},        {"m", 1.0, {1, 0}},
    {"km", 1e3, {1, 0}},  {"in", 0.0254, {1, 0}},      {"ft", 0.3048, {1, 0}},
    {"rad", 1.0, {0, 1}}, {"deg", PI / 180.0, {0, 1}}, {"\xc2\xb0", PI / 180.0, {0, 1}},
};

/* The unit at the current position, if any (does not move on failure). */
static const Unit *read_unit(P *p) {
    skip_ws(p);
    for (size_t i = 0; i < sizeof k_units / sizeof k_units[0]; ++i) {
        const size_t n = strlen(k_units[i].name);
        if (p->pos + n <= p->len && memcmp(p->s + p->pos, k_units[i].name, n) == 0 &&
            (p->pos + n == p->len || !is_name_char((unsigned char)p->s[p->pos + n]))) {
            p->pos += n;
            return &k_units[i];
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ grammar */

static int expr(P *p, HemQuantity *out);
static int unary(P *p, HemQuantity *out);

static int enter(P *p) {
    if (++p->depth > HEM_EXPR_MAX_DEPTH) {
        return fail(p, p->pos, "nested more than %d levels deep", HEM_EXPR_MAX_DEPTH);
    }
    return 0;
}

static int number(P *p, HemQuantity *out) {
    const size_t start = p->pos;
    size_t i = p->pos;
    while (i < p->len && isdigit((unsigned char)p->s[i])) {
        ++i;
    }
    if (i < p->len && p->s[i] == '.') {
        ++i;
        while (i < p->len && isdigit((unsigned char)p->s[i])) {
            ++i;
        }
    }
    if (i < p->len && (p->s[i] == 'e' || p->s[i] == 'E')) {
        size_t j = i + 1;
        if (j < p->len && (p->s[j] == '+' || p->s[j] == '-')) {
            ++j;
        }
        if (j < p->len && isdigit((unsigned char)p->s[j])) {
            while (j < p->len && isdigit((unsigned char)p->s[j])) {
                ++j;
            }
            i = j;
        }
    }
    char buf[64];
    if (i - start >= sizeof buf || (i - start == 1 && p->s[start] == '.')) {
        return fail(p, start, "not a number");
    }
    memcpy(buf, p->s + start, i - start);
    buf[i - start] = '\0';
    double v;
    if (hem_parse_double(buf, -DBL_MAX, DBL_MAX, &v) != 0) {
        return fail(p, start, "'%s' is not a finite number", buf);
    }
    p->pos = i;
    out->value = v;
    out->dim[0] = out->dim[1] = 0;
    const size_t at = p->pos;
    skip_ws(p);
    const size_t unit_at = p->pos;
    const Unit *u = read_unit(p);
    if (!u) {
        if (p->pos < p->len && is_name_start((unsigned char)p->s[p->pos])) {
            size_t e = p->pos;
            while (e < p->len && is_name_char((unsigned char)p->s[e])) {
                ++e;
            }
            return fail(p, unit_at,
                        "unknown unit '%.*s' (lengths: nm, um, mm, cm, m, km, in, "
                        "ft; angles: rad, deg)",
                        (int)(e - p->pos > 32 ? 32 : e - p->pos), p->s + p->pos);
        }
        p->pos = at;
        return 0;
    }
    int power = 1;
    if (peek(p) == '^') {
        const size_t caret = p->pos;
        ++p->pos;
        skip_ws(p);
        int neg = 0;
        if (p->pos < p->len && p->s[p->pos] == '-') {
            neg = 1;
            ++p->pos;
        }
        const size_t ds = p->pos;
        while (p->pos < p->len && isdigit((unsigned char)p->s[p->pos]) && p->pos - ds < 2) {
            ++p->pos;
        }
        if (p->pos == ds || (p->pos < p->len && isdigit((unsigned char)p->s[p->pos]))) {
            return fail(p, caret, "a unit's power must be a whole number from -99 to 99");
        }
        power = 0;
        for (size_t k = ds; k < p->pos; ++k) {
            power = 10 * power + (p->s[k] - '0');
        }
        power = neg ? -power : power;
        if (abs(u->dim[0] * power) > MAX_DIM || abs(u->dim[1] * power) > MAX_DIM) {
            return fail(p, caret, "the unit's power is too large");
        }
    }
    out->value = v * pow(u->scale, power);
    out->dim[0] = u->dim[0] * power;
    out->dim[1] = u->dim[1] * power;
    return finite_or_fail(p, start, out->value);
}

typedef struct Func {
    const char *name;
    int min_args, max_args;
} Func;

static const Func k_funcs[] = {
    {"sin", 1, 1},        {"cos", 1, 1},   {"tan", 1, 1},  {"asin", 1, 1}, {"acos", 1, 1},
    {"atan", 1, 1},       {"atan2", 2, 2}, {"sqrt", 1, 1}, {"abs", 1, 1},  {"min", 1, MAX_ARGS},
    {"max", 1, MAX_ARGS}, {"floor", 1, 1}, {"ceil", 1, 1}, {"round", 1, 1}};

static int call(P *p, const Func *f, size_t at, const HemQuantity *a, int n, HemQuantity *out) {
    char d1[64], d2[64];
    out->dim[0] = out->dim[1] = 0;
    out->value = 0.0;
    if (p->names_only) {
        return 0;
    }
    const char *name = f->name;
    if (strcmp(name, "sin") == 0 || strcmp(name, "cos") == 0 || strcmp(name, "tan") == 0) {
        if (!is_angle(&a[0]) && !is_number(&a[0])) {
            return fail(p, at, "%s needs an angle or a number, not %s", name,
                        hem_dim_name(a[0].dim, d1, sizeof d1));
        }
        out->value = name[0] == 's'   ? sin(a[0].value)
                     : name[0] == 'c' ? cos(a[0].value)
                                      : tan(a[0].value);
    } else if (strcmp(name, "asin") == 0 || strcmp(name, "acos") == 0 ||
               strcmp(name, "atan") == 0) {
        if (!is_number(&a[0])) {
            return fail(p, at, "%s needs a number, not %s", name,
                        hem_dim_name(a[0].dim, d1, sizeof d1));
        }
        if (name[1] != 't' && (a[0].value < -1.0 || a[0].value > 1.0)) {
            return fail(p, at, "%s needs a number from -1 to 1", name);
        }
        out->value = name[1] == 's'   ? asin(a[0].value)
                     : name[1] == 'c' ? acos(a[0].value)
                                      : atan(a[0].value);
        out->dim[1] = 1;
    } else if (strcmp(name, "atan2") == 0) {
        if (!same_dim(&a[0], &a[1])) {
            return fail(p, at, "atan2 needs two values of one kind, not %s and %s",
                        hem_dim_name(a[0].dim, d1, sizeof d1),
                        hem_dim_name(a[1].dim, d2, sizeof d2));
        }
        if (a[0].value == 0.0 && a[1].value == 0.0) {
            return fail(p, at, "atan2(0, 0) has no direction");
        }
        out->value = atan2(a[0].value, a[1].value);
        out->dim[1] = 1;
    } else if (strcmp(name, "sqrt") == 0) {
        if (a[0].dim[0] % 2 != 0 || a[0].dim[1] % 2 != 0) {
            return fail(p, at, "sqrt of %s has no unit", hem_dim_name(a[0].dim, d1, sizeof d1));
        }
        if (a[0].value < 0.0) {
            return fail(p, at, "sqrt of a negative value");
        }
        out->value = sqrt(a[0].value);
        out->dim[0] = a[0].dim[0] / 2;
        out->dim[1] = a[0].dim[1] / 2;
    } else if (strcmp(name, "abs") == 0) {
        *out = a[0];
        out->value = fabs(a[0].value);
    } else if (strcmp(name, "min") == 0 || strcmp(name, "max") == 0) {
        *out = a[0];
        for (int i = 1; i < n; ++i) {
            if (!same_dim(&a[i], &a[0])) {
                return fail(p, at, "%s needs values of one kind, not %s and %s", name,
                            hem_dim_name(a[0].dim, d1, sizeof d1),
                            hem_dim_name(a[i].dim, d2, sizeof d2));
            }
            if (name[1] == 'i' ? a[i].value < out->value : a[i].value > out->value) {
                out->value = a[i].value;
            }
        }
    } else { /* floor, ceil, round */
        if (!is_number(&a[0])) {
            return fail(p, at, "%s needs a number, not %s", name,
                        hem_dim_name(a[0].dim, d1, sizeof d1));
        }
        out->value = name[0] == 'f'   ? floor(a[0].value)
                     : name[0] == 'c' ? ceil(a[0].value)
                                      : round(a[0].value);
    }
    return finite_or_fail(p, at, out->value);
}

static int name_or_call(P *p, HemQuantity *out) {
    const size_t start = p->pos;
    while (p->pos < p->len && is_name_char((unsigned char)p->s[p->pos])) {
        ++p->pos;
    }
    const size_t n = p->pos - start;
    if (n > HEM_EXPR_NAME_MAX) {
        return fail(p, start, "a name is longer than %d characters", HEM_EXPR_NAME_MAX);
    }
    char name[HEM_EXPR_NAME_MAX + 1];
    memcpy(name, p->s + start, n);
    name[n] = '\0';
    out->dim[0] = out->dim[1] = 0;
    out->value = 0.0;
    if (peek(p) == '(') {
        const Func *f = NULL;
        for (size_t i = 0; i < sizeof k_funcs / sizeof k_funcs[0]; ++i) {
            if (strcmp(k_funcs[i].name, name) == 0) {
                f = &k_funcs[i];
            }
        }
        if (!f) {
            return fail(p, start, "unknown function '%s'", name);
        }
        ++p->pos;
        HemQuantity args[MAX_ARGS];
        int na = 0;
        if (peek(p) != ')') {
            for (;;) {
                if (na == f->max_args) {
                    return fail(p, p->pos, "%s takes at most %d values", name, f->max_args);
                }
                if (expr(p, &args[na]) != 0) {
                    return -1;
                }
                ++na;
                if (peek(p) == ',') {
                    ++p->pos;
                    continue;
                }
                break;
            }
        }
        if (peek(p) != ')') {
            return fail(p, p->pos, "expected ',' or ')'");
        }
        ++p->pos;
        if (na < f->min_args) {
            return fail(p, start, "%s needs %d value%s", name, f->min_args,
                        f->min_args == 1 ? "" : "s");
        }
        return call(p, f, start, args, na, out);
    }
    if (strcmp(name, "pi") == 0) {
        out->value = PI;
        return 0;
    }
    if (p->names_only) {
        if (p->visit) {
            p->visit(p->ctx, name);
        }
        out->value = 1.0;
        return 0;
    }
    const int rc = p->lookup ? p->lookup(p->ctx, name, out) : -1;
    if (rc == -2) {
        return fail(p, start, "variable '%s' has an error", name);
    }
    if (rc != 0) {
        return fail(p, start, "unknown variable '%s'", name);
    }
    return finite_or_fail(p, start, out->value);
}

static int postfix(P *p, HemQuantity *out) {
    const int c = peek(p);
    if (isdigit(c) || c == '.') {
        return number(p, out);
    }
    if (is_name_start(c)) {
        return name_or_call(p, out);
    }
    if (c == '(') {
        const size_t at = p->pos;
        ++p->pos;
        if (enter(p) != 0 || expr(p, out) != 0) {
            return -1;
        }
        --p->depth;
        if (peek(p) != ')') {
            return fail(p, p->pos, "expected ')' to close the '(' at %zu", at + 1);
        }
        ++p->pos;
        return 0;
    }
    if (c == 0) {
        return fail(p, p->pos, "the expression ends too early");
    }
    return fail(p, p->pos, "expected a number, a name or '('");
}

static int power(P *p, HemQuantity *out) {
    if (postfix(p, out) != 0) {
        return -1;
    }
    if (peek(p) != '^') {
        return 0;
    }
    const size_t at = p->pos;
    ++p->pos;
    HemQuantity e;
    if (unary(p, &e) != 0) {
        return -1;
    }
    if (p->names_only) {
        return 0;
    }
    char d[64];
    if (!is_number(&e)) {
        return fail(p, at, "a power must be a number, not %s", hem_dim_name(e.dim, d, sizeof d));
    }
    if (!is_number(out)) {
        if (e.value != floor(e.value) || fabs(e.value) > MAX_DIM) {
            return fail(p, at, "%s can only be raised to a whole power",
                        hem_dim_name(out->dim, d, sizeof d));
        }
        const int k = (int)e.value;
        if (abs(out->dim[0] * k) > MAX_DIM || abs(out->dim[1] * k) > MAX_DIM) {
            return fail(p, at, "the unit's power is too large");
        }
        out->dim[0] *= k;
        out->dim[1] *= k;
    }
    if (out->value == 0.0 && e.value < 0.0) {
        return fail(p, at, "division by zero");
    }
    const double v = pow(out->value, e.value);
    if (isnan(v)) {
        return fail(p, at, "a negative value to a fractional power is not a real number");
    }
    out->value = v;
    return finite_or_fail(p, at, v);
}

static int unary(P *p, HemQuantity *out) {
    const int c = peek(p);
    if (c == '-' || c == '+') {
        ++p->pos;
        if (enter(p) != 0 || unary(p, out) != 0) {
            return -1;
        }
        --p->depth;
        if (c == '-') {
            out->value = -out->value;
        }
        return 0;
    }
    return power(p, out);
}

static int term(P *p, HemQuantity *out) {
    if (unary(p, out) != 0) {
        return -1;
    }
    for (;;) {
        const int c = peek(p);
        if (c != '*' && c != '/') {
            return 0;
        }
        const size_t at = p->pos;
        ++p->pos;
        HemQuantity r;
        if (unary(p, &r) != 0) {
            return -1;
        }
        if (p->names_only) {
            continue;
        }
        if (c == '/' && r.value == 0.0) {
            return fail(p, at, "division by zero");
        }
        const int sign = c == '*' ? 1 : -1;
        out->dim[0] += sign * r.dim[0];
        out->dim[1] += sign * r.dim[1];
        if (abs(out->dim[0]) > MAX_DIM || abs(out->dim[1]) > MAX_DIM) {
            return fail(p, at, "the unit's power is too large");
        }
        out->value = c == '*' ? out->value * r.value : out->value / r.value;
        if (finite_or_fail(p, at, out->value) != 0) {
            return -1;
        }
    }
}

static int expr(P *p, HemQuantity *out) {
    if (enter(p) != 0 || term(p, out) != 0) {
        return -1;
    }
    for (;;) {
        const int c = peek(p);
        if (c != '+' && c != '-') {
            break;
        }
        const size_t at = p->pos;
        ++p->pos;
        HemQuantity r;
        if (term(p, &r) != 0) {
            return -1;
        }
        if (p->names_only) {
            continue;
        }
        if (!same_dim(out, &r)) {
            char d1[64], d2[64];
            return fail(p, at, "cannot %s %s %s %s", c == '+' ? "add" : "subtract",
                        hem_dim_name(r.dim, d2, sizeof d2), c == '+' ? "to" : "from",
                        hem_dim_name(out->dim, d1, sizeof d1));
        }
        out->value = c == '+' ? out->value + r.value : out->value - r.value;
        if (finite_or_fail(p, at, out->value) != 0) {
            return -1;
        }
    }
    --p->depth;
    return 0;
}

static int run(P *p, const char *text, HemQuantity *out) {
    if (!text) {
        return fail(p, 0, "no expression");
    }
    p->len = 0;
    while (p->len <= HEM_EXPR_MAX_LEN && text[p->len]) {
        ++p->len;
    }
    if (p->len > HEM_EXPR_MAX_LEN) {
        return fail(p, HEM_EXPR_MAX_LEN, "the expression is longer than %d bytes",
                    HEM_EXPR_MAX_LEN);
    }
    p->s = text;
    if (peek(p) == 0) {
        return fail(p, p->pos, "the expression is empty");
    }
    if (expr(p, out) != 0) {
        return -1;
    }
    if (peek(p) != 0) {
        return fail(p, p->pos, "unexpected '%c'", p->s[p->pos]);
    }
    return 0;
}

int hem_expr_eval(const char *text, HemExprLookup lookup, void *ctx, HemQuantity *out, char *err,
                  size_t err_size) {
    P p;
    memset(&p, 0, sizeof p);
    p.lookup = lookup;
    p.ctx = ctx;
    p.err = err;
    p.err_size = err_size;
    if (err && err_size) {
        err[0] = '\0';
    }
    HemQuantity q = {0.0, {0, 0}};
    if (run(&p, text, &q) != 0) {
        return -1;
    }
    *out = q;
    return 0;
}

typedef struct Counter {
    void (*visit)(void *ctx, const char *name);
    void *ctx;
    int n;
} Counter;

static void count_visit(void *ctx, const char *name) {
    Counter *c = (Counter *)ctx;
    ++c->n;
    if (c->visit) {
        c->visit(c->ctx, name);
    }
}

int hem_expr_names(const char *text, void (*visit)(void *ctx, const char *name), void *ctx,
                   char *err, size_t err_size) {
    Counter c = {visit, ctx, 0};
    P p;
    memset(&p, 0, sizeof p);
    p.names_only = 1;
    p.visit = count_visit;
    p.ctx = &c;
    p.err = err;
    p.err_size = err_size;
    if (err && err_size) {
        err[0] = '\0';
    }
    HemQuantity q;
    return run(&p, text, &q) == 0 ? c.n : -1;
}

/* ------------------------------------------------------------------ variables */

typedef struct VarSet {
    HemVariable *vars;
    int n;
} VarSet;

static int find_var(const VarSet *vs, const char *name) {
    for (int i = 0; i < vs->n; ++i) {
        if (strcmp(vs->vars[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static int var_lookup(void *ctx, const char *name, HemQuantity *out) {
    const VarSet *vs = (const VarSet *)ctx;
    const int i = find_var(vs, name);
    if (i < 0) {
        return -1;
    }
    if (!vs->vars[i].ok) {
        return -2;
    }
    *out = vs->vars[i].value;
    return 0;
}

typedef struct EdgeCtx {
    HemGraph *g;
    const VarSet *vs;
    const char *to;
    int failed;
} EdgeCtx;

static void add_edge(void *ctx, const char *name) {
    EdgeCtx *e = (EdgeCtx *)ctx;
    if (find_var(e->vs, name) >= 0 && hem_graph_edge(e->g, name, e->to) != 0) {
        e->failed = 1;
    }
}

static int valid_name(const char *s) {
    if (!s || !is_name_start((unsigned char)s[0]) || strlen(s) > HEM_EXPR_NAME_MAX) {
        return 0;
    }
    for (const char *c = s; *c; ++c) {
        if (!is_name_char((unsigned char)*c)) {
            return 0;
        }
    }
    return strcmp(s, "pi") != 0;
}

int hem_variables_eval(HemVariable *vars, int n, char *err, size_t err_size) {
    if (err && err_size) {
        err[0] = '\0';
    }
    if (n < 0 || (n > 0 && !vars)) {
        snprintf(err, err_size, "no variables");
        return -1;
    }
    VarSet vs = {vars, n};
    for (int i = 0; i < n; ++i) {
        if (!valid_name(vars[i].name)) {
            snprintf(err, err_size,
                     "variable %d: '%.64s' is not a name (letters, digits and _, not starting "
                     "with a digit, at most %d characters, not pi)",
                     i, vars[i].name ? vars[i].name : "", HEM_EXPR_NAME_MAX);
            return -1;
        }
        if (find_var(&vs, vars[i].name) != i) {
            snprintf(err, err_size, "two variables are called '%s'", vars[i].name);
            return -1;
        }
    }
    HemGraph *g = hem_graph_new();
    int *order = (int *)malloc((size_t)(n ? n : 1) * sizeof *order);
    int rc = g && order ? 0 : -1;
    if (rc != 0) {
        snprintf(err, err_size, "out of memory");
    }
    for (int i = 0; rc == 0 && i < n; ++i) {
        if (hem_graph_node(g, vars[i].name) != i) {
            snprintf(err, err_size, "out of memory");
            rc = -1;
        }
    }
    for (int i = 0; rc == 0 && i < n; ++i) {
        EdgeCtx e = {g, &vs, vars[i].name, 0};
        char msg[8];
        (void)hem_expr_names(vars[i].expression, add_edge, &e, msg, sizeof msg);
        if (e.failed) {
            snprintf(err, err_size, "out of memory");
            rc = -1;
        }
    }
    if (rc == 0) {
        char cycle[256];
        if (hem_graph_order(g, order, cycle, sizeof cycle) != 0) {
            snprintf(err, err_size, "variables form a cycle: %s", cycle);
            rc = -1;
        }
    }
    int failed = 0;
    if (rc == 0) {
        for (int i = 0; i < n; ++i) {
            vars[i].ok = 0;
            vars[i].error[0] = '\0';
            vars[i].value.value = 0.0;
            vars[i].value.dim[0] = vars[i].value.dim[1] = 0;
        }
        for (int k = 0; k < n; ++k) {
            HemVariable *v = &vars[order[k]];
            if (hem_expr_eval(v->expression, var_lookup, &vs, &v->value, v->error,
                              sizeof v->error) == 0) {
                v->ok = 1;
            } else {
                ++failed;
            }
        }
    }
    hem_graph_free(g);
    free(order);
    return rc == 0 ? failed : -1;
}
