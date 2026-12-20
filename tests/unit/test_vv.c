/*
 * The V&V report's metrics and writer (src/validation):
 *   - FSV: identical data score zero (Excellent, GRADE 1, SPREAD 1); the measures are
 *     symmetric in the two data sets; a small amplitude change stays Excellent while a shifted
 *     resonance is graded worse; the category bounds 0.1, 0.2, 0.4, 0.8, 1.6
 *   - GCI (Celik et al. 2008): a solution phi = phi0 + C h^p on three grids gives back p, the
 *     extrapolated value phi0 and GCI = 1.25 e_a / (r^p - 1), for equal and unequal ratios;
 *     oscillatory convergence is detected; the order against an exact value
 *   - checks of each kind; a V&V 20 comparison's u_val (root sum square) and U_val = 2 u_val;
 *     the report (Markdown, HTML, JSON) of the quick cases
 */
#include "hem_test.h"

#include "validation/vv.h"

#include <cJSON.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double k_pi = 3.14159265358979323846;

static void test_fsv(void) {
    enum { N = 200 };
    double a[N], b[N], c[N], d[N];
    for (int i = 0; i < N; ++i) {
        const double x = (double)i / N;
        a[i] = 1.0 + 1.0 / (1.0 + pow((x - 0.5) / 0.03, 2.0)) + 0.2 * sin(2 * k_pi * 3 * x);
        b[i] = 1.01 * a[i];
        c[i] = 1.0 + 1.0 / (1.0 + pow((x - 0.6) / 0.03, 2.0)) + 0.2 * sin(2 * k_pi * 3 * x);
    }
    VvFsv same, small, shift, back;
    CHECK(vv_fsv(a, a, N, &same) == 0 && same.ok);
    CHECK(same.gdm < 1e-12 && same.grade[2] == 1 && same.spread[2] == 1);
    CHECK(fabs(same.hist[2][0] - 1.0) < 1e-12);
    CHECK(vv_fsv(b, a, N, &small) == 0);
    CHECK(vv_fsv(a, b, N, &back) == 0);
    CHECK_NEAR(small.gdm, back.gdm, 1e-9); /* symmetric */
    CHECK(small.gdm < 0.1 && small.grade[2] == 1);
    CHECK(vv_fsv(c, a, N, &shift) == 0);
    CHECK(shift.gdm > small.gdm && shift.grade[2] > 1);
    printf("  FSV: 1 %% scale GDM %.4f (grade %d, spread %d); shifted peak GDM %.3f (grade %d, "
           "spread %d, %s); break point %d\n",
           small.gdm, small.grade[2], small.spread[2], shift.gdm, shift.grade[2], shift.spread[2],
           vv_fsv_spread_name(shift.spread[2]), shift.breakpoint);
    double hist = 0.0;
    for (int k = 0; k < VV_FSV_CATS; ++k) {
        hist += shift.hist[2][k];
    }
    CHECK_NEAR(hist, 1.0, 1e-12);
    CHECK(vv_fsv_category(0.1) == 0 && vv_fsv_category(0.1001) == 1);
    CHECK(vv_fsv_category(1.6) == 4 && vv_fsv_category(1.61) == 5);
    CHECK(vv_fsv_category(NAN) == 5);
    CHECK(strcmp(vv_fsv_category_name(2), "Good") == 0);
    for (int i = 0; i < N; ++i) {
        d[i] = NAN;
    }
    CHECK(vv_fsv(d, a, N, &back) != 0); /* refused */
    CHECK(vv_fsv(a, a, 5, &back) != 0);
}

static void test_gci(void) {
    const double h[3] = {0.1, 0.2, 0.4}, hu[3] = {0.1, 0.15, 0.27};
    double phi[3], phu[3];
    for (int i = 0; i < 3; ++i) {
        phi[i] = 1.0 + 0.5 * h[i] * h[i];
        phu[i] = 1.0 + 0.5 * pow(hu[i], 1.5);
    }
    VvGci g;
    CHECK(vv_gci(h, phi, 3, 1.0, &g) == 0 && g.ok);
    CHECK_NEAR(g.p, 2.0, 1e-9);
    CHECK_NEAR(g.p_exact, 2.0, 1e-9);
    CHECK_NEAR(g.phi_ext, 1.0, 1e-12);
    CHECK(g.convergence == 1);
    const double ea = fabs((phi[0] - phi[1]) / phi[0]);
    CHECK_NEAR(g.gci21, 1.25 * ea / 3.0, 1e-12);
    CHECK_NEAR(g.asymptotic, 1.0, 0.02);
    /* unequal ratios: the fixed-point iteration */
    CHECK(vv_gci(hu, phu, 3, NAN, &g) == 0 && g.ok);
    CHECK_NEAR(g.p, 1.5, 1e-6);
    CHECK_NEAR(g.phi_ext, 1.0, 1e-9);
    CHECK(isnan(g.p_exact));
    printf("  GCI: unequal ratios %.3f / %.3f give p %.6f, extrapolated %.9f, GCI fine %.3e\n",
           g.r21, g.r32, g.p, g.phi_ext, g.gci21);
    /* oscillatory */
    const double osc[3] = {1.0, 1.01, 0.98};
    CHECK(vv_gci(h, osc, 3, NAN, &g) == 0 && g.convergence == -1);
    /* refused: grids out of order */
    const double bad[3] = {0.2, 0.1, 0.4};
    CHECK(vv_gci(bad, phi, 3, NAN, &g) != 0);
}

static void test_checks(void) {
    VvResult *r = (VvResult *)calloc(1, sizeof *r);
    CHECK(r != NULL);
    if (!r) {
        return;
    }
    CHECK(vv_check(r, "rel", "1", 1.004, 1.0, VV_ERR_REL, 5e-3, "t")->pass);
    CHECK(!vv_check(r, "rel", "1", 1.006, 1.0, VV_ERR_REL, 5e-3, "t")->pass);
    CHECK(vv_check(r, "db", "1", 1.1, 1.0, VV_ERR_DB, 1.0, "t")->pass);
    CHECK(vv_check(r, "upper", "dB", -70.0, NAN, VV_ERR_UPPER, -60.0, "t")->pass);
    CHECK(!vv_check(r, "upper", "dB", -50.0, NAN, VV_ERR_UPPER, -60.0, "t")->pass);
    CHECK(vv_check_range(r, "range", "dB", 1.0, 0.0, -0.4, 5.3, "t")->pass);
    CHECK(!vv_check_range(r, "range", "dB", 6.0, 0.0, -0.4, 5.3, "t")->pass);
    CHECK(!vv_check(r, "nan", "1", NAN, 1.0, VV_ERR_ABS, 1.0, "t")->pass);
    const double h[3] = {1, 2, 4}, phi[3] = {1.01, 1.04, 1.16};
    const VvStudy *s = vv_study(r, "q", "1", h, phi, 3, 1.0, 2.0, 1.7, "t");
    CHECK(s && s->pass && fabs(s->gci.p_exact - 2.0) < 1e-9);
    const double x[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    CHECK(vv_series(r, "s", "x", "y", x, x, x, 12, 1) != NULL);
    CHECK(r->series[0].fsv_result.ok && r->series[0].fsv_result.gdm == 0.0);
    /* V&V 20 comparison: u_val is the root sum square of the standard uncertainties (the GUM's
     * combined standard uncertainty), U_val = k u_val with k = 2 (NIST TN 1297) */
    const VvValidation *v = vv_validation(r, "q", "K", 1.5, 1.0, 0.3, 0.4, 1.2, "t");
    CHECK(v && fabs(v->E - 0.5) < 1e-15 && fabs(v->u_val - 1.3) < 1e-12);
    CHECK(v && v->k == 2.0 && fabs(v->U_val - 2.6) < 1e-12);
    vv_result_free(r);
    free(r);
}

static void test_report(const char *dir) {
    const VvContext ctx = {.level = VV_QUICK};
    const int total = vv_case_count();
    CHECK(total >= 4);
    CHECK(vv_case_find("thermo.if97") != NULL);
    CHECK(vv_case_match(vv_case_find("thermo.if97"), "thermo."));
    CHECK(vv_case_match(vv_case_find("thermo.if97"), "thermo*"));
    CHECK(!vv_case_match(vv_case_find("thermo.if97"), "em."));
    const VvCase **cases = (const VvCase **)calloc((size_t)total, sizeof *cases);
    VvResult *res = (VvResult *)calloc((size_t)total, sizeof *res);
    if (!cases || !res) {
        free(cases);
        free(res);
        CHECK(0);
        return;
    }
    int n = 0;
    for (int i = 0; i < total; ++i) {
        const VvCase *c = vv_case_at(i);
        CHECK(vv_standard_find(c->standard) != NULL); /* every case names a known standard */
        if (c->quick && strncmp(c->id, "thermo.", 7) == 0) {
            cases[n] = c;
            vv_run_case(c, &ctx, &res[n]);
            CHECK(res[n].status == VV_PASS);
            ++n;
        }
    }
    const VvReportInfo info = {.version = "test",
                               .git_sha = "-",
                               .device = "cpu",
                               .level = "quick",
                               .date = "-",
                               .platform = "test"};
    char err[256] = "";
    CHECK(vv_report_write(dir, cases, res, n, &info, err, sizeof err) == 0);
    char path[1100];
    snprintf(path, sizeof path, "%s/report.json", dir);
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    if (f) {
        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        char *text = (char *)calloc((size_t)size + 1, 1);
        if (text && fread(text, 1, (size_t)size, f) == (size_t)size) {
            cJSON *root = cJSON_Parse(text);
            CHECK(root != NULL);
            const cJSON *sum = cJSON_GetObjectItemCaseSensitive(root, "summary");
            const cJSON *passed = cJSON_GetObjectItemCaseSensitive(sum, "passed");
            CHECK(cJSON_IsNumber(passed) && passed->valueint == n);
            cJSON_Delete(root);
        }
        free(text);
        fclose(f);
    }
    snprintf(path, sizeof path, "%s/report.html", dir);
    f = fopen(path, "rb");
    CHECK(f != NULL);
    if (f) {
        fclose(f);
    }
    for (int i = 0; i < n; ++i) {
        vv_result_free(&res[i]);
    }
    free(cases);
    free(res);
}

int main(int argc, char **argv) {
    RUN_TEST(test_fsv);
    RUN_TEST(test_gci);
    RUN_TEST(test_checks);
    /* a nested folder that does not exist yet: the writer creates its parents */
    char dir[1000];
    snprintf(dir, sizeof dir, "%s/vv-report/nested", argc > 1 ? argv[1] : ".");
    test_report(dir);
    printf("[ -- ] test_report\n");
    return TEST_EXIT();
}
