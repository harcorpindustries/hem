/*
 * Fluid flow on the GPU against the CPU reference (tests/fluid_cases.h has the cases):
 *
 *   - most of the module at once (a parabolic inlet with a ramp, a pressure outlet, a wall
 *     function, symmetry, a spinning curved body, a staircase body, LES, a body force, probes,
 *     forces and planes) on both devices, for D3Q19 and D3Q27: velocities, forces and probes
 *     agree to single precision
 *   - plane Poiseuille flow on the GPU in single precision
 *   - flow past a cylinder at Re 100: the Strouhal number and the drag coefficient
 *   - repeated runs and checkpoint / restore bit for bit on the GPU
 *   - heat and scalars: natural convection with a turbulence model, a scalar and its source on
 *     both devices; natural convection at Ra 1e5 against de Vahl Davis (1983); checkpoints
 */
#include "fluid_cases.h"

/* Largest difference of the velocity fields of two worlds, relative to the largest speed. */
static double field_diff(HemWorld *a, HemWorld *b) {
    const int fa = hem_world_find_field(a, "fl.u"), fb = hem_world_find_field(b, "fl.u");
    HemFieldInfo ia, ib;
    if (fa < 0 || fb < 0 || hem_world_field_info(a, fa, &ia) != 0 ||
        hem_world_field_info(b, fb, &ib) != 0 || ia.values != ib.values) {
        return INFINITY;
    }
    const float *x = hem_world_field_data(a, fa), *y = hem_world_field_data(b, fb);
    double d = 0.0, peak = 0.0;
    for (size_t i = 0; i < ia.values; ++i) {
        d = fmax(d, fabs((double)x[i] - (double)y[i]));
        peak = fmax(peak, fabs((double)x[i]));
    }
    return peak > 0.0 ? d / peak : INFINITY;
}

/* Largest difference of a force's series, relative to its largest magnitude. */
static double force_diff(HemWorld *a, HemWorld *b, const char *name) {
    void *sa = fl_state(a, "fl"), *sb = fl_state(b, "fl");
    size_t na = 0, nb = 0;
    const double *x = fl_module_force_series(sa, fl_module_force_find(sa, name), &na);
    const double *y = fl_module_force_series(sb, fl_module_force_find(sb, name), &nb);
    const FlConfig *cfg = fl_module_config(sa);
    if (!x || !y || na != nb || na == 0 || !cfg) {
        return INFINITY;
    }
    const size_t stride = 3u * (size_t)cfg->nforce;
    double d = 0.0, peak = 0.0;
    for (size_t i = 0; i < na; ++i) {
        for (int c = 0; c < 3; ++c) {
            d = fmax(d, fabs(x[i * stride + (size_t)c] - y[i * stride + (size_t)c]));
            peak = fmax(peak, fabs(x[i * stride + (size_t)c]));
        }
    }
    return peak > 0.0 ? d / peak : INFINITY;
}

static void cpu_gpu_case(const char *lattice, const char *collision, const char *turbulence) {
    static char json[8192];
    fl_busy_scene(json, sizeof json, "cpu", lattice, collision, turbulence);
    HemWorld *c = fl_must_build(json);
    fl_busy_scene(json, sizeof json, "gpu", lattice, collision, turbulence);
    HemWorld *g = fl_must_build(json);
    if (!c || !g) {
        hem_world_destroy(c);
        hem_world_destroy(g);
        return;
    }
    FlReport rc, rg;
    memset(&rc, 0, sizeof rc);
    memset(&rg, 0, sizeof rg);
    CHECK(fl_module_report(fl_state(g, "fl"), &rg) == 0 && rg.on_gpu);
    CHECK(fl_run(c, 0.03, 0.01) == 0);
    CHECK(fl_run(g, 0.03, 0.01) == 0);
    const double du = field_diff(c, g);
    const double fb = force_diff(c, g, "ball"), fa = force_diff(c, g, "all");
    CHECK(fl_module_report(fl_state(c, "fl"), &rc) == 0);
    CHECK(fl_module_report(fl_state(g, "fl"), &rg) == 0);
    printf("  %s, %s, %s: %ld steps; CPU and GPU differ by %.2e (velocity), %.2e and %.2e "
           "(forces); kinetic energy %.6e and %.6e J; mass %.9e and %.9e kg\n",
           lattice, collision, turbulence, rc.steps, du, fb, fa, rc.kinetic_energy,
           rg.kinetic_energy, rc.mass, rg.mass);
    /* single precision over some fifty steps */
    CHECK(rc.steps == rg.steps && rc.steps > 40);
    CHECK(du < 1e-4);
    CHECK(fb < 1e-3 && fa < 1e-3);
    CHECK(fabs(rc.kinetic_energy - rg.kinetic_energy) < 1e-4 * rc.kinetic_energy);
    CHECK(fabs(rc.mass - rg.mass) < 1e-6 * rc.mass);
    /* the probes */
    void *sc = fl_state(c, "fl"), *sg = fl_state(g, "fl");
    size_t nc = 0, ng = 0;
    const double *pc = fl_module_probe_series(sc, fl_module_probe_find(sc, "a"), &nc);
    const double *pg = fl_module_probe_series(sg, fl_module_probe_find(sg, "a"), &ng);
    CHECK(pc && pg && nc == ng && nc > 0);
    if (pc && pg && nc == ng && nc > 0) {
        const size_t last = 8 * (nc - 1); /* two probes: 8 values a sample */
        const double speed = fabs(pc[last]) + fabs(pc[last + 1]) + fabs(pc[last + 2]);
        CHECK(fabs(pc[last] - pg[last]) < 1e-4 * speed);
        CHECK(fabs(pc[last + 3] - pg[last + 3]) < 1e-3 * fabs(pc[last + 3]) + 1e-6);
    }
    hem_world_destroy(c);
    hem_world_destroy(g);
}

static void test_cpu_gpu(void) {
    cpu_gpu_case("d3q19", "regularized", "wale");
    cpu_gpu_case("d3q27", "trt", "smagorinsky");
    cpu_gpu_case("d3q19", "bgk", "none");
}

static void test_poiseuille(void) {
    /* single precision: the TRT parabola to the float round-off of the steady state */
    double e = fl_poiseuille_error("gpu", ",\"collision\":\"trt\"");
    printf("  Poiseuille on the GPU (TRT, f32): largest error %.3e of the centre velocity\n", e);
    CHECK(e < 1e-3);
    e = fl_poiseuille_error("gpu", ",\"collision\":\"regularized\",\"lattice\":\"d3q27\"");
    printf("  Poiseuille on the GPU (regularised, D3Q27, f32): largest error %.3e\n", e);
    CHECK(e < 1e-2);
}

static void test_cylinder(void) {
    double st = 0.0, cd = 0.0, cl = 0.0;
    CHECK(fl_cylinder("gpu", &st, &cd, &cl) == 0);
    /* Re 100 in a channel ten diameters wide: St 0.16 to 0.21 (Williamson 1996 gives 0.164
     * unconfined; the blockage raises it), mean Cd within 15 % of 1.35 (Park, Kwon and Choi
     * 1998, unconfined), mean lift near zero */
    CHECK(st >= 0.16 && st <= 0.21);
    CHECK(fabs(cd / 1.35 - 1.0) <= 0.15);
    CHECK(fabs(cl) < 0.1);
}

static void test_checkpoint(void) {
    static char json[8192];
    fl_busy_scene(json, sizeof json, "gpu", "d3q19", "regularized", "wale");
    HemWorld *a = fl_must_build(json);
    HemWorld *b = fl_must_build(json);
    HemWorld *c = fl_must_build(json);
    if (!a || !b || !c) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        hem_world_destroy(c);
        return;
    }
    CHECK(fl_run(a, 0.01, 0.005) == 0);
    void *mid = NULL;
    size_t nmid = 0;
    CHECK(hem_world_save_memory(a, &mid, &nmid) == 0);
    CHECK(fl_run(a, 0.02, 0.005) == 0);
    CHECK(hem_world_load_memory(b, mid, nmid) == 0);
    CHECK(fl_run(b, 0.02, 0.005) == 0);
    CHECK(fl_run(c, 0.02, 0.005) == 0);
    void *ea = NULL, *eb = NULL, *ec = NULL;
    size_t na = 0, nb = 0, nc = 0;
    CHECK(hem_world_save_memory(a, &ea, &na) == 0);
    CHECK(hem_world_save_memory(b, &eb, &nb) == 0);
    CHECK(hem_world_save_memory(c, &ec, &nc) == 0);
    const int same_b = na == nb && ea && eb && memcmp(ea, eb, na) == 0;
    const int same_c = na == nc && ea && ec && memcmp(ea, ec, na) == 0;
    printf("  GPU: restored run %s the continued one; a repeated run %s\n",
           same_b ? "is bit for bit" : "differs from", same_c ? "is bit for bit" : "differs");
    CHECK(same_b);
    CHECK(same_c);
    hem_world_free(mid);
    hem_world_free(ea);
    hem_world_free(eb);
    hem_world_free(ec);
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

/* Largest difference of a field of two worlds (absolute), and the largest value. */
static double any_field_diff(HemWorld *a, HemWorld *b, const char *name, double *peak) {
    const int fa = hem_world_find_field(a, name), fb = hem_world_find_field(b, name);
    HemFieldInfo ia, ib;
    *peak = 0.0;
    if (fa < 0 || fb < 0 || hem_world_field_info(a, fa, &ia) != 0 ||
        hem_world_field_info(b, fb, &ib) != 0 || ia.values != ib.values) {
        return INFINITY;
    }
    const float *x = hem_world_field_data(a, fa), *y = hem_world_field_data(b, fb);
    double d = 0.0;
    for (size_t i = 0; i < ia.values; ++i) {
        d = fmax(d, fabs((double)x[i] - (double)y[i]));
        *peak = fmax(*peak, fabs((double)x[i]));
    }
    return d;
}

static const char *k_heat_extra =
    ",\"turbulence\":\"smagorinsky\",\"scalars\":[{\"name\":\"h2o\",\"diffusivity\":5e-5}],"
    "\"sources\":[{\"quantity\":\"h2o\",\"rate\":1e-9,\"position\":[0.008,0.004,0.0005]}]";

static void test_heat_cpu_gpu(void) {
    static char json[8192];
    double alpha = 0.0;
    fl_heat_cavity_scene(json, sizeof json, "cpu", 16, 1e4, 9.80665, &alpha, k_heat_extra);
    HemWorld *c = fl_must_build(json);
    fl_heat_cavity_scene(json, sizeof json, "gpu", 16, 1e4, 9.80665, &alpha, k_heat_extra);
    HemWorld *g = fl_must_build(json);
    if (!c || !g) {
        hem_world_destroy(c);
        hem_world_destroy(g);
        return;
    }
    CHECK(fl_run(c, 1.0, 0.1) == 0);
    CHECK(fl_run(g, 1.0, 0.1) == 0);
    double pt, ph, pu;
    const double dt = any_field_diff(c, g, "fl.T", &pt);
    const double dh = any_field_diff(c, g, "fl.h2o", &ph);
    const double du = any_field_diff(c, g, "fl.u", &pu);
    printf("  heat on both devices: temperature differs by %.2e K, the scalar by %.2e of %.2e, "
           "velocity by %.2e of %.2e m/s\n",
           dt, dh, ph, du, pu);
    /* single precision over about a thousand steps */
    CHECK(dt < 1e-3);
    CHECK(dh < 1e-4 * ph);
    CHECK(du < 1e-3 * pu);
    hem_world_destroy(c);
    hem_world_destroy(g);
}

static void test_heat_cavity(void) {
    /* de Vahl Davis (1983): Nu 4.519 at Ra 1e5; 64 cells resolve it to 3 % */
    const double nu5 = fl_heat_cavity("gpu", 64, 1e5, 9.80665, 0.3);
    printf("  natural convection on the GPU, Ra 1e5: Nu %.4f (de Vahl Davis 4.519)\n", nu5);
    CHECK(fabs(nu5 / 4.519 - 1.0) < 0.03);
}

static void test_heat_checkpoint(void) {
    static char json[8192];
    double alpha = 0.0;
    fl_heat_cavity_scene(json, sizeof json, "gpu", 16, 1e4, 9.80665, &alpha, k_heat_extra);
    HemWorld *a = fl_must_build(json);
    HemWorld *b = fl_must_build(json);
    if (!a || !b) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        return;
    }
    void *mid = NULL, *ea = NULL, *eb = NULL;
    size_t nm = 0, na = 0, nb = 0;
    CHECK(fl_run(a, 0.3, 0.1) == 0);
    CHECK(hem_world_save_memory(a, &mid, &nm) == 0);
    CHECK(fl_run(a, 0.6, 0.1) == 0);
    CHECK(hem_world_load_memory(b, mid, nm) == 0);
    CHECK(fl_run(b, 0.6, 0.1) == 0);
    CHECK(hem_world_save_memory(a, &ea, &na) == 0);
    CHECK(hem_world_save_memory(b, &eb, &nb) == 0);
    CHECK(na == nb && ea && eb && memcmp(ea, eb, na) == 0);
    hem_world_free(mid);
    hem_world_free(ea);
    hem_world_free(eb);
    hem_world_destroy(a);
    hem_world_destroy(b);
}

/* The cylinder example, on the GPU, to its end time: it stays stable and sheds. */
static const char *g_examples = NULL;

static void test_example(void) {
    if (!g_examples) {
        return;
    }
    char path[1024], err[1024] = "";
    snprintf(path, sizeof path, "%s/world/fluid_cylinder.json", g_examples);
    HemScene s;
    if (hem_scene_load_json(path, &s, err, sizeof err) != 0) {
        printf("  %s: %s\n", path, err);
        CHECK(0);
        return;
    }
    const double end = s.world ? s.world->end_time : 0.0;
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    hem_scene_free(&s);
    if (!w) {
        printf("  %s\n", err);
        CHECK(0);
        return;
    }
    const int rc = fl_run(w, end, 1.0);
    if (rc != 0) {
        printf("  example: %s\n", hem_world_error(w));
    }
    CHECK(rc == 0);
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(w, "flow"), &r) == 0);
    if (r.nforce == 1) {
        printf("  world/fluid_cylinder.json to %.0f s on the %s: Re %.1f, tau %.4f, %ld steps, "
               "Mach %.3f; St %.4f, mean Cd %.4f, mean Cl %.4f\n",
               end, r.on_gpu ? "gpu" : "cpu", r.reynolds, r.tau, r.steps, r.mach_max,
               r.force[0].strouhal, r.force[0].cd, r.force[0].cl);
        CHECK(r.force[0].strouhal >= 0.16 && r.force[0].strouhal <= 0.21);
    }
    CHECK(r.nforce == 1 && rc == 0 && r.mach_max < 0.3);
    hem_world_destroy(w);
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0); /* the last line is there if a test crashes */
    g_examples = argc > 1 ? argv[1] : NULL;
    RUN_TEST(test_cpu_gpu);
    RUN_TEST(test_poiseuille);
    RUN_TEST(test_checkpoint);
    RUN_TEST(test_heat_cpu_gpu);
    RUN_TEST(test_heat_checkpoint);
    RUN_TEST(test_cylinder);
    RUN_TEST(test_heat_cavity);
    RUN_TEST(test_example);
    return TEST_EXIT();
}
