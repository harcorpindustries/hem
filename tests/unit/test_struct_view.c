/*
 * The Structures view's model (src/app/struct_model.c; DESIGN.md "Results views",
 * docs/physics/structures.md "In the app"), on the example scenes the view is shown with:
 *
 *   - the quantities: every key found again, the signed ones are the components;
 *   - the plane: the thinnest axis by default, the layer of a position, void cells (the
 *     bracket's hole) left out, values and ranges read from the module's fields, the in-plane
 *     displacement of a node the mean of its cells;
 *   - the magnification: 1, 2 or 5 times a power of ten drawing the largest displacement as
 *     about a tenth of the plane, never below 1;
 *   - the mode shown: the scene's mode_shown, set through the document (property.set) and
 *     undone by the app's history, and the module showing another mode without solving again
 *     exactly as a world built with that mode_shown does.
 *
 * usage: test_struct_view EXAMPLES_DIR
 */
#include "hem_test.h"

#include "app/history.h"
#include "app/struct_model.h"
#include "hem/hem.h"
#include "hem/world.h"
#include "struct/struct.h"
#include "world/modules.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *g_examples;

static int load(HemScene *s, const char *file) {
    char path[1024], err[512] = "";
    snprintf(path, sizeof path, "%s/world/%s", g_examples, file);
    if (hem_scene_load_json(path, s, err, sizeof err) != 0) {
        printf("  %s: %s\n", file, err);
        return -1;
    }
    return 0;
}

static void *module_of(HemWorld *w, const char **name) {
    for (int m = 0; w && m < hem_world_module_count(w); ++m) {
        void *st = sm_world_module(w, m, name);
        if (st) {
            return st;
        }
    }
    return NULL;
}

static void test_quantities(void) {
    const int n = hem_struct_qty_count();
    CHECK(n == 12);
    for (int i = 0; i < n; ++i) {
        const HemStructQty *q = hem_struct_qty(i);
        CHECK(q != NULL);
        if (!q) {
            continue;
        }
        CHECK(hem_struct_qty_find(q->key) == i);
        /* the components are signed, magnitudes and ratios are not */
        CHECK(q->sgn == (q->comp >= 0));
    }
    CHECK(hem_struct_qty(n) == NULL && hem_struct_qty(-1) == NULL);
    CHECK(hem_struct_qty_find("speed") == -1 && hem_struct_qty_find(NULL) == -1);
}

static void test_magnification(void) {
    CHECK(hem_struct_auto_magnification(1e-3, 1.0) == 100.0);
    CHECK(hem_struct_auto_magnification(3e-3, 1.0) == 20.0);
    CHECK(hem_struct_auto_magnification(1.5e-6, 0.2) == 1e4);
    CHECK(hem_struct_auto_magnification(0.5, 1.0) == 1.0); /* already large: as it is */
    CHECK(hem_struct_auto_magnification(0.0, 1.0) == 1.0);
    CHECK(hem_struct_auto_magnification(NAN, 1.0) == 1.0);
    /* drawn between 1/25 and 1/10 of the extent over seven decades */
    double worst_lo = 1.0, worst_hi = 0.0;
    for (int k = 0; k < 700; ++k) {
        const double u = pow(10.0, -9.0 + 0.01 * k), m = hem_struct_auto_magnification(u, 1.0);
        const double p = log10(m), frac = m * u;
        const double lead = m / pow(10.0, floor(p + 1e-9));
        CHECK(fabs(lead - 1.0) < 1e-9 || fabs(lead - 2.0) < 1e-9 || fabs(lead - 5.0) < 1e-9);
        worst_lo = fmin(worst_lo, frac);
        worst_hi = fmax(worst_hi, frac);
    }
    printf("  magnification: the largest displacement drawn at %.3f to %.3f of the plane\n",
           worst_lo, worst_hi);
    CHECK(worst_lo >= 0.04 - 1e-12 && worst_hi <= 0.1 + 1e-12);
}

static void test_bracket_plane(void) {
    HemScene s;
    if (load(&s, "struct_bracket.json") != 0) {
        CHECK(0);
        return;
    }
    char err[512] = "";
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    if (!w) {
        printf("  bracket: %s\n", err);
    }
    CHECK(w != NULL);
    const char *name = NULL;
    void *st = module_of(w, &name);
    CHECK(st != NULL && strcmp(name, "bracket") == 0);
    if (!st) {
        hem_world_destroy(w);
        hem_scene_free(&s);
        return;
    }
    const int *mat = sm_module_cell_materials(st);
    CHECK(mat != NULL);
    HemStructPlane pl;
    CHECK(hem_struct_plane(w, name, "nope", -1, NAN, mat, &pl) == -1);
    CHECK(hem_struct_plane(w, "nobody", "displacement", -1, NAN, mat, &pl) == -1);
    CHECK(hem_struct_plane(w, name, "displacement", -1, NAN, mat, &pl) == 0);
    /* 80 x 8 x 12 cells: y is the thinnest axis, the plane x across and z up, the middle layer */
    CHECK(pl.axis == 1 && pl.a1 == 0 && pl.a2 == 2 && pl.layer == 4);
    CHECK(strcmp(pl.unit, "m") == 0);
    /* the hole (radius 7 mm round x = 60 mm, z = 15 mm) is void, the bar around it solid */
    const size_t hole = hem_struct_cell(&pl, 23, 5), bar = hem_struct_cell(&pl, 23, 0);
    CHECK(!hem_struct_solid(&pl, hole) && hem_struct_solid(&pl, bar));
    /* the tip moves down, the most of the plane; the root does not */
    SmReport r;
    CHECK(sm_module_report(st, &r) == 0);
    const double umax = hem_struct_plane_umax(&pl);
    double tip[2], root[2];
    hem_struct_node_disp(&pl, 80, 6, tip);
    hem_struct_node_disp(&pl, 0, 6, root);
    printf("  bracket: largest displacement %.4g m (report %.4g m), tip node %.4g m down, largest "
           "von Mises %.4g Pa\n",
           umax, r.u_max, -tip[1], r.vm_max);
    CHECK(umax > 0.0 && umax <= r.u_max * (1.0 + 1e-6));
    CHECK(tip[1] < -0.5 * umax && fabs(root[0]) + fabs(root[1]) < 1e-3 * umax);
    /* a node's in-plane displacement is the mean of the solid cells around it */
    double nd[2];
    hem_struct_node_disp(&pl, 40, 3, nd);
    double ex = 0.0, ez = 0.0;
    for (int dj = -1; dj <= 0; ++dj) {
        for (int di = -1; di <= 0; ++di) {
            const size_t q = hem_struct_cell(&pl, 40 + di, 3 + dj);
            ex += 0.25 * pl.u[q];
            ez += 0.25 * pl.u[2 * pl.nc + q];
        }
    }
    CHECK(fabs(nd[0] - ex) <= 1e-12 * umax && fabs(nd[1] - ez) <= 1e-12 * umax);
    /* the magnitude's range is the plane's, from 0 up */
    double lo, hi;
    hem_struct_range(&pl, &lo, &hi);
    CHECK(lo >= 0.0 && hi >= umax * (1.0 - 1e-6));
    /* a signed quantity's range is symmetric; von Mises is a scalar of the stress */
    CHECK(hem_struct_plane(w, name, "sxx", -1, NAN, mat, &pl) == 0);
    hem_struct_range(&pl, &lo, &hi);
    CHECK(lo == -hi && hi > 0.0);
    CHECK(hem_struct_plane(w, name, "von_mises", -1, NAN, mat, &pl) == 0);
    hem_struct_range(&pl, &lo, &hi);
    CHECK(lo >= 0.0 && hi <= r.vm_max * (1.0 + 1e-6) && hi > 0.0);
    /* a position picks its layer, clamped to the grid */
    CHECK(hem_struct_plane(w, name, "uz", 2, 0.0151, mat, &pl) == 0 && pl.layer == 6);
    CHECK(hem_struct_plane(w, name, "uz", 2, -1.0, mat, &pl) == 0 && pl.layer == 0);
    CHECK(hem_struct_plane(w, name, "uz", 2, 9.0, mat, &pl) == 0 && pl.layer == 11);
    /* the view's mode reads 0 for a module the scene does not have, 1 when not modal */
    CHECK(hem_struct_doc_mode(&s, "nobody") == 0 && hem_struct_doc_mode(&s, "bracket") == 1);
    hem_world_destroy(w);
    hem_scene_free(&s);
}

/* The largest difference between two worlds' fields of module "plate". */
static double field_diff(HemWorld *a, HemWorld *b, const char *field, size_t n) {
    char f[64];
    snprintf(f, sizeof f, "plate.%s", field);
    const float *x = hem_world_field_data(a, hem_world_find_field(a, f));
    const float *y = hem_world_field_data(b, hem_world_find_field(b, f));
    double d = 0.0, m = 0.0;
    for (size_t i = 0; x && y && i < n; ++i) {
        d = fmax(d, fabs((double)x[i] - y[i]));
        m = fmax(m, fabs((double)y[i]));
    }
    return x && y && m > 0.0 ? d / m : 1.0;
}

static void test_modes(void) {
    HemScene s;
    if (load(&s, "struct_plate_modes.json") != 0) {
        CHECK(0);
        return;
    }
    char err[512] = "";
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    CHECK(w != NULL);
    const char *name = NULL;
    void *st = module_of(w, &name);
    CHECK(st != NULL);
    int count = 0;
    const double *f = st ? sm_module_frequencies(st, &count) : NULL;
    CHECK(f && count == 6);
    if (!st || !f) {
        hem_world_destroy(w);
        hem_scene_free(&s);
        return;
    }
    printf("  plate: %d modes, %.2f to %.2f Hz\n", count, f[0], f[count - 1]);
    /* the mode shown is the document's: picking mode 3 is one undo step */
    HemHistory h;
    memset(&h, 0, sizeof h);
    hem_history_reset(&h, &s);
    CHECK(hem_struct_doc_mode(&s, "plate") == 1);
    CHECK(hem_struct_doc_set_mode(&s, "plate", 3, err, sizeof err) == 0);
    CHECK(hem_struct_doc_mode(&s, "plate") == 3);
    CHECK(hem_history_track(&h, &s) == 1);
    CHECK(hem_struct_doc_set_mode(&s, "plate", 0, err, sizeof err) == -1); /* below 1 */
    printf("  mode 0 refused: %s\n", err);
    CHECK(hem_struct_doc_mode(&s, "plate") == 3);
    CHECK(hem_struct_doc_set_mode(&s, "nobody", 2, err, sizeof err) == -1);
    /* the module shows mode 3 without solving again, as a world built with mode_shown 3 */
    CHECK(sm_module_show_mode(st, 3) == 0 && sm_module_config(st)->mode_shown == 3);
    CHECK(sm_module_show_mode(st, 7) == -1 && sm_module_show_mode(st, 0) == -1);
    HemWorld *w3 = hem_world_from_scene(&s, err, sizeof err);
    CHECK(w3 != NULL);
    if (w3) {
        const size_t nc = 20u * 20u * 2u;
        const double du = field_diff(w, w3, "u", 3 * nc), dv = field_diff(w, w3, "von_mises", nc);
        printf("  mode 3 shown in place vs built: displacement %.1e, von Mises %.1e (relative)\n",
               du, dv);
        CHECK(du < 1e-6 && dv < 1e-6);
        hem_world_destroy(w3);
    }
    /* undo goes back to mode 1 */
    CHECK(hem_history_undo(&h, &s) == 0);
    CHECK(hem_struct_doc_mode(&s, "plate") == 1);
    CHECK(hem_history_redo(&h, &s) == 0);
    CHECK(hem_struct_doc_mode(&s, "plate") == 3);
    hem_history_free(&h);
    hem_world_destroy(w);
    hem_scene_free(&s);
}

int main(int argc, char **argv) {
    g_examples = argc > 1 ? argv[1] : "examples";
    RUN_TEST(test_quantities);
    RUN_TEST(test_magnification);
    RUN_TEST(test_bracket_plane);
    RUN_TEST(test_modes);
    return TEST_EXIT();
}
