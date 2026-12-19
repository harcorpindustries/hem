/*
 * Monte Carlo collisions (src/pic/mcc.c) against exact results:
 *
 *   - the unscattered fraction of a monoenergetic electron beam in a gas of constant
 *     cross-section decays as exp(-n sigma v t) (the null-collision method's rate)
 *   - at a constant collision frequency, elastic collisions with atoms of mass M cool electrons
 *     as E(t) = E0 exp(-2 (m / M) nu t)
 *   - excitation loses exactly its threshold; ionisation shares the rest between two electrons
 *   - charge exchange brings ions to the gas temperature: mean energy 3/2 k T
 *   - the LXCat text reader, and the files it refuses
 *
 * Statistical checks are within four standard deviations of the estimate.
 */
#include "hem_test.h"

#include "numerics/philox.h"
#include "pic/mcc.h"

#include <stdlib.h>
#include <string.h>

#define ME  9.1093837139e-31  /* kg, CODATA 2022 */
#define QE  1.602176634e-19   /* C */
#define KB  1.380649e-23      /* J/K */
#define AMU 1.66053906892e-27 /* kg, CODATA 2022 */

static void rand12(uint32_t particle, uint32_t step, float r[12]) {
    for (uint32_t k = 0; k < 3; ++k) {
        HemPhilox4 c = {{particle, step, k, 0u}};
        const HemPhilox4 w = hem_philox4x32_10(c, 0x2468aceu, 0x13579bdu);
        for (int i = 0; i < 4; ++i) {
            r[4 * k + i] = hem_u01(w.v[i]);
        }
    }
}

static MccProcess constant(MccKind kind, double sigma, double thr) {
    MccProcess p;
    memset(&p, 0, sizeof p);
    p.kind = kind;
    p.threshold = thr;
    p.n = 2;
    p.e[0] = 0.0;
    p.e[1] = 1000.0;
    p.sigma[0] = p.sigma[1] = sigma;
    return p;
}

static void test_unscattered(void) {
    MccSpecies s;
    memset(&s, 0, sizeof s);
    s.mass = ME;
    s.nproc = 1;
    s.proc[0] = constant(MCC_ELASTIC, 1e-19, 0.0);
    const MccGas g = {1e21, 300.0, 39.948 * AMU};
    mcc_prepare(&s, &g);
    const double e0 = 10.0, v0 = sqrt(2.0 * e0 * QE / ME), nu = g.density * 1e-19 * v0;
    const double dt = 1e-10, t = 1.0 / nu;
    const int steps = (int)(t / dt + 0.5);
    const int n = 100000;
    int unscattered = 0;
    for (int i = 0; i < n; ++i) {
        double v[3] = {v0, 0.0, 0.0};
        int hit = 0;
        for (int k = 0; k < steps && !hit; ++k) {
            float r[12];
            MccResult o;
            rand12((uint32_t)i, (uint32_t)k, r);
            mcc_collide(&s, &g, dt, v, r, &o);
            hit = o.process >= 0;
        }
        unscattered += !hit;
    }
    /* the null-collision method collides with probability (1 - exp(-nu_max dt)) nu / nu_max a
     * step: exact for its own model, and exp(-nu dt) to first order in nu_max dt */
    const double pstep = mcc_probability(&s, dt) * nu / s.nu_max;
    const double f = (double)unscattered / n, ex = pow(1.0 - pstep, steps);
    const double cont = exp(-nu * steps * dt);
    const double sd = sqrt(ex * (1.0 - ex) / n);
    printf("  unscattered after %d steps (nu t = %.3f, nu_max dt = %.3f): %.5f; the method's "
           "exact %.5f (sd %.1e); exp(-nu t) %.5f\n",
           steps, nu * steps * dt, s.nu_max * dt, f, ex, sd, cont);
    CHECK(fabs(f - ex) < 4.0 * sd);
    /* the bias against exp(-nu t) is about nu_max dt / 2 of the rate */
    CHECK(fabs(log(f) / log(cont) - 1.0) < 0.6 * s.nu_max * dt);
}

static void test_cooling(void) {
    /* sigma = nu0 / (n v(E)) on log-spaced points: a constant collision frequency */
    MccSpecies s;
    memset(&s, 0, sizeof s);
    s.mass = ME;
    s.nproc = 1;
    MccProcess *p = &s.proc[0];
    p->kind = MCC_ELASTIC;
    const double nu0 = 1e8;
    const MccGas g = {1e21, 300.0, 100.0 * ME};
    p->n = 400;
    for (int i = 0; i < p->n; ++i) {
        p->e[i] = 1e-3 * pow(10.0, 5.0 * i / (p->n - 1.0));
        p->sigma[i] = nu0 / (g.density * sqrt(2.0 * p->e[i] * QE / ME));
    }
    mcc_prepare(&s, &g);
    const double dt = 1e-10, e0 = 10.0;
    const int steps = 2500, n = 20000;
    double sum = 0.0, sum2 = 0.0;
    for (int i = 0; i < n; ++i) {
        const double v0 = sqrt(2.0 * e0 * QE / ME);
        double v[3] = {0.0, 0.0, v0};
        for (int k = 0; k < steps; ++k) {
            float r[12];
            MccResult o;
            rand12((uint32_t)i + 1000000u, (uint32_t)k, r);
            mcc_collide(&s, &g, dt, v, r, &o);
            memcpy(v, o.v, sizeof v);
        }
        const double e = 0.5 * ME * (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) / QE;
        sum += e;
        sum2 += e * e;
    }
    const double mean = sum / n, sd = sqrt((sum2 / n - mean * mean) / n);
    const double ex = e0 * exp(-2.0 * (1.0 / 100.0) * nu0 * steps * dt);
    printf("  elastic cooling, constant nu, M = 100 m: mean energy %.4f eV after nu t = %.0f, "
           "exact %.4f eV (sd %.1e); nu_max / nu0 = %.4f\n",
           mean, nu0 * steps * dt, ex, sd, s.nu_max / nu0);
    /* the discrete mean factor is (1 - 2 m / M) per collision: exp(-0.02 x) to 1e-3 here */
    CHECK(fabs(mean - ex) < 4.0 * sd + 2e-3 * ex);
}

static void test_inelastic(void) {
    MccSpecies s;
    memset(&s, 0, sizeof s);
    s.mass = ME;
    s.nproc = 2;
    s.proc[0] = constant(MCC_EXCITATION, 1e-20, 11.5);
    s.proc[1] = constant(MCC_IONISATION, 1e-20, 15.76);
    const MccGas g = {1e24, 300.0, 39.948 * AMU};
    mcc_prepare(&s, &g);
    int nexc = 0, nion = 0, ok = 1;
    for (uint32_t i = 0; i < 20000; ++i) {
        const double e = 20.0 + 0.01 * i;
        double v[3] = {0.0, sqrt(2.0 * e * QE / ME), 0.0};
        float r[12];
        MccResult o;
        rand12(i, 7u, r);
        r[0] = 0.0f; /* collides */
        mcc_collide(&s, &g, 1e-9, v, r, &o);
        if (o.process == 0) {
            ++nexc;
            ok &= fabs(o.lost - 11.5 * QE) < 1e-9 * e * QE && !o.made_pair;
        } else if (o.process == 1) {
            ++nion;
            ok &= fabs(o.lost - 15.76 * QE) < 1e-9 * e * QE && o.made_pair;
        }
    }
    printf("  excitation %d and ionisation %d collisions: thresholds lost exactly: %s\n", nexc,
           nion, ok ? "yes" : "NO");
    CHECK(ok && nexc > 1000 && nion > 1000);
    /* equal cross-sections: as many of each, within four standard deviations */
    CHECK(abs(nexc - nion) < 4.0 * sqrt((double)(nexc + nion)));
}

static void test_charge_exchange(void) {
    MccSpecies s;
    memset(&s, 0, sizeof s);
    s.mass = 39.948 * AMU;
    s.nproc = 1;
    s.proc[0] = constant(MCC_CHARGE_EXCHANGE, 5e-19, 0.0);
    const MccGas g = {1e22, 500.0, 39.948 * AMU};
    mcc_prepare(&s, &g);
    double sum = 0.0;
    const int n = 50000;
    for (int i = 0; i < n; ++i) {
        double v[3] = {3000.0, 0.0, 0.0};
        float r[12];
        MccResult o;
        rand12((uint32_t)i, 3u, r);
        r[0] = 0.0f;
        r[1] = 0.0f;
        mcc_collide(&s, &g, 1e-9, v, r, &o);
        sum += 0.5 * s.mass * (o.v[0] * o.v[0] + o.v[1] * o.v[1] + o.v[2] * o.v[2]);
    }
    const double mean = sum / n, ex = 1.5 * KB * g.temperature;
    /* the energy of a Maxwellian has sd sqrt(3/2) k T */
    const double sd = sqrt(1.5) * KB * g.temperature / sqrt((double)n);
    printf("  charge exchange: mean ion energy %.5e J, 3/2 k T = %.5e J (sd %.1e)\n", mean, ex, sd);
    CHECK(fabs(mean - ex) < 4.0 * sd);
}

static const char k_lxcat[] = "This is a comment before the blocks.\n"
                              "EFFECTIVE\n"
                              "Ar\n"
                              " 1.360000e-5 / mass ratio\n"
                              "SPECIES: e / Ar\n"
                              "COMMENT: a made-up table for the reader's test\n"
                              "-----------------------------\n"
                              " 0.000000e+0\t7.500000e-20\n"
                              " 1.000000e+1 1.500000e-19\n"
                              " 1.000000e+2\t5.000000e-20\n"
                              "-----------------------------\n"
                              "\n"
                              "EXCITATION\n"
                              "Ar -> Ar*(11.5eV)\n"
                              " 1.150000e+1\n"
                              "-----------------------------\n"
                              " 1.150000e+1 0.0\n"
                              " 3.000000e+1 1.0e-20\n"
                              "-----------------------------\n"
                              "IONIZATION\n"
                              "N2 -> N2^+\n"
                              " 1.560000e+1\n"
                              "-----------------------------\n"
                              " 1.560000e+1 0.0\n"
                              " 1.000000e+2 2.0e-20\n"
                              "-----------------------------\n";

static void test_lxcat(void) {
    MccSpecies s;
    memset(&s, 0, sizeof s);
    char err[256] = "";
    CHECK(mcc_parse_lxcat(k_lxcat, "Ar", &s, err, sizeof err) == 0);
    CHECK(s.nproc == 2 && s.proc[0].kind == MCC_ELASTIC && s.proc[0].n == 3);
    CHECK(s.proc[1].kind == MCC_EXCITATION && s.proc[1].threshold == 11.5);
    CHECK(fabs(mcc_sigma(&s.proc[0], 5.0) - 1.125e-19) < 1e-30);
    CHECK(mcc_sigma(&s.proc[1], 11.0) == 0.0);
    CHECK(mcc_sigma(&s.proc[0], 500.0) == 5e-20);
    memset(&s, 0, sizeof s);
    CHECK(mcc_parse_lxcat(k_lxcat, NULL, &s, err, sizeof err) == 0 && s.nproc == 3);
    memset(&s, 0, sizeof s);
    CHECK(mcc_parse_lxcat(k_lxcat, "He", &s, err, sizeof err) != 0);
    CHECK(mcc_parse_lxcat("ATTACHMENT\nO2\n0\n-----\n1 1\n-----\n", NULL, &s, err, sizeof err) !=
          0);
    CHECK(mcc_parse_lxcat("ELASTIC\nAr\n1e-5\n-----\n2 1e-20\n1 1e-20\n-----\n", NULL, &s, err,
                          sizeof err) != 0); /* energies not increasing */
    CHECK(mcc_parse_lxcat("ELASTIC\nAr\n1e-5\n-----\n1 1e-20\n2 1e-20\n", NULL, &s, err,
                          sizeof err) != 0); /* not closed */
    printf("  LXCat reader: %s\n", err);
}

int main(void) {
    RUN_TEST(test_unscattered);
    RUN_TEST(test_cooling);
    RUN_TEST(test_inelastic);
    RUN_TEST(test_charge_exchange);
    RUN_TEST(test_lxcat);
    return TEST_EXIT();
}
