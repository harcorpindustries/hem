/*
 * The material point method of the particle module (method mpm, docs/physics/particles.md)
 * on the CPU, against exact and published references:
 *
 *   - the 3 x 3 singular value decomposition the plastic models use: F = U diag(s) V^T with
 *     U, V rotations
 *   - an elastic column on a fixed floor between slip walls (uniaxial strain) released under
 *     gravity: its centre of mass oscillates about the exact static sag rho g H^2 / (3 M) with
 *     the exact period 4 H / c of a fixed-free bar, c = sqrt(M / rho), M = lambda + 2 mu
 *   - plane granular column collapse (sand, Drucker-Prager) at aspect ratios a = 0.5 and 3,
 *     either side of the regime change (a about 1.8 to 2.3): run-out (L - L0) / L0 against 1.2 a
 *     and 1.9 a^(2/3), and final height against H0 (a < 1.15) and a^0.4 L0 (Lube et al. 2005)
 *   - mass conserved exactly: every particle keeps its volume to the bit, none is lost
 *   - snow (Stomakhin et al. 2013) dropped on the floor: it yields and stays finite
 *   - a checkpoint in the middle giving the run that never stopped, bit for bit (side arrays
 *     included)
 *   - the lattice source, the elastic step limit, refused configurations
 *
 * --full: the elastic column on the finer grid of the nightly run.
 */
#include "lagrangian_cases.h"

#include <cJSON.h>

static int g_full = 0;

/* ------------------------------------------------------------------ singular values */

static void test_svd(void) {
    double worst = 0.0, worst_orth = 0.0;
    int proper = 1, sorted = 1;
    for (uint32_t t = 0; t < 2000; ++t) {
        uint32_t r[4], q[4], z[4];
        pt_rand4(31, t, 0, r);
        pt_rand4(31, t, 1, q);
        pt_rand4(31, t, 2, z);
        const uint32_t w[12] = {r[0], r[1], r[2], r[3], q[0], q[1], q[2], q[3], z[0]};
        float F[9];
        for (int k = 0; k < 9; ++k) {
            /* near the identity (the deformations mpm sees), and some far from it */
            const float u = (float)(w[k] >> 8) / 16777216.0f - 0.5f;
            F[k] = (k % 4 == 0 ? 1.0f : 0.0f) + (t < 1000 ? 0.4f : 3.0f) * u;
        }
        float U[9], s[3], V[9], R[9];
        pt_svd3(F, U, s, V);
        for (int a = 0; a < 3; ++a) {
            for (int b = 0; b < 3; ++b) {
                R[3 * a + b] = U[3 * a] * s[0] * V[3 * b] + U[3 * a + 1] * s[1] * V[3 * b + 1] +
                               U[3 * a + 2] * s[2] * V[3 * b + 2];
                worst = fmax(worst, fabs((double)R[3 * a + b] - F[3 * a + b]));
                double uu = 0.0, vv = 0.0;
                for (int k = 0; k < 3; ++k) {
                    uu += (double)U[3 * k + a] * U[3 * k + b];
                    vv += (double)V[3 * k + a] * V[3 * k + b];
                }
                worst_orth = fmax(worst_orth, fmax(fabs(uu - (a == b)), fabs(vv - (a == b))));
            }
        }
        const double du = U[0] * (U[4] * U[8] - U[5] * U[7]) - U[1] * (U[3] * U[8] - U[5] * U[6]) +
                          U[2] * (U[3] * U[7] - U[4] * U[6]);
        const double dv = V[0] * (V[4] * V[8] - V[5] * V[7]) - V[1] * (V[3] * V[8] - V[5] * V[6]) +
                          V[2] * (V[3] * V[7] - V[4] * V[6]);
        proper &= fabs(du - 1.0) < 1e-5 && fabs(dv - 1.0) < 1e-5;
        sorted &= s[0] >= s[1] && s[1] >= fabsf(s[2]) * (1.0f - 1e-5f);
    }
    printf("  2000 matrices: |U diag(s) V^T - F| at most %.2e, |U^T U - I|, |V^T V - I| at most "
           "%.2e, rotations %s, sorted %s\n",
           worst, worst_orth, proper ? "yes" : "NO", sorted ? "yes" : "NO");
    CHECK(worst < 2e-5 * 4.0);
    CHECK(worst_orth < 1e-5);
    CHECK(proper);
    CHECK(sorted);
}

/* ------------------------------------------------------------------ elastic column */

typedef struct {
    double period, sag, period_exact, sag_exact, dt, dt_wave;
} ColumnResult;

/* The column of `cells` cells per metre on `device`: its period and mean sag. */
static int elastic_column(const char *device, int cells, ColumnResult *out, double **trace,
                          int *ntrace) {
    static char json[8192];
    pt_elastic_column_scene(json, sizeof json, device, cells);
    HemWorld *w = pt_must_build(json);
    if (!w) {
        return -1;
    }
    void *st = pt_state(w);
    PtReport r;
    memset(&r, 0, sizeof r);
    if (pt_module_report(st, &r) != 0) {
        hem_world_destroy(w);
        return -1;
    }
    double mu, la;
    pt_lame(PT_COL_E, PT_COL_NU, &mu, &la);
    const double M = la + 2.0 * mu, c = sqrt(M / PT_COL_RHO), H = 1.0, g = 9.80665;
    out->period_exact = 4.0 * H / c;
    out->sag_exact = PT_COL_RHO * g * H * H / (3.0 * M);
    out->dt = r.dt;
    out->dt_wave = r.dt_wave;
    const int steps = (int)ceil(1.1 * out->period_exact / r.dt);
    double *d = (double *)calloc((size_t)steps + 1, sizeof(double));
    if (!d) {
        hem_world_destroy(w);
        return -1;
    }
    const double z0 = pt_mean_z(st);
    for (int k = 1; k <= steps; ++k) {
        if (hem_world_step(w, r.dt) != 0) {
            printf("  step failed: %s\n", hem_world_error(w));
            free(d);
            hem_world_destroy(w);
            return -1;
        }
        d[k] = z0 - pt_mean_z(st);
    }
    /* the sag oscillates between 0 and twice the static sag: its mean over a period is the
     * static sag, and it crosses the mean at T / 4 (up) and 3 T / 4 (down) */
    const int nT = (int)floor(out->period_exact / r.dt);
    double mean = 0.0;
    for (int k = 0; k < nT; ++k) {
        mean += 0.5 * (d[k] + d[k + 1]);
    }
    mean /= nT;
    double up = -1.0, down = -1.0;
    for (int k = 0; k < steps; ++k) {
        const double a = d[k] - mean, b = d[k + 1] - mean;
        const double t = (k + a / (a - b)) * r.dt;
        if (up < 0.0 && a < 0.0 && b >= 0.0) {
            up = t;
        } else if (up >= 0.0 && down < 0.0 && a > 0.0 && b <= 0.0) {
            down = t;
        }
    }
    out->period = up >= 0.0 && down >= 0.0 ? 2.0 * (down - up) : NAN;
    out->sag = mean;
    if (trace) {
        *trace = d;
        *ntrace = steps + 1;
    } else {
        free(d);
    }
    hem_world_destroy(w);
    return 0;
}

static void test_elastic_column(void) {
    const int cells = g_full ? 64 : 32;
    ColumnResult r;
    memset(&r, 0, sizeof r);
    CHECK(elastic_column("cpu", cells, &r, NULL, NULL) == 0);
    const double ep = (r.period - r.period_exact) / r.period_exact;
    const double es = (r.sag - r.sag_exact) / r.sag_exact;
    printf("  elastic column, %d cells high, step %.3e s (elastic limit %.3e s): period %.6e s "
           "(exact %.6e s, %+.2f %%), mean sag of the centre of mass %.6e m (exact %.6e m, "
           "%+.2f %%)\n",
           cells, r.dt, r.dt_wave, r.period, r.period_exact, 100.0 * ep, r.sag, r.sag_exact,
           100.0 * es);
    /* tolerances: period within 1 %, sag within 3 % (the stencil smears the fixed end over
     * half a cell, which shifts H by up to h / 2: 1.6 % in H, 3 % in H^2 on 32 cells) */
    CHECK(r.dt <= r.dt_wave * (1.0 + 1e-12));
    CHECK(fabs(ep) < 0.01);
    CHECK(fabs(es) < 0.03);
}

/* ------------------------------------------------------------------ column collapse */

typedef struct {
    double run_out, height, ke_end, pe0;
    long held0, held;
    int mass_bits;   /* every particle's volume unchanged to the bit */
    double mass_rel; /* relative change of the summed mass */
    double plastic_max;
} CollapseResult;

/* Lube et al. 2005, plane collapses: (L - L0) / L0 and H / L0 against a. */
static double lube_run_out(double a) {
    return a < 1.8 ? 1.2 * a : 1.9 * pow(a, 2.0 / 3.0);
}

static double lube_height(double a) {
    return a < 1.15 ? a : pow(a, 0.4);
}

static double sum_mass(void *st, double *v0_by_id, uint32_t nid, int *bits) {
    const PtStore *s = pt_module_store(st);
    const size_t cap = (size_t)s->cap;
    double m = 0.0;
    for (long i = 0; i < s->n; ++i) {
        const float v0 = s->aux[(size_t)PT_AUX_V0 * cap + (size_t)i];
        const uint32_t id = s->id[i];
        if (id < nid) {
            if (v0_by_id[id] < 0.0) {
                v0_by_id[id] = v0;
            } else {
                *bits &= (float)v0_by_id[id] == v0;
            }
        }
        m += 1600.0 * (double)v0;
    }
    return m;
}

static int collapse(const char *device, double a, int res, double t_end, CollapseResult *o) {
    memset(o, 0, sizeof *o);
    static char json[8192];
    const double L0 = PT_SAND_L0;
    pt_collapse_scene(json, sizeof json, device, a, res, L0 * (1.0 + lube_run_out(a)));
    HemWorld *w = pt_must_build(json);
    if (!w) {
        return -1;
    }
    void *st = pt_state(w);
    PtReport r0, r1;
    memset(&r0, 0, sizeof r0);
    memset(&r1, 0, sizeof r1);
    CHECK(pt_module_report(st, &r0) == 0);
    o->held0 = r0.held;
    const uint32_t nid = (uint32_t)r0.held;
    double *v0 = (double *)malloc((size_t)(nid ? nid : 1u) * sizeof(double));
    for (uint32_t k = 0; v0 && k < nid; ++k) {
        v0[k] = -1.0;
    }
    o->mass_bits = 1;
    const double m0 = v0 ? sum_mass(st, v0, nid, &o->mass_bits) : 0.0;
    o->pe0 = r0.potential;
    const int rc = pt_run(w, t_end, 0.05);
    CHECK(rc == 0 && pt_module_report(st, &r1) == 0);
    const double m1 = v0 ? sum_mass(st, v0, nid, &o->mass_bits) : 0.0;
    o->mass_rel = m0 > 0.0 ? fabs(m1 - m0) / m0 : 1.0;
    o->held = r1.held;
    o->ke_end = r1.kinetic;
    o->plastic_max = r1.plastic_max;
    const PtStore *s = pt_module_store(st);
    const double h = L0 / res, half = 0.25 * h, x0 = 1.5 * h, z0 = 1.5 * h;
    double xmax = 0.0, zmax = 0.0;
    for (long i = 0; s && i < s->n; ++i) {
        xmax = fmax(xmax, (double)s->x[(size_t)i]);
        zmax = fmax(zmax, (double)s->x[2 * (size_t)s->cap + (size_t)i]);
    }
    /* the material reaches half a particle spacing beyond its outermost particles */
    o->run_out = xmax + half - x0;
    o->height = zmax + half - z0;
    free(v0);
    hem_world_destroy(w);
    return rc;
}

static void test_column_collapse(void) {
    /* cells across the column: the squat one needs more (its slope is a few cells long); the
     * run-out of a rate-independent Drucker-Prager continuum depends on the grid, so the case
     * is defined on these grids (docs/physics/particles.md has the grid study) */
    const double as[2] = {0.5, 3.0};
    const int rs[2] = {32, 8};
    for (int k = 0; k < 2; ++k) {
        const double a = as[k], L0 = PT_SAND_L0, H0 = a * L0;
        const double t_end = 0.3 + 4.0 * sqrt(2.0 * H0 / 9.80665);
        CollapseResult r;
        const int res = rs[k];
        CHECK(collapse("cpu", a, res, t_end, &r) == 0);
        const double ro = (r.run_out - L0) / L0, ro_ref = lube_run_out(a);
        const double hf = r.height / L0, hf_ref = lube_height(a);
        printf("  column a = %.1f (%d cells across, %ld points) after %.2f s: run-out (L - L0) / "
               "L0 = %.3f (Lube et al. 2005: %.3f, %+.1f %%), final height H / L0 = %.3f "
               "(%.3f, %+.1f %%); kinetic energy left %.2e of the potential drop scale %.2e J; "
               "plastic strain up to %.3f; mass change %.1e, volumes kept to the bit: %s\n",
               a, res, r.held, t_end, ro, ro_ref, 100.0 * (ro - ro_ref) / ro_ref, hf, hf_ref,
               100.0 * (hf - hf_ref) / hf_ref, r.ke_end, fabs(r.pe0), r.plastic_max, r.mass_rel,
               r.mass_bits ? "yes" : "NO");
        /* tolerance: within 25 % of the scaling laws, the scatter of the measurements they fit
         * (Lube et al. 2005, figures 6 and 9) */
        CHECK(fabs(ro - ro_ref) <= 0.25 * ro_ref);
        CHECK(fabs(hf - hf_ref) <= 0.25 * hf_ref);
        /* at rest, every particle kept, mass exact */
        CHECK(r.held == r.held0);
        CHECK(r.mass_bits);
        CHECK(r.mass_rel < 1e-12);
        CHECK(r.plastic_max > 0.0);
    }
}

/* ------------------------------------------------------------------ snow */

static void test_snow(void) {
    static char json[8192];
    const double h = 0.05;
    char phys[2048];
    snprintf(phys, sizeof phys,
             "\"device\":\"cpu\",\"gravity\":\"standard\",\"max_particles\":4096,"
             "\"species\":[{\"name\":\"snow\",\"method\":\"mpm\",\"model\":\"snow\","
             "\"density\":400,\"youngs_modulus\":1.4e5,\"poisson_ratio\":0.2}],"
             "\"sources\":[{\"species\":\"snow\",\"fill\":\"lattice\",\"spacing\":0.025,"
             "\"min\":[0.2,0.2,0.3],\"max\":[0.4,0.4,0.5],\"velocity\":[0,0,-3]}],"
             "\"boundaries\":[{\"where\":\"all\",\"mpm_wall\":\"separate\",\"friction\":0.3}]");
    pt_mpm_scene(json, sizeof json, h, 12, 12, 12, phys);
    HemWorld *w = pt_must_build(json);
    if (!w) {
        return;
    }
    void *st = pt_state(w);
    PtReport r0, r1;
    memset(&r0, 0, sizeof r0);
    memset(&r1, 0, sizeof r1);
    CHECK(pt_module_report(st, &r0) == 0);
    CHECK(pt_run(w, 0.4, 0.05) == 0);
    CHECK(pt_module_report(st, &r1) == 0);
    printf("  snow block (%ld points, step %.2e s) dropped at 3 m/s: plastic strain |ln Jp| up "
           "to %.3f (mean %.3f), J %.3f to %.3f, stress up to %.3g Pa\n",
           r1.held, r1.dt, r1.plastic_max, r1.plastic_mean, r1.J_min, r1.J_max, r1.mises_max);
    CHECK(r0.held == 512 && r1.held == r0.held);
    CHECK(r1.plastic_max > 0.0 && isfinite(r1.plastic_max));
    CHECK(r1.J_min > 0.0 && isfinite(r1.mises_max));
    CHECK(fabs(r1.mass - r0.mass) <= 1e-5 * r0.mass);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ checkpoints */

static int same_mpm_store(void *a, void *b) {
    const PtStore *s = pt_module_store(a), *t = pt_module_store(b);
    if (!s || !t || s->n != t->n || s->naux != t->naux) {
        return 0;
    }
    const size_t n = (size_t)s->n, cs = (size_t)s->cap, ct = (size_t)t->cap;
    int same = 1;
    for (int c = 0; c < 3; ++c) {
        same &= memcmp(s->x + c * cs, t->x + c * ct, n * 4) == 0;
        same &= memcmp(s->v + c * cs, t->v + c * ct, n * 4) == 0;
    }
    for (int k = 0; k < s->naux; ++k) {
        same &= memcmp(s->aux + k * cs, t->aux + k * ct, n * 4) == 0;
    }
    return same && memcmp(s->id, t->id, n * 4) == 0;
}

static void test_checkpoint(void) {
    static char json[8192];
    pt_collapse_scene(json, sizeof json, "cpu", 2.0, 4, 0.5);
    HemWorld *a = pt_must_build(json), *b = pt_must_build(json), *c = pt_must_build(json);
    if (a && b && c) {
        CHECK(pt_run(a, 0.3, 0.05) == 0);
        CHECK(pt_run(b, 0.15, 0.05) == 0);
        void *data = NULL;
        size_t size = 0;
        CHECK(hem_world_save_memory(b, &data, &size) == 0);
        CHECK(data && hem_world_load_memory(c, data, size) == 0);
        hem_world_free(data);
        CHECK(pt_run(c, 0.3, 0.05) == 0);
        const int same = same_mpm_store(pt_state(a), pt_state(c));
        printf("  sand restarted at 0.15 s %s the run that never stopped at 0.3 s (F, C, V0 "
               "and plastic state included)\n",
               same ? "equals" : "DIFFERS from");
        CHECK(same);
    }
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

/* ------------------------------------------------------------------ lattice, limits, refusals */

static void test_lattice_and_limits(void) {
    static char json[8192];
    pt_elastic_column_scene(json, sizeof json, "cpu", 16);
    HemWorld *w = pt_must_build(json);
    if (!w) {
        return;
    }
    void *st = pt_state(w);
    PtReport r;
    memset(&r, 0, sizeof r);
    CHECK(pt_module_report(st, &r) == 0);
    /* 4 x 4 x 32 sites, each of volume (h / 2)^3 */
    const PtStore *s = pt_module_store(st);
    const double h = 1.0 / 16, v0 = s ? s->aux[(size_t)PT_AUX_V0 * (size_t)s->cap] : 0.0;
    double mu, la;
    pt_lame(PT_COL_E, PT_COL_NU, &mu, &la);
    const double c = sqrt((la + 2.0 * mu) / PT_COL_RHO);
    printf("  lattice: %ld points of %.4e m^3 (exact %.4e); step %.4e s = 0.3 h / c (%.4e s)\n",
           r.held, v0, pow(0.5 * h, 3.0), r.dt, 0.3 * h / c);
    CHECK(r.held == 4 * 4 * 32);
    CHECK(fabs(v0 - pow(0.5 * h, 3.0)) < 1e-6 * v0);
    CHECK(fabs(r.dt - 0.3 * h / c) < 1e-9 * r.dt);
    CHECK(fabs(r.mass - PT_COL_RHO * 2.0 * h * 2.0 * h) < 1e-5 * r.mass);
    hem_world_destroy(w);
}

static void refused(const char *phys, int cells, const char *why) {
    static char json[8192];
    char err[1024] = "";
    pt_mpm_scene(json, sizeof json, 0.1, cells, cells, cells, phys);
    HemWorld *w = pt_build(json, err, sizeof err);
    CHECK(w == NULL);
    CHECK(strstr(err, why) != NULL);
    if (!strstr(err, why)) {
        printf("  expected '%s' in: %s\n", why, err);
    }
    hem_world_destroy(w);
}

static void test_refusals(void) {
    static const char *sp = "\"species\":[{\"name\":\"m\",\"method\":\"mpm\"}],";
    char p[1024];
    snprintf(p, sizeof p,
             "%s\"sources\":[{\"species\":\"m\",\"min\":0.3,\"max\":0.5,\"count\":10}],"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"periodic\"},{\"where\":\"xmax\","
             "\"type\":\"periodic\"}]",
             sp);
    refused(p, 8, "not periodic");
    snprintf(p, sizeof p,
             "%s\"sources\":[{\"species\":\"m\",\"min\":0.3,\"max\":0.5,\"fill\":\"lattice\"}]",
             sp);
    refused(p, 8, "spacing above 0");
    snprintf(p, sizeof p,
             "%s\"sources\":[{\"species\":\"m\",\"min\":0.3,\"max\":0.5,\"fill\":\"lattice\","
             "\"spacing\":0.05,\"rate\":10}]",
             sp);
    refused(p, 8, "leave rate out");
    snprintf(p, sizeof p,
             "%s\"sources\":[{\"species\":\"m\",\"min\":0.1,\"max\":0.2,\"count\":10}]", sp);
    refused(p, 4, "at least 5 cells");
    snprintf(p, sizeof p,
             "\"species\":[{\"name\":\"m\",\"method\":\"mpm\",\"poisson_ratio\":0.5}]");
    refused(p, 8, "poisson_ratio");
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        g_full |= strcmp(argv[i], "--full") == 0;
    }
    RUN_TEST(test_svd);
    RUN_TEST(test_lattice_and_limits);
    RUN_TEST(test_elastic_column);
    RUN_TEST(test_column_collapse);
    RUN_TEST(test_snow);
    RUN_TEST(test_checkpoint);
    RUN_TEST(test_refusals);
    return TEST_EXIT();
}
