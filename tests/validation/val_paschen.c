/*
 * Paschen breakdown of argon (PLAN.md 6.3; docs/physics/particles.md, "Breakdown and secondary
 * emission"): parallel plates in argon at 1 Torr and 300 K, the built-in cross-sections for the
 * electrons (elastic, excitation, ionisation), argon ions that cross the gap without colliding,
 * and a constant ion-induced secondary emission yield GAMMA at the cathode. The applied voltage is
 * held by an ideal source (particles.hold_voltage).
 *
 * Breakdown: SEEDS electrons start at the cathode; their avalanches make ions, the ions release
 * electrons at the cathode, and so on. A run of three generation times (one ion and one electron
 * crossing each) counts the secondary electrons released in each window; the growth indicator is
 * g = ln(S3 / S2), positive when every generation makes more electrons than the one before
 * (gamma (exp(alpha d) - 1) > 1). For each pd the breakdown voltage V_b is found by bisection on
 * the applied voltage with the sign of g (false position), then interpolated linearly in g.
 *
 * Compared with (all printed; the checks are stated below):
 *   (a) the Townsend-Paschen formula V_b = B pd / ln(A pd / ln(1 + 1/gamma)) with A and B fitted
 *       to this code's own Townsend coefficient alpha/p = A exp(-B p / E), measured by electron
 *       swarms over the reduced fields of the breakdown points, and the Townsend criterion with
 *       the swarms' alpha itself (printed: V_b lies 8 to 48 % above them, because the gap
 *       multiplies less than exp(alpha d) and some electrons return to the cathode);
 *   (a') Townsend's criterion with the gap's own multiplication M and escape share f_e, both
 *       measured at V_b: gamma f_e (M - 1) = 1 within its expanded counting uncertainty (k = 2);
 *   (b) the measured curve of Lisovskiy, Yakovin and Yegorenkov (2000), Fig. 1 (stainless-steel
 *       plates, 1.1 cm gap; digitised), by FSV (IEEE Std 1597.1-2022) on a common grid of pd.
 * And the swarm's alpha/N against Kruithof (1940) as tabulated by Dutton (1975), Table 7.3.
 *
 * usage: val_paschen [--gpu] [--full] [--alpha] [--point pd V] [--multiplication pd V]
 *                    [--product pd V] [--curve pd V]
 *   default: alpha/N at 300 Td; at pd = 1 Torr cm decay below and growth above the measured
 *            breakdown voltage by TOL_MEAS (the nightly CPU run)
 *   --full:  alpha/N from 100 to 1000 Td and the curve at six pd from 0.6 to 5 Torr cm, FSV
 *   --alpha: the swarms only
 *   --point: one run at pd (Torr cm) and V (V), the windows printed
 *   --multiplication: electrons at the anode per electron leaving the cathode, no feedback,
 *            against exp(alpha d) of a swarm
 *   --product: the Townsend product gamma f_e (M - 1) of the gap at pd and V
 *   --curve: the breakdown voltage at one pd, from a starting guess V
 */
#include "hem/hem.h"
#include "hem_test.h"
#include "validation/vv.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TORR  133.322368 /* Pa */
#define TGAS  300.0      /* K */
#define TD    1e-21      /* V m^2 */
#define GAMMA 0.01       /* ion-induced yield of the cathode (stated; see the docs) */
/* alpha/N = nu_i / (N W) against Kruithof from 100 to 1000 Td: Phelps's fits are within 15 % of
 * those measurements, and nu_i / W departs from the steady-state Townsend alpha as alpha / N
 * grows (+7 to +22 % here) */
#define ALPHA_TOL 0.25
/* the breakdown voltage against the measured curve (all points); see the docs */
#define TOL_MEAS 0.25
/* coverage factor of the expanded uncertainty of the Townsend product at V_b (ASME V&V 20) */
#define K_COVER 2.0
static double g_gamma = GAMMA; /* the cathode's yield in the runs (0: no feedback) */
static int g_seeds = 300; /* electrons that start each breakdown run (100 in the nightly run) */
#define WEIGHT 1e-2       /* real particles per macro-particle: no space charge to speak of */
#define MAXDZ  1.4e-3     /* m: keeps nu_max dt near 0.1 at 1 Torr */
#define LXY    0.1        /* m: the periodic extent across the plates (two cells) */
/* The ions' mass (u). The ions cross without colliding and the yield is constant, so their mass
 * sets only how long a generation takes, not whether it makes more electrons than the last: 1 u
 * shortens the runs 6.3 times against argon's 39.948 u (a run with --argon-ions checks it). */
static double g_ion_amu = 1.0;

static double gas_n(void) {
    return TORR / (HEM_KB * TGAS);
}

/* Lisovskiy, Yakovin and Yegorenkov (2000), Fig. 1, "our data": pL (Torr cm), U (V) */
static const double k_ls_pd[] = {0.19,  0.226, 0.261, 0.297, 0.331, 0.371, 0.420, 0.464, 0.558,
                                 0.650, 0.744, 0.832, 0.928, 1.12,  1.30,  1.48,  1.84,  2.20,
                                 2.97,  3.68,  4.58,  5.55,  6.46,  7.41,  8.42,  9.16};
static const double k_ls_v[] = {943, 735, 626, 549, 487, 423, 367, 331, 283, 252, 239, 225, 221,
                                216, 218, 222, 227, 233, 254, 269, 291, 309, 333, 350, 364, 376};
#define NLS ((int)(sizeof k_ls_pd / sizeof k_ls_pd[0]))

/* Kruithof (1940) in Dutton (1975), Table 7.3: E/N (Td), alpha/N (1e-21 m^2) */
static const double k_kr_en[] = {45.2,  50.9,  56.5,  62.2,  70.6,  79.1,  90.4,  101.7,
                                 113.0, 127.1, 141.2, 169.5, 197.7, 226.0, 254.2, 282.5,
                                 339,   396,   452,   509,   565,   678,   791,   904,
                                 1017,  1130,  1412,  1977,  2825,  4520};
static const double k_kr_a[] = {0.109, 0.158, 0.216, 0.282, 0.40, 0.53, 0.74, 0.95, 1.22, 1.55,
                                1.90,  2.62,  3.35,  4.1,   4.8,  5.6,  7.0,  8.5,  9.8,  11.2,
                                12.5,  14.9,  17.0,  19.0,  20.7, 22.3, 25.6, 30.5, 35.0, 39.0};
#define NKR ((int)(sizeof k_kr_en / sizeof k_kr_en[0]))

/* log-log interpolation in a table (x ascending), clamped at the ends */
static double loglog(const double *x, const double *y, int n, double v) {
    if (v <= x[0]) {
        return y[0];
    }
    for (int i = 0; i + 1 < n; ++i) {
        if (v <= x[i + 1]) {
            const double t = log(v / x[i]) / log(x[i + 1] / x[i]);
            return exp(log(y[i]) + t * log(y[i + 1] / y[i]));
        }
    }
    return y[n - 1];
}

static HemSolver *open_scene(const char *txt, HemScene *s, HemBackend backend) {
    char err[512] = "";
    if (hem_scene_parse_json(txt, s, err, sizeof err) != 0) {
        fprintf(stderr, "scene: %s\n", err);
        return NULL;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = backend;
    HemSolver *sv = hem_solver_create(s, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "solver: %s\n", err);
        hem_scene_free(s);
    }
    return sv;
}

/* ------------------------------------------------------------------ Townsend coefficient */

typedef struct Alpha {
    int ok;
    double alpha_n; /* alpha / N = nu_i / (N W), m^2 */
    double w;       /* drift velocity, m/s */
    double ionisations;
} Alpha;

/* Electrons in a uniform field in a periodic box of argon at 1 Torr: the ionisation frequency
 * over the drift velocity. Every electron stays (no walls), so the electrons alive are the
 * starting ones plus the ionisations. */
static Alpha run_alpha(HemBackend backend, double en_td, int electrons) {
    Alpha r;
    memset(&r, 0, sizeof r);
    const double n = gas_n(), ez = en_td * TD * n;
    char txt[3072];
    snprintf(txt, sizeof txt,
             "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.004,\"cell\":0.001},"
             "\"time\":{\"steps\":10000000},\"boundaries\":\"periodic\","
             "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":%.17g},"
             "{\"name\":\"Ar+\",\"preset\":\"ion\",\"mass_amu\":39.948,\"charge_state\":1,"
             "\"weight\":%.17g}],"
             "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\",\"box\":{\"min\":0,"
             "\"max\":0.004},\"density\":%.17g,\"temperature_ev\":5}],"
             "\"particles\":{\"max\":1000000,\"seed\":4,\"static_e\":[0,0,%.17g],"
             "\"collisions\":{\"enabled\":true,\"gas\":\"Ar\",\"pressure\":%.17g,"
             "\"temperature\":%g,\"mass_amu\":39.948,\"seed\":17,\"sets\":[{\"species\":\"e\","
             "\"kind\":\"electron\",\"cross_sections\":\"argon\",\"ion_species\":\"Ar+\"}]}}}",
             WEIGHT, WEIGHT, electrons * WEIGHT / 6.4e-8, ez, TORR, TGAS);
    HemScene s;
    HemSolver *sv = open_scene(txt, &s, backend);
    if (!sv) {
        return r;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    /* relax for about 300 collision times of a 10 eV electron (or until the electrons doubled),
     * then sample until they have grown fourfold or a step budget is spent */
    const double nu = 3e-13 * n;
    const long relax = (long)(300.0 / (nu * info.dt));
    const long every = 1000;
    const long cap = 8L * electrons + 1000000L;
    float *mom = (float *)malloc((size_t)cap * 3 * sizeof(float));
    int *spc = (int *)malloc((size_t)cap * sizeof(int));
    HemParticleStats a, b;
    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    /* relax in chunks, and no longer than until the electrons have doubled (high fields) */
    int ok = mom && spc;
    for (long done = 0; ok && done < relax; done += 200) {
        ok = hem_solver_step(sv, 200) >= 0 && hem_solver_particle_stats(sv, &a) == 0;
        if (a.ionisations >= (double)electrons) {
            break;
        }
    }
    const double e0 = (double)electrons + a.ionisations;
    double integral = 0.0, wsum = 0.0, prev = e0;
    long samples = 0, steps = 0, chunk = 100;
    b = a;
    while (ok && steps < 300000) {
        ok = hem_solver_step(sv, chunk) >= 0 && hem_solver_particle_stats(sv, &b) == 0;
        steps += chunk;
        const double ne = (double)electrons + b.ionisations;
        /* the electrons grow exponentially between samples: the log-mean is exact */
        integral += (ne > prev ? (ne - prev) / log(ne / prev) : ne) * (double)chunk * info.dt;
        chunk = ne < 1.02 * prev && chunk < every ? 2 * chunk : chunk;
        prev = ne;
        const long np = ok ? hem_solver_read_particles(sv, NULL, mom, spc, cap) : -1;
        double vz = 0.0;
        long cnt = 0;
        for (long i = 0; i < np; ++i) {
            if (spc[i] != 0) {
                continue;
            }
            const double ux = mom[3 * i], uy = mom[3 * i + 1], uz = mom[3 * i + 2];
            vz += uz / sqrt(1.0 + (ux * ux + uy * uy + uz * uz) / (HEM_C0 * HEM_C0));
            ++cnt;
        }
        if (cnt > 0) {
            wsum += -vz / (double)cnt; /* electrons drift against E */
            ++samples;
        }
        if (b.dropped > 0) {
            ok = 0; /* the store is full: the count of electrons no longer holds */
        }
        if (ne > 4.0 * e0 && samples >= 20) {
            break;
        }
    }
    if (ok && samples > 0 && integral > 0.0) {
        r.ok = 1;
        r.w = wsum / (double)samples;
        r.ionisations = b.ionisations - a.ionisations;
        r.alpha_n = r.ionisations / integral / (n * r.w);
    }
    free(mom);
    free(spc);
    hem_solver_destroy(sv);
    hem_scene_free(&s);
    return r;
}

/* ------------------------------------------------------------------ breakdown runs */

/* The swarms' drift velocities (filled by the Townsend-coefficient runs): the electrons'
 * crossing time of a generation. Without them, 1e5 m/s (no more than W above 100 Td). */
static double g_w_en[16], g_w[16];
static int g_nw;

static double drift_at(double en) {
    return g_nw >= 2 ? loglog(g_w_en, g_w, g_nw, en) : (g_nw == 1 ? g_w[0] : 1e5);
}

typedef struct Point {
    int ok;
    double s[3];     /* secondary electrons released in each window (macro-particles) */
    double g;        /* ln(S3 / S2) */
    double verdict;  /* hem_breakdown_analyse of the secondary electrons per sample */
    double steps;    /* steps run */
    double ions_max; /* the most particles alive */
    double impacts;  /* ion impacts on the cathode (real) */
    double emitted;  /* electrons released there (real) */
    double back;     /* electrons that came back to the cathode (real) */
    double anode;    /* electrons that reached the anode (real) */
    double ionisations;
} Point;

static Point run_point(HemBackend backend, double pd, double volt, int verbose) {
    Point r;
    memset(&r, 0, sizeof r);
    const double d = pd * 1e-2; /* at 1 Torr */
    int nz = (int)ceil(d / MAXDZ) + 1;
    nz = nz < 8 ? 8 : nz;
    const double dz = d / (nz - 1); /* the particles' gap, half a cell from each wall, is d */
    char txt[4096];
    snprintf(txt, sizeof txt,
             "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":[%g,%g,%.17g],"
             "\"cell\":[%g,%g,%.17g]},\"time\":{\"steps\":100000000},"
             "\"boundaries\":{\"x-\":\"periodic\",\"x+\":\"periodic\",\"y-\":\"periodic\","
             "\"y+\":\"periodic\",\"z-\":\"pec\",\"z+\":\"pec\"},"
             "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":%g},"
             "{\"name\":\"Ar+\",\"preset\":\"ion\",\"mass_amu\":%.17g,\"charge_state\":1,"
             "\"weight\":%g}],"
             "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\",\"box\":{\"min\":[0,0,"
             "%.17g],\"max\":[%g,%g,%.17g]},\"density\":%.17g,\"temperature_ev\":0.5}],"
             "\"particles\":{\"max\":1000000,\"seed\":%u,\"static_e\":[0,0,%.17g],"
             "\"hold_voltage\":true,"
             "\"collisions\":{\"enabled\":true,\"gas\":\"Ar\",\"pressure\":%.17g,"
             "\"temperature\":%g,\"mass_amu\":39.948,\"seed\":%u,\"sets\":[{\"species\":\"e\","
             "\"kind\":\"electron\",\"cross_sections\":\"argon\",\"ion_species\":\"Ar+\"}]},"
             "\"secondary_emission\":{\"enabled\":true,\"rules\":[{\"surface\":\"z_min\","
             "\"species\":\"Ar+\",\"electrons\":\"e\",\"yield\":\"constant\",\"gamma\":%g,"
             "\"energy\":\"chung_everhart\",\"emit_ev\":4.5}]}}}",
             LXY, LXY, nz * dz, LXY / 2, LXY / 2, dz, WEIGHT, g_ion_amu, WEIGHT, 0.5 * dz, LXY, LXY,
             0.5 * dz + 0.02 * d, g_seeds * WEIGHT / (LXY * LXY * 0.02 * d),
             (unsigned)(1000.0 * pd + volt), -volt / d, TORR, TGAS,
             (unsigned)(7.0 * pd + 3.0 * volt), g_gamma);
    HemScene s;
    HemSolver *sv = open_scene(txt, &s, backend);
    if (!sv) {
        return r;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    /* one generation: an electron across the gap at the swarm's drift velocity and an ion back
     * (no collisions: uniformly accelerated) */
    const double en = volt / d / gas_n() / TD;
    const double ti = d * sqrt(2.0 * g_ion_amu * HEM_AMU / (HEM_QE * volt));
    const long gen = (long)ceil((1.05 * ti + 1.2 * d / drift_at(en)) / info.dt);
    const long every = gen / 40 > 0 ? gen / 40 : 1;
    double t[121], y[121], last = 0.0;
    int ns = 0;
    int ok = 1;
    for (int w = 0; w < 3 && ok; ++w) {
        double start = last;
        for (int k = 0; k < 40 && ok; ++k) {
            HemParticleStats st;
            memset(&st, 0, sizeof st);
            ok = hem_solver_step(sv, every) >= 0 && hem_solver_particle_stats(sv, &st) == 0;
            if (!ok) {
                break;
            }
            r.steps += (double)every;
            r.ions_max = fmax(r.ions_max, (double)st.count);
            t[ns] = r.steps * info.dt;
            y[ns++] = st.secondary_electrons - last;
            last = st.secondary_electrons;
        }
        r.s[w] = last - start;
        if (verbose > 1) {
            printf("      window %d: %.0f released, %.0f steps, %.0f particles\n", w, r.s[w],
                   r.steps, r.ions_max);
            fflush(stdout);
        }
    }
    if (ok) {
        r.ok = 1;
        r.g = r.s[1] > 0.0 && r.s[2] > 0.0 ? log(r.s[2] / r.s[1]) : (r.s[2] > 0.0 ? 5.0 : -5.0);
        HemBreakdown bd;
        memset(&bd, 0, sizeof bd);
        hem_breakdown_analyse(t, y, ns, &bd);
        r.verdict = bd.verdict;
        hem_solver_emission(sv, s.n_shapes + 4, 1, &r.impacts, NULL);
        hem_solver_emission(sv, s.n_shapes + 4, 0, &r.back, &r.emitted);
        hem_solver_emission(sv, s.n_shapes + 5, 0, &r.anode, NULL);
        HemParticleStats fin;
        memset(&fin, 0, sizeof fin);
        if (hem_solver_particle_stats(sv, &fin) == 0) {
            r.ionisations = fin.ionisations;
        }
    }
    if (verbose) {
        printf("    pd %.3g Torr cm, %.1f V (E/N %.0f Td): windows %.0f %.0f %.0f, g %+.3f, "
               "verdict %d, %.0f steps, at most %.0f particles; cathode %.3g ions, %.3g "
               "electrons released, %.3g back\n",
               pd, volt, volt / d / gas_n() / TD, r.s[0], r.s[1], r.s[2], r.g, (int)r.verdict,
               r.steps, r.ions_max, r.impacts, r.emitted, r.back);
        fflush(stdout);
    }
    hem_solver_destroy(sv);
    hem_scene_free(&s);
    return r;
}

/* The breakdown voltage at pd: g(V) = ln(S3 / S2) changes sign there. A bracket from a starting
 * guess (steps of 10 %), then bisection by false position (the Illinois variant: the end that
 * stays twice in a row has its g halved), then the zero of the line through the last bracket. */
static double breakdown_voltage(HemBackend backend, double pd, double guess, int iters) {
    double lo = 0.0, hi = 0.0, glo = 0.0, ghi = 0.0;
    double v = guess;
    for (int k = 0; k < 8 && !(lo > 0.0 && hi > 0.0); ++k) {
        const Point p = run_point(backend, pd, v, 1);
        if (!p.ok) {
            return 0.0;
        }
        if (p.g > 0.0) {
            hi = v;
            ghi = p.g;
            v = lo > 0.0 ? v : v / 1.1;
        } else {
            lo = v;
            glo = p.g;
            v = hi > 0.0 ? v : v * 1.1;
        }
    }
    if (!(lo > 0.0 && hi > 0.0)) {
        return 0.0;
    }
    int side = 0;
    for (int k = 0; k < iters && hi - lo > 0.005 * lo; ++k) {
        const double m = lo + (-glo) * (hi - lo) / (ghi - glo);
        const Point p = run_point(backend, pd, m, 1);
        if (!p.ok) {
            return 0.0;
        }
        if (p.g == 0.0) {
            return m; /* on the zero (a run repeats exactly: the same point again changes nothing)
                       */
        }
        if (p.g > 0.0) {
            hi = m;
            ghi = p.g;
            glo = side == -1 ? 0.5 * glo : glo;
            side = -1;
        } else {
            lo = m;
            glo = p.g;
            ghi = side == 1 ? 0.5 * ghi : ghi;
            side = 1;
        }
    }
    return lo + (-glo) * (hi - lo) / (ghi - glo);
}

/* Townsend-Paschen: V_b = B pd / ln(A pd / ln(1 + 1/gamma)), A in 1/(Torr cm), B in V/(Torr cm) */
static double paschen(double a, double b, double pd) {
    const double den = log(a * pd / log(1.0 + 1.0 / GAMMA));
    return den > 0.0 ? b * pd / den : 0.0;
}

/* The Townsend criterion alpha(E/N) d = ln(1 + 1/gamma) with the swarms' alpha (log-log
 * between them, extended along the last two at either end): V_b at pd (Torr cm), by bisection. */
static double townsend_alpha(const double *ens, const double *al, int nen, double pd) {
    const double d = pd * 1e-2, n = gas_n(), want = log(1.0 + 1.0 / GAMMA);
    double lo = 50.0, hi = 5000.0;
    for (int it = 0; it < 100; ++it) {
        const double v = sqrt(lo * hi), en = v / d / n / TD;
        int k = 0;
        while (k + 2 < nen && ens[k + 1] < en) {
            ++k;
        }
        const double t = log(en / ens[k]) / log(ens[k + 1] / ens[k]);
        const double a = exp(log(al[k]) + t * log(al[k + 1] / al[k])) * n;
        if (a * d > want) {
            hi = v;
        } else {
            lo = v;
        }
    }
    return nen >= 2 ? sqrt(lo * hi) : 0.0;
}

/* The Townsend product of the gap as the code runs it, P = gamma f_e (M - 1), at pd and volt:
 * f_e, the share of the electrons leaving the cathode (seeds and secondaries) that do not come
 * back to it, from a run with the cathode's yield; M, the electrons reaching the anode per
 * electron that leaves it, from a run without (no feedback). P = 1 is Townsend's breakdown
 * criterion with the gap's own multiplication and escape instead of exp(alpha d) and 1. The
 * standard uncertainty of ln P from the counts: Furry statistics for M (an avalanche's size
 * varies as much as its mean: 1/N0 for N0 starting electrons), binomial for f_e, and for the
 * voltage the growth indicator's own scatter (each secondary's offspring has variance about 2
 * at breakdown, so ln(S3/S2) scatters by sqrt(2/S2 + 2/S3)). */
typedef struct Product {
    int ok;
    double M, fe, P, u; /* u: standard uncertainty of ln P */
    double feedback_g;  /* ln(S3/S2) of the run with the yield */
} Product;

static Product townsend_product(HemBackend backend, double pd, double volt) {
    Product q;
    memset(&q, 0, sizeof q);
    const double seeds = g_seeds * WEIGHT; /* real */
    const Point fb = run_point(backend, pd, volt, 1);
    const double saved = g_gamma;
    g_gamma = 0.0;
    const Point mu = run_point(backend, pd, volt, 1);
    g_gamma = saved;
    const double started = seeds - mu.back, left = fb.emitted + seeds;
    if (!fb.ok || !mu.ok || !(started > 0.0) || !(left > 0.0)) {
        return q;
    }
    q.M = mu.anode / started;
    q.fe = 1.0 - fb.back / left;
    q.P = GAMMA * q.fe * (q.M - 1.0);
    q.feedback_g = fb.g;
    const double n0 = started / WEIGHT, nl = left / WEIGHT;
    const double uf = sqrt(q.fe * (1.0 - q.fe) / nl) / q.fe;
    /* a window without electrons (a discharge dying out) leaves the voltage's term unbounded */
    q.u = fb.s[1] > 0.0 && fb.s[2] > 0.0 ? sqrt(1.0 / n0 + uf * uf + 2.0 / fb.s[1] + 2.0 / fb.s[2])
                                         : INFINITY;
    q.ok = q.M > 1.0 && q.fe > 0.0;
    printf(
        "    Townsend product at pd %.3g Torr cm, %.1f V: M %.4g, escape %.4f, gamma f_e (M - 1) "
        "= %.4f (u(ln P) %.3f)\n",
        pd, volt, q.M, q.fe, q.P, q.u);
    fflush(stdout);
    return q;
}

int main(int argc, char **argv) {
    HemBackend backend = HEM_BACKEND_CPU;
    int full = 0, alpha_only = 0;
    double point_pd = 0.0, point_v = 0.0, mult_pd = 0.0, mult_v = 0.0, prod_pd = 0.0, prod_v = 0.0,
           curve_pd = 0.0, curve_v = 0.0;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--gpu") == 0) {
            backend = HEM_BACKEND_GPU;
        } else if (strcmp(argv[i], "--full") == 0) {
            full = 1;
        } else if (strcmp(argv[i], "--seeds") == 0 && i + 1 < argc) {
            g_seeds = (int)strtol(argv[++i], NULL, 10);
            g_seeds = g_seeds < 10 ? 10 : g_seeds;
        } else if (strcmp(argv[i], "--multiplication") == 0 && i + 2 < argc) {
            mult_pd = strtod(argv[i + 1], NULL);
            mult_v = strtod(argv[i + 2], NULL);
            i += 2;
        } else if (strcmp(argv[i], "--curve") == 0 && i + 2 < argc) {
            curve_pd = strtod(argv[i + 1], NULL);
            curve_v = strtod(argv[i + 2], NULL);
            i += 2;
        } else if (strcmp(argv[i], "--product") == 0 && i + 2 < argc) {
            prod_pd = strtod(argv[i + 1], NULL);
            prod_v = strtod(argv[i + 2], NULL);
            i += 2;
        } else if (strcmp(argv[i], "--argon-ions") == 0) {
            g_ion_amu = 39.948;
        } else if (strcmp(argv[i], "--alpha") == 0) {
            alpha_only = 1;
        } else if (strcmp(argv[i], "--point") == 0 && i + 2 < argc) {
            point_pd = strtod(argv[i + 1], NULL);
            point_v = strtod(argv[i + 2], NULL);
            i += 2;
        }
    }
    const char *dev = backend == HEM_BACKEND_GPU ? "gpu" : "cpu";
    if (mult_pd > 0.0 && mult_v > 0.0) {
        /* steady-state Townsend multiplication without feedback: electrons that reach the anode
         * per seed electron that leaves the cathode, against exp(alpha d) of a swarm */
        g_gamma = 0.0;
        const double d = mult_pd * 1e-2, en = mult_v / d / gas_n() / TD;
        const Alpha a = run_alpha(backend, en, 2000);
        g_w_en[0] = en;
        g_w[0] = a.w;
        g_nw = 1;
        const Point p = run_point(backend, mult_pd, mult_v, 2);
        const double started = g_seeds * WEIGHT - p.back;
        printf("  multiplication at %.0f Td over %.3g m: anode %.4g, back %.4g, ionisations %.4g "
               "(real); M = %.4g per electron leaving the cathode; exp(alpha d) = %.4g with the "
               "swarm's alpha/N %.4g e-21 m^2\n",
               en, d, p.anode, p.back, p.ionisations * WEIGHT, p.anode / started,
               exp(a.alpha_n * gas_n() * d), a.alpha_n / 1e-21);
        return TEST_EXIT();
    }
    if (curve_pd > 0.0 && curve_v > 0.0) {
        /* one point of the curve, from a guess (the swarm there gives the drift) */
        const double en = curve_v / (curve_pd * 1e-2) / gas_n() / TD;
        const Alpha a = run_alpha(backend, en, 2000);
        g_w_en[0] = en;
        g_w[0] = a.w;
        g_nw = 1;
        const double vb = breakdown_voltage(backend, curve_pd, curve_v, 3);
        printf("  pd %.3g Torr cm: V_b %.1f V\n", curve_pd, vb);
        CHECK(vb > 0.0);
        return TEST_EXIT();
    }
    if (prod_pd > 0.0 && prod_v > 0.0) {
        /* the Townsend product of the gap at one point (the swarm there gives the drift) */
        const double en = prod_v / (prod_pd * 1e-2) / gas_n() / TD;
        const Alpha a = run_alpha(backend, en, 2000);
        g_w_en[0] = en;
        g_w[0] = a.w;
        g_nw = 1;
        const Product q = townsend_product(backend, prod_pd, prod_v);
        printf("  exp(alpha d) = %.4g with the swarm's alpha/N %.4g e-21 m^2; M / exp(alpha d) = "
               "%.3f\n",
               exp(a.alpha_n * gas_n() * prod_pd * 1e-2), a.alpha_n / 1e-21,
               q.M / exp(a.alpha_n * gas_n() * prod_pd * 1e-2));
        CHECK(q.ok);
        return TEST_EXIT();
    }
    if (point_pd > 0.0 && point_v > 0.0) {
        const Point p = run_point(backend, point_pd, point_v, 2);
        CHECK(p.ok);
        return TEST_EXIT();
    }

    /* the Townsend coefficient from swarms */
    static const double k_en_full[] = {100.0, 150.0, 200.0, 300.0, 450.0, 650.0, 1000.0};
    static const double k_en_nightly[] = {300.0};
    const double *ens = full ? k_en_full : k_en_nightly;
    const int nen = full ? 7 : 1;
    double al[7];
    printf("Townsend coefficient of argon, %s, N = %.3g m^-3 (1 Torr, 300 K)\n", dev, gas_n());
    printf("  E/N (Td)  W (m/s)    alpha/N (1e-21 m^2)  Kruithof  error\n");
    for (int k = 0; k < nen; ++k) {
        const Alpha a = run_alpha(backend, ens[k], full ? 4000 : 1000);
        CHECK(a.ok);
        al[k] = a.alpha_n;
        g_w_en[g_nw] = ens[k];
        g_w[g_nw++] = a.w;
        const double ref = loglog(k_kr_en, k_kr_a, NKR, ens[k]) * 1e-21;
        const double err = a.ok ? (a.alpha_n - ref) / ref : 0.0;
        printf("  %8.1f  %9.4g  %8.4f (%6.0f ionisations)  %8.4f  %+6.3f\n", ens[k], a.w,
               a.alpha_n / 1e-21, a.ionisations, ref / 1e-21, err);
        fflush(stdout);
        CHECK(fabs(err) < ALPHA_TOL);
    }
    if (alpha_only) {
        return TEST_EXIT();
    }

    if (!full) {
        /* the nightly run: at pd = 1 Torr cm the discharge must die out at TOL_MEAS below the
         * measured breakdown voltage and grow at TOL_MEAS above it (V_b within the band) */
        g_seeds = 200;
        const double meas = loglog(k_ls_pd, k_ls_v, NLS, 1.0);
        printf(
            "breakdown at pd 1 Torr cm, %s, gamma %.3g, %d seed electrons (measured V_b %.0f V)\n",
            dev, GAMMA, g_seeds, meas);
        const Point lo = run_point(backend, 1.0, (1.0 - TOL_MEAS) * meas, 1);
        const Point hi = run_point(backend, 1.0, (1.0 + TOL_MEAS) * meas, 1);
        CHECK(lo.ok && hi.ok);
        CHECK(lo.g < 0.0);
        CHECK(hi.g > 0.0);
        CHECK(lo.emitted > 0.0 && fabs(lo.emitted / lo.impacts - GAMMA) < 0.5 * GAMMA);
        /* the Townsend product of the gap itself gives the same verdicts: below 1 where the
         * discharge dies out, above 1 where it grows (where it dies out the last windows hold a
         * handful of electrons, too few to bound P by its counting uncertainty) */
        const Product plo = townsend_product(backend, 1.0, (1.0 - TOL_MEAS) * meas);
        const Product phi = townsend_product(backend, 1.0, (1.0 + TOL_MEAS) * meas);
        CHECK(plo.ok && phi.ok);
        CHECK(plo.P < 1.0);
        CHECK(phi.P > 1.0);
        return TEST_EXIT();
    }
    static const double k_pd_full[] = {0.6, 0.8, 1.1, 1.8, 3.0, 5.0};
    const double *pds = k_pd_full;
    const int npd = 6;
    double vb[6];
    int all = 1;
    printf("Paschen curve of argon, %s, gamma %.3g, %d seed electrons, ions of %.4g u\n", dev,
           GAMMA, g_seeds, g_ion_amu);
    for (int k = 0; k < npd; ++k) {
        const double guess = loglog(k_ls_pd, k_ls_v, NLS, pds[k]);
        vb[k] = breakdown_voltage(backend, pds[k], guess, 3);
        CHECK(vb[k] > 0.0);
        all &= vb[k] > 0.0;
        printf("  pd %.3g Torr cm: V_b %.1f V\n", pds[k], vb[k]);
        fflush(stdout);
    }
    /* (a) Townsend: A and B of alpha/p = A exp(-B p / E), a least-squares line of ln(alpha/p)
     * on p/E through the swarms whose E/N lies within the breakdown points' range (one swarm
     * beyond it on either side), and the Townsend criterion with the swarms' alpha itself
     * (log-log between them) */
    const double n_torr = gas_n() * 1e-6; /* per cm^3 at 1 Torr */
    double en_lo = 1e30, en_hi = 0.0;
    for (int k = 0; k < npd; ++k) {
        const double en = vb[k] / (pds[k] * 1e-2) / gas_n() / TD;
        en_lo = fmin(en_lo, en);
        en_hi = fmax(en_hi, en);
    }
    int k0 = 0, k1 = nen - 1;
    while (k0 + 1 < nen && ens[k0 + 1] <= en_lo) {
        ++k0;
    }
    while (k1 > 0 && ens[k1 - 1] >= en_hi) {
        --k1;
    }
    double fa = 0.0, fb = 0.0;
    {
        double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
        const int m = k1 - k0 + 1;
        for (int k = k0; k <= k1; ++k) {
            const double x = 1.0 / (ens[k] * TD * 1e4 * n_torr); /* p/E, (cm Torr)/V */
            const double yv = log(al[k] * 1e4 * n_torr);         /* alpha/p, 1/(cm Torr) */
            sx += x;
            sy += yv;
            sxx += x * x;
            sxy += x * yv;
        }
        if (m >= 2) {
            const double slope = (m * sxy - sx * sy) / (m * sxx - sx * sx);
            fb = -slope;
            fa = exp((sy - slope * sx) / m);
        }
        printf("  A = %.3f /(Torr cm), B = %.1f V/(Torr cm) from the swarms at %.0f to %.0f Td\n",
               fa, fb, ens[k0], ens[k1]);
    }
    printf(
        "  pd (Torr cm)  V_b (V)  Townsend A,B  Townsend alpha  measured   (relative to each)\n");
    for (int k = 0; k < npd && all; ++k) {
        const double meas = loglog(k_ls_pd, k_ls_v, NLS, pds[k]);
        const double tp = fa > 0.0 ? paschen(fa, fb, pds[k]) : 0.0;
        const double ta = townsend_alpha(ens, al, nen, pds[k]);
        printf("  %11.3g  %7.1f  %7.1f %+6.3f  %7.1f %+6.3f  %5.0f %+6.3f\n", pds[k], vb[k], tp,
               tp > 0.0 ? (vb[k] - tp) / tp : 0.0, ta, ta > 0.0 ? (vb[k] - ta) / ta : 0.0, meas,
               (vb[k] - meas) / meas);
        CHECK(fabs(vb[k] - meas) / meas < TOL_MEAS);
    }
    /* why V_b lies above the Townsend criterion with the swarms' alpha: at V_b the gap's own
     * multiplication falls short of exp(alpha d) (the electrons leave the cathode cold and
     * reach the swarm's energies only after falling through some of the gap, and nu_i / W is not
     * the steady-state spatial growth), and some leave the cathode only to come back to it. With
     * those two measured, Townsend's criterion holds at V_b within its uncertainty. */
    printf("  pd (Torr cm)  V_b (V)  exp(alpha d)  M      M / exp(alpha d)  escape  gamma f_e "
           "(M-1)\n");
    for (int k = 0; k < npd && all; ++k) {
        const double d = pds[k] * 1e-2, en = vb[k] / d / gas_n() / TD;
        int j = 0;
        while (j + 2 < nen && ens[j + 1] < en) {
            ++j;
        }
        const double t = log(en / ens[j]) / log(ens[j + 1] / ens[j]);
        const double ead = exp(exp(log(al[j]) + t * log(al[j + 1] / al[j])) * gas_n() * d);
        const Product q = townsend_product(backend, pds[k], vb[k]);
        printf("  %11.3g  %7.1f  %12.4g  %6.4g  %16.3f  %6.4f  %.4f +- %.3f (ln, k = 1)\n", pds[k],
               vb[k], ead, q.M, q.M / ead, q.fe, q.P, q.u);
        fflush(stdout);
        CHECK(q.ok && fabs(log(q.P)) <= K_COVER * q.u);
    }
    if (all) {
        /* FSV on a common grid: 41 values of pd, log-spaced over the simulated range, both
         * curves interpolated log-log */
        double cs[41], cr[41];
        for (int i = 0; i < 41; ++i) {
            const double pd = pds[0] * pow(pds[npd - 1] / pds[0], i / 40.0);
            cs[i] = loglog(pds, vb, npd, pd);
            cr[i] = loglog(k_ls_pd, k_ls_v, NLS, pd);
        }
        VvFsv f;
        CHECK(vv_fsv(cs, cr, 41, &f) == 0 && f.ok);
        printf("  FSV against Lisovskiy et al.: ADM %.3f (%s), FDM %.3f (%s), GDM %.3f (%s)\n",
               f.adm, vv_fsv_category_name(f.grade[0] - 1), f.fdm,
               vv_fsv_category_name(f.grade[1] - 1), f.gdm, vv_fsv_category_name(f.grade[2] - 1));
        /* "Good" or better (IEEE Std 1597.1 categories; REQ-PIC-007). A known limitation: with
         * the constant yield the curve is flatter than the measured one and FSV grades it Poor
         * (GDM 0.615), so this check fails until the cathode's yield follows E/N (PLAN.md 6.3b) */
        CHECK(f.gdm <= 0.4);
    }
    return TEST_EXIT();
}
