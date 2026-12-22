/*
 * Secondary electron emission (src/pic/see.c) and the breakdown judgement
 * (src/pic/breakdown.c) against exact results:
 *
 *   - the yields: the Ar+ fits of Phelps and Petrovic 1999 at their published form (written out
 *     here on their own), Vaughan's curve at its peak and threshold, the constant yield
 *   - the expected count with the weight ratio, rounded at random: the mean is the yield
 *   - the emitted energy: the Maxwellian flux has mean 2 T; the Chung-Everhart distribution,
 *     cut at 50 eV, its distribution function F(E) at the quartiles
 *   - the cosine law: mean cos 2/3 about any normal
 *   - the rule table: the first matching rule of a species and surface (object, material, wall)
 *   - hem_breakdown_analyse on exact exponentials, a constant and noise
 *
 * Statistical checks are within five standard deviations of the estimate.
 */
#include "hem_test.h"

#include "hem/hem.h"
#include "pic/see.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static double dirty(double e) {
    double g = 0.006 * e / (1.0 + e / 10.0);
    if (e > 80.0) {
        g += 1.05e-4 * pow(e - 80.0, 1.2) / pow(1.0 + e / 8000.0, 1.5);
    }
    return g;
}

static void test_yields(void) {
    static const double es[] = {1.0, 10.0, 79.0, 80.0, 100.0, 500.0, 1000.0, 5000.0};
    for (size_t i = 0; i < sizeof es / sizeof es[0]; ++i) {
        CHECK(fabs(see_argon_ion_dirty(es[i]) - dirty(es[i])) < 1e-12);
    }
    CHECK(see_argon_ion_dirty(0.0) == 0.0);
    CHECK(fabs(see_argon_ion_clean(100.0) - 0.07) < 1e-15);
    CHECK(fabs(see_argon_ion_clean(500.0) - 0.07) < 1e-15);
    CHECK(fabs(see_argon_ion_clean(1500.0) -
               (0.07 + 1e-5 * pow(1000.0, 1.2) / pow(1.0 + 1500.0 / 70000.0, 0.7))) < 1e-12);
    /* Vaughan: the largest yield at its energy, nothing below the threshold, the k = 0.62 and
     * k = 0.25 branches either side */
    CHECK(fabs(see_vaughan(400.0, 2.0, 400.0) - 2.0) < 1e-12);
    CHECK(see_vaughan(12.0, 2.0, 400.0) == 0.0);
    const double v1 = (200.0 - 12.5) / (400.0 - 12.5), v2 = (800.0 - 12.5) / (400.0 - 12.5);
    CHECK(fabs(see_vaughan(200.0, 2.0, 400.0) - 2.0 * pow(v1 * exp(1.0 - v1), 0.62)) < 1e-12);
    CHECK(fabs(see_vaughan(800.0, 2.0, 400.0) - 2.0 * pow(v2 * exp(1.0 - v2), 0.25)) < 1e-12);
    SeeRule r;
    memset(&r, 0, sizeof r);
    r.model = HEM_YIELD_CONSTANT;
    r.gamma = 0.25;
    CHECK(see_yield(&r, 1e3) == 0.25);
    r.model = HEM_YIELD_ARGON_ION;
    r.gamma = 2.0;
    CHECK(fabs(see_yield(&r, 300.0) - 2.0 * dirty(300.0)) < 1e-12);
}

static void test_count_and_energy(void) {
    SeeSetup m;
    memset(&m, 0, sizeof m);
    m.weight[0] = 1.0; /* electrons */
    m.weight[1] = 4.0; /* ions: four real per macro-particle */
    SeeRule r;
    memset(&r, 0, sizeof r);
    r.model = HEM_YIELD_CONSTANT;
    r.gamma = 0.3;
    r.electrons = 0;
    r.energy = HEM_EMIT_MAXWELLIAN;
    r.emit_ev = 2.0;
    const int n = 200000;
    double sum = 0.0, se = 0.0, sc = 0.0;
    int over = 0;
    double q[3] = {0.0, 0.0, 0.0};
    const double nrm[3] = {0.6, 0.0, 0.8};
    for (int i = 0; i < n; ++i) {
        float u[4], v[4];
        see_randoms(5u, (uint32_t)i, 3u, 0u, u);
        see_randoms(5u, (uint32_t)i, 3u, 1u, v);
        sum += see_count(&m, 1, &r, 100.0, u[0]); /* 1.2 per impact */
        se += see_energy(&r, v[0], v[1]);
        double d[3];
        see_direction(nrm, v[2], v[3], d);
        sc += d[0] * nrm[0] + d[1] * nrm[1] + d[2] * nrm[2];
        over += d[0] * nrm[0] + d[2] * nrm[2] < 0.0;
        /* Chung-Everhart with a 4.5 eV work function: the quartiles of F */
        SeeRule ce = r;
        ce.energy = HEM_EMIT_CHUNG_EVERHART;
        ce.emit_ev = 4.5;
        const double e = see_energy(&ce, v[0], v[1]);
        const double y = 4.5 / (e + 4.5), yc = 4.5 / 54.5;
        const double f =
            (1.0 - 3.0 * y * y + 2.0 * y * y * y) / (1.0 - 3.0 * yc * yc + 2.0 * yc * yc * yc);
        for (int k = 0; k < 3; ++k) {
            q[k] += f < 0.25 * (k + 1);
        }
        CHECK(i > 50 || (e >= 0.0 && e <= 50.0 + 1e-9));
    }
    printf("  count %.5f per impact (1.2), Maxwellian mean %.5f eV (4), mean cosine %.5f (2/3), "
           "Chung-Everhart quartiles %.4f %.4f %.4f\n",
           sum / n, se / n, sc / n, q[0] / n, q[1] / n, q[2] / n);
    CHECK(fabs(sum / n - 1.2) < 5.0 * sqrt(0.16 / n));
    CHECK(fabs(se / n - 4.0) < 5.0 * sqrt(8.0 / n));
    CHECK(fabs(sc / n - 2.0 / 3.0) < 5.0 * sqrt(1.0 / 18.0 / n));
    CHECK(over == 0);
    for (int k = 0; k < 3; ++k) {
        const double p = 0.25 * (k + 1);
        CHECK(fabs(q[k] / n - p) < 5.0 * sqrt(p * (1.0 - p) / n));
    }
    /* at most SEE_MAX_EMIT per impact */
    r.gamma = 50.0;
    CHECK(see_count(&m, 1, &r, 10.0, 0.5f) == SEE_MAX_EMIT);
}

static void test_rules(void) {
    const char *txt =
        "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":0.001},\"time\":{"
        "\"steps\":10},"
        "\"materials\":[{\"name\":\"steel\",\"pec\":true}],"
        "\"objects\":[{\"name\":\"a\",\"type\":\"box\",\"material\":\"steel\",\"min\":0,"
        "\"max\":0.002},{\"name\":\"b\",\"type\":\"box\",\"material\":\"steel\","
        "\"min\":0.008,\"max\":0.01}],"
        "\"species\":[{\"name\":\"e\",\"preset\":\"electron\"},{\"name\":\"i\",\"preset\":\"ion\","
        "\"mass_amu\":40,\"charge_state\":1}],"
        "\"particles\":{\"secondary_emission\":{\"enabled\":true,\"rules\":["
        "{\"surface\":\"b\",\"species\":\"i\",\"electrons\":\"e\",\"gamma\":0.2},"
        "{\"surface\":\"steel\",\"species\":\"i\",\"electrons\":\"e\",\"gamma\":0.1},"
        "{\"surface\":\"walls\",\"species\":\"e\",\"electrons\":\"e\",\"yield\":\"electron\"},"
        "{\"surface\":\"z_max\",\"species\":\"i\",\"electrons\":\"e\",\"gamma\":0.3}]}}}";
    HemScene s;
    char err[256] = "";
    if (hem_scene_parse_json(txt, &s, err, sizeof err) != 0) {
        fprintf(stderr, "  scene: %s\n", err);
        CHECK(0);
        return;
    }
    CHECK(hem_scene_validate(&s, err, sizeof err) == 0);
    const int pec_index[2] = {0, 1};
    SeeSetup *m = NULL;
    CHECK(see_setup_build(&s, 2, pec_index, &m, err, sizeof err) == 0 && m);
    if (m) {
        CHECK(m->nsurf == 8);
        CHECK(m->rule_of[1 * 8 + 0] == 1);      /* ion on a: by material */
        CHECK(m->rule_of[1 * 8 + 1] == 0);      /* ion on b: by name, first */
        CHECK(m->rule_of[1 * 8 + 2 + 5] == 3);  /* ion on z_max */
        CHECK(m->rule_of[1 * 8 + 2 + 4] == -1); /* ion on z_min: none */
        CHECK(m->rule_of[0 * 8 + 2 + 0] == 2);  /* electron on x_min: walls */
        CHECK(m->rule_of[0 * 8 + 0] == -1);
    }
    see_setup_free(m);
    /* a surface that is not there, a positive species released */
    HemEmissionRule *r = &s.particles->emission->rules[0];
    snprintf(r->surface, sizeof r->surface, "nowhere");
    CHECK(hem_scene_validate(&s, err, sizeof err) != 0);
    snprintf(r->surface, sizeof r->surface, "x_min");
    snprintf(r->electrons, sizeof r->electrons, "i");
    CHECK(hem_scene_validate(&s, err, sizeof err) != 0);
    /* species in use cannot be removed */
    CHECK(hem_scene_remove_item(&s, HEM_ITEM_SPECIES, 0, err, sizeof err) != 0);
    /* round trip */
    snprintf(r->electrons, sizeof r->electrons, "e");
    char *json = hem_scene_to_json(&s);
    HemScene t;
    memset(&t, 0, sizeof t);
    const int parsed = json && hem_scene_parse_json(json, &t, err, sizeof err) == 0;
    CHECK(parsed);
    const HemEmission *te = parsed && t.particles ? t.particles->emission : NULL;
    CHECK(te != NULL);
    if (te) {
        CHECK(te->n_rules == 4 && te->enabled);
        CHECK(te->rules[2].model == HEM_YIELD_ELECTRON);
        CHECK(fabs(te->rules[3].gamma - 0.3) < 1e-15);
    }
    if (parsed) {
        hem_scene_free(&t);
    }
    free(json);
    hem_scene_free(&s);
}

static void test_breakdown(void) {
    double t[64], y[64];
    HemBreakdown b;
    for (int i = 0; i < 64; ++i) {
        t[i] = 1e-7 * i;
        y[i] = 10.0 * exp(2e6 * t[i]);
    }
    CHECK(hem_breakdown_analyse(t, y, 64, &b) == 0);
    CHECK(b.verdict == HEM_BREAKDOWN_GROWING);
    CHECK(fabs(b.growth_rate - 2e6) < 1e-6 * 2e6 && b.r2 > 0.999999);
    CHECK(fabs(b.doubling_time - log(2.0) / 2e6) < 1e-12);
    for (int i = 0; i < 64; ++i) {
        y[i] = 10.0 * exp(-2e6 * t[i]);
    }
    CHECK(hem_breakdown_analyse(t, y, 64, &b) == 0 && b.verdict == HEM_BREAKDOWN_DECAYING);
    for (int i = 0; i < 64; ++i) {
        y[i] = 100.0 + ((i * 37) % 11) - 5.0; /* a constant with noise */
    }
    CHECK(hem_breakdown_analyse(t, y, 64, &b) == 0 && b.verdict == HEM_BREAKDOWN_STEADY);
    CHECK(hem_breakdown_analyse(t, y, 6, &b) == 0 && b.verdict == HEM_BREAKDOWN_UNKNOWN);
    CHECK(hem_breakdown_analyse(t, y, 64, NULL) == -1);
}

int main(void) {
    RUN_TEST(test_yields);
    RUN_TEST(test_count_and_energy);
    RUN_TEST(test_rules);
    RUN_TEST(test_breakdown);
    return TEST_EXIT();
}
