/*
 * Secondary electron emission at surfaces (particles.secondary_emission) through the public
 * solver API, shared by the CPU and GPU runs of tests/gpu/test_pic_backends.c. No field and no
 * gas: ions (or electrons) drift into metal and every impact releases electrons.
 *
 * - wall: ions of 4 keV (1 u) onto the PEC wall z_min, constant yield 0.3, Maxwellian electrons
 *   of 2 eV: released / impacts = 0.3; the count budget; the released electrons' mean energy 2 T
 *   and mean cosine 2/3 (the flux of a Maxwellian, cosine law); the discrete Gauss law node by
 *   node inside the domain.
 * - object: the same ions onto a metal box with the Ar+ fit for practical cathodes: released /
 *   impacts = the fit at 4 keV (tallied on the object).
 * - electron: electrons of 400 eV onto the box with Vaughan's yield peaking at 400 eV at 1.5.
 */
#ifndef HEM_TEST_PIC_SEE_CASES_H
#define HEM_TEST_PIC_SEE_CASES_H

#include "hem_test.h"

#include "hem/hem.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEE_CASE_STEPS 1500

typedef struct SeeCaseResult {
    int ok;
    double impacts, emitted; /* real particles at the surface tallied */
    double secondary;        /* macro-particles released (stats) */
    long count0, count, injected, removed, dropped;
    double mean_ev, mean_cos; /* the released electrons alive at the end */
    long electrons;
    double gauss_rel; /* max |eps0 div E - (rho - rho0)| over the largest |rho - rho0| */
    long dup_ids;     /* live particles that share an id with another (none) */
} SeeCaseResult;

static inline int see_case_id_cmp(const void *a, const void *b) {
    const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

/* Charge density at the nodes from particle positions (m) of one charge per macro-particle qw:
 * x and y periodic, z bounded. */
static inline void see_case_rho(const HemSolverInfo *in, const float *pos, const int *sp, long n,
                                const double *qw, double *rho) {
    const int N[3] = {in->nodes[0], in->nodes[1], in->nodes[2]};
    memset(rho, 0, (size_t)N[0] * N[1] * N[2] * sizeof(double));
    const double inv_v = 1.0 / (in->cell[0] * in->cell[1] * in->cell[2]);
    for (long p = 0; p < n; ++p) {
        long i0[3];
        double f[3];
        for (int a = 0; a < 3; ++a) {
            const double g = ((double)pos[3 * p + a] - in->origin[a]) / in->cell[a];
            const double fl = floor(g);
            i0[a] = (long)fl;
            f[a] = g - fl;
        }
        for (int c = 0; c < 8; ++c) {
            double w = qw[sp[p]] * inv_v;
            long q[3];
            int inside = 1;
            for (int a = 0; a < 3; ++a) {
                const int b = (c >> a) & 1;
                w *= b ? f[a] : 1.0 - f[a];
                q[a] = i0[a] + b;
                if (a < 2) {
                    const long m = N[a] - 1;
                    q[a] = (q[a] % m + m) % m;
                } else if (q[a] < 0 || q[a] >= N[a]) {
                    inside = 0;
                }
            }
            if (inside) {
                rho[q[0] + (size_t)N[0] * ((size_t)q[1] + (size_t)N[1] * (size_t)q[2])] += w;
            }
        }
    }
}

/* kind 0 wall, 1 object, 2 electron */
static inline SeeCaseResult see_case(HemBackend backend, int kind) {
    SeeCaseResult r;
    memset(&r, 0, sizeof r);
    const double w = 1e-3; /* no space charge to speak of */
    char txt[4096];
    const char *box = kind == 0 ? ""
                                : ",\"objects\":[{\"name\":\"target\",\"type\":\"box\","
                                  "\"material\":\"pec\",\"min\":[-1,-1,-1],"
                                  "\"max\":[1,1,0.0025]}]";
    const char *rule =
        kind == 0   ? "\"surface\":\"z_min\",\"species\":\"ion\",\"yield\":\"constant\","
                      "\"gamma\":0.3,\"energy\":\"maxwellian\",\"emit_ev\":2"
        : kind == 1 ? "\"surface\":\"target\",\"species\":\"ion\",\"yield\":\"argon_ion\","
                      "\"gamma\":1,\"energy\":\"chung_everhart\",\"emit_ev\":4.5"
                    : "\"surface\":\"target\",\"species\":\"fast\",\"yield\":\"electron\","
                      "\"yield_max\":1.5,\"energy_max_ev\":400,\"energy\":"
                      "\"maxwellian\",\"emit_ev\":2";
    /* the impacting species drifts towards -z at 4 keV (ions, 1 u) or 400 eV (electrons) */
    /* the plasma's lower face; the box's surface lies half way between nodes, where the GPU's
     * metal test (the metal fraction of the cell) and the CPU's exact shape test agree */
    const double z0 = kind == 0 ? 0.001 : 0.0027;
    const double v =
        kind == 2 ? sqrt(2.0 * 400.0 * HEM_QE / HEM_ME) : sqrt(2.0 * 4000.0 * HEM_QE / HEM_AMU);
    snprintf(
        txt, sizeof txt,
        "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":[0.008,0.008,0.04],"
        "\"cell\":0.001},"
        "\"time\":{\"steps\":%d},"
        "\"boundaries\":{\"x-\":\"periodic\",\"x+\":\"periodic\",\"y-\":\"periodic\","
        "\"y+\":\"periodic\",\"z-\":\"pec\",\"z+\":\"pec\"}%s,"
        "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":%g},"
        "{\"name\":\"ion\",\"preset\":\"ion\",\"mass_amu\":%.17g,\"charge_state\":1,"
        "\"weight\":%g},{\"name\":\"fast\",\"preset\":\"electron\",\"weight\":%g}],"
        "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"%s\",\"box\":{\"min\":[0,0,%g],"
        "\"max\":[0.008,0.008,%g]},\"density\":%g,\"temperature_ev\":0,"
        "\"drift\":[0,0,%.17g]}],"
        "\"particles\":{\"max\":200000,\"seed\":11,\"secondary_emission\":{\"enabled\":true,"
        "\"rules\":[{%s,\"electrons\":\"e\"}]}}}",
        SEE_CASE_STEPS, box, w, 1.0, w, w, kind == 2 ? "fast" : "ion", z0, z0 + 0.0015,
        6000.0 * w / (0.008 * 0.008 * 0.0015), -v, rule);
    HemScene s;
    char err[512] = "";
    if (hem_scene_parse_json(txt, &s, err, sizeof err) != 0) {
        fprintf(stderr, "emission case: %s\n", err);
        return r;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = backend;
    HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "emission case: %s\n", err);
        hem_scene_free(&s);
        return r;
    }
    HemSolverInfo in;
    hem_solver_get_info(sv, &in);
    const size_t nn = (size_t)in.nodes[0] * in.nodes[1] * in.nodes[2];
    const long cap = 200000;
    float *pos = (float *)malloc((size_t)cap * 3 * sizeof(float));
    float *mom = (float *)malloc((size_t)cap * 3 * sizeof(float));
    int *sp = (int *)malloc((size_t)cap * sizeof(int));
    double *rho0 = (double *)calloc(nn, sizeof(double)),
           *rho1 = (double *)calloc(nn, sizeof(double));
    float *E = (float *)malloc(3 * nn * sizeof(float));
    const double qw[3] = {-HEM_QE * w, HEM_QE * w, -HEM_QE * w};
    const double mass[3] = {HEM_ME, HEM_AMU, HEM_ME};
    HemParticleStats a, b;
    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    const int imp_sp = kind == 2 ? 2 : 1; /* the fast electrons, else the ions */
    const int surface = kind == 0 ? s.n_shapes + 4 : 0;
    if (pos && mom && sp && rho0 && rho1 && E && hem_solver_particle_stats(sv, &a) == 0) {
        const long n0 = hem_solver_read_particles(sv, pos, NULL, sp, cap);
        see_case_rho(&in, pos, sp, n0, qw, rho0);
        if (n0 >= 0 && hem_solver_step(sv, SEE_CASE_STEPS) >= 0 &&
            hem_solver_particle_stats(sv, &b) == 0 &&
            hem_solver_emission(sv, surface, imp_sp, &r.impacts, NULL) == 0 &&
            hem_solver_emission(sv, surface, 0, NULL, &r.emitted) == 0) {
            const long n1 = hem_solver_read_particles(sv, pos, mom, sp, cap);
            see_case_rho(&in, pos, sp, n1, qw, rho1);
            int ok = n1 >= 0;
            for (int c = 0; ok && c < 3; ++c) {
                ok = hem_solver_read_field(sv, (HemComponent)c, E + (size_t)c * nn, nn) == 0;
            }
            double sum_e = 0.0, sum_c = 0.0;
            for (long p = 0; ok && p < n1; ++p) {
                if (sp[p] != 0) {
                    continue;
                }
                const double ux = mom[3 * p], uy = mom[3 * p + 1], uz = mom[3 * p + 2];
                const double u2 = ux * ux + uy * uy + uz * uz;
                const double g = sqrt(1.0 + u2 / (HEM_C0 * HEM_C0));
                sum_e += (g - 1.0) * mass[0] * HEM_C0 * HEM_C0 / HEM_QE;
                sum_c += u2 > 0.0 ? fabs(uz) / sqrt(u2) : 0.0;
                ++r.electrons;
            }
            /* Gauss's law at the nodes inside (z from 1 to nz - 2 beside the wall; from node 4
             * above the box, whose surface at 2.5 cells leaves absorbed charge in the cut cell
             * where the particles no longer count it; x and y periodic) */
            const int nx = in.nodes[0], ny = in.nodes[1], nz = in.nodes[2];
            double worst = 0.0, scale = 0.0;
            for (int k = kind == 0 ? 1 : 4; ok && k + 1 < nz; ++k) {
                for (int j = 0; j + 1 < ny; ++j) {
                    for (int i = 0; i + 1 < nx; ++i) {
                        const int im = i ? i - 1 : nx - 2, jm = j ? j - 1 : ny - 2;
                        const size_t c = (size_t)i + (size_t)nx * ((size_t)j + (size_t)ny * k);
                        const size_t cx = (size_t)im + (size_t)nx * ((size_t)j + (size_t)ny * k);
                        const size_t cy = (size_t)i + (size_t)nx * ((size_t)jm + (size_t)ny * k);
                        const size_t cz =
                            (size_t)i + (size_t)nx * ((size_t)j + (size_t)ny * (k - 1));
                        const float *Ex = E, *Ey = E + nn, *Ez = E + 2 * nn;
                        const double div = ((double)Ex[c] - Ex[cx]) / in.cell[0] +
                                           ((double)Ey[c] - Ey[cy]) / in.cell[1] +
                                           ((double)Ez[c] - Ez[cz]) / in.cell[2];
                        const double drho = rho1[c] - rho0[c];
                        worst = fmax(worst, fabs(HEM_EPS0 * div - drho));
                        scale = fmax(scale, fabs(drho));
                    }
                }
            }
            /* every live particle's id is its own (the released electrons take theirs too) */
            uint32_t *ids = ok && n1 > 0 ? (uint32_t *)malloc((size_t)n1 * sizeof *ids) : NULL;
            if (ids && hem_solver_read_particle_ids(sv, ids, n1) == n1) {
                qsort(ids, (size_t)n1, sizeof *ids, see_case_id_cmp);
                for (long p = 1; p < n1; ++p) {
                    r.dup_ids += ids[p] == ids[p - 1];
                }
            } else if (n1 > 0) {
                ok = 0;
            }
            free(ids);
            if (ok) {
                r.ok = 1;
                r.gauss_rel = scale > 0.0 ? worst / scale : 1.0;
                r.mean_ev = r.electrons ? sum_e / (double)r.electrons : 0.0;
                r.mean_cos = r.electrons ? sum_c / (double)r.electrons : 0.0;
                r.secondary = b.secondary_electrons;
                r.count0 = a.count;
                r.count = b.count;
                r.injected = b.injected;
                r.removed = b.removed;
                r.dropped = b.dropped;
            }
        }
    }
    if (!r.ok) {
        fprintf(stderr, "emission case %d: %s\n", kind, hem_solver_error(sv));
    }
    free(pos);
    free(mom);
    free(sp);
    free(rho0);
    free(rho1);
    free(E);
    hem_solver_destroy(sv);
    hem_scene_free(&s);
    return r;
}

/* A binomial ratio k / n against p: within 5 standard deviations (plus one count). */
static inline int see_ratio_agrees(double k, double n, double p, double var1) {
    return n > 0.0 && fabs(k - p * n) <= 5.0 * sqrt(var1 * n) + 1.0;
}

#endif
