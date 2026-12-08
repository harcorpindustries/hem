/* SI prefixes both ways: what the app shows and what it takes when a value is typed. */
#include "hem_test.h"

#include <string.h>

#include "io/si_units.h"

static int same(const char *a, const char *b) {
    if (strcmp(a, b) != 0) {
        fprintf(stderr, "  got '%s', want '%s'\n", a, b);
        return 0;
    }
    return 1;
}

static void test_format(void) {
    char s[64];
    hem_format_length(0.03, s, sizeof s);
    CHECK(same(s, "30.00 mm"));
    hem_format_length(1e-8, s, sizeof s);
    CHECK(same(s, "10.00 nm"));
    hem_format_length(2.5e-6, s, sizeof s);
    CHECK(same(s, "2.500 \xc2\xb5m"));
    hem_format_length(-0.15, s, sizeof s);
    CHECK(same(s, "-150.0 mm"));
    hem_format_length(1.0, s, sizeof s);
    CHECK(same(s, "1.000 m"));
    hem_format_length(0.0, s, sizeof s);
    CHECK(same(s, "0.000 m"));
    hem_format_time(1.0296e-9, s, sizeof s);
    CHECK(same(s, "1.030 ns"));
    hem_format_time(1.907e-12, s, sizeof s);
    CHECK(same(s, "1.907 ps"));
    hem_format_time(3.3e-17, s, sizeof s);
    CHECK(same(s, "33.00 as"));
    hem_format_freq(5e14, s, sizeof s);
    CHECK(same(s, "500.0 THz"));
    hem_format_freq(6e9, s, sizeof s);
    CHECK(same(s, "6.000 GHz"));
    /* rounding carries into the next prefix */
    hem_format_length(0.99999, s, sizeof s);
    CHECK(same(s, "1.000 m"));
    /* compact for rulers and labels */
    hem_format_si(0.14, "m", 4, 1, s, sizeof s);
    CHECK(same(s, "140 mm"));
    hem_format_si(1e-7, "m", 3, 1, s, sizeof s);
    CHECK(same(s, "100 nm"));
}

static void test_parse(void) {
    double v = 0.0;
    CHECK(hem_parse_si("10 nm", "m", 1.0, &v) == 0);
    CHECK_NEAR(v, 1e-8, 1e-20);
    CHECK(hem_parse_si("2.5e-8", "m", 1.0, &v) == 0);
    CHECK_NEAR(v, 2.5e-8, 1e-20);
    CHECK(hem_parse_si("1.2 um", "m", 1.0, &v) == 0);
    CHECK_NEAR(v, 1.2e-6, 1e-18);
    CHECK(hem_parse_si("1.2 \xc2\xb5m", "m", 1.0, &v) == 0);
    CHECK_NEAR(v, 1.2e-6, 1e-18);
    CHECK(hem_parse_si("1.2\xce\xbcm", "m", 1.0, &v) == 0);
    CHECK_NEAR(v, 1.2e-6, 1e-18);
    CHECK(hem_parse_si("40 mm", "m", 1.0, &v) == 0);
    CHECK_NEAR(v, 0.04, 1e-15);
    CHECK(hem_parse_si("3 m", "m", 1.0, &v) == 0);
    CHECK_NEAR(v, 3.0, 1e-15);
    CHECK(hem_parse_si("500 THz", "Hz", 1.0, &v) == 0);
    CHECK_NEAR(v, 5e14, 1.0);
    CHECK(hem_parse_si("6 ghz", "Hz", 1.0, &v) == 0);
    CHECK_NEAR(v, 6e9, 1e-3);
    CHECK(hem_parse_si("3ns", "s", 1.0, &v) == 0);
    CHECK_NEAR(v, 3e-9, 1e-21);
    /* a bare number is in the unit the field showed */
    CHECK(hem_parse_si("25", "m", 1e-3, &v) == 0);
    CHECK_NEAR(v, 0.025, 1e-15);
    CHECK(hem_parse_si(" 7 ", "", 1.0, &v) == 0);
    CHECK_NEAR(v, 7.0, 0.0);
    /* wrong unit or junk is refused */
    CHECK(hem_parse_si("10 nz", "m", 1.0, &v) != 0);
    CHECK(hem_parse_si("10 s", "m", 1.0, &v) != 0);
    CHECK(hem_parse_si("abc", "m", 1.0, &v) != 0);
    CHECK(hem_parse_si("", "m", 1.0, &v) != 0);
    /* round trip of what the field shows */
    char s[64];
    const double xs[] = {1e-12, 3.3e-9, 0.123456, 4.2e3, -7.5e-5};
    for (size_t i = 0; i < sizeof xs / sizeof xs[0]; ++i) {
        hem_format_si(xs[i], "m", 6, 1, s, sizeof s);
        CHECK(hem_parse_si(s, "m", 1.0, &v) == 0);
        CHECK_NEAR(v / xs[i], 1.0, 1e-5);
    }
}

static void test_steps(void) {
    CHECK_NEAR(hem_si_tick(0.14, 12), 0.01, 1e-15);
    CHECK_NEAR(hem_si_tick(1.4e-6, 12), 1e-7, 1e-20);
    CHECK_NEAR(hem_si_step(0.03), 2e-4, 1e-15);
    CHECK_NEAR(hem_si_step(1e-8), 1e-10, 1e-22);
}

int main(void) {
    RUN_TEST(test_format);
    RUN_TEST(test_parse);
    RUN_TEST(test_steps);
    return TEST_EXIT();
}
