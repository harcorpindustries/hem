/*
 * Electron swarm in argon (PLAN.md 6.2; docs/physics/particles.md, "Validation"): electrons in a
 * uniform static field E in a periodic box of argon, colliding through the built-in cross-sections
 * (Phelps's analytic fits: elastic and excitation; ionisation off, as it is negligible up to
 * 50 Td and would change the number of electrons). After the swarm relaxes, the drift velocity
 * W = <v_z> and the mean energy are averaged over time and electrons at reduced fields E/N
 * (1 Td = 1e-21 V m^2) and compared with
 *
 *   - the measured drift velocity of Nakamura and Kurachi (1988), 300 K (between their points the
 *     reference is interpolated linearly): each field within 12 %, and with --full the curve by
 *     Feature Selective Validation (IEEE Std 1597.1-2022), its global grade "Good" or better;
 *   - the mean energy of Phelps's two-term Boltzmann tabulation of the same cross-sections at
 *     10 and 30 Td, within 15 %.
 *
 * Why 10 to 50 Td: the swarm relaxes in about its energy relaxation time, the mean energy over the
 * power the field feeds in (e E W); below 10 Td that is millions of steps of the field solver,
 * as the null-collision test must stay near 0.1 per step at the highest collision frequency.
 * The 12 % covers the fits (Phelps quotes 15 % on derived coefficients) and the statistical error
 * (the standard error of W from 20 batch means is required below 3 %); the 15 % covers
 * two-term against Monte Carlo kinetics.
 *
 * usage: val_argon_swarm [--gpu] [--full]
 *   default: 30 and 50 Td with 1000 electrons (the nightly CPU run, about 40 minutes)
 *   --full:  eight fields from 10 to 50 Td with 50000 electrons and FSV (a GPU run)
 */
#include "hem/hem.h"
#include "hem_test.h"
#include "validation/vv.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* gas atoms per m^3 (2.7 Torr at 300 K): about 0.1 null-collision tests per step */
#define NGAS    8.8e22
#define TD      1e-21 /* V m^2 */
#define REAL_E  64.0  /* real electrons in the box (1e9 per m^3): no space charge to speak of */
#define BATCHES 20

/* Nakamura and Kurachi (1988), 300 K: E/N (Td), W (m/s) */
static const double k_nk_en[] = {0.5, 1.0, 2.0, 3.0, 5.0, 10.0, 20.0, 30.0, 50.0};
static const double k_nk_w[] = {2490.0, 2930.0,  3440.0,  3810.0, 4750.0,
                                9560.0, 18800.0, 27100.0, 41200.0};
/* Phelps, two-term Boltzmann (eletrans.txt): E/N (Td), mean energy (eV) */
static const double k_ph_en[] = {10.0, 30.0};
static const double k_ph_mean[] = {5.37, 5.88};

static double nk_drift(double en) {
    const int n = (int)(sizeof k_nk_en / sizeof k_nk_en[0]);
    for (int i = 0; i + 1 < n; ++i) {
        if (en >= k_nk_en[i] && en <= k_nk_en[i + 1]) {
            const double t = (en - k_nk_en[i]) / (k_nk_en[i + 1] - k_nk_en[i]);
            return k_nk_w[i] + t * (k_nk_w[i + 1] - k_nk_w[i]);
        }
    }
    return 0.0;
}

typedef struct Swarm {
    int ok;
    double w, w_se; /* m/s, and its standard error (batch means) */
    double mean_ev;
} Swarm;

static Swarm run_swarm(HemBackend backend, double en_td, int electrons, long relax, long average) {
    Swarm r;
    memset(&r, 0, sizeof r);
    const double ez = en_td * TD * NGAS, weight = REAL_E / electrons;
    char txt[2048];
    /* the electrons start near the swarm's mean energy (3.5 eV temperature: 5.25 eV mean) */
    snprintf(txt, sizeof txt,
             "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.004,\"cell\":0.001},"
             "\"time\":{\"steps\":%ld},\"boundaries\":\"periodic\","
             "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":%.17g}],"
             "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\",\"box\":{\"min\":0,"
             "\"max\":0.004},\"density\":1e9,\"temperature_ev\":3.5}],"
             "\"particles\":{\"max\":%d,\"seed\":2,\"static_e\":[0,0,%.17g],"
             "\"collisions\":{\"enabled\":true,\"gas\":\"Ar\",\"density\":%.17g,"
             "\"temperature\":300,\"mass_amu\":39.948,\"seed\":9,\"sets\":[{\"species\":\"e\","
             "\"kind\":\"electron\",\"cross_sections\":\"argon\",\"ionisation\":false}]}}}",
             relax + average, weight, 2 * electrons, ez, NGAS);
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
    const long cap = 2L * electrons;
    float *mom = (float *)malloc((size_t)cap * 3 * sizeof(float));
    /* samples every `every` steps (about the velocity's correlation time at a few eV on the CPU;
     * the GPU reads fewer, larger samples back) */
    const long every = backend == HEM_BACKEND_GPU ? 200 : 50;
    const long per_batch = average / every / BATCHES;
    double batch[BATCHES], sum_e = 0.0;
    long samples = 0;
    int ok = mom && per_batch > 0 && hem_solver_step(sv, relax) >= 0;
    for (int b = 0; ok && b < BATCHES; ++b) {
        double acc = 0.0;
        for (long k = 0; ok && k < per_batch; ++k) {
            ok = hem_solver_step(sv, every) >= 0;
            const long n = ok ? hem_solver_read_particles(sv, NULL, mom, NULL, cap) : -1;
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
            acc += vz / (double)n;
            sum_e += st.kinetic_energy / ((double)st.count * weight * HEM_QE);
            ++samples;
        }
        batch[b] = acc / (double)per_batch;
    }
    if (ok && samples > 0) {
        double m = 0.0, v = 0.0;
        for (int b = 0; b < BATCHES; ++b) {
            m += batch[b] / BATCHES;
        }
        for (int b = 0; b < BATCHES; ++b) {
            v += (batch[b] - m) * (batch[b] - m) / (BATCHES - 1);
        }
        r.ok = 1;
        r.w = -m; /* electrons drift against E */
        r.w_se = sqrt(v / BATCHES);
        r.mean_ev = sum_e / (double)samples;
    }
    free(mom);
    hem_solver_destroy(sv);
    hem_scene_free(&s);
    return r;
}

/* About five energy relaxation times (mean energy over e E W) from a start near the mean. */
static long relax_steps(double en) {
    return en < 12.0 ? 1200000 : (en < 17.0 ? 600000 : (en < 22.0 ? 400000 : 250000));
}

int main(int argc, char **argv) {
    HemBackend backend = HEM_BACKEND_CPU;
    int full = 0;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--gpu") == 0) {
            backend = HEM_BACKEND_GPU;
        } else if (strcmp(argv[i], "--full") == 0) {
            full = 1;
        }
    }
    static const double k_full[] = {10.0, 15.0, 20.0, 25.0, 30.0, 35.0, 40.0, 50.0};
    static const double k_nightly[] = {30.0, 50.0};
    const double *fields = full ? k_full : k_nightly;
    const int nf = full ? 8 : 2;
    const int electrons = full ? 50000 : 1000;
    double w[8], ref[8];
    int all = 1;
    printf("electron swarm in argon, %s, N = %.3g m^-3, %d electrons\n",
           backend == HEM_BACKEND_GPU ? "gpu" : "cpu", NGAS, electrons);
    printf("  E/N (Td)  W (m/s)   +-     measured  error    mean energy (eV)  two-term\n");
    for (int k = 0; k < nf; ++k) {
        const double en = fields[k];
        const Swarm r = run_swarm(backend, en, electrons, relax_steps(en), 200000);
        CHECK(r.ok);
        if (!r.ok) {
            all = 0;
            continue;
        }
        w[k] = r.w;
        ref[k] = nk_drift(en);
        const double err = (r.w - ref[k]) / ref[k];
        double ref_mean = 0.0;
        for (int j = 0; j < 2; ++j) {
            ref_mean = k_ph_en[j] == en ? k_ph_mean[j] : ref_mean;
        }
        printf("  %8.2f  %8.0f  %5.0f  %8.0f  %+6.3f   %6.3f            ", en, r.w, r.w_se, ref[k],
               err, r.mean_ev);
        if (ref_mean > 0.0) {
            printf("%.2f\n", ref_mean);
        } else {
            printf("-\n");
        }
        CHECK(fabs(err) < 0.12);
        CHECK(r.w_se < 0.03 * r.w);
        if (ref_mean > 0.0) {
            CHECK(fabs(r.mean_ev - ref_mean) < 0.15 * ref_mean);
        }
    }
    if (full && all) {
        /* FSV on a common abscissa: both curves resampled linearly onto 41 fields from 10 to
         * 50 Td (the method needs at least 12 points) */
        double cw[41], cr[41];
        for (int i = 0; i < 41; ++i) {
            const double en = 10.0 + i;
            int j = 0;
            while (j + 2 < nf && fields[j + 1] < en) {
                ++j;
            }
            const double t = (en - fields[j]) / (fields[j + 1] - fields[j]);
            cw[i] = w[j] + t * (w[j + 1] - w[j]);
            cr[i] = nk_drift(en);
        }
        VvFsv f;
        CHECK(vv_fsv(cw, cr, 41, &f) == 0 && f.ok);
        printf("  FSV against Nakamura and Kurachi: ADM %.3f (%s), FDM %.3f (%s), GDM %.3f (%s)\n",
               f.adm, vv_fsv_category_name(f.grade[0] - 1), f.fdm,
               vv_fsv_category_name(f.grade[1] - 1), f.gdm, vv_fsv_category_name(f.grade[2] - 1));
        CHECK(f.gdm <= 0.4); /* "Good" or better (IEEE Std 1597.1 categories) */
    }
    return TEST_EXIT();
}
