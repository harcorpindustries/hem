/*
 * Regression tests for review findings: UTF-8-safe truncation, CSV cells that cannot become
 * spreadsheet formulas, non-finite particles from the API, and an emitting plane at the edge
 * of a periodic axis.
 */
#include "hem/hem.h"
#include "hem_test.h"
#include "io/text_safe.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void test_utf8(void) {
    /* "aé€" = 61 | c3 a9 | e2 82 ac */
    const char *s = "a\xc3\xa9\xe2\x82\xac";
    CHECK(hem_utf8_fit(s, 10) == 6);
    CHECK(hem_utf8_fit(s, 6) == 6);
    CHECK(hem_utf8_fit(s, 5) == 3); /* the euro sign would be cut: left out whole */
    CHECK(hem_utf8_fit(s, 4) == 3);
    CHECK(hem_utf8_fit(s, 2) == 1); /* the e-acute would be cut */
    CHECK(hem_utf8_fit(s, 0) == 0);
    char out[5];
    hem_utf8_copy(out, sizeof out, s); /* room for 4 bytes */
    CHECK(strcmp(out, "a\xc3\xa9") == 0);
    hem_utf8_copy(out, 1, s);
    CHECK(out[0] == '\0');
    /* well-formed UTF-8 (RFC 3629) and the first byte that is not */
    size_t bad = 99;
    CHECK(hem_utf8_valid(s, strlen(s), &bad) && bad == 99);
    CHECK(hem_utf8_valid("", 0, NULL));
    CHECK(hem_utf8_valid("\xf0\x9f\xa7\xaa \xe7\x8e\xbb\xef\xbf\xbd", 11,
                         NULL));                        /* U+1F9EA, U+73BB, U+FFFD */
    CHECK(hem_utf8_valid("\xf4\x8f\xbf\xbf", 4, NULL)); /* U+10FFFF */
    static const struct {
        const char *text;
        size_t at;
    } k_bad[] = {
        {"ab\x80", 2},           /* continuation byte without a lead */
        {"a\xc0\x80", 1},        /* overlong NUL */
        {"\xc1\xbf", 0},         /* overlong */
        {"\xe0\x80\xaf", 0},     /* overlong slash */
        {"x\xed\xa0\x80", 1},    /* surrogate U+D800 */
        {"\xf4\x90\x80\x80", 0}, /* above U+10FFFF */
        {"\xf5\x80\x80\x80", 0}, /* no such lead byte */
        {"\xff", 0},             /* no such byte */
        {"ok\xe2\x82", 2},       /* the text ends inside a character */
        {"\xc3\xa9\xc3(", 2},    /* a lead byte followed by ASCII */
        {"\xf0\x9f\xa7(", 0},    /* the fourth byte is missing */
    };
    for (size_t i = 0; i < sizeof k_bad / sizeof k_bad[0]; ++i) {
        bad = 99;
        CHECK(!hem_utf8_valid(k_bad[i].text, strlen(k_bad[i].text), &bad));
        CHECK(bad == k_bad[i].at);
        if (bad != k_bad[i].at) {
            fprintf(stderr, "  case %zu: bad at %zu, expected %zu\n", i, bad, k_bad[i].at);
        }
    }
    /* the length is honoured: a NUL inside is a character like any other */
    CHECK(hem_utf8_valid("a\0b", 3, NULL));
    CHECK(!hem_utf8_valid("\xc3\xa9", 1, NULL));
}

static void cell_text(const char *in, char *out, size_t size) {
    FILE *f = tmpfile();
    CHECK(f != NULL);
    if (!f) {
        out[0] = '\0';
        return;
    }
    hem_csv_write_cell(f, in);
    rewind(f);
    const size_t n = fread(out, 1, size - 1, f);
    out[n] = '\0';
    fclose(f);
}

static void test_csv_cells(void) {
    char got[128];
    cell_text("probe", got, sizeof got);
    CHECK(strcmp(got, "probe") == 0);
    cell_text("=cmd|' /C calc'!A0", got, sizeof got);
    CHECK(strcmp(got, "'=cmd|' /C calc'!A0") == 0);
    cell_text("+1", got, sizeof got);
    CHECK(got[0] == '\'');
    cell_text("-x", got, sizeof got);
    CHECK(got[0] == '\'');
    cell_text("@sum", got, sizeof got);
    CHECK(got[0] == '\'');
    cell_text("a,b", got, sizeof got);
    CHECK(strcmp(got, "\"a,b\"") == 0);
    cell_text("=a,\"b\"", got, sizeof got);
    CHECK(strcmp(got, "\"'=a,\"\"b\"\"\"") == 0);
    CHECK(hem_csv_formula_start("=x") && !hem_csv_formula_start("x=") &&
          !hem_csv_formula_start(""));
}

static const char *k_beam =
    "{\"schema_version\":1,\"name\":\"beam\",\"domain\":{\"min\":0,\"max\":0.02,\"cell\":0.001},"
    "\"time\":{\"steps\":20},\"boundaries\":\"cpml\","
    "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":1000}],"
    "\"particle_sources\":[{\"name\":\"gun\",\"type\":\"beam\",\"species\":\"e\","
    "\"center\":[0.01,0.01,0.006],\"direction\":\"+z\",\"energy_ev\":100,\"current\":0.001}],"
    "\"particles\":{\"max\":1000}}";

static void test_nonfinite_particles(void) {
    HemScene s;
    char err[512];
    CHECK(hem_scene_parse_json(k_beam, &s, err, sizeof err) == 0);
    HemSolverOptions opt;
    memset(&opt, 0, sizeof opt);
    opt.backend = HEM_BACKEND_CPU;
    HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
    CHECK(sv != NULL);
    if (sv) {
        const double ok_pos[3] = {0.01, 0.01, 0.01}, ok_mom[3] = {0.0, 0.0, 1e6};
        const double nan_pos[3] = {0.01, NAN, 0.01}, inf_mom[3] = {0.0, 0.0, INFINITY};
        CHECK(hem_solver_add_particles(sv, 0, ok_pos, ok_mom, 1) == 1);
        CHECK(hem_solver_add_particles(sv, 0, nan_pos, ok_mom, 1) == 0);
        CHECK(hem_solver_add_particles(sv, 0, ok_pos, inf_mom, 1) == 0);
        CHECK(hem_solver_step(sv, 5) >= 0);
        HemParticleStats st;
        CHECK(hem_solver_particle_stats(sv, &st) == 0);
        CHECK(isfinite(st.kinetic_energy) && isfinite(st.field_energy));
        hem_solver_destroy(sv);
    }
    hem_scene_free(&s);
}

/* An emitting plane at node 0 of a periodic axis has no cell behind it (it used to read the
 * field at index -1): refused at setup. One cell in is accepted. */
static void test_emitter_on_periodic_edge(void) {
    const char *fmt =
        "{\"schema_version\":1,\"name\":\"diode\",\"domain\":{\"min\":0,\"max\":0.01,"
        "\"cell\":0.001},\"time\":{\"steps\":10},\"boundaries\":\"periodic\","
        "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":100}],"
        "\"particle_sources\":[{\"name\":\"k\",\"type\":\"emission\",\"species\":\"e\","
        "\"direction\":\"+x\",\"position\":%s}],\"particles\":{\"max\":1000}}";
    char json[1024];
    snprintf(json, sizeof json, fmt, "0.002");
    for (int k = 0; k < 2; ++k) {
        HemScene s;
        char err[512] = "";
        const int parsed = hem_scene_parse_json(json, &s, err, sizeof err) == 0;
        CHECK(parsed);
        if (!parsed) {
            continue;
        }
        if (k == 0) {
            /* the plane moved onto node 0 through the C API, past the file loader's checks */
            s.particles->sources[0].center[0] = 0.0;
        }
        HemSolverOptions opt;
        memset(&opt, 0, sizeof opt);
        opt.backend = HEM_BACKEND_CPU;
        HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
        if (k == 0) {
            CHECK(sv == NULL); /* refused (by validation or the emitter setup), never run */
            printf("  plane at node 0: %s\n", err);
        } else {
            CHECK(sv != NULL);
            if (sv) {
                CHECK(hem_solver_step(sv, 5) >= 0);
            }
        }
        if (sv) {
            hem_solver_destroy(sv);
        }
        hem_scene_free(&s);
    }
}

int main(void) {
    RUN_TEST(test_utf8);
    RUN_TEST(test_csv_cells);
    RUN_TEST(test_nonfinite_particles);
    RUN_TEST(test_emitter_on_periodic_edge);
    return TEST_EXIT();
}
