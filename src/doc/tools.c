/*
 * The tools registry (doc/tools.h): selection kinds, the Tools tab's lists, the command
 * search over tools and the keymap check. Constant tables and pure functions only.
 */
#include "doc/tools.h"

#include "cad/sketch_ops.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ selection kinds */

/* 1 when path's first segment is `head` and a second segment follows. */
static int under(const char *path, const char *head) {
    const size_t n = strlen(head);
    return path && strncmp(path, head, n) == 0 && path[n] == '/' && path[n + 1] != '\0';
}

#define KIND_MATCH(fn, head)                                                                       \
    static int fn(const char *path, const cJSON *doc) {                                            \
        (void)doc;                                                                                 \
        return under(path, head);                                                                  \
    }

KIND_MATCH(m_object, "objects")
KIND_MATCH(m_material, "materials")
KIND_MATCH(m_source, "sources")
KIND_MATCH(m_probe, "probes")
KIND_MATCH(m_port, "ports")
KIND_MATCH(m_monitor, "monitors")
KIND_MATCH(m_region, "regions")
KIND_MATCH(m_physics, "physics")
KIND_MATCH(m_coupling, "couplings")
KIND_MATCH(m_output, "outputs")
KIND_MATCH(m_frame, "frames")
KIND_MATCH(m_species, "species")
KIND_MATCH(m_psource, "particle_sources")

/* The scene's own kinds: one per list of the scene format (docs/scene-format.md). */
static const HemSelectionKind k_core_kinds[] = {
    {"object", "core", "object", "objects", m_object},
    {"material", "core", "material", "materials", m_material},
    {"source", "physics.em", "source", "sources", m_source},
    {"probe", "physics.em", "probe", "probes", m_probe},
    {"port", "physics.em", "port", "ports", m_port},
    {"monitor", "physics.em", "monitor", "monitors", m_monitor},
    {"region", "core", "region", "regions", m_region},
    {"physics", "core", "physics module", "physics modules", m_physics},
    {"coupling", "core", "coupling", "couplings", m_coupling},
    {"output", "core", "output", "outputs", m_output},
    {"frame", "world", "frame", "frames", m_frame},
    {"species", "physics.particles", "particle species", "particle species", m_species},
    {"particle_source", "physics.particles", "particle source", "particle sources", m_psource},
};

static const HemSelectionKind *core_kinds(int *count) {
    *count = (int)(sizeof k_core_kinds / sizeof k_core_kinds[0]);
    return k_core_kinds;
}

/* Every domain's kinds, the most specific first (the Sketcher's go before the core's). */
typedef const HemSelectionKind *(*KindTable)(int *count);
static const KindTable k_kind_tables[] = {hem_design_selection_kinds, core_kinds};
#define N_KIND_TABLES ((int)(sizeof k_kind_tables / sizeof k_kind_tables[0]))

int hem_selection_kind_count(void) {
    int total = 0;
    for (int t = 0; t < N_KIND_TABLES; ++t) {
        int n = 0;
        k_kind_tables[t](&n);
        total += n;
    }
    return total;
}

const HemSelectionKind *hem_selection_kind_at(int index) {
    for (int t = 0; index >= 0 && t < N_KIND_TABLES; ++t) {
        int n = 0;
        const HemSelectionKind *rows = k_kind_tables[t](&n);
        if (index < n) {
            return &rows[index];
        }
        index -= n;
    }
    return NULL;
}

const HemSelectionKind *hem_selection_kind_find(const char *id) {
    for (int i = 0; id && i < hem_selection_kind_count(); ++i) {
        const HemSelectionKind *k = hem_selection_kind_at(i);
        if (strcmp(k->id, id) == 0) {
            return k;
        }
    }
    return NULL;
}

const HemSelectionKind *hem_selection_kind_of(const char *path, const cJSON *doc) {
    for (int i = 0; path && i < hem_selection_kind_count(); ++i) {
        const HemSelectionKind *k = hem_selection_kind_at(i);
        if (k->match && k->match(path, doc)) {
            return k;
        }
    }
    return NULL;
}

const char *hem_selection_kind_id(const HemSelection *sel, const cJSON *doc) {
    if (!sel || sel->count <= 0) {
        return "none";
    }
    const HemSelectionKind *first = hem_selection_kind_of(sel->paths[0], doc);
    if (!first) {
        return "mixed";
    }
    for (int i = 1; i < sel->count; ++i) {
        if (hem_selection_kind_of(sel->paths[i], doc) != first) {
            return "mixed";
        }
    }
    return first->id;
}

void hem_selection_title(const HemSelection *sel, const cJSON *doc, char *buf, size_t size) {
    if (!buf || !size) {
        return;
    }
    const char *id = hem_selection_kind_id(sel, doc);
    if (strcmp(id, "none") == 0) {
        snprintf(buf, size, "Nothing selected");
        return;
    }
    const HemSelectionKind *k = hem_selection_kind_find(id);
    const int n = sel->count;
    snprintf(buf, size, "%d %s selected", n,
             k ? (n == 1 ? k->one : k->many) : (n == 1 ? "item" : "items"));
}

/* 1 when the space-separated list has the word. */
static int has_word(const char *list, const char *word) {
    const size_t n = strlen(word);
    for (const char *p = list; p && *p;) {
        while (*p == ' ') {
            ++p;
        }
        const char *e = p;
        while (*e && *e != ' ') {
            ++e;
        }
        if ((size_t)(e - p) == n && n && strncmp(p, word, n) == 0) {
            return 1;
        }
        p = e;
    }
    return 0;
}

int hem_operator_applies(const HemOperator *op, const char *kind_id) {
    if (!op || !kind_id || (hem_operator_flags(op) & HEM_OPF_INTERNAL)) {
        return 0;
    }
    const int nothing = strcmp(kind_id, "none") == 0;
    const HemOperatorInfo *in = hem_operator_info(op);
    if (in && in->kinds) {
        if (nothing) {
            return has_word(in->kinds, "none");
        }
        return has_word(in->kinds, "any") || has_word(in->kinds, kind_id);
    }
    /* the default rule: an operator that takes an entity or a path goes with a selection */
    const HemOptionSet *set = hem_option_set_find(op->params);
    const int targets = set && (hem_option_find(set, "entity") || hem_option_find(set, "path"));
    return targets ? !nothing : nothing;
}

/* ------------------------------------------------------------------ tool lists */

int hem_tool_listed(const HemOperator *op) {
    return op && !(hem_operator_flags(op) & HEM_OPF_INTERNAL);
}

int hem_tool_capability_on(const HemOperator *op, const HemOpContext *ctx) {
    return !ctx || !ctx->capability_on ||
           ctx->capability_on(hem_operator_capability(op), ctx->user);
}

int hem_tools_for_selection(const HemSelection *sel, const cJSON *doc, const HemOpContext *ctx,
                            const HemOperator **out, int max) {
    int n = 0;
    for (int i = 0; i < hem_operator_count(); ++i) {
        const HemOperator *op = hem_operator_at(i);
        if (hem_tool_listed(op) && hem_tool_capability_on(op, ctx) &&
            hem_operator_relevant(op, sel, doc)) {
            if (out && n < max) {
                out[n] = op;
            }
            ++n;
        }
    }
    return n;
}

/* Titles of the categories the core knows; others take their id with a capital. */
static const struct {
    const char *id, *title;
} k_categories[] = {
    {"scene", "Scene"},         {"item", "Lists"},      {"property", "Properties"},
    {"material", "Materials"},  {"entity", "Objects"},  {"heat", "Heat"},
    {"acoustics", "Acoustics"}, {"fluid", "Fluids"},    {"struct", "Structures"},
    {"rigid", "Rigid bodies"},  {"sketch", "Sketch"},   {"datum", "Reference geometry"},
    {"variable", "Variables"},  {"project", "Project"}, {"frame", "Frames"},
    {"other", "Other"},
};

const char *hem_tool_category_title(const char *category, char *buf, size_t size) {
    for (size_t i = 0; category && i < sizeof k_categories / sizeof k_categories[0]; ++i) {
        if (strcmp(k_categories[i].id, category) == 0) {
            return k_categories[i].title;
        }
    }
    snprintf(buf, size, "%s", category ? category : "");
    if (buf[0]) {
        buf[0] = (char)toupper((unsigned char)buf[0]);
    }
    return buf;
}

static int cmp_all(const void *pa, const void *pb) {
    const HemOperator *a = *(const HemOperator *const *)pa;
    const HemOperator *b = *(const HemOperator *const *)pb;
    char ba[64], bb[64];
    const int c = strcmp(hem_tool_category_title(hem_operator_category(a), ba, sizeof ba),
                         hem_tool_category_title(hem_operator_category(b), bb, sizeof bb));
    if (c) {
        return c;
    }
    const int t = strcmp(a->title, b->title);
    return t ? t : strcmp(a->name, b->name);
}

int hem_tools_all(const HemOpContext *ctx, const HemOperator **out, int max) {
    int n = 0;
    for (int i = 0; i < hem_operator_count(); ++i) {
        const HemOperator *op = hem_operator_at(i);
        if (hem_tool_listed(op) && hem_tool_capability_on(op, ctx)) {
            if (out && n < max) {
                out[n] = op;
            }
            ++n;
        }
    }
    if (out) {
        qsort((void *)out, (size_t)(n < max ? n : max), sizeof *out, cmp_all);
    }
    return n;
}

/* Case-insensitive substring search. */
static const char *find_ci(const char *hay, const char *needle, size_t n) {
    for (const char *h = hay; h && *h; ++h) {
        size_t i = 0;
        while (i < n && h[i] && tolower((unsigned char)h[i]) == tolower((unsigned char)needle[i])) {
            ++i;
        }
        if (i == n) {
            return h;
        }
    }
    return NULL;
}

/* 0 when a word of the query is in none of the operator's words, else a score. */
static int score_of(const HemOperator *op, const char *query) {
    int all = 1, words = 0;
    for (const char *p = query; *p;) {
        while (*p == ' ') {
            ++p;
        }
        const char *e = p;
        while (*e && *e != ' ') {
            ++e;
        }
        const size_t n = (size_t)(e - p);
        if (n) {
            ++words;
            all &= find_ci(op->title, p, n) || find_ci(op->name, p, n) ||
                   find_ci(op->description, p, n) || find_ci(hem_operator_category(op), p, n);
        }
        p = e;
    }
    if (!all) {
        return 0;
    }
    if (!words) {
        return 1;
    }
    /* the query as typed, without its outer spaces */
    while (*query == ' ') {
        ++query;
    }
    size_t q = strlen(query);
    while (q && query[q - 1] == ' ') {
        --q;
    }
    const char *at = find_ci(op->title, query, q);
    if (at == op->title) {
        return 4;
    }
    if (at) {
        return 3;
    }
    return find_ci(op->name, query, q) ? 2 : 1;
}

int hem_tools_search(const char *query, const HemOpContext *ctx, HemToolMatch *out, int max) {
    int n = 0;
    for (int s = 4; s >= 1; --s) { /* best first; registry order within a score */
        for (int i = 0; i < hem_operator_count(); ++i) {
            const HemOperator *op = hem_operator_at(i);
            if (!hem_tool_listed(op) || score_of(op, query ? query : "") != s) {
                continue;
            }
            if (out && n < max) {
                out[n] = (HemToolMatch){op, s, !hem_tool_capability_on(op, ctx)};
            }
            ++n;
        }
    }
    return n;
}

void hem_tool_off_hint(const HemOperator *op, char *buf, size_t size) {
    const HemCapability *cap = hem_capability_find(hem_operator_capability(op));
    snprintf(buf, size, "Turn on %s to use this", cap ? cap->title : hem_operator_capability(op));
}

/* ------------------------------------------------------------------ the keymap */

enum { MOD_CTRL = 1, MOD_ALT = 2, MOD_SHIFT = 4, MOD_CMD = 8 };

static int mod_of(const char *w, size_t n) {
    static const struct {
        const char *name;
        int bit;
    } k[] = {{"ctrl", MOD_CTRL}, {"control", MOD_CTRL}, {"alt", MOD_ALT}, {"option", MOD_ALT},
             {"opt", MOD_ALT},   {"shift", MOD_SHIFT},  {"cmd", MOD_CMD}, {"command", MOD_CMD},
#ifdef __APPLE__
             {"mod", MOD_CMD}
#else
             {"mod", MOD_CTRL}
#endif
    };
    for (size_t i = 0; i < sizeof k / sizeof k[0]; ++i) {
        if (strlen(k[i].name) == n) {
            size_t j = 0;
            while (j < n && tolower((unsigned char)w[j]) == k[i].name[j]) {
                ++j;
            }
            if (j == n) {
                return k[i].bit;
            }
        }
    }
    return 0;
}

int hem_key_normalise(const char *in, char *out, size_t size) {
    if (!out || !size) {
        return -1;
    }
    out[0] = '\0';
    if (!in) {
        return -1;
    }
    int mods = 0;
    char key[24] = "";
    const char *p = in;
    while (*p) {
        while (*p == ' ') {
            ++p;
        }
        const char *e = p;
        while (*e && *e != '+') {
            ++e;
        }
        const char *t = e; /* trim the part's trailing spaces */
        while (t > p && t[-1] == ' ') {
            --t;
        }
        const size_t n = (size_t)(t - p);
        if (n == 0 && *e == '+' && e[1] == '\0') { /* "Ctrl++": the plus key */
            snprintf(key, sizeof key, "+");
            break;
        }
        if (*e == '+') {
            const int m = mod_of(p, n);
            if (!m) {
                return -1; /* an unknown modifier */
            }
            mods |= m;
            p = e + 1;
            continue;
        }
        if (n == 0 || n >= sizeof key) {
            return -1;
        }
        for (size_t i = 0; i < n; ++i) { /* "f11" -> "F11", "space" -> "Space", "e" -> "E" */
            key[i] = (char)(i == 0 || n == 1 || (key[0] == 'F' && isdigit((unsigned char)p[i]))
                                ? toupper((unsigned char)p[i])
                                : tolower((unsigned char)p[i]));
        }
        key[n] = '\0';
        if (mod_of(key, n)) {
            return -1; /* modifiers with no key */
        }
        p = e;
    }
    if (!key[0]) {
        return -1;
    }
    snprintf(out, size, "%s%s%s%s%s", (mods & MOD_CTRL) ? "Ctrl+" : "",
             (mods & MOD_ALT) ? "Alt+" : "", (mods & MOD_SHIFT) ? "Shift+" : "",
             (mods & MOD_CMD) ? "Cmd+" : "", key);
    return 0;
}

/* One binding in the check: an operator's or a fixed one. */
typedef struct Bind {
    char key[32];
    const HemOperator *op;    /* or NULL */
    const HemKeyBinding *fix; /* or NULL */
} Bind;

/* Do the contexts of a and b overlap? */
static int overlap(const Bind *a, const Bind *b) {
    if (a->fix && b->fix) {
        return strcmp(a->fix->context, "global") == 0 || strcmp(b->fix->context, "global") == 0 ||
               strcmp(a->fix->context, b->fix->context) == 0;
    }
    if (a->fix || b->fix) {
        const HemKeyBinding *f = a->fix ? a->fix : b->fix;
        const HemOperator *op = a->fix ? b->op : a->op;
        return strcmp(f->context, "global") == 0 || hem_operator_applies(op, f->context) ||
               (strcmp(f->context, "none") != 0 && hem_operator_applies(op, "any"));
    }
    /* two operators: a selection kind (or nothing selected) both apply to */
    if (hem_operator_applies(a->op, "none") && hem_operator_applies(b->op, "none")) {
        return 1;
    }
    if (hem_operator_applies(a->op, "any") && hem_operator_applies(b->op, "any")) {
        return 1;
    }
    for (int i = 0; i < hem_selection_kind_count(); ++i) {
        const char *k = hem_selection_kind_at(i)->id;
        if (hem_operator_applies(a->op, k) && hem_operator_applies(b->op, k)) {
            return 1;
        }
    }
    return 0;
}

static const char *bind_name(const Bind *b) {
    return b->op ? b->op->name : b->fix->what;
}

static void add_clash(HemKeyClash *out, int max, int *n, const char *key, const char *a,
                      const char *b) {
    if (out && *n < max) {
        snprintf(out[*n].key, sizeof out[*n].key, "%s", key);
        snprintf(out[*n].a, sizeof out[*n].a, "%s", a);
        snprintf(out[*n].b, sizeof out[*n].b, "%s", b);
    }
    ++*n;
}

int hem_keymap_clashes(const HemKeyBinding *fixed, int n_fixed, const HemOpContext *ctx,
                       HemKeyClash *out, int max) {
    const int cap = hem_operator_count() + (n_fixed > 0 ? n_fixed : 0);
    Bind *b = (Bind *)calloc((size_t)(cap > 0 ? cap : 1), sizeof *b);
    if (!b) {
        return -1;
    }
    int nb = 0, n = 0;
    for (int i = 0; i < hem_operator_count(); ++i) {
        const HemOperator *op = hem_operator_at(i);
        const char *k = hem_operator_shortcut(op);
        if (!k[0] || !hem_tool_listed(op) || !hem_tool_capability_on(op, ctx)) {
            continue;
        }
        if (hem_key_normalise(k, b[nb].key, sizeof b[nb].key) != 0) {
            add_clash(out, max, &n, k, op->name, "(not a valid shortcut)");
            continue;
        }
        b[nb++].op = op;
    }
    for (int i = 0; i < n_fixed; ++i) {
        if (!fixed[i].key || !fixed[i].key[0]) {
            continue;
        }
        if (hem_key_normalise(fixed[i].key, b[nb].key, sizeof b[nb].key) != 0) {
            add_clash(out, max, &n, fixed[i].key, fixed[i].what, "(not a valid shortcut)");
            continue;
        }
        b[nb++].fix = &fixed[i];
    }
    for (int i = 0; i < nb; ++i) {
        for (int j = i + 1; j < nb; ++j) {
            if (strcmp(b[i].key, b[j].key) == 0 && overlap(&b[i], &b[j])) {
                add_clash(out, max, &n, b[i].key, bind_name(&b[i]), bind_name(&b[j]));
            }
        }
    }
    free(b);
    return n;
}
