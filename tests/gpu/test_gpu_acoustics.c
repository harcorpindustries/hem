/*
 * Linear acoustics on the GPU against the CPU reference (tests/acoustics_cases.h has the cases):
 *
 *   - every part of the module at once (CPML, impedance with a spring, soft and absorbing walls,
 *     relaxation, ISO 9613 air absorption, attenuation, monopole, dipole, piston, probes, maps)
 *     on both devices: the probe series and fields agree to single precision
 *   - the point source in free field and a room mode on the GPU against the analytic values
 *   - repeated runs and checkpoint / restore bit for bit on the GPU
 *   - device "auto" picks the GPU for a large region
 */
#include "acoustics_cases.h"

static double series_diff(HemWorld *a, HemWorld *b, const char *probe, double *peak) {
    size_t na = 0, nb = 0;
    double dt;
    double *x = ac_series(a, "ac", probe, &na, &dt);
    double *y = ac_series(b, "ac", probe, &nb, &dt);
    double d = x && y && na == nb && na > 0 ? 0.0 : INFINITY;
    *peak = 0.0;
    for (size_t i = 0; x && y && na == nb && i < na; ++i) {
        d = fmax(d, fabs(x[i] - y[i]));
        *peak = fmax(*peak, fabs(x[i]));
    }
    free(x);
    free(y);
    return d;
}

static void test_cpu_gpu(void) {
    static char json[8192];
    ac_busy_scene(json, sizeof json, "cpu");
    HemWorld *c = ac_must_build(json);
    ac_busy_scene(json, sizeof json, "gpu");
    HemWorld *g = ac_must_build(json);
    if (!c || !g) {
        hem_world_destroy(c);
        hem_world_destroy(g);
        return;
    }
    AcReport rc, rg;
    memset(&rc, 0, sizeof rc);
    memset(&rg, 0, sizeof rg);
    CHECK(ac_module_report(ac_state(g, "ac"), &rg) == 0 && rg.on_gpu);
    CHECK(ac_run(c, 8e-3, 1e-3) == 0);
    CHECK(ac_run(g, 8e-3, 1e-3) == 0);
    double pa, pb;
    const double da = series_diff(c, g, "a", &pa), db = series_diff(c, g, "b", &pb);
    CHECK(ac_module_report(ac_state(c, "ac"), &rc) == 0);
    CHECK(ac_module_report(ac_state(g, "ac"), &rg) == 0);
    printf("  CPU and GPU: probes differ by %.2e and %.2e of their peaks; energy %.6e and %.6e J\n",
           da / pa, db / pb, rc.energy_stored, rg.energy_stored);
    /* single precision over a few hundred steps */
    CHECK(da < 1e-4 * pa && db < 1e-4 * pb);
    CHECK(fabs(rc.energy_stored - rg.energy_stored) < 1e-4 * rc.energy_stored);
    CHECK(fabs(rc.energy_in - rg.energy_in) < 1e-4 * fabs(rc.energy_in));
    /* the maps */
    for (int m = 0; m < 2; ++m) {
        double *x = NULL, *y = NULL;
        size_t nx = 0, ny = 0;
        uint32_t d[3];
        CHECK(ac_module_monitor(ac_state(c, "ac"), m, &x, &nx, d) == 0);
        CHECK(ac_module_monitor(ac_state(g, "ac"), m, &y, &ny, d) == 0);
        double diff = 0.0, peak = 0.0;
        for (size_t i = 0; x && y && nx == ny && i < nx; ++i) {
            if (m == 1 && x[i] < 40.0) {
                continue; /* levels: compared where there is sound to speak of */
            }
            diff = fmax(diff, fabs(x[i] - y[i]));
            peak = fmax(peak, fabs(x[i]));
        }
        printf("  map %d: CPU and GPU differ by %.2e (peak %.3g)\n", m, diff, peak);
        /* dft: relative to the peak; spl: in dB where the level is above 0 dB */
        CHECK(nx == ny && (m == 0 ? diff < 1e-3 * peak : diff < 0.01));
        free(x);
        free(y);
    }
    hem_world_destroy(c);
    hem_world_destroy(g);
}

static void test_analytic(void) {
    const double e = ac_free_field_error("gpu", NULL);
    printf("  GPU point source in free field: largest error %.2f %% of the peak\n", 100.0 * e);
    CHECK(e < 0.02);
    const double L[3] = {0.5, 0.4, 0.3}, h = 0.02;
    static char json[4096];
    ac_room_scene(json, sizeof json, L, h, "gpu", NULL);
    HemWorld *w = ac_must_build(json);
    if (w) {
        CHECK(ac_run(w, 0.3, 0.05) == 0);
        size_t n = 0;
        double dt = 0.0;
        double *s = ac_series(w, "ac", "mic", &n, &dt);
        const int lmn[3] = {1, 0, 0};
        const double fd = ac_mode_discrete(L, lmn, ac_c0(), h, dt);
        const double fm = s ? ac_peak(s, n, dt, fd - 10.0, fd + 10.0) : 0.0;
        printf("  GPU room mode (1,0,0): %.3f Hz (scheme %.3f Hz)\n", fm, fd);
        CHECK(fabs(fm - fd) / fd < 2e-4);
        free(s);
        hem_world_destroy(w);
    }
}

static int same_series(HemWorld *a, HemWorld *b, const char *probe) {
    size_t na = 0, nb = 0;
    double dt;
    double *x = ac_series(a, "ac", probe, &na, &dt);
    double *y = ac_series(b, "ac", probe, &nb, &dt);
    const int same = x && y && na == nb && memcmp(x, y, na * sizeof(double)) == 0;
    free(x);
    free(y);
    return same;
}

static int same_field(HemWorld *a, HemWorld *b, const char *name) {
    const int fa = hem_world_find_field(a, name), fb = hem_world_find_field(b, name);
    HemFieldInfo ia, ib;
    if (fa < 0 || fb < 0 || hem_world_field_info(a, fa, &ia) != 0 ||
        hem_world_field_info(b, fb, &ib) != 0 || ia.values != ib.values) {
        return 0;
    }
    return memcmp(hem_world_field_data(a, fa), hem_world_field_data(b, fb),
                  ia.values * sizeof(float)) == 0;
}

static void test_bit_for_bit(void) {
    static char json[8192];
    ac_busy_scene(json, sizeof json, "gpu");
    HemWorld *a = ac_must_build(json), *b = ac_must_build(json), *c = ac_must_build(json);
    if (!a || !b || !c) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        hem_world_destroy(c);
        return;
    }
    CHECK(ac_run(a, 3e-3, 7e-4) == 0);
    void *blob = NULL;
    size_t size = 0;
    CHECK(hem_world_save_memory(a, &blob, &size) == 0);
    CHECK(ac_run(a, 7e-3, 7e-4) == 0);
    CHECK(hem_world_load_memory(b, blob, size) == 0);
    CHECK(ac_run(b, 7e-3, 7e-4) == 0);
    CHECK(ac_run(c, 7e-3, 7e-4) == 0);
    const int restored = same_field(a, b, "ac.p") && same_field(a, b, "ac.spl") &&
                         same_series(a, b, "a") && same_series(a, b, "b");
    const int repeated = same_field(a, c, "ac.p") && same_series(a, c, "a");
    printf("  GPU checkpoint / restore bit for bit: %s; a repeated run: %s\n",
           restored ? "yes" : "no", repeated ? "the same" : "different");
    CHECK(restored);
    CHECK(repeated);
    hem_world_free(blob);
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

static void test_auto(void) {
    const double L[3] = {0.8, 0.8, 0.8};
    static char json[4096];
    ac_room_scene(json, sizeof json, L, 0.02, "auto", NULL); /* 64000 cells */
    HemWorld *w = ac_must_build(json);
    AcReport r;
    memset(&r, 0, sizeof r);
    CHECK(w && ac_module_report(ac_state(w, "ac"), &r) == 0 && r.on_gpu);
    hem_world_destroy(w);
}

int main(void) {
    RUN_TEST(test_cpu_gpu);
    RUN_TEST(test_analytic);
    RUN_TEST(test_bit_for_bit);
    RUN_TEST(test_auto);
    return TEST_EXIT();
}
