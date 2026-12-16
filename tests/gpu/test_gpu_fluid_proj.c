/*
 * The projection solver on the GPU (src/fluid/fluid_proj_gpu.c, shaders/fluid_proj.wgsl, the
 * shared numerics' multigrid-preconditioned conjugate gradients) against the CPU reference:
 *
 *   - a busy scene: an inlet with a ramp and a parabolic profile, a pressure outlet, a symmetry
 *     face, a moving wall, bodies with a force, probes, Boussinesq heat with walls at a
 *     temperature, a heat flux and coupled-free surfaces, a scalar with its source: velocities,
 *     temperature, the scalar, the force series and the probes agree to single precision
 *   - the lid-driven cavity at Re 100 on the GPU against Ghia, Ghia and Shin (1982)
 *   - natural convection at Ra 1e5 on the GPU against de Vahl Davis (1983)
 *   - repeated runs and checkpoint / restore bit for bit on the GPU
 *
 * usage: test_gpu_fluid_proj [--fast]   (--fast, every pull request: the GPU against the CPU and
 * the checkpoints; the cavity and the convection, thousands of steps each, run nightly on the
 * software adapters)
 *
 * Tolerances are those of the lattice Boltzmann GPU cases (gpu.fluid): velocity 1e-3 of its
 * peak, temperature 1e-3 K, scalar 1e-4 of its peak, forces 1e-3; not to be loosened.
 */
#include "fluid_cases.h"

static double max_diff(HemWorld *a, HemWorld *b, const char *field, double *peak_out) {
    const int fa = hem_world_find_field(a, field), fb = hem_world_find_field(b, field);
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
    if (peak_out) {
        *peak_out = peak;
    }
    return d;
}

static double series_diff(HemWorld *a, HemWorld *b, int force) {
    void *sa = fl_state(a, "fl"), *sb = fl_state(b, "fl");
    const FlConfig *cfg = fl_module_config(sa);
    size_t na = 0, nb = 0;
    const double *x =
        force ? fl_module_force_series(sa, 0, &na) : fl_module_probe_series(sa, 0, &na);
    const double *y =
        force ? fl_module_force_series(sb, 0, &nb) : fl_module_probe_series(sb, 0, &nb);
    if (!x || !y || na != nb || na == 0 || !cfg) {
        return INFINITY;
    }
    const size_t stride = force ? 3u * (size_t)cfg->nforce : 4u * (size_t)cfg->nprobe;
    const int nv = force ? 3 : 3; /* forces: Fx Fy Fz; probes: the velocity */
    double d = 0.0, peak = 0.0;
    for (size_t i = 0; i < na; ++i) {
        for (int c = 0; c < nv; ++c) {
            d = fmax(d, fabs(x[i * stride + (size_t)c] - y[i * stride + (size_t)c]));
            peak = fmax(peak, fabs(x[i * stride + (size_t)c]));
        }
    }
    return peak > 0.0 ? d / peak : INFINITY;
}

static void busy_scene(char *buf, size_t size, const char *device) {
    snprintf(buf, size,
             "{\"schema_version\":2,\"name\":\"busy\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"oil\",\"eps_r\":1,\"fluid\":{\"density\":1000,"
             "\"viscosity\":0.02,\"expansion\":2e-4},\"thermal\":{\"conductivity\":20,"
             "\"heat_capacity\":1000}},{\"name\":\"steel\",\"eps_r\":1}],"
             "\"objects\":[{\"name\":\"ball\",\"type\":\"sphere\",\"material\":\"steel\","
             "\"center\":[0.012,0.0081,0.0079],\"radius\":0.0031},"
             "{\"name\":\"step\",\"type\":\"box\",\"material\":\"steel\","
             "\"min\":[0.022,0,0],\"max\":[0.026,0.004,0.016]}],"
             "\"regions\":[{\"name\":\"duct\",\"min\":[0,0,0],\"max\":[0.032,0.016,0.016],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"duct\","
             "\"background\":\"oil\",\"device\":\"%s\",\"solver\":\"projection\","
             "\"thermal\":\"boussinesq\",\"gravity\":\"fixed\",\"gravity_vector\":[0,-9.81,0],"
             "\"temperature\":300,\"initial_velocity\":[0.02,0,0],\"velocity_scale\":0.1,"
             "\"scalars\":[{\"name\":\"ink\",\"diffusivity\":2e-5}],"
             "\"sources\":[{\"quantity\":\"ink\",\"rate\":1e-9,\"position\":[0.006,0.008,0.008]},"
             "{\"quantity\":\"temperature\",\"rate\":2,\"min\":[0.016,0.01,0.004],"
             "\"max\":[0.02,0.014,0.012]}],"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"velocity\",\"velocity\":[0.1,0,0],"
             "\"profile\":\"parabolic\",\"ramp_time\":0.002,\"inlet_temperature\":295,"
             "\"scalars\":{\"ink\":0.5}},"
             "{\"where\":\"xmax\",\"type\":\"pressure\",\"pressure\":1},"
             "{\"where\":\"ymin\",\"type\":\"wall\",\"thermal\":\"temperature\","
             "\"temperature\":310},"
             "{\"where\":\"ymax\",\"type\":\"wall\",\"velocity\":[0.05,0,0],\"thermal\":"
             "\"heat_flux\",\"heat_flux\":500},"
             "{\"where\":\"zmax\",\"type\":\"symmetry\"},"
             "{\"where\":\"surface\",\"entity\":\"ball\",\"type\":\"wall\",\"thermal\":"
             "\"temperature\",\"temperature\":290}],"
             "\"forces\":[{\"name\":\"ball\",\"entity\":\"ball\"}],"
             "\"probes\":[{\"name\":\"a\",\"position\":[0.018,0.0083,0.0077]}]}]}",
             device);
}

static void test_cpu_gpu(void) {
    static char json[8192];
    busy_scene(json, sizeof json, "cpu");
    HemWorld *c = fl_must_build(json);
    busy_scene(json, sizeof json, "gpu");
    HemWorld *g = fl_must_build(json);
    if (!c || !g) {
        hem_world_destroy(c);
        hem_world_destroy(g);
        return;
    }
    CHECK(fl_run(c, 0.05, 0.01) == 0);
    CHECK(fl_run(g, 0.05, 0.01) == 0);
    FlReport rc, rg;
    memset(&rc, 0, sizeof rc);
    memset(&rg, 0, sizeof rg);
    CHECK(fl_module_report(fl_state(c, "fl"), &rc) == 0);
    CHECK(fl_module_report(fl_state(g, "fl"), &rg) == 0);
    double pu = 0.0, ps = 0.0;
    const double du = max_diff(c, g, "fl.u", &pu);
    const double dt = max_diff(c, g, "fl.T", NULL);
    const double ds = max_diff(c, g, "fl.ink", &ps);
    const double df = series_diff(c, g, 1), dp = series_diff(c, g, 0);
    printf("  busy scene, %ld steps, GPU %s: velocity %.2e of %.3g m/s, temperature %.2e K, ink "
           "%.2e of %.3g, force %.2e, probe %.2e; %d and %d pressure iterations, |div u| dt "
           "%.2e (GPU)\n",
           rg.steps, rg.on_gpu ? "on" : "OFF", du / pu, pu, dt, ds / ps, ps, df, dp,
           rc.pressure_iterations, rg.pressure_iterations, rg.divergence);
    CHECK(rg.on_gpu);
    CHECK(du < 1e-3 * pu);
    CHECK(dt < 1e-3);
    CHECK(ds < 1e-4 * ps);
    CHECK(df < 1e-3);
    CHECK(dp < 1e-3);
    hem_world_destroy(c);
    hem_world_destroy(g);
}

/* the cavity at Re 100 on 64 x 64 on the GPU against Ghia, Ghia and Shin (1982) */
static const double k_ghia_y[17] = {1.0000, 0.9766, 0.9688, 0.9609, 0.9531, 0.8516,
                                    0.7344, 0.6172, 0.5000, 0.4531, 0.2813, 0.1719,
                                    0.1016, 0.0703, 0.0625, 0.0547, 0.0000};
static const double k_ghia_u[17] = {1.00000,  0.84123,  0.78871,  0.73722,  0.68717,  0.23151,
                                    0.00332,  -0.13641, -0.20581, -0.21090, -0.15662, -0.10150,
                                    -0.06434, -0.04775, -0.04192, -0.03717, 0.00000};

static void test_cavity(void) {
    const int n = 64;
    static char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"cavity\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"fl\",\"eps_r\":1,\"fluid\":{\"density\":1,"
             "\"viscosity\":0.01}}],"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[1,1,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"box\","
             "\"background\":\"fl\",\"device\":\"gpu\",\"solver\":\"projection\","
             "\"boundaries\":[{\"where\":\"ymax\",\"type\":\"wall\",\"velocity\":[1,0,0]},"
             "{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\",\"type\":"
             "\"periodic\"}]}]}",
             1.0 / n, 1.0 / n);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    CHECK(fl_run(w, 22.0, 1.0) == 0);
    double u[64], e = 0.0;
    for (int k = 0; k < n; ++k) {
        u[k] = 0.5 * (fl_u(w, "fl", 0, 31, (unsigned)k, 0) + fl_u(w, "fl", 0, 32, (unsigned)k, 0));
    }
    for (int i = 0; i < 17; ++i) {
        const double x = k_ghia_y[i] * n - 0.5;
        double v;
        if (x <= 0.0) {
            v = u[0] * (k_ghia_y[i] * n) / 0.5;
        } else if (x >= n - 1) {
            v = u[n - 1] + (1.0 - u[n - 1]) * (k_ghia_y[i] * n - (n - 0.5)) / 0.5;
        } else {
            const int j = (int)floor(x);
            v = u[j] + (u[j + 1] - u[j]) * (x - j);
        }
        e = fmax(e, fabs(v - k_ghia_u[i]));
    }
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0);
    printf("  cavity Re 100, 64 x 64, on the GPU: largest difference from Ghia %.4f of the lid "
           "speed; %d iterations, residual %.1e, |div u| dt %.2e\n",
           e, r.pressure_iterations, r.pressure_residual, r.divergence);
    /* the CPU case's tolerance (unit.fluid_proj) */
    CHECK(r.on_gpu && e < 0.02);
    hem_world_destroy(w);
}

/* natural convection at Ra 1e5 on 64 x 64 against de Vahl Davis (1983): Nu 4.519 */
static void test_convection(void) {
    static char json[8192];
    double alpha = 0.0;
    const int n = 64;
    fl_heat_cavity_scene(json, sizeof json, "gpu", n, 1e5, 9.80665, &alpha,
                         ",\"solver\":\"projection\"");
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    const double L = n * 1e-3, t = 0.4 * L * L / alpha;
    double nu = NAN;
    if (fl_run(w, t, t / 20.0) == 0) {
        nu = fl_cavity_nusselt(w, "fl", n, n, 1e-3, alpha, 10.0);
    }
    printf("  natural convection by projection on the GPU, Ra 1e5: Nu %.4f (de Vahl Davis 4.519)\n",
           nu);
    /* the lattice Boltzmann GPU case's tolerance */
    CHECK(fabs(nu / 4.519 - 1.0) < 0.03);
    hem_world_destroy(w);
}

static void test_checkpoint(void) {
    static char json[8192];
    busy_scene(json, sizeof json, "gpu");
    HemWorld *a = fl_must_build(json);
    HemWorld *b = fl_must_build(json);
    HemWorld *c = fl_must_build(json);
    if (!a || !b || !c) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        hem_world_destroy(c);
        return;
    }
    CHECK(fl_run(a, 0.02, 0.01) == 0);
    void *mid = NULL, *ea = NULL, *eb = NULL, *ec = NULL;
    size_t nm = 0, na = 0, nb = 0, nc = 0;
    CHECK(hem_world_save_memory(a, &mid, &nm) == 0);
    CHECK(fl_run(a, 0.04, 0.01) == 0);
    CHECK(hem_world_load_memory(b, mid, nm) == 0);
    CHECK(fl_run(b, 0.04, 0.01) == 0);
    CHECK(fl_run(c, 0.04, 0.01) == 0);
    CHECK(hem_world_save_memory(a, &ea, &na) == 0);
    CHECK(hem_world_save_memory(b, &eb, &nb) == 0);
    CHECK(hem_world_save_memory(c, &ec, &nc) == 0);
    const int same_b = na == nb && ea && eb && memcmp(ea, eb, na) == 0;
    const int same_c = na == nc && ea && ec && memcmp(ea, ec, na) == 0;
    printf("  projection on the GPU: restored run %s, repeated run %s\n",
           same_b ? "bit for bit" : "differs", same_c ? "bit for bit" : "differs");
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

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    const int fast = argc > 1 && strcmp(argv[1], "--fast") == 0;
    RUN_TEST(test_cpu_gpu);
    RUN_TEST(test_checkpoint);
    if (!fast) {
        RUN_TEST(test_cavity);
        RUN_TEST(test_convection);
    }
    return TEST_EXIT();
}
