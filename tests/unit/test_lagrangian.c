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
    cJSON *res = cJSON_CreateObject();
    const int rc = hem_operator_run(hem_operator_find("lagrangian.setup"), doc, p, res, err, 512);
    if (rc != 0) {
        printf("  lagrangian.setup refused: %s\n", err);
    }
    CHECK(rc == 0);
    char *json = cJSON_PrintUnformatted(doc);
    CHECK(json && strstr(json, "\"smoke.carrier_velocity\"") && strstr(json, "\"lagrangian\""));
    char e2[1024] = "";
    HemWorld *w = json ? pt_build(json, e2, sizeof e2) : NULL;
    if (!w) {
        printf("  world refused: %s\n", e2);
    }
    CHECK(w != NULL);
    CHECK(w && hem_world_find_field(w, "smoke.carrier_velocity") >= 0);
    hem_world_destroy(w);
    free(json);
    cJSON_Delete(p);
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
    return TEST_EXIT();
}
