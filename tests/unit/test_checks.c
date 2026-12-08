/* Pre-run checks (src/app/checks.c): the examples pass clean, and each fix clears its
 * warning. */
#include "hem/hem.h"
#include "hem_test.h"

#include "scene/checks.h"

#include <stdlib.h>
#include <string.h>

static const char *g_examples_dir;

static const char *k_level[] = {"info", "WARN", "ERROR"};

static void print_report(const char *label, const HemCheckReport *r) {
    printf("  %-28s f_hi %.3g GHz, %.1f cells/wl, run %.3g ns, need %.3g ns, %.3g M nodes\n", label,
           r->f_hi * 1e-9, r->cells_per_wl, r->t_end * 1e9, r->t_need * 1e9, r->nodes * 1e-6);
    for (int i = 0; i < r->n; ++i) {
        printf("    %-5s %s%s%s\n", k_level[r->items[i].level], r->items[i].text,
               r->items[i].fix_label[0] ? "  -> " : "", r->items[i].fix_label);
    }
}

static int count_level(const HemCheckReport *r, HemCheckLevel l) {
    int n = 0;
    for (int i = 0; i < r->n; ++i) {
        n += r->items[i].level == l;
    }
    return n;
}

static const HemCheck *find_fix(const HemCheckReport *r, HemCheckFix f) {
    for (int i = 0; i < r->n; ++i) {
        if (r->items[i].fix == f) {
            return &r->items[i];
        }
    }
    return NULL;
}

static void test_examples_clean(void) {
    static const char *files[] = {
        "absorber_layer.json",       "demo_tactical.json",        "dielectric_sphere.json",
        "dipole_freespace.json",     "fresnel_halfspace.json",    "parallel_plate_ports.json",
        "pec_cavity.json",           "pec_sphere_conformal.json", "plane_wave_sphere.json",
        "stl_corner_reflector.json", "thin_wire_dipole.json",     "double_slit.json",
        "electron_beam_cavity.json", "plasma_slab.json",
    };
    if (!g_examples_dir) {
        return;
    }
    for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i) {
        char path[1024], err[256];
        snprintf(path, sizeof path, "%s/%s", g_examples_dir, files[i]);
        HemScene s;
        const int rc = hem_scene_load_json(path, &s, err, sizeof err);
        CHECK(rc == 0);
        if (rc != 0) {
            fprintf(stderr, "%s: %s\n", files[i], err);
            continue;
        }
        HemCheckReport r;
        hem_checks_run(&s, &r);
        print_report(files[i], &r);
        CHECK(count_level(&r, HEM_CHECK_ERROR) == 0);
        CHECK(count_level(&r, HEM_CHECK_WARN) == 0);
        hem_scene_free(&s);
    }
}

static const char *k_bad =
    "{\"schema_version\": 1, \"name\": \"bad\",\n"
    " \"domain\": {\"min\": [0,0,0], \"max\": [0.1,0.1,0.1], \"cell\": 0.005},\n"
    " \"time\": {\"steps\": 20}, \"boundaries\": \"cpml\",\n"
    " \"objects\": [{\"name\": \"ball\", \"type\": \"sphere\", \"material\": \"pec\",\n"
    "   \"center\": [0.05,0.05,0.085], \"radius\": 0.01}],\n"
    " \"sources\": [{\"name\": \"s\", \"component\": \"Ez\", \"position\": [0.05,0.05,0.03],\n"
    "   \"waveform\": {\"type\": \"gaussian\", \"f_max\": 10e9}}]}\n";

static void test_fixes(void) {
    HemScene s;
    char err[256];
    CHECK(hem_scene_parse_json(k_bad, &s, err, sizeof err) == 0);
    HemCheckReport r;
    hem_checks_run(&s, &r);
    print_report("bad scene", &r);
    CHECK(count_level(&r, HEM_CHECK_ERROR) == 0);
    CHECK(count_level(&r, HEM_CHECK_WARN) == 3);
    CHECK(find_fix(&r, HEM_FIX_ADD_PROBE) != NULL);
    /* apply in the order a user would: cells, domain, then run length (depends on both) */
    const HemCheckFix order[3] = {HEM_FIX_CELL, HEM_FIX_DOMAIN, HEM_FIX_STEPS};
    for (int k = 0; k < 3; ++k) {
        const HemCheck *c = find_fix(&r, order[k]);
        CHECK(c != NULL);
        if (c) {
            CHECK(hem_checks_apply_fix(&s, c) == 0);
        }
        hem_checks_run(&s, &r);
    }
    print_report("after fixes", &r);
    CHECK(count_level(&r, HEM_CHECK_WARN) == 0);
    CHECK(r.cells_per_wl >= 7.5);
    CHECK(s.domain_max[2] >= 0.095 + 8 * s.cell[2] - 1e-12);
    CHECK(fabs(s.domain_min[0]) < 1e-12); /* the x faces had room already */
    hem_scene_free(&s);
}

static void test_no_excitation(void) {
    HemScene s;
    hem_scene_init(&s);
    for (int a = 0; a < 3; ++a) {
        s.domain_max[a] = 0.1;
        s.cell[a] = 0.005;
    }
    s.steps = 100;
    s.courant = 0.9;
    HemCheckReport r;
    hem_checks_run(&s, &r);
    print_report("empty scene", &r);
    CHECK(r.n >= 1 && r.items[0].level == HEM_CHECK_ERROR);
    CHECK(r.items[0].fix == HEM_FIX_ADD_SOURCE);
    CHECK(hem_checks_apply_fix(&s, &r.items[0]) == -1); /* the app adds the source */
    hem_scene_free(&s);
}

int main(int argc, char **argv) {
    g_examples_dir = argc > 1 ? argv[1] : NULL;
    RUN_TEST(test_examples_clean);
    RUN_TEST(test_fixes);
    RUN_TEST(test_no_excitation);
    return TEST_EXIT();
}
