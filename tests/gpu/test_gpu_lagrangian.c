/*
 * Particles on the GPU against the CPU reference (tests/lagrangian_cases.h has the scenes):
 *
 *   - the radix sort and the cell ranges of the same keys: the same permutation, bit for bit
 *   - Philox words of the GPU equal the CPU's, bit for bit
 *   - a busy box (gravity, reflecting, periodic and absorbing faces, a fed tracer stream, a
 *     full store): the same counts injected, held, removed and dropped on both devices, every
 *     particle's position and velocity to single precision (REQ-PIC-002 for the particle
 *     store: the backends give the same totals)
 *   - the projectile on the GPU against the exact parabola
 *   - repeated GPU runs, and a GPU checkpoint in the middle, bit for bit
 *   - droplets: Stokes settling on the GPU against the exact solution; Schiller-Naumann
 *     settling on the GPU against the CPU; two-way coupling with the fluid on the GPU
 *     conserving momentum, against the same run on the CPU
 *   - mass-loaded relaxation and settling on the GPU against the exact two-phase solution
 *   - the material point method: an elastic column (the centre of mass over a period of its
 *     oscillation) and a sand column collapse on the GPU against the CPU (the same particles
 *     kept, the same mass to the bit, positions and run-out to stated bounds); a GPU restart
 *     of sand bit for bit with its side arrays
 *   - SPH: the dam break on both devices, the same counts and mass, every particle's position,
 *     density and pressure close to the CPU's, the surge front alike, and a GPU restart of it
 *     bit for bit
 *   - grains (dem): normal impacts on the GPU against the Hertz contact time and the
 *     restitution; a poured cluster against the CPU grain by grain; the energy budget of
 *     impacts with friction and rolling resistance; a GPU restart bit for bit
 */
#include "dem_cases.h"

#include "numerics/philox.h"

static PtGpu *small_gpu(long cap, uint32_t n) {
    PtStep st;
    memset(&st, 0, sizeof st);
    for (int a = 0; a < 3; ++a) {
        st.n[a] = n;
        st.h[a] = 1.0f;
        st.L[a] = (float)n;
    }
    char err[256] = "";
    PtGpu *g = pt_gpu_create(cap, &st, err, sizeof err);
    if (!g) {
        printf("  no GPU particle context: %s\n", err);
    }
    return g;
}

static void test_sort_gpu(void) {
    const uint32_t n = 70000, nside = 12, nkeys = nside * nside * nside + 2;
    PtGpu *g = small_gpu(n, nside);
    CHECK(g != NULL);
    if (!g) {
        return;
    }
    uint32_t *k = (uint32_t *)malloc(n * 4), *v = (uint32_t *)malloc(n * 4);
    uint32_t *k2 = (uint32_t *)malloc(n * 4), *v2 = (uint32_t *)malloc(n * 4);
    uint32_t *gk = (uint32_t *)malloc(n * 4), *gv = (uint32_t *)malloc(n * 4);
    uint32_t *cs = (uint32_t *)malloc((nkeys + 1) * 4), *gs = (uint32_t *)malloc((nkeys + 1) * 4);
    if (!k || !v || !k2 || !v2 || !gk || !gv || !cs || !gs) {
        CHECK(0);
        return;
    }
    uint32_t r[4];
    for (uint32_t i = 0; i < n; ++i) {
        pt_rand4(99, i, 3, r);
        k[i] = r[1] % nkeys;
        v[i] = i;
    }
    CHECK(pt_gpu_sort_test(g, k, n, nkeys, gk, gv, gs) == 0);
    pt_radix_sort(k, v, k2, v2, n, pt_key_bits(nkeys - 1));
    pt_cell_ranges(k, n, nkeys, cs);
    const int same = memcmp(k, gk, n * 4) == 0 && memcmp(v, gv, n * 4) == 0 &&
                     memcmp(cs, gs, (nkeys + 1) * 4) == 0;
    printf("  GPU sort of %u keys (%d bits) and %u ranges: %s the CPU's\n", n,
           pt_key_bits(nkeys - 1), nkeys, same ? "bit for bit" : "DIFFERENT from");
    CHECK(same);
    /* Philox */
    const uint32_t m = 4096;
    uint32_t *gw = (uint32_t *)malloc(4 * m * 4);
    CHECK(gw && pt_gpu_rand_test(g, 0x0123456789abcdefull, 1u, m, gw) == 0);
    int rsame = gw != NULL;
    for (uint32_t i = 0; gw && i < m; ++i) {
        pt_rand4(0x0123456789abcdefull, i, 1u, r);
        rsame &= memcmp(r, gw + 4 * i, 16) == 0;
    }
    CHECK(rsame);
    free(gw);
    free(k);
    free(v);
    free(k2);
    free(v2);
    free(gk);
    free(gv);
    free(cs);
    free(gs);
    pt_gpu_destroy(g);
}

static void test_busy_cpu_gpu(void) {
    static char json[8192];
    pt_busy_scene(json, sizeof json, "cpu", 6000, 3);
    HemWorld *c = pt_must_build(json);
    pt_busy_scene(json, sizeof json, "gpu", 6000, 3);
    HemWorld *g = pt_must_build(json);
    if (!c || !g) {
        hem_world_destroy(c);
        hem_world_destroy(g);
        return;
    }
    CHECK(pt_run(c, 0.4, 0.05) == 0);
    CHECK(pt_run(g, 0.4, 0.05) == 0);
    PtReport rc, rg;
    CHECK(pt_module_report(pt_state(c), &rc) == 0);
    CHECK(pt_module_report(pt_state(g), &rg) == 0 && rg.on_gpu);
    printf("  busy box, CPU / GPU: injected %ld / %ld, held %ld / %ld, removed %ld / %ld, dropped "
           "%ld / %ld; kinetic energy %.6e / %.6e J\n",
           rc.injected, rg.injected, rc.held, rg.held, rc.removed, rg.removed, rc.dropped,
           rg.dropped, rc.kinetic, rg.kinetic);
    CHECK(rc.injected == rg.injected && rc.held == rg.held && rc.removed == rg.removed &&
          rc.dropped == rg.dropped);
    for (int k = 0; k < 2; ++k) {
        CHECK(rc.held_species[k] == rg.held_species[k]);
    }
    CHECK(fabs(rc.kinetic - rg.kinetic) < 1e-4 * rc.kinetic);
    CHECK(fabs(rc.mass - rg.mass) < 1e-5 * rc.mass);
    double *xc = NULL, *vc = NULL, *xg = NULL, *vg = NULL;
    uint32_t *ic = NULL, *ig = NULL;
    const long nc = pt_by_id(pt_state(c), &xc, &vc, &ic);
    const long ng = pt_by_id(pt_state(g), &xg, &vg, &ig);
    CHECK(nc == ng && nc > 0);
    double dx = 0.0, dv = 0.0;
    int ids = nc == ng;
    for (long i = 0; ids && i < nc; ++i) {
        ids &= ic[i] == ig[i];
        for (int a = 0; a < 3; ++a) {
            dx = fmax(dx, fabs(xc[3 * i + a] - xg[3 * i + a]));
            dv = fmax(dv, fabs(vc[3 * i + a] - vg[3 * i + a]));
        }
    }
    printf("  largest difference over %ld particles: position %.2e m, velocity %.2e m/s\n", nc, dx,
           dv);
    CHECK(ids);
    CHECK(dx < 1e-3 && dv < 1e-3);
    free(xc);
    free(vc);
    free(ic);
    free(xg);
    free(vg);
    free(ig);
    hem_world_destroy(c);
    hem_world_destroy(g);
}

static void test_projectile_gpu(void) {
    static char json[4096];
    pt_projectile_scene(json, sizeof json, "gpu");
    HemWorld *w = pt_must_build(json);
    if (!w) {
        return;
    }
    CHECK(pt_run(w, 1.0, 0.01) == 0);
    const PtStore *s = pt_module_store(pt_state(w));
    const double g = 9.80665, ex[3] = {4.0, 5.0, 9.0 - 0.5 * g};
    double err = 0.0;
    for (int c = 0; s && s->n == 1 && c < 3; ++c) {
        err = fmax(err, fabs((double)s->x[(size_t)c * (size_t)s->cap] - ex[c]));
    }
    printf("  projectile on the GPU after 1 s: position error %.3e m\n", err);
    CHECK(s && s->n == 1 && err < 1e-4);
    hem_world_destroy(w);
}

static int same_gpu_store(void *a, void *b) {
    const PtStore *s = pt_module_store(a), *t = pt_module_store(b);
    if (!s || !t || s->n != t->n) {
        return 0;
    }
    const size_t n = (size_t)s->n, cs = (size_t)s->cap;
    int same = 1;
    for (int c = 0; c < 3; ++c) {
        same &= memcmp(s->x + c * cs, t->x + c * cs, n * 4) == 0;
        same &= memcmp(s->v + c * cs, t->v + c * cs, n * 4) == 0;
    }
    return same && memcmp(s->id, t->id, n * 4) == 0;
}

static void test_checkpoint_gpu(void) {
    static char json[8192];
    pt_busy_scene(json, sizeof json, "gpu", 100000, 5);
    HemWorld *a = pt_must_build(json), *b = pt_must_build(json), *c = pt_must_build(json);
    if (a && b && c) {
        CHECK(pt_run(a, 0.3, 0.05) == 0 && pt_run(c, 0.3, 0.05) == 0);
        CHECK(same_gpu_store(pt_state(a), pt_state(c)));
        CHECK(pt_run(b, 0.15, 0.05) == 0);
        void *data = NULL;
        size_t size = 0;
        HemWorld *d = pt_must_build(json);
        CHECK(hem_world_save_memory(b, &data, &size) == 0);
        CHECK(d && data && hem_world_load_memory(d, data, size) == 0);
        hem_world_free(data);
        CHECK(d && pt_run(d, 0.3, 0.05) == 0);
        CHECK(d && same_gpu_store(pt_state(a), pt_state(d)));
        printf("  GPU: repeated runs and a restart at 0.15 s give the same store bit for bit\n");
        hem_world_destroy(d);
    }
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

static void test_droplets_gpu(void) {
    static char json[4096];
    /* Stokes: exact whatever the step */
    const double rp = 1000.0, d = 5e-5, rf = 1.2041, mu = 1.8205e-5, g = 9.80665;
    pt_settle_scene(json, sizeof json, "gpu", "stokes", rp, d, 2e-3);
    HemWorld *w = pt_must_build(json);
    if (!w) {
        return;
    }
    const double tau = rp * d * d / (18.0 * mu), vt = tau * g * (1.0 - rf / rp);
    double ev = 0.0;
    for (int k = 1; k <= 5; ++k) {
        CHECK(pt_run(w, 0.02 * k, 0.02) == 0);
        const PtStore *s = pt_module_store(pt_state(w));
        CHECK(s && s->n == 1);
        if (s && s->n == 1) {
            ev = fmax(ev, fabs(s->v[2 * (size_t)s->cap] + vt * (1.0 - exp(-0.02 * k / tau))));
        }
    }
    printf("  Stokes settling on the GPU (dt / tau %.2f): largest velocity error %.2e m/s (%.1e "
           "of v_t)\n",
           2e-3 / tau, ev, ev / vt);
    CHECK(ev < 1e-5 * vt);
    hem_world_destroy(w);
    /* Schiller-Naumann at Re about 40: GPU against CPU over the transient */
    double v[2] = {0.0, 0.0};
    static const char *const dev[2] = {"cpu", "gpu"};
    for (int k = 0; k < 2; ++k) {
        pt_settle_scene(json, sizeof json, dev[k], "schiller_naumann", rp, 4e-4, 1e-3);
        HemWorld *x = pt_must_build(json);
        if (!x) {
            return;
        }
        CHECK(pt_run(x, 0.2, 0.05) == 0);
        const PtStore *s = pt_module_store(pt_state(x));
        v[k] = s && s->n == 1 ? s->v[2 * (size_t)s->cap] : 0.0;
        hem_world_destroy(x);
    }
    printf("  Schiller-Naumann settling at 0.2 s: CPU %.7f, GPU %.7f m/s (relative %.1e)\n", v[0],
           v[1], fabs(v[1] - v[0]) / fabs(v[0]));
    CHECK(v[0] != 0.0 && fabs(v[1] - v[0]) < 1e-5 * fabs(v[0]));
}

static void test_two_way_gpu(void) {
    static char json[8192];
    double p[2][4];
    static const char *const dev[2] = {"cpu", "gpu"};
    for (int k = 0; k < 2; ++k) {
        pt_two_way_scene(json, sizeof json, dev[k], "lbm");
        HemWorld *w = pt_must_build(json);
        if (!w) {
            return;
        }
        PtReport r0, r1;
        FlReport f1;
        CHECK(pt_module_report(pt_state(w), &r0) == 0);
        CHECK(pt_run(w, 0.1, 0.01) == 0);
        CHECK(pt_module_report(pt_state(w), &r1) == 0);
        CHECK(fl_module_report(pt_fluid_state(w), &f1) == 0);
        CHECK(r1.on_gpu == (k == 1) && f1.on_gpu == (k == 1));
        p[k][0] = r0.momentum[0];
        p[k][1] = r1.momentum[0];
        p[k][2] = f1.momentum[0];
        p[k][3] = r1.carrier_force[0] * 0.01;
        hem_world_destroy(w);
    }
    const double res = fabs(p[1][1] + p[1][2] + p[1][3] - p[1][0]) / p[1][0];
    printf("  two-way on the GPU after 0.1 s: droplets %.6f -> %.6f (CPU %.6f), fluid %.6f "
           "(CPU %.6f) kg m/s; relative imbalance %.2e\n",
           p[1][0], p[1][1], p[0][1], p[1][2], p[0][2], res);
    /* the fluid's distributions are binary32 on the GPU (double on the CPU): 10^-4 */
    CHECK(res < 1e-4);
    CHECK(fabs(p[1][1] - p[0][1]) < 1e-4 * p[0][0] && fabs(p[1][2] - p[0][2]) < 1e-4 * p[0][0]);
}

/* Mass-loaded relaxation and settling on the GPU (droplets and fluid there) against the exact
 * two-phase solution, at loadings 1 and 100 with dt / tau = 450; the fluid is binary32 on the
 * GPU; the budget holds to 10^-5 as on the CPU. */
static void test_loaded_gpu(void) {
    static const char *const solvers[2] = {"lbm", "projection"};
    static const double loads[2] = {1.0, 100.0};
    for (int s = 0; s < 2; ++s) {
        const double tol = 1e-4;
        for (int k = 0; k < 2; ++k) {
            double ev = 0.0, eu = 0.0, eb = 0.0;
            pt_loaded_case("gpu", solvers[s], loads[k], 0.001, &ev, &eu, &eb);
            printf("  loaded box on the GPU (%s), loading %g: droplets %.2e m/s, fluid %.2e m/s, "
                   "budget %.2e\n",
                   solvers[s], loads[k], ev, eu, eb);
            CHECK(ev < tol && eu < tol);
            CHECK(eb < 1e-5);
        }
    }
}

/* ------------------------------------------------------------------ material point method */

/* The sag of the elastic column's centre of mass after each of `steps` steps. */
static int column_trace(const char *device, int cells, int steps, double *d, double *dt) {
    static char json[8192];
    pt_elastic_column_scene(json, sizeof json, device, cells);
    HemWorld *w = pt_must_build(json);
    if (!w) {
        return -1;
    }
    void *st = pt_state(w);
    PtReport r;
    memset(&r, 0, sizeof r);
    int rc = pt_module_report(st, &r);
    *dt = r.dt;
    const double z0 = pt_mean_z(st);
    for (int k = 0; rc == 0 && k < steps; ++k) {
        rc = hem_world_step(w, r.dt);
        d[k] = z0 - pt_mean_z(st);
    }
    hem_world_destroy(w);
    return rc;
}

static void test_mpm_column_gpu(void) {
    enum { STEPS = 480 }; /* about 1.1 periods on 32 cells */
    static double dc[STEPS], dg[STEPS];
    double tc = 0.0, tg = 0.0;
    CHECK(column_trace("cpu", 32, STEPS, dc, &tc) == 0);
    CHECK(column_trace("gpu", 32, STEPS, dg, &tg) == 0);
    double top = 0.0, diff = 0.0;
    for (int k = 0; k < STEPS; ++k) {
        top = fmax(top, fabs(dc[k]));
        diff = fmax(diff, fabs(dc[k] - dg[k]));
    }
    printf("  elastic column, CPU / GPU over %d steps: largest sag %.4e m, largest difference "
           "%.3e m (%.2e of it)\n",
           STEPS, top, diff, diff / top);
    CHECK(tc == tg);
    /* tolerance: the centre of mass within 1 % of the largest sag all the way */
    CHECK(top > 0.0 && diff < 0.01 * top);
}

static void test_mpm_collapse_gpu(void) {
    static char json[8192];
    pt_collapse_scene(json, sizeof json, "cpu", 2.0, 4, 0.5);
    HemWorld *c = pt_must_build(json);
    pt_collapse_scene(json, sizeof json, "gpu", 2.0, 4, 0.5);
    HemWorld *g = pt_must_build(json);
    if (!c || !g) {
        hem_world_destroy(c);
        hem_world_destroy(g);
        return;
    }
    CHECK(pt_run(c, 0.6, 0.05) == 0);
    CHECK(pt_run(g, 0.6, 0.05) == 0);
    PtReport rc, rg;
    memset(&rc, 0, sizeof rc);
    memset(&rg, 0, sizeof rg);
    CHECK(pt_module_report(pt_state(c), &rc) == 0);
    CHECK(pt_module_report(pt_state(g), &rg) == 0 && rg.on_gpu);
    double *xc = NULL, *vc = NULL, *xg = NULL, *vg = NULL;
    uint32_t *ic = NULL, *ig = NULL;
    const long nc = pt_by_id(pt_state(c), &xc, &vc, &ic);
    const long ng = pt_by_id(pt_state(g), &xg, &vg, &ig);
    double dx = 0.0, mean = 0.0, xmc = 0.0, xmg = 0.0;
    int ids = nc == ng && nc > 0;
    for (long i = 0; ids && i < nc; ++i) {
        ids &= ic[i] == ig[i];
        double d2 = 0.0;
        for (int a = 0; a < 3; ++a) {
            d2 += (xc[3 * i + a] - xg[3 * i + a]) * (xc[3 * i + a] - xg[3 * i + a]);
        }
        dx = fmax(dx, sqrt(d2));
        mean += sqrt(d2) / (double)nc;
        xmc = fmax(xmc, xc[3 * i]);
        xmg = fmax(xmg, xg[3 * i]);
    }
    const double h = PT_SAND_L0 / 4;
    printf("  sand column a = 2, CPU / GPU after 0.6 s: %ld / %ld points, mass %.9e / %.9e kg; "
           "position difference mean %.2e m, largest %.2e m (cell %.3e m); front %.4f / %.4f "
           "m; plastic strain up to %.4f / %.4f\n",
           nc, ng, rc.mass, rg.mass, mean, dx, h, xmc, xmg, rc.plastic_max, rg.plastic_max);
    CHECK(ids);
    CHECK(rc.held == rg.held && rc.held == rc.injected);
    CHECK(fabs(rc.mass - rg.mass) < 1e-6 * rc.mass);
    /* tolerances: granular flow amplifies rounding, so the bounds are on what the validation
     * reads: mean displacement within a tenth of a cell, front within half a cell */
    CHECK(mean < 0.1 * h);
    CHECK(fabs(xmc - xmg) < 0.5 * h);
    free(xc);
    free(vc);
    free(ic);
    free(xg);
    free(vg);
    free(ig);
    hem_world_destroy(c);
    hem_world_destroy(g);
}

static int same_aux(void *a, void *b) {
    const PtStore *s = pt_module_store(a), *t = pt_module_store(b);
    if (!s || !t || s->n != t->n || s->naux != t->naux) {
        return 0;
    }
    int same = 1;
    for (int k = 0; k < s->naux; ++k) {
        same &= memcmp(s->aux + (size_t)k * (size_t)s->cap, t->aux + (size_t)k * (size_t)t->cap,
                       (size_t)s->n * 4) == 0;
    }
    return same;
}

static void test_mpm_checkpoint_gpu(void) {
    static char json[8192];
    pt_collapse_scene(json, sizeof json, "gpu", 2.0, 4, 0.5);
    HemWorld *a = pt_must_build(json), *b = pt_must_build(json), *d = pt_must_build(json);
    if (a && b && d) {
        CHECK(pt_run(a, 0.3, 0.05) == 0);
        CHECK(pt_run(b, 0.15, 0.05) == 0);
        void *data = NULL;
        size_t size = 0;
        CHECK(hem_world_save_memory(b, &data, &size) == 0);
        CHECK(data && hem_world_load_memory(d, data, size) == 0);
        hem_world_free(data);
        CHECK(pt_run(d, 0.3, 0.05) == 0);
        const int same =
            same_gpu_store(pt_state(a), pt_state(d)) && same_aux(pt_state(a), pt_state(d));
        printf("  GPU sand restarted at 0.15 s %s the run that never stopped (side arrays "
               "included)\n",
               same ? "equals" : "DIFFERS from");
        CHECK(same);
    }
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(d);
}

/* The farthest liquid particle (species 0) of the module. */
static double sph_front(void *st) {
    const PtStore *s = pt_module_store(st);
    double f = 0.0;
    for (long i = 0; s && i < s->n; ++i) {
        f = s->sp[i] == 0 ? fmax(f, (double)s->x[i]) : f;
    }
    return f;
}

static void test_sph_cpu_gpu(void) {
    static char json[16384];
    pt_dam_scene(json, sizeof json, "cpu", "");
    HemWorld *c = pt_must_build(json);
    pt_dam_scene(json, sizeof json, "gpu", "");
    HemWorld *g = pt_must_build(json);
    if (c && g) {
        /* 30 ms: every particle; then to T = 1.5 (83 ms): the front */
        CHECK(pt_run(c, 0.03, 0.01) == 0 && pt_run(g, 0.03, 0.01) == 0);
        PtReport rc, rg;
        memset(&rc, 0, sizeof rc);
        memset(&rg, 0, sizeof rg);
        CHECK(pt_module_report(pt_state(c), &rc) == 0);
        CHECK(pt_module_report(pt_state(g), &rg) == 0);
        CHECK(rg.on_gpu && rc.held == rg.held && rc.mass == rg.mass && rc.steps == rg.steps);
        double *xc = NULL, *vc = NULL, *xg = NULL, *vg = NULL;
        uint32_t *ic = NULL, *ig = NULL;
        const long n = pt_by_id(pt_state(c), &xc, &vc, &ic);
        const long m = pt_by_id(pt_state(g), &xg, &vg, &ig);
        double dx = 0.0;
        for (long i = 0; n == m && i < 3 * n; ++i) {
            dx = fmax(dx, fabs(xc[i] - xg[i]));
        }
        /* densities and pressures by id */
        const PtStore *sc = pt_module_store(pt_state(c)), *sg = pt_module_store(pt_state(g));
        double drho = 0.0, dp = 0.0, pmax = 0.0;
        static float rho_c[200000], p_c[200000];
        for (long i = 0; sc && i < sc->n && sc->id[i] < 200000u; ++i) {
            rho_c[sc->id[i]] = sc->rho[i];
            p_c[sc->id[i]] = sc->p[i];
            pmax = fmax(pmax, fabs((double)sc->p[i]));
        }
        for (long i = 0; sg && i < sg->n && sg->id[i] < 200000u; ++i) {
            drho = fmax(drho, fabs((double)sg->rho[i] - rho_c[sg->id[i]]) / 1000.0);
            dp = fmax(dp, fabs((double)sg->p[i] - p_c[sg->id[i]]));
        }
        const double spacing = PT_DAM_A / 20.0;
        printf("  SPH dam break, 30 ms (%ld sub-steps) on the GPU and the CPU: %ld "
               "particles each; largest position difference %.3e m (%.2e of dx), density %.3e "
               "of rho0, pressure %.3e Pa (of %.1f Pa)\n",
               rc.steps * rc.sph_substeps, n, dx, dx / spacing, drho, dp, pmax);
        /* tolerances: binary32 rounding, summed in the same order on both devices (fused
         * multiply-adds may differ), grown over the steps: 1e-3 of a spacing, 1e-4 of rest
         * density and 1e-3 of the largest pressure */
        CHECK(n == m && dx < 1e-3 * spacing);
        CHECK(drho < 1e-4);
        CHECK(dp < 1e-3 * pmax);
        free(xc);
        free(vc);
        free(ic);
        free(xg);
        free(vg);
        free(ig);
        CHECK(pt_run(c, 0.083, 0.001) == 0 && pt_run(g, 0.083, 0.001) == 0);
        const double fc = sph_front(pt_state(c)) / PT_DAM_A, fg = sph_front(pt_state(g)) / PT_DAM_A;
        printf("  surge front at 83 ms (T = 1.5): CPU Z %.4f, GPU Z %.4f\n", fc, fg);
        CHECK(fabs(fc - fg) < 0.02);
    }
    hem_world_destroy(c);
    hem_world_destroy(g);
    /* a GPU restart of the dam break, bit for bit */
    HemWorld *a = pt_must_build(json), *b = pt_must_build(json), *d = pt_must_build(json);
    if (a && b && d) {
        CHECK(pt_run(a, 0.02, 0.01) == 0 && pt_run(b, 0.01, 0.01) == 0);
        void *data = NULL;
        size_t size = 0;
        CHECK(hem_world_save_memory(b, &data, &size) == 0);
        CHECK(data && hem_world_load_memory(d, data, size) == 0);
        hem_world_free(data);
        CHECK(pt_run(d, 0.02, 0.01) == 0);
        const PtStore *s = pt_module_store(pt_state(a)), *t = pt_module_store(pt_state(d));
        CHECK(same_gpu_store(pt_state(a), pt_state(d)) && s && t &&
              memcmp(s->rho, t->rho, (size_t)s->n * 4) == 0 &&
              memcmp(s->p, t->p, (size_t)s->n * 4) == 0);
        printf("  GPU: the dam break restarted at 10 ms equals the run that never stopped\n");
    }
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(d);
}

static void test_dem_impact_gpu(void) {
    const double es[2] = {1.0, 0.5};
    for (int wall = 0; wall < 2; ++wall) {
        for (int k = 0; k < 2; ++k) {
            double e = 0.0, t = 0.0, th = 0.0, ed, td;
            CHECK(dem_impact("gpu", es[k], wall, &e, &t, &th) == 0);
            pt_dem_impact(pt_dem_damping_ratio(es[k]), &ed, &td);
            const double tw = th * td / 3.2181;
            printf("  GPU %s e %.2f: measured %.5f (%.3f %%), contact %.4g s vs %.4g s (%.3f %%)\n",
                   wall ? "wall" : "pair", es[k], e, 100.0 * (e / es[k] - 1.0), t, tw,
                   100.0 * (t / tw - 1.0));
            CHECK(fabs(e / es[k] - 1.0) < 0.01 && fabs(t / tw - 1.0) < 0.01);
        }
    }
}

/* The grains' per-grain sums of the CPU and the GPU at time t (positions, velocities). */
static void dem_compare(HemWorld *c, HemWorld *g, double *dx, double *dv, long *n) {
    double *xc = NULL, *vc = NULL, *xg = NULL, *vg = NULL;
    uint32_t *ic = NULL, *ig = NULL;
    const long nc = pt_by_id(pt_state(c), &xc, &vc, &ic);
    const long ng = pt_by_id(pt_state(g), &xg, &vg, &ig);
    *dx = *dv = INFINITY;
    *n = nc == ng ? nc : -1;
    int ids = nc == ng && nc > 0;
    for (long i = 0; ids && i < nc; ++i) {
        ids &= ic[i] == ig[i];
    }
    if (ids) {
        *dx = *dv = 0.0;
        for (long i = 0; i < nc; ++i) {
            for (int a = 0; a < 3; ++a) {
                *dx = fmax(*dx, fabs(xc[3 * i + a] - xg[3 * i + a]));
                *dv = fmax(*dv, fabs(vc[3 * i + a] - vg[3 * i + a]));
            }
        }
    }
    free(xc);
    free(vc);
    free(ic);
    free(xg);
    free(vg);
    free(ig);
}

/* Single impacts (an oblique impact of two grains with friction and rolling resistance, and a
 * grain thrown at the ground at an angle), 0.03 s with sub-steps of 1/3 of 0.1 ms. */
static const char *const k_dem_impacts[2] = {
    "\"min\":[0.044,0.05,0.05],\"max\":[0.044,0.05,0.05],\"count\":1,\"velocity\":[0.5,0,0]},"
    "{\"species\":\"g\",\"min\":[0.056,0.054,0.05],\"max\":[0.056,0.054,0.05],\"count\":1,"
    "\"velocity\":[-0.5,0,0]",
    "\"min\":[0.05,0.05,0.05],\"max\":[0.05,0.05,0.05],\"count\":1,\"velocity\":[0.3,0,-1]"};

static HemWorld *dem_impact_world(const char *device, int k) {
    char phys[4096], json[8192];
    snprintf(phys, sizeof phys,
             "\"device\":\"%s\",\"gravity\":\"none\",\"time_step\":0.0001,\"max_particles\":64,"
             "\"record_interval\":1,\"ground\":\"plane\",\"ground_height\":0.03,"
             "\"species\":[{\"name\":\"g\",\"method\":\"dem\",\"drag\":\"none\","
             "\"density\":2500,\"diameter\":0.01,\"restitution\":0.5,\"friction\":0.5,"
             "\"rolling_friction\":0.05}],\"sources\":[{\"species\":\"g\",%s}]",
             device, k_dem_impacts[k]);
    dem_scene(json, sizeof json, 0.0, 0.1, 0.02, phys, "");
    return pt_must_build(json);
}

static void test_dem_cpu_gpu(void) {
    /* the impacts, grain by grain (positions, velocities, angular velocities) */
    for (int k = 0; k < 2; ++k) {
        HemWorld *c = dem_impact_world("cpu", k), *g = dem_impact_world("gpu", k);
        if (c && g && pt_run(c, 0.03, 0.001) == 0 && pt_run(g, 0.03, 0.001) == 0) {
            const PtStore *s = pt_module_store(pt_state(c)), *t = pt_module_store(pt_state(g));
            double dx = INFINITY, dv = INFINITY, dw = INFINITY;
            if (s && t && s->n == t->n && s->dem && t->dem) {
                dx = dv = dw = 0.0;
                const size_t cs = (size_t)s->cap, ct = (size_t)t->cap;
                for (long i = 0; i < s->n; ++i) {
                    for (int a = 0; a < 3; ++a) {
                        dx = fmax(dx, fabs(s->x[a * cs + i] - t->x[a * ct + i]));
                        dv = fmax(dv, fabs(s->v[a * cs + i] - t->v[a * ct + i]));
                        dw = fmax(dw, fabs(s->dem[(1 + a) * cs + i] - t->dem[(1 + a) * ct + i]));
                    }
                }
            }
            printf("  %s, CPU / GPU after 0.03 s: largest difference position %.2e m, velocity "
                   "%.2e m/s, angular velocity %.2e rad/s\n",
                   k ? "grain at the ground" : "oblique pair", dx, dv, dw);
            CHECK(dx < 1e-6 && dv < 1e-5 && dw < 1e-3);
        }
        hem_world_destroy(c);
        hem_world_destroy(g);
    }
    /* a poured cluster, grain by grain, just before the first grains meet the floor (16.2 ms):
     * the sources, the sort and the grains' sub-steps; the impacts above compare contacts with
     * a wall and between grains (in contact, binary32 rounding grows with the contact's
     * stiffness, so a whole impacting cluster is not compared to these bounds) */
    static char json[16384];
    dem_cluster_scene(json, sizeof json, "cpu", 64, 5e5, 0.012);
    HemWorld *c = pt_must_build(json);
    dem_cluster_scene(json, sizeof json, "gpu", 64, 5e5, 0.012);
    HemWorld *g = pt_must_build(json);
    if (!c || !g) {
        hem_world_destroy(c);
        hem_world_destroy(g);
        return;
    }
    CHECK(pt_run(c, 0.016, 0.002) == 0 && pt_run(g, 0.016, 0.002) == 0);
    PtReport rc, rg;
    memset(&rc, 0, sizeof rc);
    memset(&rg, 0, sizeof rg);
    CHECK(pt_module_report(pt_state(c), &rc) == 0 && pt_module_report(pt_state(g), &rg) == 0);
    double dx, dv;
    long n;
    dem_compare(c, g, &dx, &dv, &n);
    printf("  grains at 0.016 s, CPU / GPU: %ld / %ld held, wall contacts %.0f / %.0f, lost to "
           "damping %.4g / %.4g J; largest difference position %.2e m, velocity %.2e m/s\n",
           rc.held, rg.held, rc.dem_wall_contacts, rg.dem_wall_contacts, rc.loss_damping,
           rg.loss_damping, dx, dv);
    CHECK(rg.on_gpu && rc.held == rg.held && n == rc.held && rc.held == rc.injected);
    CHECK(dx < 1e-6 && dv < 1e-4);
    hem_world_destroy(c);
    hem_world_destroy(g);
}

/* The energy budget of single impacts on the GPU (an oblique impact of two grains with friction
 * and rolling resistance, and a grain thrown at the ground) closes as on the CPU. */
static void test_dem_budget_gpu(void) {
    for (int k = 0; k < 2; ++k) {
        HemWorld *w = dem_impact_world("gpu", k);
        if (!w) {
            continue;
        }
        void *st = pt_state(w);
        PtReport r0, r1;
        memset(&r0, 0, sizeof r0);
        memset(&r1, 0, sizeof r1);
        CHECK(pt_module_report(st, &r0) == 0 && pt_run(w, 0.03, 0.001) == 0 &&
              pt_module_report(st, &r1) == 0);
        const double lost = r1.loss_damping + r1.loss_friction;
        printf("  GPU %s: kinetic %.6g -> %.6g J, rotational %.4g J, lost %.6g J (friction "
               "%.4g), residual %.3g J (%.3f %% of the loss)\n",
               k ? "grain at the ground" : "oblique pair", r0.kinetic, r1.kinetic, r1.rotational,
               lost, r1.loss_friction, r1.budget_residual, 100.0 * r1.budget_residual / lost);
        CHECK(r1.on_gpu && lost > 0.0 && r1.loss_friction > 0.0);
        CHECK(fabs(r1.budget_residual) < 0.01 * lost);
        hem_world_destroy(w);
    }
}

static void test_dem_checkpoint_gpu(void) {
    static char json[16384];
    dem_cluster_scene(json, sizeof json, "gpu", 64, 5e5, 0.012);
    HemWorld *a = pt_must_build(json), *b = pt_must_build(json), *d = pt_must_build(json);
    if (a && b && d) {
        CHECK(pt_run(a, 0.03, 0.002) == 0 && pt_run(b, 0.02, 0.002) == 0);
        void *data = NULL;
        size_t size = 0;
        CHECK(hem_world_save_memory(b, &data, &size) == 0);
        CHECK(data && hem_world_load_memory(d, data, size) == 0);
        hem_world_free(data);
        CHECK(pt_run(d, 0.03, 0.002) == 0);
        const PtStore *s = pt_module_store(pt_state(a)), *t = pt_module_store(pt_state(d));
        int same = s && t && s->n == t->n && s->dem && t->dem;
        const size_t n = same ? (size_t)s->n : 0, cs = same ? (size_t)s->cap : 0;
        for (int k = 0; same && k < 3; ++k) {
            same = memcmp(s->x + k * cs, t->x + k * cs, n * 4) == 0 &&
                   memcmp(s->v + k * cs, t->v + k * cs, n * 4) == 0;
        }
        for (int k = 0; same && k < PT_DEM_FLOATS; ++k) {
            same = memcmp(s->dem + k * cs, t->dem + k * cs, n * 4) == 0;
        }
        for (int k = 0; same && k < PT_DEM_SLOTS; ++k) {
            same = memcmp(s->cid + k * cs, t->cid + k * cs, n * 4) == 0;
        }
        printf("  GPU grains: a restart at 0.02 s gives the same grains bit for bit: %s\n",
               same ? "yes" : "no");
        CHECK(same);
    }
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(d);
}

int main(void) {
    RUN_TEST(test_sort_gpu);
    RUN_TEST(test_busy_cpu_gpu);
    RUN_TEST(test_projectile_gpu);
    RUN_TEST(test_checkpoint_gpu);
    RUN_TEST(test_droplets_gpu);
    RUN_TEST(test_two_way_gpu);
    RUN_TEST(test_loaded_gpu);
    RUN_TEST(test_mpm_column_gpu);
    RUN_TEST(test_mpm_collapse_gpu);
    RUN_TEST(test_mpm_checkpoint_gpu);
    RUN_TEST(test_sph_cpu_gpu);
    RUN_TEST(test_dem_impact_gpu);
    RUN_TEST(test_dem_cpu_gpu);
    RUN_TEST(test_dem_budget_gpu);
    RUN_TEST(test_dem_checkpoint_gpu);
    return TEST_EXIT();
}
