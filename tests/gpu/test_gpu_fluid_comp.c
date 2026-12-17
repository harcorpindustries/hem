/*
 * The compressible solver on the GPU (src/fluid/fluid_comp_gpu.c, shaders/fluid_comp.wgsl)
 * against the CPU reference:
 *
 *   - a busy scene with the same fixed time step on both devices: an inlet with a ramp, an
 *     outlet, a hot wall, a body with a force, a probe, Navier-Stokes, WENO5, a scalar and
 *     sources: density, velocity, temperature, the scalar and the force agree to single precision
 *   - Sod's shock tube on the GPU against the exact solution, with the CPU case's tolerance
 *   - conservation on the GPU (single precision), checkpoints and repeated runs bit for bit
 *
 * Tolerances: single precision resolves the dimensionless values (all near one) to about 6e-8;
 * over the runs here that leaves 1e-4 of the density, 1e-3 of the peak speed and of the peak
 * scalar and force, and 1e-2 K of the temperature; fixed here before the runs.
 */
#include "fluid_cases.h"

#include "thermo/thermo.h"

#define M_AIR 0.0289647

static double max_diff(HemWorld *a, HemWorld *b, const char *field, double *peak) {
    const int fa = hem_world_find_field(a, field), fb = hem_world_find_field(b, field);
    HemFieldInfo ia, ib;
    if (fa < 0 || fb < 0 || hem_world_field_info(a, fa, &ia) != 0 ||
        hem_world_field_info(b, fb, &ib) != 0 || ia.values != ib.values) {
        return INFINITY;
    }
    const float *x = hem_world_field_data(a, fa), *y = hem_world_field_data(b, fb);
    double d = 0.0, pk = 0.0;
    for (size_t i = 0; i < ia.values; ++i) {
        d = fmax(d, fabs((double)x[i] - (double)y[i]));
        pk = fmax(pk, fabs((double)x[i]));
    }
    if (peak) {
        *peak = pk;
    }
    return d;
}

static void busy(char *buf, size_t size, const char *device, const char *time_step) {
    snprintf(buf, size,
             "{\"schema_version\":2,\"name\":\"busy\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"gas\",\"eps_r\":1,\"fluid\":{\"eos\":\"ideal_gas\","
             "\"gamma\":1.4,\"molar_mass\":0.0289647,\"viscosity\":2e-5},\"thermal\":{"
             "\"conductivity\":0.0262}},{\"name\":\"steel\",\"eps_r\":1}],"
             "\"objects\":[{\"name\":\"post\",\"type\":\"box\",\"material\":\"steel\","
             "\"min\":[0.012,0.01,-1],\"max\":[0.016,0.016,1]}],"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[0.032,0.024,0.002],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"box\","
             "\"background\":\"gas\",\"device\":\"%s\",\"solver\":\"compressible\","
             "\"temperature\":300,\"pressure\":1e5,\"reconstruction\":\"weno5\"%s,"
             "\"scalars\":[{\"name\":\"smoke\",\"diffusivity\":1e-5}],"
             "\"sources\":[{\"quantity\":\"smoke\",\"rate\":1e-9,\"position\":[0.005,0.012,"
             "0.0005]},{\"quantity\":\"temperature\",\"rate\":5,\"position\":[0.022,0.012,"
             "0.0005]}],"
             "\"initial\":[{\"min\":[0.02,0.002,-1],\"max\":[0.026,0.008,1],\"pressure\":2e5}],"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"velocity\",\"velocity\":[60,0,0],"
             "\"ramp_time\":2e-5,\"scalars\":{\"smoke\":0.3}},{\"where\":\"xmax\",\"type\":"
             "\"pressure\"},{\"where\":\"ymin\",\"type\":\"wall\",\"thermal\":\"temperature\","
             "\"temperature\":350},{\"where\":\"ymax\",\"type\":\"wall\",\"velocity\":[20,0,0]},"
             "{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\",\"type\":"
             "\"periodic\"}],\"forces\":[{\"name\":\"post\",\"entity\":\"post\"}],"
             "\"probes\":[{\"name\":\"a\",\"position\":[0.02,0.012,0.0005]}]}]}",
             device, time_step);
}

static void test_cpu_gpu(void) {
    static char json[8192];
    busy(json, sizeof json, "cpu", ",\"time_step\":1.5e-7");
    HemWorld *c = fl_must_build(json);
    busy(json, sizeof json, "gpu", ",\"time_step\":1.5e-7");
    HemWorld *g = fl_must_build(json);
    if (!c || !g) {
        hem_world_destroy(c);
        hem_world_destroy(g);
        return;
    }
    CHECK(fl_run(c, 4e-5, 1e-5) == 0);
    CHECK(fl_run(g, 4e-5, 1e-5) == 0);
    FlReport rc, rg;
    memset(&rc, 0, sizeof rc);
    memset(&rg, 0, sizeof rg);
    CHECK(fl_module_report(fl_state(c, "fl"), &rc) == 0);
    CHECK(fl_module_report(fl_state(g, "fl"), &rg) == 0);
    double pr = 0.0, pu = 0.0, ps = 0.0;
    const double dr = max_diff(c, g, "fl.rho", &pr), du = max_diff(c, g, "fl.u", &pu);
    const double dT = max_diff(c, g, "fl.T", NULL), ds = max_diff(c, g, "fl.smoke", &ps);
    const double df = rg.nforce && rc.nforce ? fabs(rg.force[0].force[0] - rc.force[0].force[0]) /
                                                   fabs(rc.force[0].force[0])
                                             : INFINITY;
    printf("  busy compressible scene, %ld and %ld steps, GPU %s: density %.2e, velocity %.2e of "
           "%.3g m/s, temperature %.2e K, smoke %.2e of %.3g, force %.2e (Mach %.3f)\n",
           rc.steps, rg.steps, rg.on_gpu ? "on" : "OFF", dr / pr, du / pu, pu, dT, ds / ps, ps, df,
           rg.mach_max);
    CHECK(rg.on_gpu && rc.steps == rg.steps);
    CHECK(dr < 1e-4 * pr);
    CHECK(du < 1e-3 * pu);
    CHECK(dT < 1e-2);
    CHECK(ds < 1e-3 * ps);
    CHECK(df < 1e-3);
    hem_world_destroy(c);
    hem_world_destroy(g);
}

static void test_sod(void) {
    static char json[8192];
    const double R = HEM_R_UNIVERSAL, n = 200, dx = 1.0 / n;
    const double TL = 1e5 * M_AIR / R, TR = 1e4 * M_AIR / (0.125 * R);
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"sod\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},\"materials\":[{\"name\":\"gas\",\"eps_r\":1,"
             "\"fluid\":{\"eos\":\"ideal_gas\",\"gamma\":1.4,\"molar_mass\":0.0289647,"
             "\"viscosity\":1.8e-5}}],"
             "\"regions\":[{\"name\":\"tube\",\"min\":[0,0,0],\"max\":[1,%.17g,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"tube\","
             "\"background\":\"gas\",\"device\":\"gpu\",\"solver\":\"compressible\","
             "\"equations\":\"euler\",\"temperature\":%.17g,\"pressure\":1e5,\"cfl\":0.45,"
             "\"initial\":[{\"min\":[0.5,-1,-1],\"max\":[2,2,2],\"temperature\":%.17g,"
             "\"pressure\":1e4}],"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"outflow\"},{\"where\":\"xmax\","
             "\"type\":\"outflow\"},{\"where\":\"ymin\",\"type\":\"periodic\"},{\"where\":"
             "\"ymax\",\"type\":\"periodic\"},{\"where\":\"zmin\",\"type\":\"periodic\"},"
             "{\"where\":\"zmax\",\"type\":\"periodic\"}]}]}",
             dx, dx, dx, TL, TR);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    const double t_end = 0.2 / sqrt(1e5);
    CHECK(fl_run(w, t_end, t_end / 4.0) == 0);
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0);
    /* the exact solution of Sod's problem (rarefaction, contact, shock), from its star state
     * p* = 30313 Pa, u* = 293.3 m/s: the density by regions */
    const double g = 1.4, cl = sqrt(g * 1e5), ps = 30313.0, us = 0.927453 * sqrt(1e5);
    const double rho3 = pow(ps / 1e5, 1.0 / g);
    const double rho4 = 0.125 * (ps / 1e4 + 1.0 / 6.0) / (ps / 1e4 / 6.0 + 1.0);
    const double ss = sqrt(g * 1e4 / 0.125) * sqrt(2.4 / 2.8 * ps / 1e4 + 0.4 / 2.8);
    const double c3 = cl * pow(ps / 1e5, (g - 1.0) / (2.0 * g));
    const int fr = hem_world_find_field(w, "fl.rho");
    const float *rho = hem_world_field_data(w, fr);
    double l1 = 0.0;
    const double t = r.time;
    for (int i = 0; rho && i < 200; ++i) {
        const double s = ((i + 0.5) * dx - 0.5) / t;
        double re;
        if (s <= -cl) {
            re = 1.0;
        } else if (s <= us - c3) {
            const double c = 2.0 / 2.4 * (cl - 0.2 * s);
            re = pow(c / cl, 5.0);
        } else if (s <= us) {
            re = rho3;
        } else if (s <= ss) {
            re = rho4;
        } else {
            re = 0.125;
        }
        l1 += fabs((double)rho[i] - re) * dx;
    }
    printf("  Sod on the GPU, 200 cells: L1(rho) %.5f kg/m^2 (t = %.6g s, %ld steps)\n", l1, t,
           r.steps);
    /* the CPU case's tolerance (unit.fluid_comp) */
    CHECK(r.on_gpu && l1 < 0.006);
    hem_world_destroy(w);
}

static void test_checkpoint(void) {
    static char json[8192];
    busy(json, sizeof json, "gpu", "");
    HemWorld *a = fl_must_build(json);
    HemWorld *b = fl_must_build(json);
    HemWorld *c = fl_must_build(json);
    if (!a || !b || !c) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        hem_world_destroy(c);
        return;
    }
    FlReport r0;
    memset(&r0, 0, sizeof r0);
    CHECK(fl_module_report(fl_state(a, "fl"), &r0) == 0);
    CHECK(fl_run(a, 2e-5, 1e-5) == 0);
    void *mid = NULL, *ea = NULL, *eb = NULL, *ec = NULL;
    size_t nm = 0, na = 0, nb = 0, nc = 0;
    CHECK(hem_world_save_memory(a, &mid, &nm) == 0);
    CHECK(fl_run(a, 4e-5, 1e-5) == 0);
    CHECK(hem_world_load_memory(b, mid, nm) == 0);
    CHECK(fl_run(b, 4e-5, 1e-5) == 0);
    CHECK(fl_run(c, 4e-5, 1e-5) == 0);
    CHECK(hem_world_save_memory(a, &ea, &na) == 0);
    CHECK(hem_world_save_memory(b, &eb, &nb) == 0);
    CHECK(hem_world_save_memory(c, &ec, &nc) == 0);
    const int same_b = na == nb && ea && eb && memcmp(ea, eb, na) == 0;
    const int same_c = na == nc && ea && ec && memcmp(ea, ec, na) == 0;
    printf("  compressible on the GPU: restored run %s, repeated run %s\n",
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

static void test_conservation(void) {
    static char json[8192];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"blast\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},\"materials\":[{\"name\":\"gas\",\"eps_r\":1,"
             "\"fluid\":{\"eos\":\"ideal_gas\",\"gamma\":1.4,\"molar_mass\":0.0289647,"
             "\"viscosity\":2e-5},\"thermal\":{\"conductivity\":0.0262}}],"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[0.032,0.032,0.001],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"box\","
             "\"background\":\"gas\",\"device\":\"gpu\",\"solver\":\"compressible\","
             "\"temperature\":300,\"pressure\":1e5,"
             "\"initial\":[{\"min\":[0.006,0.006,-1],\"max\":[0.012,0.012,1],\"pressure\":5e5,"
             "\"temperature\":600}],"
             "\"boundaries\":[{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\","
             "\"type\":\"periodic\"}]}]}");
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    FlReport a, b;
    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    CHECK(fl_module_report(fl_state(w, "fl"), &a) == 0);
    CHECK(fl_run(w, 1e-4, 2.5e-5) == 0);
    CHECK(fl_module_report(fl_state(w, "fl"), &b) == 0);
    const double dm = fabs(b.mass / a.mass - 1.0), de = fabs(b.energy_total / a.energy_total - 1.0);
    printf("  blast in a closed box on the GPU: %ld steps; mass kept to %.1e, energy to %.1e\n",
           b.steps, dm, de);
    /* single precision: each cell's sum rounds to about 6e-8; over the run 1e-5 */
    CHECK(b.on_gpu && dm < 1e-5 && de < 1e-5);
    hem_world_destroy(w);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    RUN_TEST(test_cpu_gpu);
    RUN_TEST(test_checkpoint);
    RUN_TEST(test_conservation);
    RUN_TEST(test_sod);
    return TEST_EXIT();
}
