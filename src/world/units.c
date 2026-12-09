/*
 * SI unit strings to dimension exponents (kg, m, s, A, K, mol, cd), so a coupling can check that
 * both ends mean the same quantity. Grammar: terms separated by '*', '.', ' ' (multiply) or '/'
 * (divide the next term), each a symbol with an optional integer exponent: "W/m^3", "kg m^-3",
 * "V/m", "m/s^2", "1". No prefixes: fields are stored in base SI units.
 */
#include "hem/world.h"

#include <stdlib.h>
#include <string.h>

typedef struct Sym {
    const char *name;
    int d[7];
} Sym;

/* longest names first where one is a prefix of another (cd/C, mol/m, Pa, Wb/W, Hz/H) */
static const Sym k_syms[] = {
    {"mol", {0, 0, 0, 0, 0, 1, 0}},  {"Ohm", {1, 2, -3, -2, 0, 0, 0}},
    {"kg", {1, 0, 0, 0, 0, 0, 0}},   {"cd", {0, 0, 0, 0, 0, 0, 1}},
    {"Pa", {1, -1, -2, 0, 0, 0, 0}}, {"Hz", {0, 0, -1, 0, 0, 0, 0}},
    {"Wb", {1, 2, -2, -1, 0, 0, 0}}, {"sr", {0, 0, 0, 0, 0, 0, 0}},
    {"rad", {0, 0, 0, 0, 0, 0, 0}},  {"m", {0, 1, 0, 0, 0, 0, 0}},
    {"s", {0, 0, 1, 0, 0, 0, 0}},    {"A", {0, 0, 0, 1, 0, 0, 0}},
    {"K", {0, 0, 0, 0, 1, 0, 0}},    {"N", {1, 1, -2, 0, 0, 0, 0}},
    {"J", {1, 2, -2, 0, 0, 0, 0}},   {"W", {1, 2, -3, 0, 0, 0, 0}},
    {"C", {0, 0, 1, 1, 0, 0, 0}},    {"V", {1, 2, -3, -1, 0, 0, 0}},
    {"S", {-1, -2, 3, 2, 0, 0, 0}},  {"F", {-1, -2, 4, 2, 0, 0, 0}},
    {"H", {1, 2, -2, -2, 0, 0, 0}},  {"T", {1, 0, -2, -1, 0, 0, 0}},
};

static int is_alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

int hem_unit_parse(const char *unit, int dims[7]) {
    int d[7] = {0, 0, 0, 0, 0, 0, 0};
    if (!unit || !dims) {
        return -1;
    }
    const char *p = unit;
    int sign = 1, terms = 0, pending_op = 0;
    while (*p) {
        if (*p == ' ' || *p == '*' || *p == '.') {
            ++p;
            continue;
        }
        if (*p == '/') {
            if (pending_op) {
                return -1;
            }
            sign = -1;
            pending_op = 1;
            ++p;
            continue;
        }
        if (*p == '1' && terms == 0 && !is_alpha(p[1]) && p[1] != '^') {
            ++p; /* dimensionless "1" (also "1/s") */
            ++terms;
            continue;
        }
        const char *start = p;
        while (is_alpha(*p)) {
            ++p;
        }
        const size_t len = (size_t)(p - start);
        if (len == 0) {
            return -1;
        }
        const Sym *sym = NULL;
        for (size_t i = 0; i < sizeof k_syms / sizeof k_syms[0]; ++i) {
            if (strlen(k_syms[i].name) == len && strncmp(k_syms[i].name, start, len) == 0) {
                sym = &k_syms[i];
                break;
            }
        }
        if (!sym) {
            return -1;
        }
        long e = 1;
        if (*p == '^') {
            ++p;
            char *end = NULL;
            e = strtol(p, &end, 10);
            if (end == p || e < -12 || e > 12) {
                return -1;
            }
            p = end;
        }
        for (int a = 0; a < 7; ++a) {
            d[a] += sign * (int)e * sym->d[a];
        }
        sign = 1;
        pending_op = 0;
        ++terms;
    }
    if (terms == 0 || pending_op) {
        return -1;
    }
    memcpy(dims, d, sizeof d);
    return 0;
}

int hem_unit_compatible(const char *a, const char *b) {
    int da[7], db[7];
    if (hem_unit_parse(a, da) != 0 || hem_unit_parse(b, db) != 0) {
        return 0;
    }
    return memcmp(da, db, sizeof da) == 0;
}
