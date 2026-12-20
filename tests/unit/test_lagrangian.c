/*
 * The particle module (lagrangian) on the CPU, against exact references:
 *
 *   - a projectile under standard gravity: the exact parabola (kick-drift-kick is exact for a
 *     constant force, so only binary32 rounding remains) and its energy
 *   - a tracer in solid-body rotation through a carrier field: the radius after one turn,
 *     second order in the step
 *   - the radix sort against a stable reference sort, the cell ranges, Philox words
 *   - the particle count budget (injected = held + removed + dropped), the deposits (the counts
 *     and masses they sum equal the store's), kinetic energy kept exactly by reflecting walls
 *     without gravity, periodic faces keeping every particle
 *   - the same seed giving the same run, another seed another
 *   - a checkpoint in the middle giving the run that never stopped, bit for bit; damaged
 *     blobs refused without change
 *   - refused configurations, and the lagrangian.setup operator coupling a fluid's velocity
 *   - tracers carried by a lid-driven cavity (fluid.u coupled into carrier_velocity)
 *   - droplets: Stokes settling from rest against the exact solution (velocity and height,
 *     for steps from 0.13 to 1.3 relaxation times), Schiller-Naumann terminal velocity at
 *     Reynolds numbers 10 to 100 against the correlation solved exactly and the transient
 *     against an accurate solution, two-way coupling with the lattice Boltzmann and projection
 *     solvers conserving momentum (droplets plus fluid), and a two-way restart bit for bit
 */
#include "lagrangian_cases.h"

#include "doc/doc.h"
#include "numerics/philox.h"

#include <cJSON.h>

static const char *g_examples = "examples";

/* ------------------------------------------------------------------ projectile */

static void test_projectile(void) {
    static char json[4096];
    pt_projectile_scene(json, sizeof json, "cpu");
    HemWorld *w = pt_must_build(json);
    if (!w) {
        return;
    }
    void *st = pt_state(w);
    PtReport r0, r1;
    CHECK(pt_module_report(st, &r0) == 0 && r0.held == 1);
    CHECK(pt_run(w, 1.0, 0.01) == 0);
    CHECK(pt_module_report(st, &r1) == 0 && r1.held == 1);
    const PtStore *s = pt_module_store(st);
    const double t = 1.0, g = 9.80665;
    const double ex[3] = {1.0 + 3.0 * t, 5.0, 1.0 + 8.0 * t - 0.5 * g * t * t};
    double err = 0.0;
    for (int c = 0; s && c < 3; ++c) {
        err = fmax(err, fabs((double)s->x[(size_t)c * (size_t)s->cap] - ex[c]));
    }
    const double vz = s ? s->v[2 * (size_t)s->cap] : 0.0;
    const double e0 = r0.kinetic + r0.potential, e1 = r1.kinetic + r1.potential;
    printf("  projectile after 1 s (1000 steps): position error %.3e m, vz %.7f (exact %.7f), "
           "energy %.9e -> %.9e J (relative %.2e)\n",
           err, vz, 8.0 - g, e0, e1, fabs(e1 - e0) / e0);
    CHECK(err < 1e-4);
    CHECK(fabs(vz - (8.0 - g)) < 1e-4);
    CHECK(fabs(e1 - e0) < 1e-5 * e0);
    CHECK(r1.steps == 1000);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ tracer rotation */

/* The radius error of a tracer after one turn of solid-body rotation u = W x (x - c) through
 * the carrier field, steps per turn `nsteps`. */
static double rotation_error(int nsteps) {
    const uint32_t n = 32;
    const float h = 1.0f / 32.0f;
    const size_t nc = (size_t)n * n * n;
    float *u = (float *)calloc(3 * nc, sizeof(float));
    PtStore s;
    PtWork wk;
    if (!u || pt_store_init(&s, 4) != 0 || pt_work_init(&wk, 4, nc) != 0) {
        free(u);
        return INFINITY;
    }
    const double W = 2.0 * 3.14159265358979323846; /* one turn per second */
    for (uint32_t k = 0; k < n; ++k) {
        for (uint32_t j = 0; j < n; ++j) {
            for (uint32_t i = 0; i < n; ++i) {
                const double x = (i + 0.5) * h - 0.5, y = (j + 0.5) * h - 0.5;
                const size_t q = i + (size_t)n * (j + (size_t)n * k);
                u[q] = (float)(-W * y);
                u[nc + q] = (float)(W * x);
            }
        }
    }
    PtStep st;
    memset(&st, 0, sizeof st);
    for (int a = 0; a < 3; ++a) {
        st.n[a] = n;
        st.h[a] = h;
        st.L[a] = 1.0f;
    }
    st.dt = (float)(1.0 / nsteps);
    st.carrier = u;
    st.nspecies = 1;
    st.method[0] = PT_TRACER;
    s.n = 1;
    s.x[0] = 0.75f; /* radius 0.25 about the centre */
    s.x[4] = 0.5f;
    s.x[8] = 0.5f;
    long removed[PT_MAX_SPECIES] = {0};
    for (int i = 0; i < nsteps; ++i) {
        pt_cpu_push(&s, &st, &wk, removed);
        pt_cpu_sort(&s, &wk);
    }
    const double dx = s.x[0] - 0.5, dy = s.x[4] - 0.5;
    const double e = fabs(sqrt(dx * dx + dy * dy) - 0.25) + fabs(atan2(dy, dx));
    free(u);
    pt_store_free(&s);
    pt_work_free(&wk);
    return e;
}

static void test_tracer_rotation(void) {
    const double e1 = rotation_error(100), e2 = rotation_error(200);
    const double order = log(e1 / e2) / log(2.0);
    /* the midpoint rule turns each step by atan(th / (1 - th^2 / 2)) instead of th = W dt:
     * after one turn the phase lags by 2 pi th^2 / 6 to leading order, the radius grows by
     * pi th^3 / 4 (relative) */
    const double th = 2.0 * 3.14159265358979323846 / 100.0;
    const double pred = 2.0 * 3.14159265358979323846 * th * th / 6.0;
    printf("  tracer, one turn of solid-body rotation: error %.3e (100 steps; midpoint-rule "
           "theory %.3e), %.3e (200 steps), observed order %.2f\n",
           e1, pred, e2, order);
    CHECK(fabs(e1 - pred) < 0.05 * pred);
    CHECK(order > 1.9 && order < 2.1);
}

/* ------------------------------------------------------------------ sort, ranges, RNG */

static int cmp_pair(const void *a, const void *b) {
    const uint32_t *p = (const uint32_t *)a, *q = (const uint32_t *)b;
    if (p[0] != q[0]) {
        return p[0] < q[0] ? -1 : 1;
    }
    return p[1] < q[1] ? -1 : (p[1] > q[1]); /* the index: a stable order */
}

static void test_sort(void) {
    const uint32_t n = 50000, nkeys = 1002;
    uint32_t *k = (uint32_t *)malloc(n * 4), *v = (uint32_t *)malloc(n * 4);
    uint32_t *k2 = (uint32_t *)malloc(n * 4), *v2 = (uint32_t *)malloc(n * 4);
    uint32_t *pairs = (uint32_t *)malloc(2 * n * 4), *start = (uint32_t *)malloc((nkeys + 1) * 4);
    if (!k || !v || !k2 || !v2 || !pairs || !start) {
        CHECK(0);
        return;
    }
    uint32_t r[4];
    for (uint32_t i = 0; i < n; ++i) {
        pt_rand4(7, i, 0, r);
        k[i] = r[0] % nkeys;
        v[i] = i;
        pairs[2 * i] = k[i];
        pairs[2 * i + 1] = i;
    }
    qsort(pairs, n, 2 * sizeof(uint32_t), cmp_pair);
    pt_radix_sort(k, v, k2, v2, n, pt_key_bits(nkeys - 1));
    int same = 1;
    for (uint32_t i = 0; i < n; ++i) {
        same &= k[i] == pairs[2 * i] && v[i] == pairs[2 * i + 1];
    }
    CHECK(same);
    pt_cell_ranges(k, n, nkeys, start);
    int ranges = start[nkeys] == n;
    for (uint32_t c = 0; c < nkeys; ++c) {
        for (uint32_t i = start[c]; i < start[c + 1]; ++i) {
            ranges &= k[i] == c;
        }
        ranges &= start[c] <= start[c + 1];
    }
    CHECK(ranges);
    CHECK(pt_key_bits(1) == 2 && pt_key_bits(3) == 2 && pt_key_bits(4) == 4 &&
          pt_key_bits(1001) == 10);
    /* the words are those of the shared Philox (counter id, purpose, 0, 0) */
    HemPhilox4 c = {{123u, 1u, 0u, 0u}};
    const HemPhilox4 ref = hem_philox4x32_10(c, 0x89abcdefu, 0x01234567u);
    pt_rand4(0x0123456789abcdefull, 123u, 1u, r);
    CHECK(memcmp(r, ref.v, sizeof r) == 0);
    free(k);
    free(v);
    free(k2);
    free(v2);
    free(pairs);
    free(start);
}

/* ------------------------------------------------------------------ budgets */

static void test_budget(void) {
    static char json[8192];
    pt_busy_scene(json, sizeof json, "cpu", 6000, 3);
    HemWorld *w = pt_must_build(json);
    if (!w) {
        return;
    }
    void *st = pt_state(w);
    CHECK(pt_run(w, 0.4, 0.05) == 0);
    PtReport r;
    CHECK(pt_module_report(st, &r) == 0);
    printf("  busy box after 0.4 s: injected %ld, held %ld, removed %ld, dropped %ld; frames %d\n",
           r.injected, r.held, r.removed, r.dropped, r.frames);
    CHECK(r.injected == r.held + r.removed + r.dropped);
    CHECK(r.removed > 0 && r.dropped > 0 && r.held <= 6000);
    CHECK(r.removed_species[0] == 0); /* grains never reach the absorbing top */
    CHECK(r.held_species[0] == 3000);
    CHECK(r.frames == 9);
    /* the deposits sum to the store */
    const int f = hem_world_find_field(w, "p.number_density");
    const int fm = hem_world_find_field(w, "p.mass_density");
    const float *nd = hem_world_field_data(w, f), *md = hem_world_field_data(w, fm);
    double count = 0.0, mass = 0.0;
    for (int i = 0; nd && md && i < 1000; ++i) {
        count += nd[i]; /* cells of 1 m^3 */
        mass += md[i];
    }
    const PtConfig *cfg = pt_module_config(st);
    const double m_ex = (double)r.held_species[0] * cfg->species[0].mass +
                        (double)r.held_species[1] * cfg->species[1].mass;
    CHECK(count == (double)r.held);
    CHECK(fabs(mass - m_ex) < 1e-5 * m_ex);
    CHECK(fabs(r.mass - m_ex) < 1e-5 * m_ex);
    hem_world_destroy(w);
}

static void test_reflect_energy(void) {
    static char json[4096];
    pt_scene(json, sizeof json,
             "\"device\":\"cpu\",\"gravity\":\"none\",\"time_step\":0.01,"
             "\"species\":[{\"name\":\"a\",\"method\":\"ballistic\"}],"
             "\"sources\":[{\"species\":\"a\",\"min\":1,\"max\":9,\"count\":500,"
             "\"velocity_spread\":20}],\"boundaries\":[{\"where\":\"all\",\"type\":\"reflect\"}]",
             "");
    HemWorld *w = pt_must_build(json);
    if (!w) {
        return;
    }
    void *st = pt_state(w);
    PtReport r0, r1;
    CHECK(pt_module_report(st, &r0) == 0);
    CHECK(pt_run(w, 2.0, 0.1) == 0);
    CHECK(pt_module_report(st, &r1) == 0);
    /* the speeds only change sign: the sum of m v^2 / 2 per cell changes by rounding only */
    printf("  reflecting box, no gravity, 200 steps: kinetic energy %.9e -> %.9e J, held %ld\n",
           r0.kinetic, r1.kinetic, r1.held);
    CHECK(r1.held == 500 && r1.removed == 0);
    CHECK(fabs(r1.kinetic - r0.kinetic) < 1e-6 * r0.kinetic);
    hem_world_destroy(w);
    pt_scene(json, sizeof json,
             "\"device\":\"cpu\",\"gravity\":\"none\",\"time_step\":0.01,"
             "\"species\":[{\"name\":\"a\"}],"
             "\"sources\":[{\"species\":\"a\",\"min\":0,\"max\":10,\"count\":400,"
             "\"velocity_spread\":30}],\"boundaries\":[{\"where\":\"all\",\"type\":\"periodic\"}]",
             "");
    w = pt_must_build(json);
    if (w) {
        CHECK(pt_run(w, 1.0, 0.1) == 0);
        CHECK(pt_module_report(pt_state(w), &r1) == 0 && r1.held == 400 && r1.removed == 0);
        hem_world_destroy(w);
    }
}

/* ------------------------------------------------------------------ determinism, checkpoints */

static int same_store(void *a, void *b) {
    const PtStore *s = pt_module_store(a), *t = pt_module_store(b);
    if (!s || !t || s->n != t->n) {
        return 0;
    }
    const size_t n = (size_t)s->n, cs = (size_t)s->cap, ct = (size_t)t->cap;
    int same = 1;
    for (int c = 0; c < 3; ++c) {
        same &= memcmp(s->x + c * cs, t->x + c * ct, n * 4) == 0;
        same &= memcmp(s->v + c * cs, t->v + c * ct, n * 4) == 0;
    }
    return same && memcmp(s->id, t->id, n * 4) == 0 && memcmp(s->sp, t->sp, n * 4) == 0;
}

static void test_determinism(void) {
    static char json[8192];
    pt_busy_scene(json, sizeof json, "cpu", 100000, 11);
    HemWorld *a = pt_must_build(json), *b = pt_must_build(json);
    pt_busy_scene(json, sizeof json, "cpu", 100000, 12);
    HemWorld *c = pt_must_build(json);
    if (a && b && c) {
        CHECK(pt_run(a, 0.2, 0.05) == 0 && pt_run(b, 0.2, 0.05) == 0 && pt_run(c, 0.2, 0.05) == 0);
        CHECK(same_store(pt_state(a), pt_state(b)));
        CHECK(!same_store(pt_state(a), pt_state(c)));
    }
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

static void test_checkpoint(void) {
    static char json[8192];
    pt_busy_scene(json, sizeof json, "cpu", 100000, 5);
    HemWorld *a = pt_must_build(json), *b = pt_must_build(json), *c = pt_must_build(json);
    if (!a || !b || !c) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        hem_world_destroy(c);
        return;
    }
    CHECK(pt_run(a, 0.3, 0.05) == 0);
    CHECK(pt_run(b, 0.15, 0.05) == 0);
    void *data = NULL;
    size_t size = 0;
    CHECK(hem_world_save_memory(b, &data, &size) == 0);
    /* damaged: a byte of the module's blob changed; the world refuses and keeps its state */
    PtReport before, after;
    CHECK(pt_module_report(pt_state(c), &before) == 0);
    unsigned char *bad = (unsigned char *)malloc(size);
    if (bad && data) {
        memcpy(bad, data, size);
        bad[size / 2] ^= 0x5a;
        CHECK(hem_world_load_memory(c, bad, size) != 0);
        CHECK(pt_module_report(pt_state(c), &after) == 0 && after.steps == before.steps &&
              after.held == before.held);
    }
    free(bad);
    CHECK(data && hem_world_load_memory(c, data, size) == 0);
    hem_world_free(data);
    CHECK(pt_run(c, 0.3, 0.05) == 0);
    CHECK(same_store(pt_state(a), pt_state(c)));
    PtReport ra, rc;
    memset(&ra, 0, sizeof ra);
    memset(&rc, 0, sizeof rc);
    CHECK(pt_module_report(pt_state(a), &ra) == 0);
    CHECK(pt_module_report(pt_state(c), &rc) == 0);
    CHECK(ra.injected == rc.injected && ra.removed == rc.removed && ra.frames == rc.frames &&
          ra.kinetic == rc.kinetic);
    const PtFrame *fa = pt_module_frame(pt_state(a), ra.frames - 1);
    const PtFrame *fc = pt_module_frame(pt_state(c), rc.frames - 1);
    CHECK(fa && fc && fa->n == fc->n &&
          memcmp(fa->data, fc->data, (size_t)fa->n * PT_FRAME_CHANNELS * 4) == 0);
    printf("  restart at 0.15 s equals the run that never stopped at 0.3 s (%ld particles, %d "
           "frames)\n",
           ra.held, ra.frames);
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

/* ------------------------------------------------------------------ refusals and operators */

static void refused(const char *phys, const char *why) {
    static char json[4096];
    char err[1024] = "";
    pt_scene(json, sizeof json, phys, "");
    HemWorld *w = pt_build(json, err, sizeof err);
    CHECK(w == NULL);
    CHECK(strstr(err, why) != NULL);
    if (!strstr(err, why)) {
        printf("  expected '%s' in: %s\n", why, err);
    }
    hem_world_destroy(w);
}

static void test_refusals(void) {
    refused("\"species\":[{\"name\":\"a\"}],\"sources\":[{\"species\":\"b\",\"min\":0,"
            "\"max\":1}]",
            "no species 'b'");
    refused("\"species\":[{\"name\":\"a\"},{\"name\":\"a\"}]", "two species are called 'a'");
    refused("\"boundaries\":[{\"where\":\"xmin\",\"type\":\"periodic\"}]", "periodic");
    refused("\"species\":[{\"name\":\"a\"}],\"sources\":[{\"species\":\"a\",\"min\":2,"
            "\"max\":1}]",
            "max is below min");
    refused("\"time_step\":0", "time_step");
    refused("\"units\":{\"length\":0.001}", "SI units");
    refused("\"species\":[{\"name\":\"a\",\"method\":\"droplet\",\"density\":0}]",
            "needs a density and a diameter");
    /* the compressible solver does not take a force density (yet) */
    static char json[8192];
    pt_two_way_scene(json, sizeof json, "cpu", "compressible");
    char err[1024] = "";
    HemWorld *w = pt_build(json, err, sizeof err);
    CHECK(w == NULL && strstr(err, "force_density") != NULL);
    hem_world_destroy(w);
}

static void test_setup_operator(void) {
    const char *base =
        "{\"schema_version\":2,\"domain\":{\"min\":0,\"max\":1,\"cell\":0.5},"
        "\"time\":{\"steps\":1},"
        "\"materials\":[{\"name\":\"air\",\"eps_r\":1,\"fluid\":{\"density\":1200,"
        "\"viscosity\":12}}],"
        "\"regions\":[{\"name\":\"duct\",\"min\":[0,0,0],\"max\":[1,0.25,0.25],\"cell\":0.0625}],"
        "\"physics\":[{\"name\":\"flow\",\"kind\":\"fluid\",\"region\":\"duct\","
        "\"background\":\"air\",\"velocity_scale\":1}]}";
    cJSON *doc = cJSON_Parse(base);
    CHECK(doc != NULL);
    if (!doc) {
        return;
    }
    char err[512] = "";
    cJSON *p =
        cJSON_Parse("{\"region\":\"duct\",\"name\":\"smoke\",\"carrier_from\":\"flow.u\","
                    "\"options\":{\"device\":\"cpu\",\"species\":[{\"name\":\"s\"}],\"sources\":[{"
                    "\"species\":\"s\",\"min\":[0,0,0],\"max\":[0.1,0.25,0.25],"
                    "\"rate\":1000}]}}");
    cJSON *p2 = cJSON_Parse("{\"region\":\"duct\",\"name\":\"spray\",\"carrier_from\":\"flow.u\","
                            "\"density_from\":\"flow.rho\",\"force_to\":\"flow.force_density\","
                            "\"options\":{\"device\":\"cpu\",\"species\":[{\"name\":\"d\","
                            "\"method\":\"droplet\"}]}}");
    cJSON *res = cJSON_CreateObject();
    const int rc = hem_operator_run(hem_operator_find("lagrangian.setup"), doc, p, res, err, 512);
    if (rc != 0) {
        printf("  lagrangian.setup refused: %s\n", err);
    }
    CHECK(rc == 0);
    char *json = cJSON_PrintUnformatted(doc);
    CHECK(json && strstr(json, "\"smoke.carrier_velocity\"") && strstr(json, "\"lagrangian\""));
    free(json);
    const int rc2 = hem_operator_run(hem_operator_find("lagrangian.setup"), doc, p2, res, err, 512);
    if (rc2 != 0) {
        printf("  lagrangian.setup (droplets) refused: %s\n", err);
    }
    CHECK(rc2 == 0);
    json = cJSON_PrintUnformatted(doc);
    CHECK(json && strstr(json, "\"spray.carrier_density\"") &&
          strstr(json, "\"spray.force_density\"") && strstr(json, "\"conservative\""));
    char e2[1024] = "";
    HemWorld *w = json ? pt_build(json, e2, sizeof e2) : NULL;
    if (!w) {
        printf("  world refused: %s\n", e2);
    }
    CHECK(w != NULL);
    CHECK(w && hem_world_find_field(w, "smoke.carrier_velocity") >= 0);
    CHECK(w && hem_world_find_field(w, "spray.force_density") >= 0 &&
          hem_world_find_field(w, "flow.force_density") >= 0 &&
          hem_world_find_field(w, "spray.carrier_density") >= 0);
    hem_world_destroy(w);
    free(json);
    cJSON_Delete(p);
    cJSON_Delete(p2);
    cJSON_Delete(res);
    cJSON_Delete(doc);
}

/* ------------------------------------------------------------------ tracers in a cavity */

static void test_cavity_tracers(void) {
    char path[1024];
    snprintf(path, sizeof path, "%s/world/particles_cavity_tracers.json", g_examples);
    HemScene s;
    char err[1024] = "";
    if (hem_scene_load_json(path, &s, err, sizeof err) != 0) {
        printf("  %s: %s\n", path, err);
        CHECK(0);
        return;
    }
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    hem_scene_free(&s);
    if (!w) {
        printf("  world refused: %s\n", err);
        CHECK(0);
        return;
    }
    CHECK(pt_run(w, 2.0, 0.25) == 0);
    PtReport r;
    void *st = pt_state(w);
    CHECK(pt_module_report(st, &r) == 0);
    /* the tracers circulate with the flow: they stay in the cavity and move */
    double v = 0;
    uint32_t *ids = NULL;
    double *xs = NULL, *vs = NULL;
    const long n = pt_by_id(st, &xs, &vs, &ids);
    for (long i = 0; i < n; ++i) {
        v = fmax(v, fabs(vs[3 * i]) + fabs(vs[3 * i + 1]));
    }
    printf("  tracers in the lid-driven cavity after 2 s: held %ld of %ld, removed %ld, fastest "
           "%.3f m/s\n",
           r.held, r.injected, r.removed, v);
    CHECK(r.held == r.injected && r.removed == 0);
    CHECK(v > 0.01 && v < 1.0);
    free(xs);
    free(vs);
    free(ids);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ droplets */

/* The droplet's vertical velocity and height now (one particle). */
static int drop_state(void *st, double *vz, double *z) {
    const PtStore *s = pt_module_store(st);
    if (!s || s->n != 1) {
        return -1;
    }
    *vz = s->v[2 * (size_t)s->cap];
    *z = s->x[2 * (size_t)s->cap];
    return 0;
}

/* Stokes settling of a 50 um water droplet in air from rest: v(t) = -v_t (1 - exp(-t / tau)),
 * z(t) = z0 - v_t (t - tau (1 - exp(-t / tau))), with tau = rho_p d^2 / (18 mu) and
 * v_t = tau g (1 - rho_f / rho_p). The exponential integrator is exact for this case whatever
 * the step (h = dt / tau from 0.13 to 2.6 here): only binary32 rounding is left. */
static void settle_stokes(double dt, double *ev, double *ez, double *vt_out, double *tau_out) {
    static char json[4096];
    const double rp = 1000.0, d = 5e-5, rf = 1.2041, mu = 1.8205e-5, g = 9.80665;
    pt_settle_scene(json, sizeof json, "cpu", "stokes", rp, d, dt);
    *ev = *ez = INFINITY;
    HemWorld *w = pt_must_build(json);
    if (!w) {
        return;
    }
    void *st = pt_state(w);
    const double tau = rp * d * d / (18.0 * mu), vt = tau * g * (1.0 - rf / rp);
    *vt_out = vt;
    *tau_out = tau;
    double emv = 0.0, emz = 0.0;
    for (int k = 1; k <= 10; ++k) {
        if (pt_run(w, 0.01 * k, 0.01) != 0) {
            break;
        }
        const double t = 0.01 * k, e = exp(-t / tau);
        double vz = 0.0, z = 0.0;
        CHECK(drop_state(st, &vz, &z) == 0);
        emv = fmax(emv, fabs(vz + vt * (1.0 - e)));
        emz = fmax(emz, fabs(z - (9.0 - vt * (t - tau * (1.0 - e)))));
    }
    *ev = emv;
    *ez = emz;
    hem_world_destroy(w);
}

static void test_stokes_settling(void) {
    const double dts[3] = {1e-3, 5e-3, 0.01};
    for (int k = 0; k < 3; ++k) {
        double ev = 0.0, ez = 0.0, vt = 0.0, tau = 0.0;
        settle_stokes(dts[k], &ev, &ez, &vt, &tau);
        printf("  Stokes settling (d 50 um, tau %.4e s, v_t %.6f m/s), dt %.0e s (dt / tau "
               "%.2f): largest error over 0.1 s: velocity %.2e m/s (%.1e of v_t), height "
               "%.2e m\n",
               tau, vt, dts[k], dts[k] / tau, ev, ev / vt, ez);
        /* the height carries the rounding of one binary32 addition near 9 m per step */
        const double steps = 0.1 / dts[k], ulp = ldexp(1.0, -20); /* of 8 to 16 m */
        CHECK(ev < 1e-5 * vt);
        CHECK(ez < steps * 0.5 * ulp);
    }
}

/* Schiller-Naumann settling: the terminal velocity reached from rest against the correlation
 * solved exactly (v f(Re(v)) = tau_s g (1 - rho_f / rho_p) by bisection in double), for water
 * droplets in air at terminal Reynolds numbers from 10 to 100; and the transient against an
 * accurate solution of the equation of motion (RK4 in double, 10^5 steps). */
static double sn_rhs(double v, double d, double rp, double rf, double mu, double g) {
    const double ts = rp * d * d / (18.0 * mu);
    const double re = rf * fabs(v) * d / mu;
    const double f = 1.0 + 0.15 * pow(re, 0.687);
    return -v * f / ts - (1.0 - rf / rp) * g;
}

static void test_schiller_naumann(void) {
    static char json[4096];
    const double ds[4] = {2.1e-4, 3e-4, 4e-4, 6e-4};
    const double rp = 1000.0, rf = 1.2041, mu = 1.8205e-5, g = 9.80665;
    for (int k = 0; k < 4; ++k) {
        const double d = ds[k];
        pt_settle_scene(json, sizeof json, "cpu", "schiller_naumann", rp, d, 1e-3);
        HemWorld *w = pt_must_build(json);
        if (!w) {
            return;
        }
        void *st = pt_state(w);
        /* the transient at 0.05 s */
        double v = 0.0;
        const int nref = 100000;
        const double hr = 0.05 / nref;
        for (int i = 0; i < nref; ++i) {
            const double k1 = sn_rhs(v, d, rp, rf, mu, g);
            const double k2 = sn_rhs(v + 0.5 * hr * k1, d, rp, rf, mu, g);
            const double k3 = sn_rhs(v + 0.5 * hr * k2, d, rp, rf, mu, g);
            const double k4 = sn_rhs(v + hr * k3, d, rp, rf, mu, g);
            v += hr / 6.0 * (k1 + 2.0 * k2 + 2.0 * k3 + k4);
        }
        double vz = 0.0, z = 0.0;
        CHECK(pt_run(w, 0.05, 0.05) == 0 && drop_state(st, &vz, &z) == 0);
        const double v05 = vz, et = fabs(vz - v) / fabs(v);
        CHECK(pt_run(w, 4.0, 0.05) == 0 && drop_state(st, &vz, &z) == 0);
        const double vt = pt_terminal_velocity(PT_DRAG_SCHILLER_NAUMANN, rp, d, rf, mu, g);
        const double re = rf * vt * d / mu;
        /* the reference satisfies the correlation */
        const double ts = rp * d * d / (18.0 * mu);
        const double res = fabs(vt * (1.0 + 0.15 * pow(re, 0.687)) - ts * g * (1.0 - rf / rp)) / vt;
        const double ev = fabs(-vz - vt) / vt;
        printf("  Schiller-Naumann settling, d %.0f um: terminal %.6f m/s (correlation %.6f, Re "
               "%.1f, residual %.0e): error %.2e; at 0.05 s %.6f m/s (accurate %.6f): error "
               "%.2e\n",
               d * 1e6, -vz, vt, re, res, ev, -v05, -v, et);
        CHECK(res < 1e-12);
        CHECK(ev < 1e-5);
        CHECK(et < 5e-3);
        hem_world_destroy(w);
    }
}

/* Two-way coupling: droplets thrown through a still fluid in a periodic box give it their
 * momentum through the drag; the droplets' and the fluid's momentum together stay at the
 * droplets' initial momentum, up to the drag of the last window (published, handed to the
 * fluid at the start of the next one). */
static void two_way_budget(const char *solver, double *res_out, double *moved_out) {
    static char json[8192];
    pt_two_way_scene(json, sizeof json, "cpu", solver);
    *res_out = INFINITY;
    *moved_out = 0.0;
    HemWorld *w = pt_must_build(json);
    if (!w) {
        return;
    }
    void *ps = pt_state(w), *fs = pt_fluid_state(w);
    PtReport r0, r1;
    FlReport f1;
    CHECK(ps && fs && pt_module_report(ps, &r0) == 0);
    CHECK(pt_run(w, 0.2, 0.01) == 0);
    CHECK(pt_module_report(ps, &r1) == 0 && fl_module_report(fs, &f1) == 0);
    /* every component: the droplets' and the fluid's momentum and the drag still to be handed
     * over, against the droplets' momentum at the start */
    double dev = 0.0, p0 = 0.0, total = 0.0;
    for (int c = 0; c < 3; ++c) {
        const double t = r1.momentum[c] + f1.momentum[c] + r1.carrier_force[c] * 0.01;
        dev += (t - r0.momentum[c]) * (t - r0.momentum[c]);
        p0 += r0.momentum[c] * r0.momentum[c];
        total = c == 0 ? t : total;
    }
    const double pending = r1.carrier_force[0] * 0.01;
    const double moved = r0.momentum[0] - r1.momentum[0];
    const double res = sqrt(dev / p0);
    printf("  two-way (%s), after 0.2 s: droplets %.6f -> %.6f kg m/s, fluid %.6f kg m/s, "
           "drag of the last window %.6f N s, impulse given %.6f N s; sum %.6f kg m/s, "
           "relative imbalance %.2e; transverse: droplets %.2e %.2e, fluid %.2e %.2e\n",
           solver, r0.momentum[0], r1.momentum[0], f1.momentum[0], pending, r1.carrier_impulse[0],
           total, res, r1.momentum[1], r1.momentum[2], f1.momentum[1], f1.momentum[2]);
    CHECK(f1.external);
    *res_out = res;
    *moved_out = moved / r0.momentum[0];
    hem_world_destroy(w);
}

static void test_two_way(void) {
    static const char *const solvers[2] = {"projection", "lbm"};
    for (int k = 0; k < 2; ++k) {
        double res = 0.0, moved = 0.0;
        two_way_budget(solvers[k], &res, &moved);
        CHECK(moved > 0.3); /* most of it went to the fluid */
        CHECK(res < 1e-5);
    }
}

/* A two-way run restarted from a checkpoint in the middle equals the run that never stopped,
 * the droplets and the fluid bit for bit. */
static void test_two_way_checkpoint(void) {
    static char json[8192];
    pt_two_way_scene(json, sizeof json, "cpu", "lbm");
    HemWorld *a = pt_must_build(json), *b = pt_must_build(json), *d = pt_must_build(json);
    if (a && b && d) {
        CHECK(pt_run(a, 0.1, 0.01) == 0 && pt_run(b, 0.05, 0.01) == 0);
        void *data = NULL;
        size_t size = 0;
        CHECK(hem_world_save_memory(b, &data, &size) == 0);
        CHECK(data && hem_world_load_memory(d, data, size) == 0);
        hem_world_free(data);
        CHECK(pt_run(d, 0.1, 0.01) == 0);
        CHECK(same_store(pt_state(a), pt_state(d)));
        FlReport fa, fd;
        CHECK(fl_module_report(pt_fluid_state(a), &fa) == 0);
        CHECK(fl_module_report(pt_fluid_state(d), &fd) == 0);
        PtReport ra, rd;
        CHECK(pt_module_report(pt_state(a), &ra) == 0 && pt_module_report(pt_state(d), &rd) == 0);
        const int same =
            memcmp(fa.momentum, fd.momentum, sizeof fa.momentum) == 0 &&
            memcmp(ra.carrier_impulse, rd.carrier_impulse, sizeof ra.carrier_impulse) == 0;
        printf("  two-way restart at 0.05 s: droplets, fluid momentum and drag impulse %s\n",
               same ? "bit for bit" : "DIFFERENT");
        CHECK(same);
    }
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(d);
}

/* The spray example: oil droplets and sand grains in a water channel, two-way coupled; the sand
 * settles onto the floor (absorbed, counted), and the water takes the drag. */
static void test_spray_example(void) {
    char path[1024];
    snprintf(path, sizeof path, "%s/world/particles_spray.json", g_examples);
    HemScene s;
    char err[1024] = "";
    if (hem_scene_load_json(path, &s, err, sizeof err) != 0) {
        printf("  %s: %s\n", path, err);
        CHECK(0);
        return;
    }
    for (int i = 0; s.world && i < s.world->n_physics; ++i) {
        if (strcmp(s.world->physics[i].kind, "lagrangian") == 0 ||
            strcmp(s.world->physics[i].kind, "fluid") == 0) {
            /* the CPU (the scene says auto) */
            char *j = s.world->physics[i].config;
            cJSON *c = cJSON_Parse(j);
            cJSON_DeleteItemFromObjectCaseSensitive(c, "device");
            cJSON_AddStringToObject(c, "device", "cpu");
            s.world->physics[i].config = cJSON_PrintUnformatted(c);
            cJSON_Delete(c);
            free(j);
        }
    }
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    hem_scene_free(&s);
    if (!w) {
        printf("  world refused: %s\n", err);
        CHECK(0);
        return;
    }
    CHECK(pt_run(w, 0.6, 0.05) == 0);
    PtReport r;
    FlReport f;
    CHECK(pt_module_report(pt_state(w), &r) == 0 && fl_module_report(pt_fluid_state(w), &f) == 0);
    printf("  channel after 0.6 s: injected %ld (oil %ld, sand %ld), held %ld, removed oil %ld, "
           "sand %ld; drag on the water %.3e %.3e %.3e N, impulse %.3e N s; water's coupled "
           "force %.3e N\n",
           r.injected, r.injected_species[0], r.injected_species[1], r.held, r.removed_species[0],
           r.removed_species[1], r.carrier_force[0], r.carrier_force[1], r.carrier_force[2],
           r.carrier_impulse[0], f.external_force[0]);
    CHECK(r.injected == r.held + r.removed + r.dropped);
    CHECK(r.removed_species[1] > 0); /* sand reached the floor */
    CHECK(r.carrier_impulse[0] != 0.0 && f.external);
    hem_world_destroy(w);
}

/* Mass-loaded relaxation and settling against the exact two-phase solution: in every cell the
 * droplets (loading 0.1, 1, 10, 100 times the fluid's mass) and the fluid relax together and
 * settle, for droplets whose relaxation time is far below the step (1 mm: tau = 2.2 us,
 * dt / tau = 450) and above it (40 mm: tau = 3.6 ms, dt / tau = 0.28), on the lattice
 * Boltzmann and the projection solvers. At each window's end: the droplets' mean velocity, the
 * fluid's (its momentum plus the impulse published and not yet handed over), and the momentum
 * budget (droplets + fluid + pending = initial + the droplets' weight less buoyancy times t).
 * The lattice Boltzmann velocity is Guo's, half a step behind the forcing: its momentum is
 * rho u + F dt / 2, and the velocity the droplets see lags by half a fluid step of the window's
 * impulse, so its tolerance is dt_f / (2 window) of the initial slip. */
static void test_loaded(void) {
    static const double loads[4] = {0.1, 1.0, 10.0, 100.0};
    static const double ds[2] = {0.001, 0.04};
    static const char *const solvers[2] = {"lbm", "projection"};
    double worst[2][3] = {{0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}};
    for (int s = 0; s < 2; ++s) {
        /* the projection solver takes the impulse exactly; the lattice Boltzmann velocity lags
         * half a fluid step (0.1 ms) of the 10 ms window's impulse (an initial slip of 1 m/s) */
        const double tol = s == 0 ? 0.5 * 0.0001 / 0.01 : 1e-4;
        for (int j = 0; j < 2; ++j) {
            for (int k = 0; k < 4; ++k) {
                double ev = 0.0, eu = 0.0, eb = 0.0;
                pt_loaded_case("cpu", solvers[s], loads[k], ds[j], &ev, &eu, &eb);
                const double tau = PT_LOADED_RHO_P * ds[j] * ds[j] / (18.0 * PT_LOADED_MU);
                printf("  loaded box (%s), loading %g, dt / tau %.3g: largest error over 5 "
                       "windows: droplets %.2e m/s, fluid %.2e m/s; momentum budget %.2e\n",
                       solvers[s], loads[k], 0.001 / tau, ev, eu, eb);
                CHECK(ev < tol);
                CHECK(eu < tol);
                CHECK(eb < 1e-5);
                worst[s][0] = fmax(worst[s][0], ev);
                worst[s][1] = fmax(worst[s][1], eu);
                worst[s][2] = fmax(worst[s][2], eb);
            }
        }
        printf("  loaded box (%s), worst: droplets %.2e m/s, fluid %.2e m/s, budget %.2e\n",
               solvers[s], worst[s][0], worst[s][1], worst[s][2]);
    }
}

/* The air spray example (a dense mist sprayed into a small chamber of air, two-way coupled, the
 * mist's mass up to 17 times the air's in a cell of the plume) runs stably on the lattice
 * Boltzmann and on the projection solver: 0.1 s, the droplets reach the floor, the air takes
 * their drag, and the flow stays below half its Mach and Courant limits. */
static void test_spray_air(void) {
    static const char *const solvers[2] = {"lbm", "projection"};
    for (int k = 0; k < 2; ++k) {
        char path[1024];
        snprintf(path, sizeof path, "%s/world/particles_spray_air.json", g_examples);
        HemScene s;
        char err[1024] = "";
        if (hem_scene_load_json(path, &s, err, sizeof err) != 0) {
            printf("  %s: %s\n", path, err);
            CHECK(0);
            return;
        }
        for (int i = 0; s.world && i < s.world->n_physics; ++i) {
            char *j = s.world->physics[i].config;
            cJSON *c = cJSON_Parse(j);
            cJSON_DeleteItemFromObjectCaseSensitive(c, "device");
            cJSON_AddStringToObject(c, "device", "cpu");
            if (strcmp(s.world->physics[i].kind, "fluid") == 0) {
                cJSON_DeleteItemFromObjectCaseSensitive(c, "solver");
                cJSON_AddStringToObject(c, "solver", solvers[k]);
            }
            s.world->physics[i].config = cJSON_PrintUnformatted(c);
            cJSON_Delete(c);
            free(j);
        }
        HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
        hem_scene_free(&s);
        if (!w) {
            printf("  world refused: %s\n", err);
            CHECK(0);
            return;
        }
        CHECK(pt_run(w, 0.1, 0.01) == 0);
        PtReport r;
        FlReport f;
        memset(&r, 0, sizeof r);
        memset(&f, 0, sizeof f);
        CHECK(pt_module_report(pt_state(w), &r) == 0);
        CHECK(fl_module_report(pt_fluid_state(w), &f) == 0);
        const double air = f.mass, mist = r.mass;
        /* the largest mass loading of a cell: the mist's mass density over the air's */
        const int fm = hem_world_find_field(w, "mist.mass_density");
        const int fr = hem_world_find_field(w, "air.rho");
        HemFieldInfo fi;
        double load = 0.0;
        const float *md = hem_world_field_data(w, fm), *rho = hem_world_field_data(w, fr);
        if (md && rho && hem_world_field_info(w, fm, &fi) == 0) {
            for (size_t q = 0; q < fi.values; ++q) {
                load = fmax(load, (double)md[q] / (double)rho[q]);
            }
        }
        printf("  air spray (%s) after 0.1 s: %ld droplets held, %ld on the floor; mist %.3e kg "
               "against %.3e kg of air, largest mass loading of a cell %.1f; drag on the air "
               "%.3e N down; fastest air %.4f m/s\n",
               solvers[k], r.held, r.removed, mist, air, load, -r.carrier_force[2], f.u_max);
        CHECK(load > 1.0); /* a dense spray: some cells hold more mist than air */
        CHECK(r.injected == r.held + r.removed + r.dropped);
        CHECK(r.removed > 0);
        CHECK(r.carrier_force[2] < 0.0 && f.external);
        /* velocity_scale 0.5 m/s: the Mach and Courant limits are at 2 m/s; the air stays
         * below half of them */
        CHECK(f.u_max > 0.0 && f.u_max < 1.0);
        hem_world_destroy(w);
    }
}

int main(int argc, char **argv) {
    if (argc > 1) {
        g_examples = argv[1];
    }
    RUN_TEST(test_projectile);
    RUN_TEST(test_tracer_rotation);
    RUN_TEST(test_sort);
    RUN_TEST(test_budget);
    RUN_TEST(test_reflect_energy);
    RUN_TEST(test_determinism);
    RUN_TEST(test_checkpoint);
    RUN_TEST(test_refusals);
    RUN_TEST(test_setup_operator);
    RUN_TEST(test_cavity_tracers);
    RUN_TEST(test_stokes_settling);
    RUN_TEST(test_schiller_naumann);
    RUN_TEST(test_two_way);
    RUN_TEST(test_two_way_checkpoint);
    RUN_TEST(test_spray_example);
    RUN_TEST(test_loaded);
    RUN_TEST(test_spray_air);
    return TEST_EXIT();
}
