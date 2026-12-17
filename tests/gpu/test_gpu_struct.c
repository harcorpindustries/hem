/*
 * Elastodynamics on the GPU against the CPU reference (tests/struct_cases.h has the cases):
 *
 *   - a busy block (every kind of source, steel and glass, attenuation, CPML and fixed faces) on
 *     both devices: the probe series, fields and energies agree to single precision
 *   - Lamb's problem on the GPU against the wavenumber-integral solution
 *   - repeated runs and checkpoint / restore bit for bit on the GPU
 *   - a static cantilever solved on the GPU (single-precision conjugate gradients refined against
 *     double-precision residuals) against the CPU's solution
 */
#include "struct_cases.h"

static double series_diff(HemWorld *a, HemWorld *b, const char *probe, int c, double *peak) {
    size_t na = 0, nb = 0;
    double dt;
    double *x = sm_series(a, "s", probe, c, &na, &dt);
    double *y = sm_series(b, "s", probe, c, &nb, &dt);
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

static const char *k_bounds = "[{\"where\":\"zmin\",\"type\":\"cpml\",\"cells\":3},"
                              "{\"where\":\"xmax\",\"type\":\"fixed\"},"
                              "{\"where\":\"ymin\",\"type\":\"symmetry\"}]";

static void test_cpu_gpu(void) {
    static char json[8192];
    sm_block_scene(json, sizeof json, "cpu", 1, k_bounds);
    HemWorld *c = sm_must_build(json);
    sm_block_scene(json, sizeof json, "gpu", 1, k_bounds);
    HemWorld *g = sm_must_build(json);
    if (!c || !g) {
        hem_world_destroy(c);
        hem_world_destroy(g);
        return;
    }
    SmReport rc, rg;
    CHECK(sm_module_report(sm_state(g, "s"), &rg) == 0 && rg.on_gpu);
    CHECK(sm_run(c, 8e-5, 2e-5) == 0);
    CHECK(sm_run(g, 8e-5, 2e-5) == 0);
    double worst = 0.0;
    for (int k = 0; k < 6; ++k) {
        double pa, pb;
        const double da = series_diff(c, g, "a", k, &pa), db = series_diff(c, g, "b", k, &pb);
        worst = fmax(worst, fmax(da / pa, db / pb));
    }
    CHECK(sm_module_report(sm_state(c, "s"), &rc) == 0);
    CHECK(sm_module_report(sm_state(g, "s"), &rg) == 0);
    printf("  CPU and GPU: probes differ by %.2e of their peaks; energy %.6e and %.6e J, put in "
           "%.6e and %.6e J\n",
           worst, rc.energy_stored, rg.energy_stored, rc.energy_in, rg.energy_in);
    CHECK(worst < 1e-4);
    CHECK(fabs(rc.energy_stored - rg.energy_stored) < 1e-4 * rc.energy_stored);
    CHECK(fabs(rc.energy_in - rg.energy_in) < 1e-4 * fabs(rc.energy_in));
    /* the fields */
    const char *fields[4] = {"s.u", "s.v", "s.stress", "s.von_mises"};
    for (int f = 0; f < 4; ++f) {
        const int fc = hem_world_find_field(c, fields[f]), fg = hem_world_find_field(g, fields[f]);
        HemFieldInfo fi;
        hem_world_field_info(c, fc, &fi);
        const float *x = hem_world_field_data(c, fc), *y = hem_world_field_data(g, fg);
        double d = 0.0, pk = 0.0;
        for (size_t i = 0; i < fi.values; ++i) {
            d = fmax(d, fabs((double)x[i] - (double)y[i]));
            pk = fmax(pk, fabs((double)x[i]));
        }
        printf("  %s: CPU and GPU differ by %.2e of the peak\n", fields[f], d / pk);
        CHECK(d <= 1e-4 * pk);
    }
    hem_world_destroy(c);
    hem_world_destroy(g);
}

static void test_lamb_gpu(void) {
    LambResult r;
    memset(&r, 0, sizeof r);
    CHECK(sm_lamb("gpu", 0.0, &r) == 0);
    for (int k = 0; k < 2; ++k) {
        printf("  Lamb's problem on the GPU, r = %.0f m: RMS misfit %.2f %%, peak %.2f %%\n",
               r.r[k], 100.0 * r.misfit[k], 100.0 * r.peak_err[k]);
    }
    CHECK(r.misfit[0] < 0.04 && r.misfit[1] < 0.04);
    CHECK(r.peak_err[0] < 0.03 && r.peak_err[1] < 0.03);
}

static int same_field(HemWorld *a, HemWorld *b, const char *name) {
    const int fa = hem_world_find_field(a, name), fb = hem_world_find_field(b, name);
    HemFieldInfo ia;
    if (fa < 0 || fb < 0 || hem_world_field_info(a, fa, &ia) != 0) {
        return 0;
    }
    return memcmp(hem_world_field_data(a, fa), hem_world_field_data(b, fb),
                  ia.values * sizeof(float)) == 0;
}

static void test_checkpoint_gpu(void) {
    static char json[8192];
    sm_block_scene(json, sizeof json, "gpu", 1, k_bounds);
    HemWorld *a = sm_must_build(json);
    HemWorld *b = sm_must_build(json);
    HemWorld *c = sm_must_build(json);
    if (!a || !b || !c) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        hem_world_destroy(c);
        return;
    }
    CHECK(sm_run(a, 3e-5, 7e-6) == 0);
    void *blob = NULL;
    size_t size = 0;
    CHECK(hem_world_save_memory(a, &blob, &size) == 0);
    CHECK(sm_run(a, 7e-5, 7e-6) == 0);
    CHECK(hem_world_load_memory(b, blob, size) == 0);
    CHECK(sm_run(b, 7e-5, 7e-6) == 0);
    CHECK(sm_run(c, 7e-5, 7e-6) == 0);
    const int bit = same_field(a, b, "s.u") && same_field(a, b, "s.stress");
    const int repeat = same_field(a, c, "s.u") && same_field(a, c, "s.stress");
    printf("  GPU checkpoint / restore bit for bit: %s; a repeated run: %s\n", bit ? "yes" : "no",
           repeat ? "the same" : "different");
    CHECK(bit);
    CHECK(repeat);
    hem_world_free(blob);
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

static double cantilever_tip(const char *device, SmReport *r) {
    static char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"c\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.5},\"time\":{\"steps\":1},\"materials\":[{\"name\":\"steel\","
             "\"library\":\"structural_steel\"}],\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],"
             "\"max\":[0.4,0.02,0.04],\"cell\":0.005}],"
             "\"physics\":[{\"name\":\"s\",\"kind\":\"struct\",\"region\":\"r\","
             "\"analysis\":\"static\",\"device\":\"%s\",\"tolerance\":%s,"
             "\"background\":\"steel\",\"temperature_source\":\"fixed\","
             "\"temperature\":343.15,\"gravity\":\"standard\","
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"fixed\"}],"
             "\"loads\":[{\"kind\":\"traction\",\"where\":\"xmax\",\"direction\":[0,0,-1],"
             "\"amount\":1.25e6}]}]}",
             device, "1e-10");
    HemWorld *w = sm_must_build(json);
    if (!w) {
        return NAN;
    }
    double tip = NAN;
    if (sm_run(w, 1.0, 1.0) == 0) {
        void *st = sm_state(w, "s");
        tip = sm_module_face_mean(st, 0, 0.4, 2);
        sm_module_report(st, r);
    }
    hem_world_destroy(w);
    return tip;
}

static void test_static_gpu(void) {
    SmReport rc, rg;
    memset(&rc, 0, sizeof rc);
    memset(&rg, 0, sizeof rg);
    const double c = cantilever_tip("cpu", &rc), g = cantilever_tip("gpu", &rg);
    printf("  static cantilever: tip %.8g m on the CPU, %.8g m on the GPU (%d iterations, "
           "residual %.1e): %.1e apart\n",
           c, g, rg.iterations, rg.residual, fabs(g / c - 1.0));
    CHECK(rg.on_gpu);
    /* single-precision corrections refined against double-precision residuals to the same
     * tolerance as the CPU; two solutions with relative residuals of 1e-10 may differ by up to
     * the condition number of the cantilever's stiffness (about 1e6) times that, 1e-4: 1e-5 */
    CHECK(rg.residual <= 1e-10);
    CHECK(fabs(g / c - 1.0) < 1e-5);
    CHECK(fabs(rg.vm_max / rc.vm_max - 1.0) < 1e-5);
}

int main(void) {
    RUN_TEST(test_cpu_gpu);
    RUN_TEST(test_checkpoint_gpu);
    RUN_TEST(test_static_gpu);
    RUN_TEST(test_lamb_gpu);
    return TEST_EXIT();
}
