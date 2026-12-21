/*
 * Signed distance fields on the GPU in a sparse narrow band (src/cad/sdf_gpu.c,
 * shaders/sdf.wgsl) against the binary64 CPU reference (src/cad/sdf.c).
 *
 * Tolerance (binary32): the GPU evaluates the same arithmetic in binary32 on positions relative
 * to the grid origin, so a distance may differ from the reference by at most
 * delta = 64 u L, u = 2^-24, L = the grid's diagonal plus the largest distance of a node's
 * centre from the grid origin; profiles add their polygon tolerance (the inside test uses the
 * same polygon, decided in binary32 rather than exactly). Checked:
 *   - every stored distance within delta (+ the profile tolerance) of the reference;
 *   - every cell's volume fraction equal to the reference's sample count, except that a sample
 *     whose reference distance is within that tolerance of the surface may fall either way: a
 *     cell may differ by at most the number of such samples;
 *   - every cell within the band of the surface lies in a stored brick.
 * Shapes: sphere, box, cylinder, torus, an extruded profile with a hole, a revolved profile
 * with a hole, smooth union / intersection / subtraction, offset and shell (as nodes and as
 * operations on grids), degenerate operations that must not fail (a union of coincident
 * surfaces, a body minus itself, a shell of zero thickness, an offset that removes the body),
 * a grid far from the world origin, extra channels, and the memory of the sparse grid.
 *
 * usage: test_gpu_sdf [--bench N] (N cells per axis for the memory and timing; default 128)
 */
#include "hem_test.h"

#include "cad/curve2d.h"
#include "cad/sdf.h"
#include "cad/sdf_gpu.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define RUN_TEST_ARG(fn, arg)                                                                      \
    do {                                                                                           \
        int _before = hem_test_failures;                                                           \
        fn(arg);                                                                                   \
        printf("[%s] %s\n", hem_test_failures == _before ? " OK " : "FAIL", #fn);                  \
    } while (0)

static double now(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
}

static HemSdfGridDesc desc(double lo, double size, int n, double cx, double cy, double cz) {
    HemSdfGridDesc d;
    memset(&d, 0, sizeof d);
    d.origin[0] = cx + lo;
    d.origin[1] = cy + lo;
    d.origin[2] = cz + lo;
    d.h = size / n;
    d.n[0] = d.n[1] = d.n[2] = n;
    d.band = 3;
    return d;
}

/* delta for a grid and a program */
static double tolerance(const HemSdfGridDesc *d, const HemSdfProgram *p, double profile_tol) {
    double L = d->h * sqrt((double)d->n[0] * d->n[0] + (double)d->n[1] * d->n[1] +
                           (double)d->n[2] * d->n[2]);
    double far = 0.0;
    for (int i = 0; i < p->n; ++i) {
        double r = 0.0;
        for (int a = 0; a < 3; ++a) {
            r += (p->ins[i].centre[a] - d->origin[a]) * (p->ins[i].centre[a] - d->origin[a]);
        }
        far = fmax(far, sqrt(r));
    }
    return 64.0 * ldexp(1.0, -24) * (L + far) + profile_tol;
}

typedef struct Outcome {
    double max_derr;  /* largest stored-distance error, m */
    int cells_differ; /* cells whose sample count differs */
    int bad;          /* differences beyond the allowance */
    int missing;      /* band cells outside the stored bricks */
    double cpu_s, gpu_s;
} Outcome;

/* Compare a grid (already evaluated) with the reference field f. */
static Outcome compare(HemSdfGrid *grid, const HemSdf *f, const HemSdfGridDesc *d, int s,
                       double tol) {
    Outcome o;
    memset(&o, 0, sizeof o);
    const size_t nc = (size_t)d->n[0] * d->n[1] * d->n[2];
    float *ref = (float *)malloc(nc * sizeof(float));
    float *gpu = (float *)malloc(nc * sizeof(float));
    float *dist = (float *)malloc(nc * sizeof(float));
    if (!ref || !gpu || !dist) {
        free(ref);
        free(gpu);
        free(dist);
        o.bad = 1;
        return o;
    }
    double t0 = now();
    CHECK(hem_sdf_fill(f, d->origin, d->h, d->n[0], d->n[1], d->n[2], s, ref) == 0);
    o.cpu_s = now() - t0;
    t0 = now();
    CHECK(hem_sdf_grid_fill(grid, s, gpu) == 0);
    o.gpu_s = now() - t0;
    CHECK(hem_sdf_grid_read(grid, 0, 1e30f, -1e30f, dist) == 0);
    const double s3 = (double)s * s * s;
    const double band = d->band * d->h;
    for (int k = 0; k < d->n[2]; ++k) {
        for (int j = 0; j < d->n[1]; ++j) {
            for (int i = 0; i < d->n[0]; ++i) {
                const size_t q = ((size_t)k * d->n[1] + j) * d->n[0] + i;
                const double c[3] = {d->origin[0] + d->h * (i + 0.5),
                                     d->origin[1] + d->h * (j + 0.5),
                                     d->origin[2] + d->h * (k + 0.5)};
                const double dc = hem_sdf_eval(f, c);
                if (fabs(dist[q]) < 1e29f) {
                    o.max_derr = fmax(o.max_derr, fabs(dist[q] - dc));
                } else if (fabs(dc) <= band) {
                    ++o.missing;
                }
                const long nr = lround(ref[q] * s3), ng = lround(gpu[q] * s3);
                if (nr == ng) {
                    continue;
                }
                ++o.cells_differ;
                long near = 0;
                for (int c2 = 0; c2 < s; ++c2) {
                    for (int b = 0; b < s; ++b) {
                        for (int a = 0; a < s; ++a) {
                            const double x[3] = {d->origin[0] + d->h * (i + (a + 0.5) / s),
                                                 d->origin[1] + d->h * (j + (b + 0.5) / s),
                                                 d->origin[2] + d->h * (k + (c2 + 0.5) / s)};
                            near += fabs(hem_sdf_eval(f, x)) <= tol;
                        }
                    }
                }
                if (labs(nr - ng) > near) {
                    ++o.bad;
                }
            }
        }
    }
    free(ref);
    free(gpu);
    free(dist);
    return o;
}

static void check_shape(HemSdfGpu *g, const char *name, const HemSdf *f, const HemSdfGridDesc *d,
                        int s, double profile_tol) {
    char err[256] = "";
    HemSdfGrid *grid = hem_sdf_grid_eval(g, f, d, err, sizeof err);
    CHECK(grid != NULL);
    if (!grid) {
        printf("  %s: %s\n", name, err);
        return;
    }
    const double tol = tolerance(d, hem_sdf_grid_program(grid), profile_tol);
    const Outcome o = compare(grid, f, d, s, tol);
    HemSdfGridStats st;
    hem_sdf_grid_stats(grid, &st);
    printf("  %-22s delta %.2e m, distance error %.2e m, %d cells differ (all allowed: %s), "
           "%u of %u bricks\n",
           name, tol, o.max_derr, o.cells_differ, o.bad ? "no" : "yes", st.active, st.bricks);
    CHECK(o.max_derr <= tol);
    CHECK(o.bad == 0);
    CHECK(o.missing == 0);
    hem_sdf_grid_free(grid);
}

/* ------------------------------------------------------------------ shapes */

static HemSdf node(HemSdfKind k, double x, double y, double z) {
    HemSdf f;
    memset(&f, 0, sizeof f);
    f.kind = k;
    f.centre[0] = x;
    f.centre[1] = y;
    f.centre[2] = z;
    return f;
}

static void test_primitives(HemSdfGpu *g) {
    const HemSdfGridDesc d = desc(-0.5, 1.0, 48, 0, 0, 0);
    HemSdf f = node(HEM_SDF_SPHERE, 0.01, 0.02, -0.03);
    f.a = 0.3;
    check_shape(g, "sphere", &f, &d, 4, 0.0);
    f = node(HEM_SDF_BOX, -0.02, 0.0, 0.01);
    f.v[0] = 0.3;
    f.v[1] = 0.2;
    f.v[2] = 0.25;
    check_shape(g, "box", &f, &d, 4, 0.0);
    f = node(HEM_SDF_CYLINDER, 0.0, 0.03, 0.0);
    f.a = 0.25;
    f.b = 0.3;
    check_shape(g, "cylinder", &f, &d, 4, 0.0);
    f = node(HEM_SDF_TORUS, 0.0, 0.0, 0.02);
    f.a = 0.3;
    f.b = 0.1;
    check_shape(g, "torus", &f, &d, 4, 0.0);
}

/* A square of side 0.6 with a round hole of radius 0.15 (lines and a full circle). */
static void square_with_hole(HemCurve2 c[5], int starts[2], double cx, double cy, double half,
                             double hx, double hy, double r) {
    const double p[4][2] = {{cx - half, cy - half},
                            {cx + half, cy - half},
                            {cx + half, cy + half},
                            {cx - half, cy + half}};
    for (int i = 0; i < 4; ++i) {
        c[i] = hem_curve2_line(p[i], p[(i + 1) % 4]);
    }
    const double hc[2] = {hx, hy};
    c[4] = hem_curve2_circle(hc, r);
    starts[0] = 0;
    starts[1] = 4;
}

static void test_profiles(HemSdfGpu *g) {
    const HemSdfGridDesc d = desc(-0.5, 1.0, 48, 0, 0, 0);
    HemCurve2 c[5];
    int st[2];
    square_with_hole(c, st, 0.0, 0.0, 0.3, 0.05, -0.02, 0.15);
    HemProfile pr;
    memset(&pr, 0, sizeof pr);
    pr.curves = c;
    pr.n_curves = 5;
    pr.loop_start = st;
    pr.n_loops = 2;
    CHECK(hem_profile_prepare(&pr) == 0);
    HemSdf f = node(HEM_SDF_EXTRUDE, 0.0, 0.0, 0.01);
    f.b = 0.2;
    f.profile = &pr;
    const double ptol = 1e-6 * 0.6;
    check_shape(g, "extrude with a hole", &f, &d, 4, ptol);
    hem_profile_release(&pr);
    /* in (r, z): a rectangle r 0.15 .. 0.4, z -0.15 .. 0.15 with a round void of radius 0.06 */
    square_with_hole(c, st, 0.275, 0.0, 0.125, 0.275, 0.0, 0.06);
    const double q[4][2] = {{0.15, -0.15}, {0.4, -0.15}, {0.4, 0.15}, {0.15, 0.15}};
    for (int i = 0; i < 4; ++i) {
        c[i] = hem_curve2_line(q[i], q[(i + 1) % 4]);
    }
    memset(&pr, 0, sizeof pr);
    pr.curves = c;
    pr.n_curves = 5;
    pr.loop_start = st;
    pr.n_loops = 2;
    CHECK(hem_profile_prepare(&pr) == 0);
    f = node(HEM_SDF_REVOLVE, 0.0, 0.01, 0.0);
    f.profile = &pr;
    check_shape(g, "revolve with a hole", &f, &d, 4, 1e-6 * 0.3);
    hem_profile_release(&pr);
}

static void test_booleans(HemSdfGpu *g) {
    const HemSdfGridDesc d = desc(-0.5, 1.0, 48, 0, 0, 0);
    HemSdf sp = node(HEM_SDF_SPHERE, 0.15, 0.0, 0.0);
    sp.a = 0.25;
    HemSdf bx = node(HEM_SDF_BOX, -0.1, 0.0, 0.0);
    bx.v[0] = bx.v[1] = bx.v[2] = 0.2;
    HemSdf cy = node(HEM_SDF_CYLINDER, -0.1, 0.0, 0.0);
    cy.a = 0.1;
    cy.b = 0.4;
    const HemSdf *ab[2] = {&sp, &bx};
    const HemSdf *bc[2] = {&bx, &cy};
    HemSdf f = node(HEM_SDF_UNION, 0, 0, 0);
    f.children = ab;
    f.n_children = 2;
    f.k = 0.1;
    check_shape(g, "smooth union", &f, &d, 4, 0.0);
    f.kind = HEM_SDF_INTERSECT;
    check_shape(g, "smooth intersection", &f, &d, 4, 0.0);
    f.kind = HEM_SDF_SUBTRACT;
    f.children = bc;
    f.k = 0.05;
    check_shape(g, "smooth subtraction", &f, &d, 4, 0.0);
    f.k = 0.0;
    check_shape(g, "sharp subtraction", &f, &d, 4, 0.0);
    /* offset and shell as nodes */
    const HemSdf *one[1] = {&bx};
    HemSdf o = node(HEM_SDF_OFFSET, 0, 0, 0);
    o.children = one;
    o.n_children = 1;
    o.a = 0.05;
    check_shape(g, "offset node", &o, &d, 4, 0.0);
    o.kind = HEM_SDF_SHELL;
    o.a = 0.04;
    check_shape(g, "shell node", &o, &d, 4, 0.0);
}

/* Operations on grids against the reference tree of the same operation. */
static void check_op(HemSdfGrid *grid, const char *name, const HemSdf *ref, const HemSdfGridDesc *d,
                     int expect_empty) {
    CHECK(grid != NULL);
    if (!grid) {
        return;
    }
    const double tol = tolerance(d, hem_sdf_grid_program(grid), 0.0);
    const Outcome o = compare(grid, ref, d, 4, tol);
    HemSdfGridStats st;
    hem_sdf_grid_stats(grid, &st);
    printf("  %-22s distance error %.2e m, %d cells differ, %u of %u bricks\n", name, o.max_derr,
           o.cells_differ, st.active, st.bricks);
    CHECK(o.max_derr <= tol && o.bad == 0 && o.missing == 0);
    if (expect_empty) {
        const size_t nc = (size_t)d->n[0] * d->n[1] * d->n[2];
        float *fr = (float *)malloc(nc * sizeof(float));
        if (fr) {
            CHECK(hem_sdf_grid_fill(grid, 4, fr) == 0);
            double v = 0.0;
            for (size_t i = 0; i < nc; ++i) {
                v += fr[i];
            }
            CHECK(v == 0.0);
            free(fr);
        }
    }
}

static void test_operations(HemSdfGpu *g) {
    const HemSdfGridDesc d = desc(-0.5, 1.0, 40, 0, 0, 0);
    HemSdf sp = node(HEM_SDF_SPHERE, 0.1, 0.0, 0.0);
    sp.a = 0.25;
    HemSdf bx = node(HEM_SDF_BOX, -0.1, 0.05, 0.0);
    bx.v[0] = bx.v[1] = bx.v[2] = 0.18;
    char err[256] = "";
    HemSdfGrid *a = hem_sdf_grid_eval(g, &sp, &d, err, sizeof err);
    HemSdfGrid *b = hem_sdf_grid_eval(g, &bx, &d, err, sizeof err);
    CHECK(a && b);
    if (!a || !b) {
        printf("  %s\n", err);
        hem_sdf_grid_free(a);
        hem_sdf_grid_free(b);
        return;
    }
    /* sharp booleans are the operands' min and max bit for bit; a second evaluation is
     * bit-identical to the first */
    {
        const size_t nc = (size_t)d.n[0] * d.n[1] * d.n[2];
        float *da = (float *)malloc(nc * sizeof(float)), *db = (float *)malloc(nc * sizeof(float));
        float *dr = (float *)malloc(nc * sizeof(float)), *d2 = (float *)malloc(nc * sizeof(float));
        if (da && db && dr && d2) {
            CHECK(hem_sdf_grid_read(a, 0, 1e30f, -1e30f, da) == 0);
            CHECK(hem_sdf_grid_read(b, 0, 1e30f, -1e30f, db) == 0);
            HemSdfGrid *again = hem_sdf_grid_eval(g, &sp, &d, err, sizeof err);
            CHECK(again && hem_sdf_grid_read(again, 0, 1e30f, -1e30f, d2) == 0);
            CHECK(memcmp(da, d2, nc * sizeof(float)) == 0);
            hem_sdf_grid_free(again);
            static const HemSdfOpcode bo[3] = {HEM_SDFOP_UNION, HEM_SDFOP_INTERSECT,
                                               HEM_SDFOP_SUBTRACT};
            for (int i = 0; i < 3; ++i) {
                HemSdfGrid *r = hem_sdf_grid_boolean(bo[i], a, b, 0.0, err, sizeof err);
                CHECK(r && hem_sdf_grid_read(r, 0, 1e30f, -1e30f, dr) == 0);
                long compared = 0, differ = 0;
                for (size_t q = 0; r && q < nc; ++q) {
                    if (fabsf(da[q]) > 1e29f || fabsf(db[q]) > 1e29f || fabsf(dr[q]) > 1e29f) {
                        continue;
                    }
                    const float want = i == 0   ? fminf(da[q], db[q])
                                       : i == 1 ? fmaxf(da[q], db[q])
                                                : fmaxf(da[q], -db[q]);
                    ++compared;
                    differ += memcmp(&want, &dr[q], sizeof want) != 0;
                }
                CHECK(compared > 1000 && differ == 0);
                hem_sdf_grid_free(r);
            }
        }
        free(da);
        free(db);
        free(dr);
        free(d2);
    }
    const HemSdf *ab[2] = {&sp, &bx};
    const HemSdf *aa[2] = {&sp, &sp};
    HemSdf t = node(HEM_SDF_UNION, 0, 0, 0);
    t.children = ab;
    t.n_children = 2;
    static const HemSdfKind kinds[3] = {HEM_SDF_UNION, HEM_SDF_INTERSECT, HEM_SDF_SUBTRACT};
    static const HemSdfOpcode ops[3] = {HEM_SDFOP_UNION, HEM_SDFOP_INTERSECT, HEM_SDFOP_SUBTRACT};
    static const char *const names[3][2] = {{"union", "blend (smooth union)"},
                                            {"intersection", "smooth intersection"},
                                            {"subtraction", "smooth subtraction"}};
    for (int i = 0; i < 3; ++i) {
        for (int sm = 0; sm < 2; ++sm) {
            t.kind = kinds[i];
            t.k = sm ? 0.08 : 0.0;
            HemSdfGrid *r = hem_sdf_grid_boolean(ops[i], a, b, t.k, err, sizeof err);
            check_op(r, names[i][sm], &t, &d, 0);
            hem_sdf_grid_free(r);
        }
    }
    /* offset and shell of a grid; wider than the band, outward and inward */
    const HemSdf *one[1] = {&sp};
    HemSdf u = node(HEM_SDF_OFFSET, 0, 0, 0);
    u.children = one;
    u.n_children = 1;
    const double offs[3] = {0.12, -0.1, 0.02};
    for (int i = 0; i < 3; ++i) {
        u.kind = HEM_SDF_OFFSET;
        u.a = offs[i];
        HemSdfGrid *r = hem_sdf_grid_offset(a, offs[i], err, sizeof err);
        check_op(r, offs[i] > 0.05 ? "offset beyond the band" : "offset", &u, &d, 0);
        hem_sdf_grid_free(r);
    }
    u.kind = HEM_SDF_SHELL;
    u.a = 0.05;
    HemSdfGrid *r = hem_sdf_grid_shell(a, 0.05, err, sizeof err);
    check_op(r, "shell", &u, &d, 0);
    hem_sdf_grid_free(r);
    /* degenerate inputs never fail */
    t.kind = HEM_SDF_UNION;
    t.children = aa;
    t.k = 0.0;
    r = hem_sdf_grid_boolean(HEM_SDFOP_UNION, a, a, 0.0, err, sizeof err);
    check_op(r, "coincident union", &t, &d, 0);
    hem_sdf_grid_free(r);
    t.k = 0.05;
    r = hem_sdf_grid_boolean(HEM_SDFOP_UNION, a, a, 0.05, err, sizeof err);
    check_op(r, "coincident blend", &t, &d, 0);
    hem_sdf_grid_free(r);
    t.kind = HEM_SDF_SUBTRACT;
    t.k = 0.0;
    r = hem_sdf_grid_boolean(HEM_SDFOP_SUBTRACT, a, a, 0.0, err, sizeof err);
    check_op(r, "body minus itself", &t, &d, 1);
    hem_sdf_grid_free(r);
    u.kind = HEM_SDF_SHELL;
    u.a = 0.0;
    r = hem_sdf_grid_shell(a, 0.0, err, sizeof err);
    check_op(r, "zero-thickness shell", &u, &d, 1);
    hem_sdf_grid_free(r);
    u.kind = HEM_SDF_OFFSET;
    u.a = -1.0;
    r = hem_sdf_grid_offset(a, -1.0, err, sizeof err);
    check_op(r, "offset past the centre", &u, &d, 1);
    HemSdfGridStats st;
    hem_sdf_grid_stats(r, &st);
    CHECK(st.active == 0);
    hem_sdf_grid_free(r);
    /* refused: different cells, a negative blend */
    HemSdfGridDesc d2 = d;
    d2.n[0] = 41;
    HemSdfGrid *c = hem_sdf_grid_eval(g, &sp, &d2, err, sizeof err);
    CHECK(hem_sdf_grid_boolean(HEM_SDFOP_UNION, a, c, 0.0, err, sizeof err) == NULL && err[0]);
    CHECK(hem_sdf_grid_boolean(HEM_SDFOP_UNION, a, b, -1.0, err, sizeof err) == NULL);
    hem_sdf_grid_free(c);
    hem_sdf_grid_free(a);
    hem_sdf_grid_free(b);
}

/* A grid 2 km from the world origin with 2 mm cells: binary32 world coordinates would carry
 * errors of about 1e-4 m (a twentieth of a cell); relative to the grid they stay at 1e-9 m. */
static void test_floating_origin(HemSdfGpu *g) {
    const double cx = 1000.123, cy = -2000.4, cz = 500.7;
    const HemSdfGridDesc d = desc(-0.04, 0.08, 40, cx, cy, cz);
    HemSdf f = node(HEM_SDF_SPHERE, cx + 0.001, cy, cz);
    f.a = 0.025;
    check_shape(g, "sphere 2 km away", &f, &d, 4, 0.0);
}

static void test_channels(HemSdfGpu *g) {
    HemSdfGridDesc d = desc(-0.5, 1.0, 32, 0, 0, 0);
    d.channels = 2;
    HemSdf f = node(HEM_SDF_SPHERE, 0, 0, 0);
    f.a = 0.3;
    char err[256] = "";
    HemSdfGrid *grid = hem_sdf_grid_eval(g, &f, &d, err, sizeof err);
    CHECK(grid != NULL);
    if (!grid) {
        return;
    }
    const size_t nc = 32 * 32 * 32;
    float *in = (float *)malloc(nc * sizeof(float)), *out = (float *)malloc(nc * sizeof(float));
    float *dist = (float *)malloc(nc * sizeof(float));
    if (in && out && dist) {
        for (size_t q = 0; q < nc; ++q) {
            in[q] = (float)(300.0 + 0.01 * (double)q); /* a temperature, K */
        }
        CHECK(hem_sdf_grid_write(grid, 2, in) == 0);
        CHECK(hem_sdf_grid_read(grid, 2, -7.0f, -8.0f, out) == 0);
        CHECK(hem_sdf_grid_read(grid, 0, 1e30f, -1e30f, dist) == 0);
        int band = 0, wrong = 0;
        for (size_t q = 0; q < nc; ++q) {
            if (fabs(dist[q]) < 1e29f) {
                ++band;
                wrong += out[q] != in[q];
            } else {
                wrong += out[q] != (dist[q] > 0 ? -7.0f : -8.0f);
            }
        }
        CHECK(band > 0 && wrong == 0);
        /* channel 1 was never written: zero in the band */
        CHECK(hem_sdf_grid_read(grid, 1, 0.0f, 0.0f, out) == 0);
        double sum = 0.0;
        for (size_t q = 0; q < nc; ++q) {
            sum += fabs(out[q]);
        }
        CHECK(sum == 0.0);
        CHECK(hem_sdf_grid_write(grid, 3, in) == -1 && hem_sdf_grid_write(grid, 0, in) == -1);
    }
    free(in);
    free(out);
    free(dist);
    hem_sdf_grid_free(grid);
}

/* Memory and speed: a sphere with two holes drilled through it. */
static void test_memory_and_speed(HemSdfGpu *g, int n) {
    const HemSdfGridDesc d = desc(-0.5, 1.0, n, 0, 0, 0);
    HemSdf sp = node(HEM_SDF_SPHERE, 0, 0, 0);
    sp.a = 0.4;
    HemSdf c1 = node(HEM_SDF_CYLINDER, 0, 0, 0);
    c1.a = 0.1;
    c1.b = 0.6;
    HemSdf c2 = node(HEM_SDF_CYLINDER, 0.15, 0.1, 0);
    c2.a = 0.06;
    c2.b = 0.6;
    const HemSdf *ch[3] = {&sp, &c1, &c2};
    HemSdf f = node(HEM_SDF_SUBTRACT, 0, 0, 0);
    f.children = ch;
    f.n_children = 3;
    f.k = 0.02;
    char err[256] = "";
    const double t0 = now();
    HemSdfGrid *grid = hem_sdf_grid_eval(g, &f, &d, err, sizeof err);
    const double t_eval = now() - t0;
    CHECK(grid != NULL);
    if (!grid) {
        printf("  %s\n", err);
        return;
    }
    HemSdfGridStats st;
    hem_sdf_grid_stats(grid, &st);
    const double tol = tolerance(&d, hem_sdf_grid_program(grid), 0.0);
    const Outcome o = compare(grid, &f, &d, 4, tol);
    CHECK(o.max_derr <= tol && o.bad == 0 && o.missing == 0);
    const double cells = (double)n * n * n;
    printf("  sparse: %u of %u bricks, %.2f MB against %.2f MB dense (%.1f%%)\n", st.active,
           st.bricks, st.bytes_sparse / 1e6, st.bytes_dense / 1e6,
           100.0 * (double)st.bytes_sparse / (double)st.bytes_dense);
    printf("BENCH sdf_fill_cpu_%d %.4g cells/s\n", n, cells / o.cpu_s);
    printf("BENCH sdf_band_gpu_%d %.4g cells/s (band evaluation %.3f s)\n", n, cells / t_eval,
           t_eval);
    printf("BENCH sdf_fill_gpu_%d %.4g cells/s (fractions from the band %.3f s)\n", n,
           cells / o.gpu_s, o.gpu_s);
    /* at 128 cells and more the band is a small part of the grid */
    if (n >= 128) {
        CHECK(st.bytes_sparse * 2 < st.bytes_dense);
    }
    hem_sdf_grid_free(grid);
}

int main(int argc, char **argv) {
    int bench = 128;
    for (int i = 1; i + 1 < argc; ++i) {
        if (strcmp(argv[i], "--bench") == 0) {
            bench = atoi(argv[i + 1]);
        }
    }
    char err[256] = "";
    HemSdfGpu *g = hem_sdf_gpu_create(err, sizeof err);
    CHECK(g != NULL);
    if (!g) {
        printf("no GPU: %s\n", err);
        return TEST_EXIT();
    }
    printf("adapter: %s\n", hem_sdf_gpu_adapter(g));
    RUN_TEST_ARG(test_primitives, g);
    RUN_TEST_ARG(test_profiles, g);
    RUN_TEST_ARG(test_booleans, g);
    RUN_TEST_ARG(test_operations, g);
    RUN_TEST_ARG(test_floating_origin, g);
    RUN_TEST_ARG(test_channels, g);
    test_memory_and_speed(g, bench);
    hem_sdf_gpu_destroy(g);
    return TEST_EXIT();
}
