/*
 * Electron swarm in argon (PLAN.md 6.2; docs/physics/particles.md, "Validation"): electrons in a
 * uniform static field E in a periodic box of argon, colliding through the built-in cross-sections
 * (Phelps's analytic fits: elastic and excitation; ionisation off, as it is negligible below
 * 50 Td and would change the number of electrons). After the swarm relaxes, the drift velocity
 * W = <v_z> and the mean energy are averaged over time and electrons, at several reduced fields
 * E/N (1 Td = 1e-21 V m^2), and compared with
 *
 *   - the measured drift velocity of Nakamura and Kurachi (1988), 300 K: point by point within
 *     the stated tolerance, and as a curve by Feature Selective Validation (IEEE Std 1597.1-2022)
 *     with its grades reported;
 *   - the mean energy of Phelps's two-term Boltzmann tabulation for the same cross-sections
 *     (3, 10 and 30 Td).
 *
 * Tolerances: 12 % on W (the fits reproduce swarm data to about 10-15 %, and the statistical
 * error of the average is below 2 %), 15 % on the mean energy (two-term against Monte Carlo
 * kinetics, which differ by up to about 10 % in argon at these fields). FSV: the global
 * difference measure must be "Good" or better.
 *
 * usage: val_argon_swarm [--gpu] [--quick]   (--quick: 10 Td only, fewer steps)
 */
#include "hem/hem.h"
#include "hem_test.h"
#include "validation/vv.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NGAS 8.8e22 /* atoms per m^3 (2.7 Torr at 300 K): about 0.1 null-collision tests per step  \
                     */
#define N_E 2000    /* macro-electrons */
#define TD  1e-21   /* V m^2 */

/* Nakamura and Kurachi (1988), 300 K: E/N (Td), W (m/s) */
static const double k_nk_en[] = {0.5, 1.0, 2.0, 3.0, 5.0, 10.0, 20.0, 30.0, 50.0};
static const double k_nk_w[] = {2490.0, 2930.0,  3440.0,  3810.0, 4750.0,
                                9560.0, 18800.0, 27100.0, 41200.0};
/* Phelps, two-term Boltzmann (eletrans.txt): E/N (Td), mean energy (eV) */
static const double k_ph_en[] = {3.0, 10.0, 30.0};
static const double k_ph_mean[] = {4.2, 5.37, 5.88};

typedef struct Swarm {
    int ok;
    double w, w_sd; /* m/s, and the standard error of the mean */
    double mean_ev;
} Swarm;

static Swarm run_swarm(HemBackend backend, double en_td, long relax, long average) {
    Swarm r;
    memset(&r, 0, sizeof r);
    const double ez = en_td * TD * NGAS;
    char txt[2048];
    snprintf(txt, sizeof txt,
             "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.004,\"cell\":0.001},"
             "\"time\":{\"steps\":%ld},\"boundaries\":\"periodic\","
             "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":0.032}],"
             "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\",\"box\":{\"min\":0,"
             "\"max\":0.004},\"density\":1e9,\"temperature_ev\":2}],"
             "\"particles\":{\"max\":%d,\"seed\":2,\"static_e\":[0,0,%.17g],"
             "\"collisions\":{\"enabled\":true,\"gas\":\"Ar\",\"density\":%.17g,"
             "\"temperature\":300,\"mass_amu\":39.948,\"seed\":9,\"sets\":[{\"species\":\"e\","
             "\"kind\":\"electron\",\"cross_sections\":\"argon\",\"ionisation\":false}]}}}",
             relax + average, 2 * N_E, ez, NGAS);
    HemScene s;
    char err[512] = "";
    if (hem_scene_parse_json(txt, &s, err, sizeof err) != 0) {
        fprintf(stderr, "swarm: %s\n", err);
        return r;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = backend;
    HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "swarm: %s\n", err);
        hem_scene_free(&s);
        return r;
    }
    float *mom = (float *)malloc((size_t)2 * N_E * 3 * sizeof(float));
    const long every = 200;
    double sum_w = 0.0, sum_w2 = 0.0, sum_e = 0.0;
    long samples = 0;
    int ok = mom && hem_solver_step(sv, relax) >= 0;
    for (long t = 0; ok && t < average; t += every) {
        ok = hem_solver_step(sv, every) >= 0;
        const long n = ok ? hem_solver_read_particles(sv, NULL, mom, NULL, 2 * N_E) : -1;
        HemParticleStats st;
        if (n <= 0 || hem_solver_particle_stats(sv, &st) != 0) {
            ok = 0;
            break;
        }
        double vz = 0.0;
        for (long i = 0; i < n; ++i) {
            const double ux = mom[3 * i], uy = mom[3 * i + 1], uz = mom[3 * i + 2];
            const double g = sqrt(1.0 + (ux * ux + uy * uy + uz * uz) / (HEM_C0 * HEM_C0));
            vz += uz / g;
        }
        vz /= (double)n;
        sum_w += vz;
        sum_w2 += vz * vz;
        sum_e += st.kinetic_energy / (st.count * 0.032 * HEM_QE);
        ++samples;
    }
    if (ok && samples > 1) {
        r.ok = 1;
        /* electrons drift against E: W is the speed along -E */
        r.w = -sum_w / (double)samples;
        const double var = fmax(0.0, sum_w2 / samples - (sum_w / samples) * (sum_w / samples));
        r.w_sd = sqrt(var / (double)(samples - 1));
        r.mean_ev = sum_e / (double)samples;
    }
    free(mom);
    hem_solver_destroy(sv);
    hem_scene_free(&s);
    return r;
}

/* Steps for the swarm to relax at E/N: energy relaxation by elastic recoil is slowest at low
 * fields (about 1 / ((2 m / M) nu_m dt) steps). */
static long relax_steps(double en_td, int quick) {
    const long base = en_td < 2.0 ? 3000000 : (en_td < 8.0 ? 1500000 : 600000);
    return quick ? base / 3 : base;
}

int main(int argc, char **argv) {
    HemBackend backend = HEM_BACKEND_CPU;
    int quick = 0;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--gpu") == 0) {
            backend = HEM_BACKEND_GPU;
        } else if (strcmp(argv[i], "--quick") == 0) {
            quick = 1;
        }
    }
    const int npts = (int)(sizeof k_nk_en / sizeof k_nk_en[0]);
    double w[16];
    int all = 1;
    printf("electron swarm in argon, %s, N = %.3g m^-3\n",
           backend == HEM_BACKEND_GPU ? "gpu" : "cpu", NGAS);
    printf("  E/N (Td)  W (m/s)   +-       measured  error    mean energy (eV)  two-term\n");
    for (int k = 0; k < npts; ++k) {
        const double en = k_nk_en[k];
        if (quick && en != 10.0) {
            continue;
        }
        const long relax = relax_steps(en, quick);
        const Swarm r = run_swarm(backend, en, relax, relax);
        CHECK(r.ok);
        if (!r.ok) {
            all = 0;
            continue;
        }
        w[k] = r.w;
        const double err = (r.w - k_nk_w[k]) / k_nk_w[k];
        double ref_mean = 0.0;
        for (int j = 0; j < 3; ++j) {
            ref_mean = k_ph_en[j] == en ? k_ph_mean[j] : ref_mean;
        }
        printf("  %8.2f  %8.0f  %6.0f  %8.0f  %+6.3f   %6.3f            %s%.2f\n", en, r.w, r.w_sd,
               k_nk_w[k], err, r.mean_ev, ref_mean > 0.0 ? "" : "-", ref_mean);
        CHECK(fabs(err) < 0.12);
        CHECK(r.w_sd < 0.03 * r.w);
        if (ref_mean > 0.0) {
            CHECK(fabs(r.mean_ev - ref_mean) < 0.15 * ref_mean);
        }
    }
    if (!quick && all) {
        VvFsv f;
        CHECK(vv_fsv(w, k_nk_w, npts, &f) == 0 && f.ok);
        printf("  FSV against Nakamura and Kurachi: ADM %.3f (%s), FDM %.3f (%s), GDM %.3f (%s)\n",
               f.adm, vv_fsv_category_name(f.grade[0] - 1), f.fdm,
               vv_fsv_category_name(f.grade[1] - 1), f.gdm, vv_fsv_category_name(f.grade[2] - 1));
        CHECK(f.gdm <= 0.4); /* "Good" or better (IEEE Std 1597.1 categories) */
    }
    return TEST_EXIT();
}
