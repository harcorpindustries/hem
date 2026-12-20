/*
 * Field programs (src/cad/sdf_gpu.c, the CPU half): a field tree flattened into the postfix
 * program the GPU runs gives, evaluated in binary64, the reference's distance (src/cad/sdf.c)
 * at random points within 1e-12 m for primitives, booleans, offsets, shells and profiles of
 * segments and arcs (curves of other kinds within the profile tolerance); combined programs
 * equal the combined trees; offset and shell nodes against their closed forms; refusals of
 * trees too deep for the stack and of unprepared profiles. Needs no GPU.
 */
#include "hem_test.h"

#include "cad/curve2d.h"
#include "cad/sdf.h"
#include "cad/sdf_gpu.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

static uint64_t g_rng = 7u;

static double uniform(void) {
    uint64_t z = (g_rng += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return (double)((z ^ (z >> 31)) >> 11) * (1.0 / 9007199254740992.0);
}

static HemSdf node(HemSdfKind k, double x, double y, double z) {
    HemSdf f;
    memset(&f, 0, sizeof f);
    f.kind = k;
    f.centre[0] = x;
    f.centre[1] = y;
    f.centre[2] = z;
    return f;
}

/* the largest difference between program and tree over random points in [-0.6, 0.6]^3 */
static double max_diff(const HemSdf *f) {
    HemSdfProgram p;
    char err[200];
    if (hem_sdf_program_build(f, &p, err, sizeof err) != 0) {
        printf("  build: %s\n", err);
        return INFINITY;
    }
    double worst = 0.0;
    for (int i = 0; i < 4000; ++i) {
        const double x[3] = {1.2 * uniform() - 0.6, 1.2 * uniform() - 0.6, 1.2 * uniform() - 0.6};
        worst = fmax(worst, fabs(hem_sdf_program_eval(&p, x) - hem_sdf_eval(f, x)));
    }
    hem_sdf_program_free(&p);
    return worst;
}

static void test_primitives_and_booleans(void) {
    HemSdf sp = node(HEM_SDF_SPHERE, 0.1, 0, 0);
    sp.a = 0.25;
    HemSdf bx = node(HEM_SDF_BOX, -0.1, 0.02, 0);
    bx.v[0] = 0.2;
    bx.v[1] = 0.15;
    bx.v[2] = 0.1;
    HemSdf cy = node(HEM_SDF_CYLINDER, 0, 0, 0.05);
    cy.a = 0.1;
    cy.b = 0.3;
    HemSdf to = node(HEM_SDF_TORUS, 0, 0.1, 0);
    to.a = 0.3;
    to.b = 0.05;
    CHECK(max_diff(&sp) <= 1e-12);
    CHECK(max_diff(&bx) <= 1e-12);
    CHECK(max_diff(&cy) <= 1e-12);
    CHECK(max_diff(&to) <= 1e-12);
    const HemSdf *four[4] = {&sp, &bx, &cy, &to};
    for (int kind = HEM_SDF_UNION; kind <= HEM_SDF_SUBTRACT; ++kind) {
        for (int sm = 0; sm < 2; ++sm) {
            HemSdf f = node((HemSdfKind)kind, 0, 0, 0);
            f.children = four;
            f.n_children = 4;
            f.k = sm ? 0.07 : 0.0;
            CHECK(max_diff(&f) <= 1e-12);
        }
    }
    /* nested, offset and shell */
    HemSdf u = node(HEM_SDF_UNION, 0, 0, 0);
    u.children = four;
    u.n_children = 2;
    u.k = 0.05;
    const HemSdf *uc[2] = {&u, &cy};
    HemSdf s = node(HEM_SDF_SUBTRACT, 0, 0, 0);
    s.children = uc;
    s.n_children = 2;
    const HemSdf *sc[1] = {&s};
    HemSdf o = node(HEM_SDF_OFFSET, 0, 0, 0);
    o.children = sc;
    o.n_children = 1;
    o.a = -0.03;
    CHECK(max_diff(&o) <= 1e-12);
    o.kind = HEM_SDF_SHELL;
    o.a = 0.02;
    CHECK(max_diff(&o) <= 1e-12);
    /* the closed forms: a sphere offset by 0.1 is the sphere of radius 0.35; its shell of
     * thickness 0.1 is | |x| - 0.25 | - 0.05 */
    const HemSdf *spc[1] = {&sp};
    o.children = spc;
    o.kind = HEM_SDF_OFFSET;
    o.a = 0.1;
    const double x[3] = {0.1 + 0.5, 0.0, 0.0};
    CHECK(fabs(hem_sdf_eval(&o, x) - 0.15) <= 1e-15);
    o.kind = HEM_SDF_SHELL;
    CHECK(fabs(hem_sdf_eval(&o, x) - 0.2) <= 1e-15);
    const double cin[3] = {0.1, 0.0, 0.0};
    CHECK(fabs(hem_sdf_eval(&o, cin) - 0.2) <= 1e-15);
    /* an empty boolean is nothing anywhere, as in the reference */
    HemSdf e = node(HEM_SDF_UNION, 0, 0, 0);
    HemSdfProgram p;
    char err[200];
    CHECK(hem_sdf_program_build(&e, &p, err, sizeof err) == 0);
    CHECK(hem_sdf_program_eval(&p, x) == INFINITY);
    hem_sdf_program_free(&p);
}

static void test_profiles(void) {
    /* a square with a round hole, extruded; the same profile revolved */
    const double q[4][2] = {{0.1, -0.2}, {0.45, -0.2}, {0.45, 0.2}, {0.1, 0.2}};
    HemCurve2 c[6];
    for (int i = 0; i < 4; ++i) {
        c[i] = hem_curve2_line(q[i], q[(i + 1) % 4]);
    }
    const double hc[2] = {0.27, 0.01};
    c[4] = hem_curve2_circle(hc, 0.08);
    int st[2] = {0, 4};
    HemProfile pr;
    memset(&pr, 0, sizeof pr);
    pr.curves = c;
    pr.n_curves = 5;
    pr.loop_start = st;
    pr.n_loops = 2;
    HemSdf f = node(HEM_SDF_EXTRUDE, -0.2, 0, 0);
    f.b = 0.15;
    f.profile = &pr;
    /* not prepared: refused */
    HemSdfProgram p;
    char err[200] = "";
    CHECK(hem_sdf_program_build(&f, &p, err, sizeof err) == -1 && strstr(err, "prepared"));
    CHECK(hem_profile_prepare(&pr) == 0);
    CHECK(max_diff(&f) <= 1e-12);
    f.kind = HEM_SDF_REVOLVE;
    CHECK(max_diff(&f) <= 1e-12);
    hem_profile_release(&pr);
    /* an arc of a quarter circle closing a sector, and an ellipse hole (as segments) */
    const double o[2] = {0, 0}, a[2] = {0.4, 0}, b[2] = {0, 0.4};
    c[0] = hem_curve2_line(o, a);
    c[1] = hem_curve2_arc(o, 0.4, 0.0, 0.5 * 3.14159265358979323846);
    c[2] = hem_curve2_line(b, o);
    const double ec[2] = {0.15, 0.12};
    c[3] = hem_curve2_ellipse(ec, 0.06, 0.03, 0.3, 0.0, 2.0 * 3.14159265358979323846);
    int st2[2] = {0, 3};
    memset(&pr, 0, sizeof pr);
    pr.curves = c;
    pr.n_curves = 4;
    pr.loop_start = st2;
    pr.n_loops = 2;
    pr.tol = 1e-7;
    CHECK(hem_profile_prepare(&pr) == 0);
    f.kind = HEM_SDF_EXTRUDE;
    CHECK(max_diff(&f) <= 1e-7 + 1e-12);
    hem_profile_release(&pr);
}

static void test_combine_and_depth(void) {
    HemSdf sp = node(HEM_SDF_SPHERE, 0.1, 0, 0);
    sp.a = 0.25;
    HemSdf bx = node(HEM_SDF_BOX, -0.1, 0, 0);
    bx.v[0] = bx.v[1] = bx.v[2] = 0.2;
    HemSdfProgram a, b, c, d;
    char err[200];
    CHECK(hem_sdf_program_build(&sp, &a, err, sizeof err) == 0);
    CHECK(hem_sdf_program_build(&bx, &b, err, sizeof err) == 0);
    CHECK(hem_sdf_program_combine(HEM_SDFOP_SUBTRACT, &a, &b, 0.04, 0.0, &c, err, sizeof err) == 0);
    CHECK(hem_sdf_program_combine(HEM_SDFOP_SHELL, &c, NULL, 0.0, 0.03, &d, err, sizeof err) == 0);
    const HemSdf *ab[2] = {&sp, &bx};
    HemSdf s = node(HEM_SDF_SUBTRACT, 0, 0, 0);
    s.children = ab;
    s.n_children = 2;
    s.k = 0.04;
    const HemSdf *sc[1] = {&s};
    HemSdf sh = node(HEM_SDF_SHELL, 0, 0, 0);
    sh.children = sc;
    sh.n_children = 1;
    sh.a = 0.03;
    double worst = 0.0;
    for (int i = 0; i < 2000; ++i) {
        const double x[3] = {uniform() - 0.5, uniform() - 0.5, uniform() - 0.5};
        worst = fmax(worst, fabs(hem_sdf_program_eval(&d, x) - hem_sdf_eval(&sh, x)));
    }
    CHECK(worst <= 1e-12);
    HemSdfProgram bad;
    CHECK(hem_sdf_program_combine(HEM_SDFOP_SPHERE, &a, &b, 0, 0, &bad, err, sizeof err) == -1);
    hem_sdf_program_free(&a);
    hem_sdf_program_free(&b);
    hem_sdf_program_free(&c);
    hem_sdf_program_free(&d);
    /* a right-leaning chain of 20 unions needs a stack of 21: refused with a message */
    HemSdf nodes[20], leaves[20];
    const HemSdf *kids[20][2];
    for (int i = 0; i < 20; ++i) {
        leaves[i] = sp;
        nodes[i] = node(HEM_SDF_UNION, 0, 0, 0);
    }
    for (int i = 0; i < 20; ++i) {
        kids[i][0] = &leaves[i];
        kids[i][1] = i + 1 < 20 ? &nodes[i + 1] : &leaves[0];
        nodes[i].children = kids[i];
        nodes[i].n_children = 2;
    }
    err[0] = 0;
    CHECK(hem_sdf_program_build(&nodes[0], &a, err, sizeof err) == -1 && strstr(err, "stack"));
    /* the same unions as one n-ary node need a stack of 2 */
    const HemSdf *flat[20];
    for (int i = 0; i < 20; ++i) {
        flat[i] = &leaves[i];
    }
    HemSdf u = node(HEM_SDF_UNION, 0, 0, 0);
    u.children = flat;
    u.n_children = 20;
    CHECK(hem_sdf_program_build(&u, &a, err, sizeof err) == 0 && a.depth == 2);
    hem_sdf_program_free(&a);
}

int main(void) {
    RUN_TEST(test_primitives_and_booleans);
    RUN_TEST(test_profiles);
    RUN_TEST(test_combine_and_depth);
    return TEST_EXIT();
}
