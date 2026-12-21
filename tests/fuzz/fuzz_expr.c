/*
 * Fuzz target: expressions with units and variables (src/cad/expr.c), which people and agents
 * type into every length and angle field. Whatever the text, evaluation must end with a finite
 * value or an error message that names a position; listing names must agree with evaluation
 * about whether the text parses; and a set of variables built from the text must evaluate or
 * be refused without reading out of bounds.
 */
#include "fuzz.h"

#include "cad/expr.h"

#include <math.h>
#include <string.h>

#define CHECK_FUZZ(cond)                                                                           \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "check failed: %s\n", #cond);                                          \
            abort();                                                                               \
        }                                                                                          \
    } while (0)

static int lookup(void *ctx, const char *name, HemQuantity *out) {
    (void)ctx;
    if (strcmp(name, "w") == 0 || strcmp(name, "h") == 0) {
        out->value = name[0] == 'w' ? 0.04 : 0.02;
        out->dim[0] = 1;
        out->dim[1] = 0;
        return 0;
    }
    return strcmp(name, "broken") == 0 ? -2 : -1;
}

static void count(void *ctx, const char *name) {
    CHECK_FUZZ(name && name[0] && strlen(name) <= HEM_EXPR_NAME_MAX);
    ++*(int *)ctx;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    char *s = fuzz_text(data, size);
    if (!s) {
        return 0;
    }
    HemQuantity q = {0.0, {0, 0}};
    char err[256];
    if (hem_expr_eval(s, lookup, NULL, &q, err, sizeof err) == 0) {
        CHECK_FUZZ(isfinite(q.value));
        CHECK_FUZZ(abs(q.dim[0]) <= 32 && abs(q.dim[1]) <= 32);
        int n = 0;
        CHECK_FUZZ(hem_expr_names(s, count, &n, err, sizeof err) == n);
    } else {
        CHECK_FUZZ(strncmp(err, "at ", 3) == 0);
    }
    int n = 0;
    const int names = hem_expr_names(s, count, &n, err, sizeof err);
    CHECK_FUZZ(names == -1 || names == n);
    /* the text as one variable among others that use it */
    HemVariable v[3];
    memset(v, 0, sizeof v);
    v[0].name = "a";
    v[0].expression = s;
    v[1].name = "b";
    v[1].expression = "a + a";
    v[2].name = "w";
    v[2].expression = "2 mm";
    const int failed = hem_variables_eval(v, 3, err, sizeof err);
    CHECK_FUZZ(failed >= -1 && failed <= 3);
    for (int i = 0; failed >= 0 && i < 3; ++i) {
        CHECK_FUZZ(!v[i].ok || isfinite(v[i].value.value));
        CHECK_FUZZ(v[i].ok || strncmp(v[i].error, "at ", 3) == 0);
    }
    free(s);
    return 0;
}
