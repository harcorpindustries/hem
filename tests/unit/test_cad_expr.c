/*
 * Expressions with units and variables (src/cad/expr.c): precedence and associativity, numbers,
 * units and prefixes (to SI), dimension checking with the position of the problem, functions
 * and their domains, refused results (division by zero, overflow, not finite), limits on
 * length and nesting, the names an expression uses, and variables evaluated in dependency order
 * through the document's graph, with cycles and failures reported.
 */
#include "hem_test.h"

#include "cad/expr.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846

/* Evaluate; the value (NAN on error, with the message printed when `show`). */
static double ev(const char *text, int dim_len, int dim_ang) {
    HemQuantity q;
    char err[256];
    if (hem_expr_eval(text, NULL, NULL, &q, err, sizeof err) != 0) {
        printf("  unexpected error for '%s': %s\n", text, err);
        return NAN;
    }
    if (q.dim[0] != dim_len || q.dim[1] != dim_ang) {
        printf("  '%s': dimension %d %d, expected %d %d\n", text, q.dim[0], q.dim[1], dim_len,
               dim_ang);
        return NAN;
    }
    return q.value;
}

/* Expect an error whose message starts with `prefix`. */
static int bad(const char *text, const char *prefix) {
    HemQuantity q;
    char err[256] = "";
    const int rc = hem_expr_eval(text, NULL, NULL, &q, err, sizeof err);
    const int ok = rc == -1 && strncmp(err, prefix, strlen(prefix)) == 0;
    if (!ok) {
        printf("  '%s': got '%s', expected '%s...'\n", text, err, prefix);
    }
    return ok;
}

static void test_arithmetic(void) {
    CHECK_NEAR(ev("1 + 2 * 3", 0, 0), 7.0, 0);
    CHECK_NEAR(ev("(1 + 2) * 3", 0, 0), 9.0, 0);
    CHECK_NEAR(ev("10 - 4 - 3", 0, 0), 3.0, 0);  /* left-associative */
    CHECK_NEAR(ev("24 / 4 / 2", 0, 0), 3.0, 0);  /* left-associative */
    CHECK_NEAR(ev("2 ^ 3 ^ 2", 0, 0), 512.0, 0); /* right-associative */
    CHECK_NEAR(ev("-2 ^ 2", 0, 0), -4.0, 0);     /* power binds tighter than minus */
    CHECK_NEAR(ev("2 ^ -1", 0, 0), 0.5, 0);
    CHECK_NEAR(ev("--3", 0, 0), 3.0, 0);
    CHECK_NEAR(ev("+3", 0, 0), 3.0, 0);
    CHECK_NEAR(ev("1.5e3", 0, 0), 1500.0, 0);
    CHECK_NEAR(ev("2.5E-2", 0, 0), 0.025, 1e-18);
    CHECK_NEAR(ev(".5", 0, 0), 0.5, 0);
    CHECK_NEAR(ev("\t 4 \t", 0, 0), 4.0, 0);
    CHECK_NEAR(ev("pi", 0, 0), PI, 0);
    CHECK_NEAR(ev("2 * pi * 3", 0, 0), 6.0 * PI, 1e-15);
}

static void test_units(void) {
    CHECK_NEAR(ev("25 mm", 1, 0), 0.025, 1e-18);
    CHECK_NEAR(ev("25mm", 1, 0), 0.025, 1e-18);
    CHECK_NEAR(ev("3 nm", 1, 0), 3e-9, 1e-24);
    CHECK_NEAR(ev("3 um", 1, 0), 3e-6, 1e-21);
    CHECK_NEAR(ev("3 \xc2\xb5m", 1, 0), 3e-6, 1e-21);
    CHECK_NEAR(ev("4 cm", 1, 0), 0.04, 1e-17);
    CHECK_NEAR(ev("2 m", 1, 0), 2.0, 0);
    CHECK_NEAR(ev("2 km", 1, 0), 2000.0, 0);
    CHECK_NEAR(ev("1 in", 1, 0), 0.0254, 0);
    CHECK_NEAR(ev("1 ft", 1, 0), 0.3048, 0);
    CHECK_NEAR(ev("180 deg", 0, 1), PI, 1e-15);
    CHECK_NEAR(ev("90\xc2\xb0", 0, 1), PI / 2, 1e-15);
    CHECK_NEAR(ev("1 rad", 0, 1), 1.0, 0);
    CHECK_NEAR(ev("2 mm^2", 2, 0), 2e-6, 1e-21); /* the power binds to the unit */
    CHECK_NEAR(ev("(2 mm)^2", 2, 0), 4e-6, 1e-21);
    CHECK_NEAR(ev("1 m^3", 3, 0), 1.0, 0);
    CHECK_NEAR(ev("1 m^-1", -1, 0), 1.0, 0);
    CHECK_NEAR(ev("10 mm + 1 cm", 1, 0), 0.02, 1e-17);
    CHECK_NEAR(ev("2 m * 3 m", 2, 0), 6.0, 0);
    CHECK_NEAR(ev("6 m^2 / 2 m", 1, 0), 3.0, 0);
    CHECK_NEAR(ev("30 deg / 1 rad", 0, 0), PI / 6, 1e-15);
    CHECK_NEAR(ev("1 in / 1 mm", 0, 0), 25.4, 1e-12);
    CHECK(bad("2 apples", "at 3: unknown unit 'apples'"));
    CHECK(bad("2 mm^x", "at 5: a unit's power"));
    CHECK(bad("2 mm^100", "at 5: a unit's power"));
    CHECK(bad("2 m^40", "at 4: the unit's power is too large"));
}

static void test_dimensions(void) {
    CHECK(bad("1 m + 30 deg", "at 5: cannot add an angle to a length"));
    CHECK(bad("1 m - 2", "at 5: cannot subtract a number from a length"));
    CHECK(bad("1 m^2 + 1 m", "at 7: cannot add a length to an area"));
    CHECK(bad("2 ^ 1 m", "at 3: a power must be a number, not a length"));
    CHECK(bad("(2 m) ^ 0.5", "at 7: a length can only be raised to a whole power"));
    CHECK_NEAR(ev("(2 m) ^ 2", 2, 0), 4.0, 0);
    CHECK_NEAR(ev("(1 m) ^ 0", 0, 0), 1.0, 0);
}

static void test_functions(void) {
    CHECK_NEAR(ev("sin(30 deg)", 0, 0), 0.5, 1e-15);
    CHECK_NEAR(ev("cos(0)", 0, 0), 1.0, 0);
    CHECK_NEAR(ev("tan(45 deg)", 0, 0), 1.0, 1e-15);
    CHECK_NEAR(ev("asin(1)", 0, 1), PI / 2, 1e-15);
    CHECK_NEAR(ev("acos(1)", 0, 1), 0.0, 0);
    CHECK_NEAR(ev("atan(1)", 0, 1), PI / 4, 1e-15);
    CHECK_NEAR(ev("atan2(1 m, 1 m)", 0, 1), PI / 4, 1e-15);
    CHECK_NEAR(ev("sqrt(16 mm^2)", 1, 0), 0.004, 1e-18);
    CHECK_NEAR(ev("sqrt(2)", 0, 0), sqrt(2.0), 0);
    CHECK_NEAR(ev("abs(-3 mm)", 1, 0), 0.003, 1e-18);
    CHECK_NEAR(ev("min(3 mm, 1 cm, 2 mm)", 1, 0), 0.002, 1e-18);
    CHECK_NEAR(ev("max(3, 7, -1)", 0, 0), 7.0, 0);
    CHECK_NEAR(ev("floor(2.7)", 0, 0), 2.0, 0);
    CHECK_NEAR(ev("ceil(2.1)", 0, 0), 3.0, 0);
    CHECK_NEAR(ev("round(2.5)", 0, 0), 3.0, 0);
    CHECK_NEAR(ev("max(sin(pi / 2), 0.5) * 2 mm", 1, 0), 0.002, 1e-18);
    CHECK(bad("sin(1 m)", "at 1: sin needs an angle or a number, not a length"));
    CHECK(bad("asin(2)", "at 1: asin needs a number from -1 to 1"));
    CHECK(bad("acos(1 m)", "at 1: acos needs a number"));
    CHECK(bad("atan2(1 m, 1)", "at 1: atan2 needs two values of one kind"));
    CHECK(bad("atan2(0, 0)", "at 1: atan2(0, 0)"));
    CHECK(bad("sqrt(1 m)", "at 1: sqrt of a length has no unit"));
    CHECK(bad("sqrt(-1)", "at 1: sqrt of a negative value"));
    CHECK(bad("min(1 m, 1 deg)", "at 1: min needs values of one kind"));
    CHECK(bad("floor(2 mm)", "at 1: floor needs a number"));
    CHECK(bad("sinh(1)", "at 1: unknown function 'sinh'"));
    CHECK(bad("sin()", "at 1: sin needs 1 value"));
    CHECK(bad("sin(1, 2)", "at 7: sin takes at most 1 values"));
    CHECK(bad("max(1, 2", "at 9: expected ',' or ')'"));
}

static void test_refused(void) {
    CHECK(bad("", "at 1: the expression is empty"));
    CHECK(bad("   ", "at 4: the expression is empty"));
    CHECK(bad("1 +", "at 4: the expression ends too early"));
    CHECK(bad("1 2", "at 3: unexpected '2'"));
    CHECK(bad("(1 + 2", "at 7: expected ')' to close the '(' at 1"));
    CHECK(bad("1 / 0", "at 3: division by zero"));
    CHECK(bad("1 m / (2 - 2)", "at 5: division by zero"));
    CHECK(bad("0 ^ -1", "at 3: division by zero"));
    CHECK(bad("1e308 * 10", "at 7: the result is not a finite number"));
    CHECK(bad("1e999", "at 1: '1e999' is not a finite number"));
    CHECK(bad("(-8) ^ 0.5", "at 6: a negative value to a fractional power"));
    CHECK(bad("10 ^ 400", "at 4: the result is not a finite number"));
    CHECK(bad("1 # 2", "at 3: unexpected '#'"));
    CHECK(bad("width", "at 1: unknown variable 'width'"));
    CHECK(bad(".", "at 1: not a number"));
    HemQuantity q;
    char err[64];
    CHECK(hem_expr_eval(NULL, NULL, NULL, &q, err, sizeof err) == -1);
    /* limits: length and nesting */
    char *big = (char *)malloc(HEM_EXPR_MAX_LEN + 2);
    memset(big, '1', HEM_EXPR_MAX_LEN + 1);
    big[HEM_EXPR_MAX_LEN + 1] = '\0';
    CHECK(bad(big, "at 4097: the expression is longer than 4096 bytes"));
    char deep[300];
    memset(deep, '(', 100);
    deep[100] = '1';
    memset(deep + 101, ')', 100);
    deep[201] = '\0';
    CHECK(bad(deep, "at "));
    memset(deep, '-', 200);
    deep[200] = '1';
    deep[201] = '\0';
    CHECK(bad(deep, "at "));
    memset(deep, '(', 30);
    deep[30] = '1';
    memset(deep + 31, ')', 30);
    deep[61] = '\0';
    CHECK_NEAR(ev(deep, 0, 0), 1.0, 0); /* within the limit */
    char longname[80];
    memset(longname, 'a', 70);
    longname[70] = '\0';
    CHECK(bad(longname, "at 1: a name is longer than 64 characters"));
    free(big);
    /* a short error buffer is truncated safely */
    char tiny[8];
    CHECK(hem_expr_eval("1 m + 1 deg", NULL, NULL, &q, tiny, sizeof tiny) == -1);
    CHECK(strlen(tiny) < sizeof tiny);
}

/* A lookup with two fixed variables. */
static int lookup(void *ctx, const char *name, HemQuantity *out) {
    (void)ctx;
    if (strcmp(name, "w") == 0) {
        out->value = 0.02;
        out->dim[0] = 1;
        out->dim[1] = 0;
        return 0;
    }
    if (strcmp(name, "broken") == 0) {
        return -2;
    }
    return -1;
}

static void collect(void *ctx, const char *name) {
    char *buf = (char *)ctx;
    strcat(buf, name);
    strcat(buf, ";");
}

static void test_names_and_lookup(void) {
    HemQuantity q;
    char err[256];
    CHECK(hem_expr_eval("w / 2 + 3 mm", lookup, NULL, &q, err, sizeof err) == 0);
    CHECK_NEAR(q.value, 0.013, 1e-17);
    CHECK(q.dim[0] == 1);
    CHECK(hem_expr_eval("w + broken", lookup, NULL, &q, err, sizeof err) == -1);
    CHECK(strcmp(err, "at 5: variable 'broken' has an error") == 0);
    char names[256] = "";
    CHECK(hem_expr_names("a + sin(b) * pi - max(a, c_2) + 2 mm", collect, names, err, sizeof err) ==
          4);
    CHECK(strcmp(names, "a;b;a;c_2;") == 0);
    /* names mode does not check dimensions or values */
    names[0] = '\0';
    CHECK(hem_expr_names("x + 1 deg / 0", collect, names, err, sizeof err) == 1);
    CHECK(hem_expr_names("x +", collect, names, err, sizeof err) == -1);
    char text[64];
    q.value = 0.025;
    q.dim[0] = 1;
    q.dim[1] = 0;
    hem_quantity_format(&q, text, sizeof text);
    CHECK(strcmp(text, "0.025 m") == 0);
    q.dim[0] = 2;
    q.dim[1] = -1;
    hem_quantity_format(&q, text, sizeof text);
    CHECK(strcmp(text, "0.025 m^2 rad^-1") == 0);
}

static void test_variables(void) {
    HemVariable v[5];
    memset(v, 0, sizeof v);
    /* listed out of dependency order on purpose */
    v[0].name = "area";
    v[0].expression = "width * height";
    v[1].name = "height";
    v[1].expression = "width / 2";
    v[2].name = "width";
    v[2].expression = "40 mm";
    v[3].name = "angle";
    v[3].expression = "atan2(height, width)";
    v[4].name = "bad";
    v[4].expression = "width + angle";
    char err[256];
    CHECK(hem_variables_eval(v, 5, err, sizeof err) == 1);
    CHECK(v[2].ok && fabs(v[2].value.value - 0.04) < 1e-17);
    CHECK(v[1].ok && fabs(v[1].value.value - 0.02) < 1e-17);
    CHECK(v[0].ok && fabs(v[0].value.value - 8e-4) < 1e-18 && v[0].value.dim[0] == 2);
    CHECK(v[3].ok && v[3].value.dim[1] == 1);
    CHECK(!v[4].ok);
    CHECK(strcmp(v[4].error, "at 7: cannot add an angle to a length") == 0);
    /* a variable that uses a failed one fails with a message naming it */
    HemVariable w[2];
    memset(w, 0, sizeof w);
    w[0].name = "a";
    w[0].expression = "1 / 0";
    w[1].name = "b";
    w[1].expression = "a + 1";
    CHECK(hem_variables_eval(w, 2, err, sizeof err) == 2);
    CHECK(strcmp(w[1].error, "at 1: variable 'a' has an error") == 0);
    /* cycles are named */
    HemVariable c[3];
    memset(c, 0, sizeof c);
    c[0].name = "a";
    c[0].expression = "b + 1";
    c[1].name = "b";
    c[1].expression = "c * 2";
    c[2].name = "c";
    c[2].expression = "a";
    CHECK(hem_variables_eval(c, 3, err, sizeof err) == -1);
    printf("  %s\n", err);
    CHECK(strncmp(err, "variables form a cycle: ", 24) == 0);
    /* along the dependency edges: c is used by b, b by a, a by c */
    CHECK(strstr(err, "c -> b -> a -> c") || strstr(err, "b -> a -> c -> b") ||
          strstr(err, "a -> c -> b -> a"));
    c[0].expression = "a + 1";
    c[1].expression = "1";
    c[2].expression = "1";
    CHECK(hem_variables_eval(c, 3, err, sizeof err) == -1);
    CHECK(strcmp(err, "variables form a cycle: a -> a") == 0);
    /* names: duplicates and bad names */
    c[0].expression = "1";
    c[1].name = "a";
    CHECK(hem_variables_eval(c, 3, err, sizeof err) == -1);
    CHECK(strcmp(err, "two variables are called 'a'") == 0);
    c[1].name = "2x";
    CHECK(hem_variables_eval(c, 3, err, sizeof err) == -1);
    c[1].name = "pi";
    CHECK(hem_variables_eval(c, 3, err, sizeof err) == -1);
    CHECK(hem_variables_eval(NULL, 0, err, sizeof err) == 0);
}

int main(void) {
    RUN_TEST(test_arithmetic);
    RUN_TEST(test_units);
    RUN_TEST(test_dimensions);
    RUN_TEST(test_functions);
    RUN_TEST(test_refused);
    RUN_TEST(test_names_and_lookup);
    RUN_TEST(test_variables);
    return TEST_EXIT();
}
