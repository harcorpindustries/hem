/*
 * The world engine core (hem/world.h) with test-only modules:
 *   source  publishes a heat-source density q(x, t) (W/m^3) on its region
 *   decay   stores energy density u (J/m^3) with du/dt = q - k u, q from a coupling
 *   linear  one value v with dv/dt = -r v + g * other (two of them make a coupled system)
 * Checks: unit parsing, wiring errors, transfers keep integrals, sub-cycling is exact on a linear
 * ODE, the energy budget closes across two regions with different grids, time averages, and
 * Picard coupling converges at second order where explicit exchange is first order.
 */
#include "hem_test.h"

#include "hem/world.h"
#include "world/transfer.h"
#include "world_modules.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ tests */

static void test_units(void) {
    int d[7];
    CHECK(hem_unit_parse("W/m^3", d) == 0);
    CHECK(d[0] == 1 && d[1] == -1 && d[2] == -3 && d[3] == 0);
    CHECK(hem_unit_compatible("W/m^3", "kg m^-1 s^-3"));
    CHECK(hem_unit_compatible("V/m", "N/C"));
    CHECK(hem_unit_compatible("Pa", "J/m^3"));
    CHECK(hem_unit_compatible("1", "rad"));
    CHECK(hem_unit_compatible("1/s", "Hz"));
    CHECK(hem_unit_compatible("Ohm", "V/A"));
    CHECK(hem_unit_compatible("S", "1/Ohm"));
    CHECK(hem_unit_compatible("T", "Wb/m^2"));
    CHECK(hem_unit_compatible("F", "C/V"));
    CHECK(hem_unit_compatible("H", "Wb/A"));
    CHECK(hem_unit_compatible("mol/m^3", "mol*m^-3"));
    CHECK(!hem_unit_compatible("K", "W/m^3"));
    CHECK(!hem_unit_compatible("m/s", "m/s^2"));
    CHECK(hem_unit_parse("furlong", d) != 0);
    CHECK(hem_unit_parse("m//s", d) != 0);
    CHECK(hem_unit_parse("", d) != 0);
    CHECK(hem_unit_parse("m^", d) != 0);
    CHECK(hem_unit_parse("m/", d) != 0);
    CHECK(hem_unit_parse("m^99", d) != 0);
    CHECK(hem_unit_parse(NULL, d) != 0);
}

static void test_transfer(void) {
    /* conservative keeps the integral, both ways, with misaligned partial overlaps */
    HemGridSpec a = grid(0.23, 0.05, 8), b = grid(0.0, 0.1, 10);
    HemSamples sa = hem_samples(&a, HEM_LOC_CELL, 0), sb = hem_samples(&b, HEM_LOC_CELL, 0);
    float va[512], vb[1000], back[512];
    for (int i = 0; i < 512; ++i) {
        va[i] = (float)(1.0 + 0.5 * sin(0.3 * i));
    }
    CHECK(hem_transfer(&sa, va, &sb, vb, HEM_TRANSFER_CONSERVATIVE, 0.0) == 0);
    const double ia = hem_cell_integral(&sa, va), ib = hem_cell_integral(&sb, vb);
    CHECK_NEAR(ib / ia, 1.0, 1e-6);
    /* B to A: A lies inside B, so A gets B's values averaged; a constant stays constant */
    for (int i = 0; i < 1000; ++i) {
        vb[i] = 2.5f;
    }
    CHECK(hem_transfer(&sb, vb, &sa, back, HEM_TRANSFER_CONSERVATIVE, 0.0) == 0);
    for (int i = 0; i < 512; ++i) {
        CHECK_NEAR(back[i], 2.5, 1e-6);
    }
    /* fill where the destination is outside the source */
    float vfill[1000];
    CHECK(hem_transfer(&sa, va, &sb, vfill, HEM_TRANSFER_CONSERVATIVE, 7.0) == 0);
    CHECK_NEAR(vfill[0], 7.0, 1e-6);
    /* trilinear is exact on linear functions inside the source */
    HemSamples na = hem_samples(&b, HEM_LOC_NODE, 0);
    CHECK(na.count[0] == 11 && na.off[0] == 0.0);
    static float lin[1331];
    for (size_t k = 0; k < 11; ++k) {
        for (size_t j = 0; j < 11; ++j) {
            for (size_t i = 0; i < 11; ++i) {
                lin[i + 11 * (j + 11 * k)] = (float)(0.1 * i + 0.2 * j - 0.3 * k + 1.0);
            }
        }
    }
    float out[512];
    CHECK(hem_transfer(&na, lin, &sa, out, HEM_TRANSFER_TRILINEAR, -1.0) == 0);
    for (size_t k = 0; k < 8; ++k) {
        for (size_t j = 0; j < 8; ++j) {
            for (size_t i = 0; i < 8; ++i) {
                const double x = 0.23 + (i + 0.5) * 0.05, y = 0.23 + (j + 0.5) * 0.05,
                             z = 0.23 + (k + 0.5) * 0.05;
                CHECK_NEAR(out[i + 8 * (j + 8 * k)], 1.0 * x + 2.0 * y - 3.0 * z + 1.0, 1e-5);
            }
        }
    }
    /* edge and face components: Yee staggering */
    HemSamples ex = hem_samples(&b, HEM_LOC_EDGE, 0), hx = hem_samples(&b, HEM_LOC_FACE, 0);
    CHECK(ex.count[0] == 10 && ex.count[1] == 11 && ex.off[0] == 0.5 && ex.off[1] == 0.0);
    CHECK(hx.count[0] == 11 && hx.count[1] == 10 && hx.off[0] == 0.0 && hx.off[1] == 0.5);
    /* conservative refuses staggered data */
    CHECK(hem_transfer(&na, lin, &sa, out, HEM_TRANSFER_CONSERVATIVE, 0.0) == -1);
    /* GPU mapping: destination sample 0 lands where the CPU puts it */
    double first[3], step[3];
    hem_transfer_map(&na, &sa, HEM_TRANSFER_TRILINEAR, first, step);
    CHECK_NEAR(first[0], (0.23 + 0.025) / 0.1, 1e-12);
    CHECK_NEAR(step[0], 0.5, 1e-12);
    hem_transfer_map(&sa, &sb, HEM_TRANSFER_CONSERVATIVE, first, step);
    CHECK_NEAR(first[0], -0.23 / 0.05, 1e-12);
    CHECK_NEAR(step[0], 2.0, 1e-12);
}

static void test_wiring_errors(void) {
    SourceCfg sc = {1.0, 0.0, 0.0, 0.0};
    DecayCfg dc = {1.0, 0.0};
    /* nothing feeds decay.q */
    HemWorld *w = hem_world_create();
    const int r = hem_world_add_region(w, "r", &(HemGridSpec){{0, 0, 0}, {1, 1, 1}, {2, 2, 2}});
    CHECK(r == 0);
    CHECK(hem_world_add_module(w, &k_decay, "decay", r, &dc) == 0);
    CHECK(hem_world_setup(w) != 0);
    CHECK(strstr(hem_world_error(w), "no coupling provides") != NULL);
    hem_world_destroy(w);

    /* a coupling to a field of the wrong unit */
    w = hem_world_create();
    hem_world_add_region(w, "r", &(HemGridSpec){{0, 0, 0}, {1, 1, 1}, {2, 2, 2}});
    hem_world_add_module(w, &k_source, "src", 0, &sc);
    hem_world_add_module(w, &k_decay, "dec", 0, &dc);
    HemCouplingDesc d = couple("dec.u", "dec.q", HEM_COUPLE_DIRECT, HEM_TRANSFER_TRILINEAR);
    CHECK(hem_world_couple(w, &d) == 0);
    CHECK(hem_world_setup(w) != 0);
    CHECK(strstr(hem_world_error(w), "units differ") != NULL ||
          strstr(hem_world_error(w), "cannot feed itself") != NULL);
    hem_world_destroy(w);

    /* unknown provider */
    w = hem_world_create();
    hem_world_add_region(w, "r", &(HemGridSpec){{0, 0, 0}, {1, 1, 1}, {2, 2, 2}});
    hem_world_add_module(w, &k_decay, "dec", 0, &dc);
    d = couple("nobody.q", "dec.q", HEM_COUPLE_DIRECT, HEM_TRANSFER_TRILINEAR);
    hem_world_couple(w, &d);
    CHECK(hem_world_setup(w) != 0);
    CHECK(strstr(hem_world_error(w), "no module provides") != NULL);
    hem_world_destroy(w);

    /* Picard needs checkpoints */
    w = hem_world_create();
    hem_world_add_region(w, "r", &(HemGridSpec){{0, 0, 0}, {1, 1, 1}, {1, 1, 1}});
    LinCfg lc = {1.0, 1.0, 0.0};
    hem_world_add_module(w, &k_lin_nockpt, "x", 0, &lc);
    hem_world_add_module(w, &k_lin, "y", 0, &lc);
    d = couple("x.v", "y.other", HEM_COUPLE_PICARD, HEM_TRANSFER_TRILINEAR);
    hem_world_couple(w, &d);
    d = couple("y.v", "x.other", HEM_COUPLE_PICARD, HEM_TRANSFER_TRILINEAR);
    hem_world_couple(w, &d);
    CHECK(hem_world_setup(w) != 0);
    CHECK(strstr(hem_world_error(w), "checkpoint") != NULL);
    hem_world_destroy(w);

    /* misuse */
    w = hem_world_create();
    CHECK(hem_world_add_region(w, "bad name", &(HemGridSpec){{0, 0, 0}, {1, 1, 1}, {1, 1, 1}}) < 0);
    CHECK(hem_world_add_region(w, "r", &(HemGridSpec){{0, 0, 0}, {0, 1, 1}, {1, 1, 1}}) < 0);
    CHECK(hem_world_add_module(w, &k_decay, "dec", 5, &dc) < 0);
    CHECK(hem_world_step(w, 1.0) != 0);
    CHECK(hem_world_provide(w, 0, "x", "1", HEM_LOC_CELL, 1) < 0); /* not inside declare */
    hem_world_destroy(w);
}

/* source -> decay on the same grid: the exponential integrator makes the result independent of
 * the number of sub-steps, and equal to u = q/k (1 - exp(-k t)). */
static double run_decay(double sub_dt, double *u_out) {
    SourceCfg sc = {3.0, 0.0, 0.0, 0.0};
    DecayCfg dc = {2.0, sub_dt};
    HemWorld *w = hem_world_create();
    HemGridSpec g = grid(0.0, 1.0, 1);
    hem_world_add_region(w, "r", &g);
    hem_world_add_module(w, &k_source, "src", 0, &sc);
    const int dm = hem_world_add_module(w, &k_decay, "dec", 0, &dc);
    HemCouplingDesc d = couple("src.q", "dec.q", HEM_COUPLE_DIRECT, HEM_TRANSFER_CONSERVATIVE);
    hem_world_couple(w, &d);
    CHECK(hem_world_setup(w) == 0);
    for (int i = 0; i < 10; ++i) {
        CHECK(hem_world_step(w, 0.1) == 0);
    }
    const Decay *dec = (const Decay *)hem_world_module_state(w, dm);
    *u_out = dec->e[0];
    const double t = hem_world_time(w);
    hem_world_destroy(w);
    return t;
}

static void test_subcycling_exact(void) {
    double u1 = 0.0, u37 = 0.0;
    const double t = run_decay(0.0, &u1); /* one step per window */
    run_decay(0.1 / 37.0, &u37);          /* 37 sub-steps per window */
    const double q = 3.0 * (1.0 + 0.5);   /* the one cell's centre is at x = 0.5 */
    const double exact = q / 2.0 * (1.0 - exp(-2.0 * t));
    CHECK_NEAR(t, 1.0, 1e-12);
    CHECK_NEAR(u1 / exact, 1.0, 1e-6);
    CHECK_NEAR(u37 / exact, 1.0, 1e-6);
}

/* Fine source region inside a coarse decay region, misaligned: the energy the source emits is
 * the energy sent, received and taken up by the decay module, which stores or loses all of it. */
static void test_energy_budget(void) {
    SourceCfg sc = {5.0, 0.0, 0.0, 0.01};
    DecayCfg dc = {0.7, 0.03};
    HemWorld *w = hem_world_create();
    HemGridSpec ga = grid(0.23, 0.05, 8), gb = grid(0.0, 0.1, 10);
    hem_world_add_region(w, "fine", &ga);
    hem_world_add_region(w, "coarse", &gb);
    const int sm = hem_world_add_module(w, &k_source, "src", 0, &sc);
    const int dm = hem_world_add_module(w, &k_decay, "dec", 1, &dc);
    HemCouplingDesc d = couple("src.q", "dec.q", HEM_COUPLE_DIRECT, HEM_TRANSFER_CONSERVATIVE);
    const int ci = hem_world_couple(w, &d);
    CHECK(hem_world_setup(w) == 0);
    for (int i = 0; i < 20; ++i) {
        CHECK(hem_world_step(w, 0.1) == 0);
    }
    HemModuleStats ss, ds;
    HemCouplingStats cs;
    hem_world_module_stats(w, sm, &ss);
    hem_world_module_stats(w, dm, &ds);
    hem_world_coupling_stats(w, ci, &cs);
    printf("  emitted %.9g sent %.9g received %.9g in %.9g stored %.9g lost %.9g\n", ss.energy_out,
           cs.energy_sent, cs.energy_received, ds.energy_in, ds.energy_stored, ds.energy_lost);
    CHECK(cs.exchanges == 20);
    CHECK_NEAR(cs.energy_sent / ss.energy_out, 1.0, 1e-6);
    CHECK_NEAR(cs.energy_received / cs.energy_sent, 1.0, 1e-5);
    CHECK_NEAR(ds.energy_in / cs.energy_received, 1.0, 1e-9);
    CHECK_NEAR((ds.energy_stored + ds.energy_lost) / ds.energy_in, 1.0, 1e-9);
    hem_world_destroy(w);
}

/* A fast oscillating source averaged over each window (one period): the decay module sees the
 * mean, not the instantaneous value. */
static void test_time_average(void) {
    const double win = 0.25, pi = 3.14159265358979323846;
    SourceCfg sc = {2.0, 0.9, 2.0 * pi / win, win / 64.0};
    DecayCfg dc = {1.0, 0.0};
    HemWorld *w = hem_world_create();
    HemGridSpec g = grid(0.0, 0.5, 2);
    hem_world_add_region(w, "r", &g);
    hem_world_add_module(w, &k_source, "src", 0, &sc);
    const int dm = hem_world_add_module(w, &k_decay, "dec", 0, &dc);
    HemCouplingDesc d =
        couple("src.q", "dec.q", HEM_COUPLE_TIME_AVERAGED, HEM_TRANSFER_CONSERVATIVE);
    hem_world_couple(w, &d);
    CHECK(hem_world_setup(w) == 0);
    const Decay *dec = (const Decay *)hem_world_module_state(w, dm);
    const double mean_shape = 1.0 + 0.5; /* cells at x = 0.25 and 0.75 */
    for (int i = 0; i < 4; ++i) {
        CHECK(hem_world_step(w, win) == 0);
        if (i == 0) {
            /* first window: no average yet, the value at t = 0 */
            CHECK_NEAR(dec->q_mean_last, 2.0 * mean_shape, 1e-5);
        } else {
            CHECK_NEAR(dec->q_mean_last, 2.0 * mean_shape, 1e-4);
        }
    }
    CHECK(dec->accepts == 4);
    hem_world_destroy(w);
}

/* x' = -a x + b y, y' = -c y + d x: reference by RK4 with tiny steps. */
static void reference(double T, double *x, double *y) {
    const double a = 1.0, b = 0.5, c = 2.0, d = 0.8;
    double X = 1.0, Y = 0.0;
    const int n = 20000;
    const double h = T / n;
    for (int i = 0; i < n; ++i) {
        const double k1x = -a * X + b * Y, k1y = -c * Y + d * X;
        const double x2 = X + 0.5 * h * k1x, y2 = Y + 0.5 * h * k1y;
        const double k2x = -a * x2 + b * y2, k2y = -c * y2 + d * x2;
        const double x3 = X + 0.5 * h * k2x, y3 = Y + 0.5 * h * k2y;
        const double k3x = -a * x3 + b * y3, k3y = -c * y3 + d * x3;
        const double x4 = X + h * k3x, y4 = Y + h * k3y;
        const double k4x = -a * x4 + b * y4, k4y = -c * y4 + d * x4;
        X += h / 6.0 * (k1x + 2 * k2x + 2 * k3x + k4x);
        Y += h / 6.0 * (k1y + 2 * k2y + 2 * k3y + k4y);
    }
    *x = X;
    *y = Y;
}

static double coupled_error(HemCouplingKind kind, double win, long *iterations) {
    LinCfg cx = {1.0, 0.5, 1.0}, cy = {2.0, 0.8, 0.0};
    HemWorld *w = hem_world_create();
    HemGridSpec g = grid(0.0, 1.0, 1);
    hem_world_add_region(w, "r", &g);
    const int mx = hem_world_add_module(w, &k_lin, "x", 0, &cx);
    const int my = hem_world_add_module(w, &k_lin, "y", 0, &cy);
    HemCouplingDesc d = couple("x.v", "y.other", kind, HEM_TRANSFER_TRILINEAR);
    const int c0 = hem_world_couple(w, &d);
    d = couple("y.v", "x.other", kind, HEM_TRANSFER_TRILINEAR);
    hem_world_couple(w, &d);
    CHECK(hem_world_setup(w) == 0);
    const int steps = (int)lround(1.0 / win);
    for (int i = 0; i < steps; ++i) {
        CHECK(hem_world_step(w, win) == 0);
    }
    double X, Y;
    reference(1.0, &X, &Y);
    const Lin *lx = (const Lin *)hem_world_module_state(w, mx);
    const Lin *ly = (const Lin *)hem_world_module_state(w, my);
    HemCouplingStats cs;
    hem_world_coupling_stats(w, c0, &cs);
    if (iterations) {
        *iterations = cs.iterations;
    }
    const double e = fmax(fabs(lx->v - X), fabs(ly->v - Y));
    hem_world_destroy(w);
    return e;
}

static void test_picard_order(void) {
    long it1 = 0, it2 = 0;
    const double p1 = coupled_error(HEM_COUPLE_PICARD, 0.1, &it1);
    const double p2 = coupled_error(HEM_COUPLE_PICARD, 0.05, &it2);
    const double e1 = coupled_error(HEM_COUPLE_DIRECT, 0.1, NULL);
    const double e2 = coupled_error(HEM_COUPLE_DIRECT, 0.05, NULL);
    printf("  picard errors %.3e %.3e (ratio %.2f, %ld and %ld iterations); explicit %.3e %.3e "
           "(ratio %.2f)\n",
           p1, p2, p1 / p2, it1, it2, e1, e2, e1 / e2);
    CHECK(p1 / p2 > 3.3 && p1 / p2 < 4.7); /* second order */
    CHECK(e1 / e2 > 1.7 && e1 / e2 < 2.3); /* first order */
    CHECK(p1 < 0.2 * e1);
    CHECK(it1 > 10 && it1 < 10 * 20); /* more than one iteration per window, converging */
}

/* The versioned module ABI (HemModuleClass): the header every class starts with, a class built
 * for another major version refused with a reason, an older class (fewer callbacks) or a newer
 * one (more) taken as far as both know, a module without state, and create reporting errors in
 * its return value. */
static int g_null_destroyed;

static int null_create(HemWorld *w, int self, const void *cfg, void **state, char *err, size_t n) {
    (void)w;
    (void)self;
    (void)cfg;
    (void)err;
    (void)n;
    *state = NULL; /* nothing to keep */
    return 0;
}

static int failing_create(HemWorld *w, int self, const void *cfg, void **state, char *err,
                          size_t n) {
    (void)w;
    (void)self;
    (void)cfg;
    *state = NULL;
    snprintf(err, n, "no licence for this module");
    return -1;
}

static void null_destroy(void *st) {
    (void)st;
    ++g_null_destroyed;
}

static void test_module_abi(void) {
    CHECK(offsetof(HemModuleClass, abi_version) == 0);
    CHECK(offsetof(HemModuleClass, struct_size) == 4);
    CHECK(k_lin.abi_version == HEM_MODULE_ABI_VERSION &&
          hem_world_module_abi() == k_lin.abi_version);
    CHECK(k_lin.struct_size == sizeof(HemModuleClass));
    const HemGridSpec g = {{0, 0, 0}, {1, 1, 1}, {2, 2, 2}};
    LinCfg lc = {1.0, 0.0, 0.0};
    HemWorld *w = hem_world_create();
    CHECK(hem_world_add_region(w, "r", &g) == 0);
    /* another major version: refused, and the message says which */
    HemModuleClass other = k_lin;
    other.abi_version = (2u << 16) | 3u;
    CHECK(hem_world_add_module(w, &other, "a", 0, &lc) == -1);
    CHECK(strstr(hem_world_error(w), "module ABI 2.3") != NULL);
    /* not a class at all */
    other = k_lin;
    other.struct_size = 8;
    CHECK(hem_world_add_module(w, &other, "b", 0, &lc) == -1);
    /* a newer minor version (callbacks this HEM does not know follow): taken */
    union {
        HemModuleClass cls;
        unsigned char bytes[sizeof(HemModuleClass) + 64];
    } newer;
    memset(&newer, 0xab, sizeof newer);
    newer.cls = k_lin;
    newer.cls.abi_version = HEM_MODULE_ABI_VERSION + 1u;
    newer.cls.struct_size = (uint32_t)sizeof newer;
    CHECK(hem_world_add_module(w, &newer.cls, "c", 0, &lc) == 0);
    /* (an older minor version, with fewer callbacks, appears with minor 1: its missing callbacks
     * read as NULL, since the world zero-fills its copy past struct_size) */
    /* a module without state, and a create that fails with its reason */
    const HemModuleClass stateless = {HEM_MODULE_CLASS_HEADER, .name = "stateless",
                                      .create = null_create, .destroy = null_destroy};
    CHECK(hem_world_add_module(w, &stateless, "e", 0, NULL) == 1);
    const HemModuleClass failing = {HEM_MODULE_CLASS_HEADER, .name = "failing",
                                    .create = failing_create, .destroy = null_destroy};
    CHECK(hem_world_add_module(w, &failing, "f", 0, NULL) == -1);
    CHECK(strstr(hem_world_error(w), "no licence for this module") != NULL);
    hem_world_destroy(w);
    CHECK(g_null_destroyed == 0); /* nothing to destroy: no state was made */
}

int main(void) {
    RUN_TEST(test_units);
    RUN_TEST(test_module_abi);
    RUN_TEST(test_transfer);
    RUN_TEST(test_wiring_errors);
    RUN_TEST(test_subcycling_exact);
    RUN_TEST(test_energy_budget);
    RUN_TEST(test_time_average);
    RUN_TEST(test_picard_order);
    return TEST_EXIT();
}
