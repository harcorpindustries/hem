/* Strict number parsing (src/io/parse_num.c): what atoi, atof and sscanf let through. */
#include "hem_test.h"

#include "io/parse_num.h"

#include <limits.h>

static void test_long(void) {
    long v = 7;
    CHECK(hem_parse_long("42", 0, 100, &v) == 0 && v == 42);
    CHECK(hem_parse_long(" -3\t", -10, 10, &v) == 0 && v == -3);
    v = 7;
    CHECK(hem_parse_long("", 0, 100, &v) != 0 && v == 7);
    CHECK(hem_parse_long("abc", 0, 100, &v) != 0 && v == 7);
    CHECK(hem_parse_long("12abc", 0, 100, &v) != 0 && v == 7); /* atoi gives 12 */
    CHECK(hem_parse_long("1e3", 0, 10000, &v) != 0);           /* atoi gives 1 */
    CHECK(hem_parse_long("101", 0, 100, &v) != 0);
    CHECK(hem_parse_long("-1", 0, 100, &v) != 0);
    CHECK(hem_parse_long("+5", 0, 100, &v) != 0);
    CHECK(hem_parse_long("99999999999999999999999", LONG_MIN, LONG_MAX, &v) != 0);
    CHECK(hem_parse_long(NULL, 0, 100, &v) != 0);
    CHECK(hem_parse_long("5", 0, 100, NULL) != 0);
}

static void test_int(void) {
    int v = 1;
    CHECK(hem_parse_int("65535", 0, 65535, &v) == 0 && v == 65535);
    CHECK(hem_parse_int("65536", 0, 65535, &v) != 0 && v == 65535);
    CHECK(hem_parse_int("2147483648", INT_MIN, INT_MAX, &v) != 0); /* overflow: atoi is UB */
}

static void test_double(void) {
    double v = 0.0;
    CHECK(hem_parse_double("1.5e-3", 0.0, 1.0, &v) == 0 && v == 1.5e-3);
    CHECK(hem_parse_double(".25", 0.0, 1.0, &v) == 0 && v == 0.25);
    CHECK(hem_parse_double("-2", -5.0, 5.0, &v) == 0 && v == -2.0);
    v = 9.0;
    CHECK(hem_parse_double("nan", -1e30, 1e30, &v) != 0 && v == 9.0);
    CHECK(hem_parse_double("-nan", -1e30, 1e30, &v) != 0);
    CHECK(hem_parse_double("inf", -1e30, 1e30, &v) != 0);
    CHECK(hem_parse_double("1e999", -1e300, 1e300, &v) != 0);
    CHECK(hem_parse_double("1.0x", 0.0, 2.0, &v) != 0); /* atof gives 1 */
    CHECK(hem_parse_double("3", 0.0, 2.0, &v) != 0);
    CHECK(hem_parse_double("1e-320", 0.0, 1.0, &v) == 0); /* subnormal: still a value */
    float f = 0.0f;
    CHECK(hem_parse_float("0.5", 0.0f, 1.0f, &f) == 0 && f == 0.5f);
    CHECK(hem_parse_float("1e39", -1e30f, 1e30f, &f) != 0);
}

static void test_lists(void) {
    double d[5] = {0, 0, 0, 0, 0};
    CHECK(hem_parse_doubles("0.1,-2,3e2", ',', -1e3, 1e3, d, 3, 3) == 3);
    CHECK(d[0] == 0.1 && d[1] == -2.0 && d[2] == 300.0);
    CHECK(hem_parse_doubles("360,360,132,0.34", ',', 0.0, 1e5, d, 3, 5) == 4 && d[3] == 0.34);
    CHECK(hem_parse_doubles("1,2", ',', 0.0, 9.0, d, 3, 3) == -1);
    CHECK(hem_parse_doubles("1,2,3,4", ',', 0.0, 9.0, d, 3, 3) == -1);
    CHECK(hem_parse_doubles("1,,3", ',', 0.0, 9.0, d, 3, 3) == -1);
    CHECK(hem_parse_doubles("1,2,3,", ',', 0.0, 9.0, d, 3, 3) == -1);
    CHECK(hem_parse_doubles("1;2;3", ',', 0.0, 9.0, d, 3, 3) == -1);
    int v[3] = {0, 0, 0};
    CHECK(hem_parse_ints("1600x900", 'x', 1, 32768, v, 2) == 0 && v[0] == 1600 && v[1] == 900);
    CHECK(hem_parse_ints("1600x", 'x', 1, 32768, v, 2) != 0);
    CHECK(hem_parse_ints("1600x900x2", 'x', 1, 32768, v, 2) != 0);
    CHECK(hem_parse_ints("8,8,4", ',', 1, 256, v, 3) == 0 && v[2] == 4);
    CHECK(hem_parse_ints("8,8,0", ',', 1, 256, v, 3) != 0);
}

int main(void) {
    RUN_TEST(test_long);
    RUN_TEST(test_int);
    RUN_TEST(test_double);
    RUN_TEST(test_lists);
    return TEST_EXIT();
}
