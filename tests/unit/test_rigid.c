/*
 * Rigid-body dynamics on the world engine (docs/physics/rigid.md), against analytical
 * references with tolerances fixed from the scheme's error estimates: mass properties
 * (analytic and voxel), a projectile (the exact parabola), a hinged rigid pendulum (the
 * small-amplitude period and the large-amplitude period from the complete elliptic integral,
 * energy), a ball-jointed pendulum and a double pendulum, free tops (angular momentum,
 * energy, the precession of a symmetric top, the Dzhanibekov flip about the intermediate
 * axis), contacts (bounce heights e^2n h on the ground and on a box, sliding friction, a
 * resting stack, colliding spheres), kinematic and fixed bodies, the fields, a force density
 * coupled in from another module, determinism, checkpoints and refusals.
 *
 * usage: test_rigid [EXAMPLES_DIR]
 */
#include "hem_test.h"

#include "hem/hem.h"
#include "hem/world.h"
#include "rigid/rigid.h"
#include "world/modules.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI    3.14159265358979323846
#define G_STD 9.80665

/* ------------------------------------------------------------------ helpers */

static HemWorld *build(const char *json, char *err, size_t n) {
    HemScene s;
    if (hem_scene_parse_json(json, &s, err, n) != 0) {
        return NULL;
    }
    HemWorld *w = hem_world_from_scene(&s, err, n);
    hem_scene_free(&s);
    return w;
}

static HemWorld *must_build(const char *json) {
    char err[1024] = "";
    HemWorld *w = build(json, err, sizeof err);
    if (!w) {
        printf("  world refused: %s\n", err);
    }
    CHECK(w != NULL);
    return w;
}

static void *state_of(HemWorld *w) {
    for (int i = 0; w && i < hem_world_module_count(w); ++i) {
        void *st = rb_world_module(w, i, NULL);
        if (st) {
            return st;
        }
    }
    return NULL;
}

static int run(HemWorld *w, double t, double window) {
    while (hem_world_time(w) < t * (1.0 - 1e-12)) {
        const double left = t - hem_world_time(w);
        if (hem_world_step(w, left < window ? left : window) != 0) {
            printf("  step failed: %s\n", hem_world_error(w));
            return -1;
        }
    }
    return 0;
}

/* A scene: materials, objects, the rigid module's extra keys, extra top-level keys. */
static const char *scene(const char *objects, const char *physics, const char *extra) {
    static char json[32768];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"rb\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.5},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"steel\",\"eps_r\":1,\"mechanical\":{\"density\":7850}},"
             "{\"name\":\"water\",\"eps_r\":1,\"mechanical\":{\"density\":1000}},"
             "{\"name\":\"air\",\"eps_r\":1}],"
             "\"objects\":[%s],%s"
             "\"regions\":[{\"name\":\"r\",\"min\":[-2,-2,-2],\"max\":[2,2,2],\"cell\":0.2}],"
             "\"physics\":[{\"name\":\"rb\",\"kind\":\"rigid\",\"region\":\"r\",%s}]}",
             objects, extra ? extra : "", physics);
    return json;
}

static const double *series(void *st, const char *obj, size_t *n) {
    return rb_module_series(st, rb_module_body_find(st, obj), n);
}

/* Body-frame (object axes) components of a world vector at sample x. */
static void to_body(const double *x, const double v[3], double out[3]) {
    rb_quat_rotate_inv(x + 4, v, out);
}

/* Complete elliptic integral of the first kind K(k) by the arithmetic-geometric mean. */
static double ellip_k(double k) {
    double a = 1.0, b = sqrt(1.0 - k * k);
    for (int i = 0; i < 40 && fabs(a - b) > 1e-17 * a; ++i) {
        const double an = 0.5 * (a + b);
        b = sqrt(a * b);
        a = an;
    }
    return PI / (2.0 * a);
}

/* Mean period from the downward zero crossings of f (sampled every dt), interpolated
 * linearly; the number of periods measured in *count. */
static double period_of(const double *f, size_t n, double dt, int *count) {
    double first = -1.0, last = -1.0;
    int c = 0;
    for (size_t i = 1; i < n; ++i) {
        if (f[i - 1] > 0.0 && f[i] <= 0.0) {
            const double t = ((double)(i - 1) + f[i - 1] / (f[i - 1] - f[i])) * dt;
            if (first < 0.0) {
                first = t;
            } else {
                ++c;
            }
            last = t;
        }
    }
    *count = c;
    return c > 0 ? (last - first) / c : 0.0;
}

/* ------------------------------------------------------------------ mass properties */

static void write_cube_stl(const char *path, double lo, double hi) {
    FILE *f = fopen(path, "w");
    if (!f) {
        return;
    }
    /* 12 triangles of the cube [lo, hi]^3, outward normals */
    static const int faces[6][4][3] = {
        {{0, 0, 0}, {0, 1, 0}, {1, 1, 0}, {1, 0, 0}}, {{0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}},
        {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}}, {{0, 1, 0}, {0, 1, 1}, {1, 1, 1}, {1, 1, 0}},
        {{0, 0, 0}, {0, 0, 1}, {0, 1, 1}, {0, 1, 0}}, {{1, 0, 0}, {1, 1, 0}, {1, 1, 1}, {1, 0, 1}}};
    fprintf(f, "solid cube\n");
    for (int fc = 0; fc < 6; ++fc) {
        for (int t = 0; t < 2; ++t) {
            const int idx[3] = {0, 1 + t, 2 + t};
            fprintf(f, "facet normal 0 0 0\nouter loop\n");
            for (int v = 0; v < 3; ++v) {
                const int *p = faces[fc][idx[v]];
                fprintf(f, "vertex %.17g %.17g %.17g\n", p[0] ? hi : lo, p[1] ? hi : lo,
                        p[2] ? hi : lo);
            }
            fprintf(f, "endloop\nendfacet\n");
        }
    }
    fprintf(f, "endsolid cube\n");
    fclose(f);
}

static void test_mass_properties(void) {
    write_cube_stl("rigid_test_cube.stl", 0.0, 0.4);
    char json[16384];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"m\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.5},"
             "\"time\":{\"steps\":1},\"materials\":[{\"name\":\"water\",\"eps_r\":1,"
             "\"mechanical\":{\"density\":1000}}],"
             "\"objects\":["
             "{\"name\":\"bx\",\"type\":\"box\",\"material\":\"water\",\"min\":[-1,-1,-0.5],"
             "\"max\":[-0.6,-0.8,-0.2]},"
             "{\"name\":\"sp\",\"type\":\"sphere\",\"material\":\"water\",\"center\":[0.4,0.4,0.4],"
             "\"radius\":0.3},"
             "{\"name\":\"cy\",\"type\":\"cylinder\",\"material\":\"water\",\"center\":[-0.5,0.5,"
             "-0.5],\"radius\":0.2,\"height\":0.6,\"axis\":\"x\"},"
             "{\"name\":\"me\",\"type\":\"mesh\",\"material\":\"water\",\"file\":"
             "\"rigid_test_cube.stl\",\"translate\":[0.5,-1,-1]},"
             "{\"name\":\"ex\",\"type\":\"box\",\"material\":\"water\",\"min\":[-1,0.6,0.6],"
             "\"max\":[-0.9,0.7,0.7]}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[-1.2,-1.2,-1.2],\"max\":[1.2,1.2,1.2],"
             "\"cell\":0.025}],"
             "\"physics\":[{\"name\":\"rb\",\"kind\":\"rigid\",\"region\":\"r\",\"gravity\":"
             "\"none\",\"bodies\":[{\"entity\":\"bx\"},{\"entity\":\"sp\"},{\"entity\":\"cy\"},"
             "{\"entity\":\"me\"},{\"entity\":\"ex\",\"mass_properties\":\"explicit\",\"mass\":2,"
             "\"centre_of_mass\":[-0.95,0.65,0.62],\"inertia\":[3,4,5,0.5,0,0]}]}]}");
    HemScene s;
    char err[512] = "";
    if (hem_scene_parse_json(json, &s, err, sizeof err) != 0) {
        printf("  scene: %s\n", err);
        CHECK(0);
        return;
    }
    const double glo[3] = {-1.2, -1.2, -1.2}, ghi[3] = {1.2, 1.2, 1.2};
    const double gh[3] = {0.025, 0.025, 0.025};
    const HemGridSpec g = hem_region_grid(glo, ghi, gh);
    RbSetup *su =
        (RbSetup *)hem_rigid_prepare_config(&s, &s.world->physics[0], &g, err, sizeof err);
    CHECK(su != NULL);
    RbConfig cfg;
    if (!su || rb_config_parse(su, &cfg, err, sizeof err) != 0) {
        printf("  %s\n", err);
        CHECK(0);
        rb_setup_free(su);
        hem_scene_free(&s);
        return;
    }
    double m, c[3], I[6];
    /* analytic box */
    CHECK(rb_mass_properties(su, &cfg.body[0], &m, c, I, err, sizeof err) == 0);
    const double bm = 1000.0 * 0.4 * 0.2 * 0.3;
    CHECK_NEAR(m, bm, 1e-12 * bm);
    CHECK_NEAR(I[0], bm * (0.04 + 0.09) / 12.0, 1e-12);
    CHECK_NEAR(c[2], -0.35, 1e-15);
    /* voxel box: aligned with the cells, exact */
    cfg.body[0].mass_mode = RB_MASS_VOXEL;
    double vm, vc[3], vI[6];
    CHECK(rb_mass_properties(su, &cfg.body[0], &vm, vc, vI, err, sizeof err) == 0);
    double worst = fabs(vm - m) / m;
    for (int k = 0; k < 3; ++k) {
        worst = fmax(worst, fabs(vI[k] - I[k]) / I[k]);
        worst = fmax(worst, fabs(vc[k] - c[k]) / 0.025);
    }
    printf("  voxel box aligned with the cells against the analytic one: %.1e\n", worst);
    CHECK(worst < 1e-10);
    /* sphere, radius 12 cells: voxel against analytic */
    CHECK(rb_mass_properties(su, &cfg.body[1], &m, c, I, err, sizeof err) == 0);
    CHECK_NEAR(m, 1000.0 * 4.0 / 3.0 * PI * 0.027, 1e-9);
    cfg.body[1].mass_mode = RB_MASS_VOXEL;
    CHECK(rb_mass_properties(su, &cfg.body[1], &vm, vc, vI, err, sizeof err) == 0);
    const double em = fabs(vm - m) / m, ei = fabs(vI[0] - I[0]) / I[0];
    printf("  voxel sphere (radius 12 cells): mass %.2e, inertia %.2e off the exact values\n", em,
           ei);
    CHECK(em < 0.01);
    CHECK(ei < 0.02);
    /* cylinder along x: centre of mass half way, I_xx = m r^2 / 2 */
    CHECK(rb_mass_properties(su, &cfg.body[2], &m, c, I, err, sizeof err) == 0);
    CHECK_NEAR(c[0], -0.2, 1e-15);
    CHECK_NEAR(I[0], 0.5 * m * 0.04, 1e-12 * m);
    CHECK_NEAR(I[1], m * (3.0 * 0.04 + 0.36) / 12.0, 1e-12 * m);
    /* a mesh cube 0.4 m wide, 16 cells across: voxel sums, exact */
    CHECK(rb_mass_properties(su, &cfg.body[3], &m, c, I, err, sizeof err) == 0);
    const double cm = 1000.0 * 0.064;
    printf("  mesh cube: mass %.6g kg (exact %.6g), I_xx %.6g (exact %.6g)\n", m, cm, I[0],
           cm * 0.32 / 12.0);
    CHECK_NEAR(m, cm, 1e-9 * cm);
    CHECK_NEAR(I[0], cm * 0.32 / 12.0, 1e-9 * cm);
    CHECK_NEAR(c[0], 0.7, 1e-12);
    /* explicit values pass through */
    CHECK(rb_mass_properties(su, &cfg.body[4], &m, c, I, err, sizeof err) == 0);
    CHECK(m == 2.0 && c[2] == 0.62 && I[3] == 0.5);
    /* principal axes of the explicit tensor */
    RbWorld rw;
    if (rb_world_init(&rw, su, &cfg, err, sizeof err) == 0) {
        const RbBody *b = &rw.body[4];
        /* eigenvalues of [[3,0,0],[0,4,.5],[0,.5,5]]: 3, 4.5 -+ sqrt(0.5) */
        CHECK_NEAR(b->I[0], 3.0, 1e-12);
        CHECK_NEAR(b->I[1], 4.5 - sqrt(0.5), 1e-12);
        CHECK_NEAR(b->I[2], 4.5 + sqrt(0.5), 1e-12);
        rb_world_free(&rw);
    } else {
        printf("  %s\n", err);
        CHECK(0);
    }
    rb_config_free(&cfg);
    rb_setup_free(su);
    hem_scene_free(&s);
}

/* ------------------------------------------------------------------ projectile */

static void test_projectile(void) {
    /* standard gravity; then the environment's (a float field: g is that float exactly) */
    for (int env = 0; env < 2; ++env) {
        HemWorld *w = must_build(scene(
            "{\"name\":\"ball\",\"type\":\"sphere\",\"material\":\"steel\",\"center\":[-1,0,-1],"
            "\"radius\":0.05}",
            env ? "\"gravity\":\"environment\",\"bodies\":[{\"entity\":\"ball\",\"velocity\":[3,"
                  "0.5,4],\"angular_velocity\":[0,30,5]}]"
                : "\"gravity\":\"standard\",\"bodies\":[{\"entity\":\"ball\",\"velocity\":[3,0.5,"
                  "4],\"angular_velocity\":[0,30,5]}]",
            "\"environment\":{\"gravity\":{\"model\":\"uniform\",\"vector\":[0,0,-3.72076]}},"));
        void *st = state_of(w);
        if (!st) {
            hem_world_destroy(w);
            continue;
        }
        CHECK(run(w, 0.8, 0.1) == 0);
        const double g = env ? -(double)(float)3.72076 : -G_STD;
        size_t n = 0;
        const double *x = series(st, "ball", &n);
        double worst = 0.0, scale = 0.0;
        for (size_t i = 0; i < n; ++i) {
            const double *s = x + RB_SAMPLE * i;
            const double t = s[0];
            const double want[3] = {-1.0 + 3.0 * t, 0.5 * t, -1.0 + 4.0 * t + 0.5 * g * t * t};
            for (int k = 0; k < 3; ++k) {
                worst = fmax(worst, fabs(s[1 + k] - want[k]));
                scale = fmax(scale, fabs(s[1 + k] - x[1 + k]));
            }
        }
        RbReport r;
        rb_module_report(st, &r);
        printf("  projectile (%s gravity, spinning): %zu samples, largest error %.2e of %.2f m "
               "travelled; energy drift %.1e J of %.3g\n",
               env ? "environment" : "standard", n, worst, scale, r.stored - r.stored0, r.stored0);
        CHECK(n == 801);
        CHECK(worst <= 1e-12 * scale);
        CHECK(fabs(r.stored - r.stored0) <= 1e-12 * r.stored0);
        hem_world_destroy(w);
    }
}

/* ------------------------------------------------------------------ pendulums */

/* A rod 20 x 20 x 500 mm hanging from a joint at the origin, started theta0 from the vertical
 * about y. Returns the measured period; energy drift and joint error through the pointers. */
static double pendulum(const char *joint, double theta0, double dt, double t_end, double *de,
                       double *jerr, double *escale, double *I_out, double *mgd_out) {
    char phys[2048];
    const double d = 0.25, s = sin(theta0), c = cos(theta0);
    snprintf(phys, sizeof phys,
             "\"gravity\":\"standard\",\"time_step\":%.17g,\"bodies\":[{\"entity\":\"rod\","
             "\"position\":[%.17g,0,%.17g],\"orientation\":[%.17g,0,%.17g,0]}],"
             "\"joints\":[{\"kind\":\"%s\",\"body\":\"rod\",\"anchor\":[0,0,0],\"axis\":[0,1,0]}]",
             dt, -d * s, -d * c, cos(0.5 * theta0), sin(0.5 * theta0), joint);
    HemWorld *w = must_build(scene(
        "{\"name\":\"rod\",\"type\":\"box\",\"material\":\"steel\",\"min\":[-0.01,-0.01,-0.5],"
        "\"max\":[0.01,0.01,0]}",
        phys, NULL));
    void *st = state_of(w);
    if (!st) {
        hem_world_destroy(w);
        return 0.0;
    }
    const double m = 7850.0 * 0.02 * 0.02 * 0.5;
    const double I = m * (0.02 * 0.02 + 0.25) / 12.0 + m * d * d;
    *I_out = I;
    *mgd_out = m * G_STD * d;
    CHECK(run(w, t_end, 0.25) == 0);
    size_t n = 0;
    const double *x = series(st, "rod", &n);
    double *th = (double *)malloc((n ? n : 1) * sizeof(double));
    const double e0 = x[14] + x[15];
    *de = *jerr = 0.0;
    *escale = m * G_STD * d * (1.0 - c);
    for (size_t i = 0; th && i < n; ++i) {
        const double *p = x + RB_SAMPLE * i;
        th[i] = atan2(-p[1], -p[3]);
        *de = fmax(*de, fabs(p[14] + p[15] - e0));
        /* the hinge point: the rod's top centre, d above the com along the rod */
        double up[3] = {0.0, 0.0, d}, top[3];
        rb_quat_rotate(p + 4, up, top);
        const double e =
            sqrt((p[1] + top[0]) * (p[1] + top[0]) + (p[2] + top[1]) * (p[2] + top[1]) +
                 (p[3] + top[2]) * (p[3] + top[2]));
        *jerr = fmax(*jerr, e);
    }
    int count = 0;
    const double T = th ? period_of(th, n, dt, &count) : 0.0;
    CHECK(count >= 2);
    free(th);
    hem_world_destroy(w);
    return T;
}

static void test_pendulum(void) {
    double de, jerr, es, I, mgd;
    /* small amplitude */
    const double t0 = 0.02;
    const double Ts = pendulum("hinge", t0, 1e-4, 4.0, &de, &jerr, &es, &I, &mgd);
    const double T0 = 2.0 * PI * sqrt(I / mgd);
    const double Tex = 4.0 * sqrt(I / mgd) * ellip_k(sin(0.5 * t0));
    printf("  hinge, 0.02 rad: period %.9f s, small-amplitude formula %.9f s (%.2e), exact "
           "%.9f s (%.2e); joint error %.1e m\n",
           Ts, T0, Ts / T0 - 1.0, Tex, Ts / Tex - 1.0, jerr);
    CHECK(fabs(Ts / Tex - 1.0) < 1e-5);
    CHECK(fabs(Ts / T0 - 1.0) < t0 * t0 / 16.0 + 1e-5);
    CHECK(jerr < 1e-9);
    /* large amplitude: the complete elliptic integral */
    const double tl = 2.5;
    const double Tl = pendulum("hinge", tl, 1e-4, 6.0, &de, &jerr, &es, &I, &mgd);
    const double Tel = 4.0 * sqrt(I / mgd) * ellip_k(sin(0.5 * tl));
    printf("  hinge, 2.5 rad: period %.9f s, elliptic integral %.9f s (%.2e); energy drift "
           "%.1e of %.3g J; joint error %.1e m\n",
           Tl, Tel, Tl / Tel - 1.0, de / es, es, jerr);
    CHECK(fabs(Tl / Tel - 1.0) < 1e-4);
    CHECK(de < 1e-6 * es);
    CHECK(jerr < 1e-9);
    /* a ball joint swinging in a plane is the same pendulum */
    const double Tb = pendulum("ball", tl, 1e-4, 6.0, &de, &jerr, &es, &I, &mgd);
    printf("  ball joint, 2.5 rad: period %.9f s (%.2e from the elliptic integral); energy drift "
           "%.1e; joint error %.1e m\n",
           Tb, Tb / Tel - 1.0, de / es, jerr);
    CHECK(fabs(Tb / Tel - 1.0) < 1e-4);
    CHECK(de < 1e-6 * es);
    CHECK(jerr < 1e-9);
}

static void test_double_pendulum(void) {
    /* two rods: the first hinged to the world at the origin, the second hinged to its end, both
     * started horizontal; chaotic, but energy and the joints hold */
    HemWorld *w = must_build(scene(
        "{\"name\":\"a\",\"type\":\"box\",\"material\":\"steel\",\"min\":[0,-0.01,-0.01],"
        "\"max\":[0.4,0.01,0.01]},"
        "{\"name\":\"b\",\"type\":\"box\",\"material\":\"steel\",\"min\":[0.4,-0.01,-0.01],"
        "\"max\":[0.7,0.01,0.01]}",
        "\"gravity\":\"standard\",\"time_step\":1e-4,\"bodies\":[{\"entity\":\"a\"},"
        "{\"entity\":\"b\"}],\"joints\":[{\"kind\":\"hinge\",\"body\":\"a\",\"anchor\":[0,0,0],"
        "\"axis\":[0,1,0]},{\"kind\":\"hinge\",\"body\":\"b\",\"other\":\"a\",\"anchor\":[0.4,0,"
        "0],\"axis\":[0,1,0]}]",
        NULL));
    void *st = state_of(w);
    if (!st) {
        hem_world_destroy(w);
        return;
    }
    double worst = 0.0, jw = 0.0;
    RbReport r;
    for (int k = 1; k <= 20; ++k) {
        CHECK(run(w, 0.1 * k, 0.1) == 0);
        rb_module_report(st, &r);
        worst = fmax(worst, fabs(r.stored - r.stored0));
        jw = fmax(jw, r.joint_error);
    }
    const double scale = 7850.0 * 0.02 * 0.02 * (0.4 * 0.2 + 0.3 * 0.55) * G_STD;
    printf("  double pendulum, 2 s: energy drift %.1e of %.3g J, joint error %.1e\n", worst / scale,
           scale, jw);
    CHECK(worst < 1e-5 * scale);
    CHECK(jw < 1e-9);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ free tops */

static void free_top(const double w0[3], double dt, double t_end, double *flip_min, double *de,
                     double *dl, double *stay) {
    char phys[1024];
    snprintf(phys, sizeof phys,
             "\"gravity\":\"none\",\"time_step\":%.17g,\"bodies\":[{\"entity\":\"top\","
             "\"angular_velocity\":[%.17g,%.17g,%.17g]}]",
             dt, w0[0], w0[1], w0[2]);
    /* 0.1 x 0.2 x 0.3 m: I_xx > I_yy > I_zz */
    HemWorld *w = must_build(scene("{\"name\":\"top\",\"type\":\"box\",\"material\":\"water\","
                                   "\"min\":[-0.05,-0.1,-0.15],\"max\":[0.05,0.1,0.15]}",
                                   phys, NULL));
    void *st = state_of(w);
    if (!st) {
        hem_world_destroy(w);
        return;
    }
    CHECK(run(w, t_end, 1.0) == 0);
    const double m = 1000.0 * 0.006;
    const double I[3] = {m * 0.13 / 12.0, m * 0.10 / 12.0, m * 0.05 / 12.0};
    size_t n = 0;
    const double *x = series(st, "top", &n);
    int axis = 0;
    for (int k = 1; k < 3; ++k) {
        if (fabs(w0[k]) > fabs(w0[axis])) {
            axis = k;
        }
    }
    double L0 = 0.0, E0 = 0.0;
    *flip_min = 1e300;
    *de = *dl = 0.0;
    *stay = 1e300;
    for (size_t i = 0; i < n; ++i) {
        const double *p = x + RB_SAMPLE * i;
        double wb[3];
        to_body(p, p + 11, wb);
        double L2 = 0.0, E = 0.0;
        for (int k = 0; k < 3; ++k) {
            L2 += (I[k] * wb[k]) * (I[k] * wb[k]);
            E += 0.5 * I[k] * wb[k] * wb[k];
        }
        const double L = sqrt(L2);
        if (i == 0) {
            L0 = L;
            E0 = E;
        }
        *dl = fmax(*dl, fabs(L - L0) / L0);
        *de = fmax(*de, fabs(E - E0) / E0);
        *flip_min = fmin(*flip_min, wb[axis] / w0[axis]);
        *stay = fmin(*stay, fabs(wb[axis] / w0[axis]));
    }
    hem_world_destroy(w);
}

static void test_free_top(void) {
    double fmin_, de, dl, stay;
    /* the intermediate axis (y) is unstable: the spin flips over and back (Dzhanibekov) */
    const double wy[3] = {0.01, 10.0, 0.01};
    free_top(wy, 2e-4, 8.0, &fmin_, &de, &dl, &stay);
    printf("  free top about the intermediate axis: spin component reaches %.3f of its start "
           "(a flip), |L| within %.1e, energy within %.1e\n",
           fmin_, dl, de);
    CHECK(fmin_ < -0.99);
    CHECK(dl < 1e-12);
    CHECK(de < 1e-4);
    /* the largest and the smallest axes are stable */
    const double wx[3] = {10.0, 0.01, 0.01}, wz[3] = {0.01, 0.01, 10.0};
    free_top(wx, 2e-4, 8.0, &fmin_, &de, &dl, &stay);
    printf("  about the largest axis: the spin stays above %.4f of its start; |L| %.1e, energy "
           "%.1e\n",
           stay, dl, de);
    CHECK(stay > 0.999);
    CHECK(dl < 1e-12);
    CHECK(de < 1e-4);
    free_top(wz, 2e-4, 8.0, &fmin_, &de, &dl, &stay);
    printf("  about the smallest axis: the spin stays above %.4f of its start; |L| %.1e, energy "
           "%.1e\n",
           stay, dl, de);
    CHECK(stay > 0.999);
    CHECK(dl < 1e-12);
    CHECK(de < 1e-4);
}

static void test_symmetric_top(void) {
    /* a cylinder (I1 = I2) spinning at w3 about its axis with a small wobble: in the body frame
     * the transverse angular velocity turns at Omega = (I3 - I1) / I1 w3 */
    const double r = 0.1, h = 0.05, w3 = 20.0;
    char phys[512];
    snprintf(phys, sizeof phys,
             "\"gravity\":\"none\",\"time_step\":5e-4,\"bodies\":[{\"entity\":\"disc\","
             "\"angular_velocity\":[0.5,0,%.17g]}]",
             w3);
    HemWorld *w = must_build(scene("{\"name\":\"disc\",\"type\":\"cylinder\",\"material\":"
                                   "\"water\",\"center\":[0,0,0],\"radius\":0.1,\"height\":0.05,"
                                   "\"axis\":\"z\"}",
                                   phys, NULL));
    void *st = state_of(w);
    if (!st) {
        hem_world_destroy(w);
        return;
    }
    CHECK(run(w, 3.0, 1.0) == 0);
    const double I1 = (3.0 * r * r + h * h) / 12.0, I3 = 0.5 * r * r; /* per kg */
    const double Om = (I3 - I1) / I1 * w3;
    size_t n = 0;
    const double *x = series(st, "disc", &n);
    double *wx = (double *)malloc((n ? n : 1) * sizeof(double));
    for (size_t i = 0; wx && i < n; ++i) {
        double wb[3];
        to_body(x + RB_SAMPLE * i, x + RB_SAMPLE * i + 11, wb);
        wx[i] = wb[0];
    }
    int count = 0;
    const double T = wx ? period_of(wx, n, 5e-4, &count) : 0.0;
    free(wx);
    printf("  symmetric top: body-frame precession period %.8f s, (I3 - I1) / I1 w3 gives %.8f s "
           "(%.1e, %d periods)\n",
           T, 2.0 * PI / Om, T * Om / (2.0 * PI) - 1.0, count);
    CHECK(count >= 3);
    CHECK(fabs(T * Om / (2.0 * PI) - 1.0) < 1e-4);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ contacts */

/* Apex heights of a ball dropped from h above a surface at height z0: n apexes after bounces. */
static int apexes(void *st, const char *obj, double z0, double r, double *ap, int want) {
    size_t n = 0;
    const double *x = series(st, obj, &n);
    int got = 0, rising = 0;
    for (size_t i = 1; i + 1 < n && got < want; ++i) {
        const double zp = x[RB_SAMPLE * (i - 1) + 3], z = x[RB_SAMPLE * i + 3];
        const double zn = x[RB_SAMPLE * (i + 1) + 3];
        if (z > zp) {
            rising = 1;
        }
        if (rising && z >= zp && z > zn) {
            ap[got++] = z - r - z0;
            rising = 0;
        }
    }
    return got;
}

static void test_bounce(void) {
    const double h = 1.0, r = 0.05, e = 0.8, dt = 1e-4;
    char obj[512], phys[512];
    snprintf(obj, sizeof obj,
             "{\"name\":\"ball\",\"type\":\"sphere\",\"material\":\"water\",\"center\":[0,0,%.17g],"
             "\"radius\":%.17g}",
             -1.5 + h + r, r);
    snprintf(phys, sizeof phys,
             "\"gravity\":\"standard\",\"time_step\":%g,\"ground\":true,\"ground_height\":-1.5,"
             "\"bodies\":[{\"entity\":\"ball\",\"restitution\":%g}]",
             dt, e);
    HemWorld *w = must_build(scene(obj, phys, NULL));
    void *st = state_of(w);
    if (!st) {
        hem_world_destroy(w);
        return;
    }
    CHECK(run(w, 2.1, 0.1) == 0);
    double ap[3] = {0.0, 0.0, 0.0};
    const int got = apexes(st, "ball", -1.5, r, ap, 3);
    const double V = sqrt(2.0 * G_STD * h), slop = 1e-3 * 2.0 * r;
    const double tol = 2.0 * (V * dt + slop);
    RbReport rep;
    rb_module_report(st, &rep);
    const double m = 1000.0 * 4.0 / 3.0 * PI * r * r * r;
    printf("  ball (e = 0.8) from 1 m: apexes %.5f, %.5f, %.5f m against e^2n h = %.5f, %.5f, "
           "%.5f (tolerance %.1e = twice a step's fall plus the slop); contacts took %.4f J, "
           "budget residual %.1e J of %.3g\n",
           ap[0], ap[1], ap[2], e * e * h, pow(e, 4) * h, pow(e, 6) * h, tol, rep.lost_contacts,
           rep.residual, m * G_STD * h);
    CHECK(got == 3);
    for (int i = 0; i < 3; ++i) {
        CHECK(fabs(ap[i] - pow(e, 2.0 * (i + 1)) * h) < tol);
    }
    /* each impact costs (1 - e^2) of the energy before it; the residual is at most one step's
     * travel times the weight per impact */
    CHECK(fabs(rep.residual) < 4.0 * m * G_STD * (V * dt + slop));
    hem_world_destroy(w);
}

static void test_sphere_on_box(void) {
    /* the same ball on a fixed steel block */
    const double h = 0.8, r = 0.05, e = 0.6, dt = 1e-4;
    char obj[1024], phys[512];
    snprintf(obj, sizeof obj,
             "{\"name\":\"ball\",\"type\":\"sphere\",\"material\":\"water\",\"center\":[0.03,0,"
             "%.17g],\"radius\":%.17g},"
             "{\"name\":\"table\",\"type\":\"box\",\"material\":\"steel\",\"min\":[-0.5,-0.5,-1],"
             "\"max\":[0.5,0.5,-0.8]}",
             -0.8 + h + r, r);
    snprintf(phys, sizeof phys,
             "\"gravity\":\"standard\",\"time_step\":%g,\"bodies\":[{\"entity\":\"ball\","
             "\"restitution\":%g},{\"entity\":\"table\",\"motion\":\"fixed\",\"restitution\":1}]",
             dt, e);
    HemWorld *w = must_build(scene(obj, phys, NULL));
    void *st = state_of(w);
    if (!st) {
        hem_world_destroy(w);
        return;
    }
    CHECK(run(w, 1.0, 0.1) == 0);
    double ap[1] = {0.0};
    const int got = apexes(st, "ball", -0.8, r, ap, 1);
    const double tol = 2.0 * (sqrt(2.0 * G_STD * h) * dt + 1e-3 * 2.0 * r);
    printf("  ball (e = 0.6) on a fixed box from 0.8 m: apex %.5f m against e^2 h = %.5f "
           "(tolerance %.1e)\n",
           ap[0], e * e * h, tol);
    CHECK(got == 1 && fabs(ap[0] - e * e * h) < tol);
    hem_world_destroy(w);
}

static void test_friction(void) {
    /* a box slides at 2 m/s on the ground with mu = 0.3: it stops after v^2 / (2 mu g) */
    const double v0 = 2.0, mu = 0.3, dt = 1e-4;
    char phys[512];
    snprintf(phys, sizeof phys,
             "\"gravity\":\"standard\",\"time_step\":%g,\"ground\":true,\"ground_height\":-1,"
             "\"bodies\":[{\"entity\":\"blk\",\"velocity\":[%g,0,0],\"friction\":%g}]",
             dt, v0, mu);
    HemWorld *w = must_build(scene("{\"name\":\"blk\",\"type\":\"box\",\"material\":\"steel\","
                                   "\"min\":[-1.5,-0.1,-1],\"max\":[-1.3,0.1,-0.9]}",
                                   phys, NULL));
    void *st = state_of(w);
    if (!st) {
        hem_world_destroy(w);
        return;
    }
    CHECK(run(w, 1.2, 0.1) == 0);
    size_t n = 0;
    const double *x = series(st, "blk", &n);
    const double *last = x + RB_SAMPLE * (n - 1);
    const double dist = last[1] - x[1], want = v0 * v0 / (2.0 * mu * G_STD);
    const double speed = sqrt(last[8] * last[8] + last[9] * last[9] + last[10] * last[10]);
    printf("  box sliding at 2 m/s, mu 0.3: stops after %.5f m (v^2 / 2 mu g = %.5f, %.1e), "
           "then rests at %.1e m/s\n",
           dist, want, dist / want - 1.0, speed);
    CHECK(fabs(dist / want - 1.0) < 1e-3);
    CHECK(speed < 1e-6);
    hem_world_destroy(w);
}

static void test_stack(void) {
    /* a 0.2 m cube on the ground and a 0.1 m cube on it come to rest and stay */
    HemWorld *w = must_build(
        scene("{\"name\":\"low\",\"type\":\"box\",\"material\":\"steel\",\"min\":[-0.1,-0.1,-1],"
              "\"max\":[0.1,0.1,-0.8]},"
              "{\"name\":\"up\",\"type\":\"box\",\"material\":\"water\",\"min\":[-0.03,-0.05,-0.8],"
              "\"max\":[0.07,0.05,-0.7]}",
              "\"gravity\":\"standard\",\"time_step\":1e-3,\"ground\":true,\"ground_height\":-1,"
              "\"bodies\":[{\"entity\":\"low\"},{\"entity\":\"up\"}]",
              NULL));
    void *st = state_of(w);
    if (!st) {
        hem_world_destroy(w);
        return;
    }
    CHECK(run(w, 2.0, 0.1) == 0);
    const RbWorld *rw = rb_module_world(st);
    const double slop = 1e-3 * 0.1;
    double worst_v = 0.0;
    for (int i = 0; i < 2; ++i) {
        double wv[3];
        rb_omega(&rw->body[i], wv);
        worst_v = fmax(worst_v, sqrt(rw->body[i].v[0] * rw->body[i].v[0] +
                                     rw->body[i].v[1] * rw->body[i].v[1] +
                                     rw->body[i].v[2] * rw->body[i].v[2]));
        worst_v = fmax(worst_v, 0.1 * sqrt(wv[0] * wv[0] + wv[1] * wv[1] + wv[2] * wv[2]));
    }
    const double z0 = rw->body[0].x[2] - (-0.9), z1 = rw->body[1].x[2] - (-0.75);
    printf("  stack of two boxes after 2 s: heights off by %.1e and %.1e m (slop %.0e), largest "
           "speed %.1e m/s, sideways drift %.1e m\n",
           z0, z1, slop, worst_v, fabs(rw->body[1].x[0] - 0.02));
    CHECK(fabs(z0) < 3.0 * slop);
    CHECK(fabs(z1) < 5.0 * slop);
    CHECK(worst_v < 1e-3);
    CHECK(fabs(rw->body[1].x[0] - 0.02) < 1e-3);
    hem_world_destroy(w);
}

static void test_spheres_collide(void) {
    /* head on: e = 0.9 (0.9 x 1); then glancing, elastic and frictionless */
    HemWorld *w = must_build(scene(
        "{\"name\":\"a\",\"type\":\"sphere\",\"material\":\"steel\",\"center\":[-1,0,0],"
        "\"radius\":0.1},"
        "{\"name\":\"b\",\"type\":\"sphere\",\"material\":\"steel\",\"center\":[0,0,0],"
        "\"radius\":0.1}",
        "\"gravity\":\"none\",\"time_step\":1e-3,\"bodies\":[{\"entity\":\"a\",\"velocity\":[1,0,"
        "0],\"restitution\":0.9,\"friction\":0},{\"entity\":\"b\",\"restitution\":1,"
        "\"friction\":0}]",
        NULL));
    void *st = state_of(w);
    if (st) {
        CHECK(run(w, 1.5, 0.1) == 0);
        const RbWorld *rw = rb_module_world(st);
        const double va = rw->body[0].v[0], vb = rw->body[1].v[0];
        printf("  head-on spheres, e = 0.9: velocities %.12f and %.12f (exact 0.05 and 0.95), "
               "momentum change %.1e\n",
               va, vb, va + vb - 1.0);
        CHECK(fabs(va - 0.05) < 1e-12 && fabs(vb - 0.95) < 1e-12);
        CHECK(fabs(va + vb - 1.0) < 1e-14);
    }
    hem_world_destroy(w);
    w = must_build(scene(
        "{\"name\":\"a\",\"type\":\"sphere\",\"material\":\"steel\",\"center\":[-1,0.08,0],"
        "\"radius\":0.1},"
        "{\"name\":\"b\",\"type\":\"sphere\",\"material\":\"steel\",\"center\":[0,0,0],"
        "\"radius\":0.1}",
        "\"gravity\":\"none\",\"time_step\":1e-3,\"bodies\":[{\"entity\":\"a\",\"velocity\":[1,0,"
        "0],\"restitution\":1,\"friction\":0},{\"entity\":\"b\",\"restitution\":1,"
        "\"friction\":0}]",
        NULL));
    st = state_of(w);
    if (st) {
        RbReport r0, r1;
        rb_module_report(st, &r0);
        CHECK(run(w, 1.5, 0.1) == 0);
        rb_module_report(st, &r1);
        const RbWorld *rw = rb_module_world(st);
        const double dp = fabs(r1.momentum[0] - r0.momentum[0]) + fabs(r1.momentum[1]);
        printf("  glancing elastic spheres: b moves off at %.4f, %.4f m/s; kinetic energy kept "
               "to %.1e, momentum to %.1e\n",
               rw->body[1].v[0], rw->body[1].v[1], fabs(r1.kinetic / r0.kinetic - 1.0),
               dp / r0.momentum[0]);
        CHECK(rw->body[1].v[0] > 0.1 && rw->body[1].v[1] < -0.05);
        CHECK(fabs(r1.kinetic / r0.kinetic - 1.0) < 1e-12);
        CHECK(dp < 1e-12 * r0.momentum[0]);
    }
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ kinematic and fixed */

static void test_kinematic(void) {
    HemWorld *w = must_build(
        scene("{\"name\":\"k\",\"type\":\"box\",\"material\":\"steel\",\"min\":[-1,-0.1,-0.1],"
              "\"max\":[-0.8,0.1,0.1]},"
              "{\"name\":\"f\",\"type\":\"box\",\"material\":\"steel\",\"min\":[0.5,0.5,0.5],"
              "\"max\":[0.7,0.7,0.7]}",
              "\"gravity\":\"standard\",\"bodies\":[{\"entity\":\"k\",\"motion\":\"kinematic\","
              "\"velocity\":[0.5,0,0],\"angular_velocity\":[0,0,2]},{\"entity\":\"f\",\"motion\":"
              "\"fixed\",\"velocity\":[1,1,1]}]",
              NULL));
    void *st = state_of(w);
    if (!st) {
        hem_world_destroy(w);
        return;
    }
    CHECK(run(w, 1.0, 0.25) == 0);
    const RbWorld *rw = rb_module_world(st);
    double q[4];
    rb_object_quat(&rw->body[0], q);
    const double angle = 2.0 * atan2(sqrt(q[1] * q[1] + q[2] * q[2] + q[3] * q[3]), q[0]);
    printf("  kinematic body: at %.12f m, turned %.12f rad (0.4 and 2 exactly); fixed body at "
           "%.3f %.3f %.3f\n",
           rw->body[0].x[0] + 0.9, angle, rw->body[1].x[0], rw->body[1].x[1], rw->body[1].x[2]);
    CHECK(fabs(rw->body[0].x[0] + 0.9 - 0.5) < 1e-12);
    CHECK(fabs(angle - 2.0) < 1e-12);
    CHECK(rw->body[1].x[0] == 0.6 && rw->body[1].x[1] == 0.6 && rw->body[1].x[2] == 0.6);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ fields */

static void test_fields(void) {
    HemWorld *w = must_build(
        scene("{\"name\":\"s\",\"type\":\"sphere\",\"material\":\"steel\",\"center\":[0.1,0.1,0.1],"
              "\"radius\":0.5}",
              "\"gravity\":\"none\",\"bodies\":[{\"entity\":\"s\",\"velocity\":[1,2,3],"
              "\"angular_velocity\":[0,0,4]}]",
              NULL));
    void *st = state_of(w);
    if (!st) {
        hem_world_destroy(w);
        return;
    }
    CHECK(run(w, 0.1, 0.1) == 0);
    const int fid = hem_world_find_field(w, "rb.body_id"),
              fv = hem_world_find_field(w, "rb.velocity");
    CHECK(fid >= 0 && fv >= 0);
    /* the cell centred at (0.5, 0.3, 0.3) is inside; one far away is not */
    const double p[3] = {0.5, 0.3, 0.3}, far[3] = {1.9, 1.9, 1.9};
    double id = 0.0, idf = 1.0, u[3];
    hem_world_field_at(w, fid, 0, p, &id);
    hem_world_field_at(w, fid, 0, far, &idf);
    for (int c = 0; c < 3; ++c) {
        hem_world_field_at(w, fv, c, p, &u[c]);
    }
    const RbWorld *rw = rb_module_world(st);
    const double *x = rw->body[0].x;
    const double want[3] = {1.0 - 4.0 * (p[1] - x[1]), 2.0 + 4.0 * (p[0] - x[0]), 3.0};
    const double err = fmax(fabs(u[0] - want[0]), fmax(fabs(u[1] - want[1]), fabs(u[2] - want[2])));
    printf("  fields: body_id %g inside, %g outside; velocity off v + w x r by %.1e m/s\n", id, idf,
           err);
    CHECK(id == 1.0 && idf == 0.0);
    CHECK(err < 1e-5);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ coupled force density */

typedef struct Push {
    int f;
    HemWorld *w;
    double fx, c, y0;
} Push;

static int push_create(HemWorld *w, int self, const void *config, void **state, char *err,
                       size_t n) {
    (void)self;
    (void)err;
    (void)n;
    Push *p = (Push *)calloc(1, sizeof *p);
    memcpy(p, config, sizeof *p);
    p->w = w;
    *state = p;
    return 0;
}

static int push_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    (void)err;
    (void)n;
    Push *p = (Push *)st;
    p->f = hem_world_provide(w, self, "f", "N/m^3", HEM_LOC_CELL, 3);
    return p->f < 0 ? -1 : 0;
}

static int push_setup(void *st, HemWorld *w, char *err, size_t n) {
    (void)err;
    (void)n;
    Push *p = (Push *)st;
    HemFieldInfo fi;
    hem_world_field_info(w, p->f, &fi);
    const HemGridSpec *g = hem_world_region_grid(w, fi.region);
    float *f = hem_world_field_data(w, p->f);
    const size_t nc = (size_t)g->n[0] * g->n[1] * g->n[2];
    for (size_t q = 0; q < nc; ++q) {
        const size_t j = (q / g->n[0]) % g->n[1];
        const double y = g->origin[1] + ((double)j + 0.5) * g->cell[1];
        f[q] = (float)p->fx;
        f[nc + q] = 0.0f;
        f[2 * nc + q] = (float)(p->c * (y - p->y0));
    }
    return 0;
}

static void push_destroy(void *st) {
    free(st);
}

static void test_force_coupling(void) {
    /* a uniform push along x and a twist about x (f_z = c (y - y0)) on a box aligned with the
     * cells, no gravity: the force is f V over its cells, the torque c sum (y - y0)^2 V, and
     * the work of the force is the kinetic energy it gives */
    const char *json = scene("{\"name\":\"blk\",\"type\":\"box\",\"material\":\"water\","
                             "\"min\":[-0.4,-0.2,-0.2],\"max\":[0.4,0.2,0.2]}",
                             "\"gravity\":\"none\",\"time_step\":1e-3,\"bodies\":[{\"entity\":"
                             "\"blk\"}]",
                             NULL);
    HemScene s;
    char err[512] = "";
    CHECK(hem_scene_parse_json(json, &s, err, sizeof err) == 0);
    HemWorld *w = hem_world_create();
    const double glo[3] = {-2.0, -2.0, -2.0}, ghi[3] = {2.0, 2.0, 2.0}, gh[3] = {0.1, 0.1, 0.1};
    const HemGridSpec g = hem_region_grid(glo, ghi, gh);
    const int reg = hem_world_add_region(w, "r", &g);
    const HemModuleClass push = {HEM_MODULE_CLASS_HEADER, .name = "push",
                                 .create = push_create,   .declare = push_declare,
                                 .setup = push_setup,     .destroy = push_destroy};
    const Push cfg = {0, NULL, 50.0, 400.0, 0.0};
    CHECK(hem_world_add_module(w, &push, "push", reg, &cfg) >= 0);
    RbSetup *su =
        (RbSetup *)hem_rigid_prepare_config(&s, &s.world->physics[0], &g, err, sizeof err);
    CHECK(su != NULL);
    if (!su) {
        hem_world_destroy(w);
        hem_scene_free(&s);
        return;
    }
    su->coupled_force = 1;
    const int mi = hem_world_add_module(w, &hem_rigid_module, "rb", reg, su);
    rb_setup_free(su);
    HemCouplingDesc d;
    memset(&d, 0, sizeof d);
    d.from = "push.f";
    d.to = "rb.force_density";
    d.kind = HEM_COUPLE_DIRECT;
    d.transfer = HEM_TRANSFER_CONSERVATIVE;
    CHECK(mi >= 0 && hem_world_couple(w, &d) >= 0);
    if (hem_world_setup(w) != 0) {
        printf("  setup: %s\n", hem_world_error(w));
        CHECK(0);
        hem_world_destroy(w);
        hem_scene_free(&s);
        return;
    }
    void *st = rb_world_module(w, mi, NULL);
    CHECK(hem_world_step(w, 0.01) == 0);
    const RbWorld *rw = rb_module_world(st);
    const double V = 0.001, cells = 8.0 * 4.0 * 4.0;
    const double Fx = 50.0 * V * cells;
    /* sum over the cells of (y - y0)^2: four layers at y = -0.15 .. 0.15, 8 x 4 cells each */
    const double sy2 = 8.0 * 4.0 * 2.0 * (0.15 * 0.15 + 0.05 * 0.05);
    const double Tx = 400.0 * V * sy2;
    const RbBody *b = &rw->body[0];
    printf("  coupled force density: force %.9g N (f V over its cells: %.9g), torque %.9g N m "
           "(%.9g)\n",
           b->F[0], Fx, b->T[0], Tx);
    CHECK(fabs(b->F[0] - Fx) < 1e-6 * Fx);
    CHECK(fabs(b->T[0] - Tx) < 1e-5 * Tx);
    CHECK(fabs(b->F[1]) + fabs(b->F[2]) < 1e-6 * Fx);
    /* the push for a while: work in = kinetic energy gained, budget closed */
    CHECK(run(w, 0.3, 0.01) == 0);
    RbReport r;
    rb_module_report(st, &r);
    HemModuleStats ms;
    hem_world_module_stats(w, mi, &ms);
    printf("  after 0.3 s: work of the coupled forces %.9g J, kinetic energy %.9g J, residual "
           "%.1e J\n",
           ms.energy_in, r.kinetic, r.residual);
    CHECK(ms.energy_in > 0.0 && fabs(r.residual) < 1e-6 * ms.energy_in);
    hem_world_destroy(w);
    hem_scene_free(&s);
}

/* ------------------------------------------------------------------ determinism, checkpoints */

static const char *busy_scene(void) {
    return scene(
        "{\"name\":\"rod\",\"type\":\"box\",\"material\":\"steel\",\"min\":[-0.01,-0.01,-0.5],"
        "\"max\":[0.01,0.01,0]},"
        "{\"name\":\"ball\",\"type\":\"sphere\",\"material\":\"water\",\"center\":[1,0,-0.5],"
        "\"radius\":0.08},"
        "{\"name\":\"blk\",\"type\":\"box\",\"material\":\"steel\",\"min\":[0.9,-0.1,-1],"
        "\"max\":[1.1,0.1,-0.8]},"
        "{\"name\":\"can\",\"type\":\"cylinder\",\"material\":\"water\",\"center\":[-1,0,-0.9],"
        "\"radius\":0.1,\"height\":0.2,\"axis\":\"z\"}",
        "\"gravity\":\"environment\",\"time_step\":1e-3,\"ground\":true,\"ground_height\":-1,"
        "\"bodies\":[{\"entity\":\"rod\",\"angular_velocity\":[0,3,0]},{\"entity\":\"ball\","
        "\"restitution\":0.7,\"angular_velocity\":[1,2,3]},{\"entity\":\"blk\",\"velocity\":[0.3,"
        "0,0]},{\"entity\":\"can\",\"velocity\":[0.5,0.2,0],\"linear_damping\":0.1}],"
        "\"joints\":[{\"kind\":\"hinge\",\"body\":\"rod\",\"anchor\":[0,0,0],\"axis\":[0,1,0]}]",
        "\"environment\":{\"gravity\":{\"model\":\"uniform\",\"vector\":[0,0,-9.81]}},");
}

static void test_checkpoint(void) {
    HemWorld *a = must_build(busy_scene());
    HemWorld *b = must_build(busy_scene());
    HemWorld *c = must_build(busy_scene());
    if (!a || !b || !c) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        hem_world_destroy(c);
        return;
    }
    CHECK(run(a, 0.5, 0.05) == 0);
    CHECK(run(c, 0.5, 0.05) == 0);
    void *blob = NULL, *blob_c = NULL;
    size_t size = 0, size_c = 0;
    CHECK(hem_world_save_memory(a, &blob, &size) == 0);
    CHECK(hem_world_save_memory(c, &blob_c, &size_c) == 0);
    const int det = size == size_c && memcmp(blob, blob_c, size) == 0;
    CHECK(hem_world_load_memory(b, blob, size) == 0);
    CHECK(run(a, 1.0, 0.05) == 0);
    CHECK(run(b, 1.0, 0.05) == 0);
    void *ba = NULL, *bb = NULL;
    size_t sa = 0, sb = 0;
    CHECK(hem_world_save_memory(a, &ba, &sa) == 0);
    CHECK(hem_world_save_memory(b, &bb, &sb) == 0);
    const int same = sa == sb && memcmp(ba, bb, sa) == 0;
    RbReport r;
    rb_module_report(state_of(a), &r);
    printf("  two runs %s; checkpoint / restore and on: %s (%zu bytes); budget: stored %.4f J "
           "from %.4f, contacts took %.4f, damping %.4f, residual %.1e J\n",
           det ? "identical" : "different", same ? "bit for bit" : "different", sa, r.stored,
           r.stored0, r.lost_contacts, r.lost_damping, r.residual);
    CHECK(det);
    CHECK(same);
    hem_world_free(blob);
    hem_world_free(blob_c);
    hem_world_free(ba);
    hem_world_free(bb);
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

/* ------------------------------------------------------------------ refusals */

static void refuse(const char *objects, const char *physics, const char *what) {
    char err[1024] = "";
    HemWorld *w = build(scene(objects, physics, NULL), err, sizeof err);
    printf("  refused (%s): %s\n", what, w ? "NOT REFUSED" : err);
    CHECK(w == NULL && err[0]);
    hem_world_destroy(w);
}

static void test_errors(void) {
    const char *ob = "{\"name\":\"a\",\"type\":\"box\",\"material\":\"steel\",\"min\":[0,0,0],"
                     "\"max\":[0.2,0.2,0.2]},{\"name\":\"b\",\"type\":\"sphere\",\"material\":"
                     "\"air\",\"center\":[1,1,1],\"radius\":0.1},{\"name\":\"c\",\"type\":"
                     "\"box\",\"material\":\"steel\",\"min\":[-1,-1,-1],\"max\":[-0.8,-0.8,-0.8]}";
    refuse(ob, "\"bodies\":[{\"entity\":\"nothing\"}]", "no such object");
    refuse(ob, "\"bodies\":[{\"entity\":\"a\"},{\"entity\":\"a\"}]", "one object twice");
    refuse(ob, "\"bodies\":[{\"entity\":\"b\"}]", "no density");
    refuse(ob, "\"bodies\":[{\"entity\":\"a\"}],\"joints\":[{\"kind\":\"ball\",\"body\":\"c\"}]",
           "joint on an object that is not a body");
    refuse(ob,
           "\"bodies\":[{\"entity\":\"a\"}],\"joints\":[{\"kind\":\"ball\",\"body\":\"a\","
           "\"other\":\"a\"}]",
           "a body joined to itself");
    refuse(ob,
           "\"bodies\":[{\"entity\":\"a\",\"motion\":\"fixed\"}],\"joints\":[{\"kind\":"
           "\"hinge\",\"body\":\"a\"}]",
           "a joint that cannot move");
    refuse(ob, "\"bodies\":[{\"entity\":\"a\",\"orientation\":[1,0,0]}]",
           "three-number quaternion");
    refuse(ob, "\"bodies\":[{\"entity\":\"a\",\"orientation\":[0,0,0,0]}]", "zero quaternion");
    refuse(ob, "\"bodies\":[{\"entity\":\"a\",\"mass_properties\":\"explicit\",\"inertia\":[1,1]}]",
           "short inertia");
    refuse(ob,
           "\"bodies\":[{\"entity\":\"a\",\"mass_properties\":\"explicit\",\"inertia\":[1,1,"
           "5,0,0,0]}]",
           "an inertia no body has");
    refuse(ob, "\"units\":{\"length\":0.001},\"bodies\":[{\"entity\":\"a\"}]", "units not SI");
    refuse(ob, "\"time_step\":0,\"bodies\":[{\"entity\":\"a\"}]", "zero time step");
}

/* ------------------------------------------------------------------ examples */

static void test_examples(const char *dir) {
    static const char *const names[] = {"rigid_playground.json"};
    for (size_t i = 0; dir && i < sizeof names / sizeof names[0]; ++i) {
        char path[1024], err[1024] = "";
        snprintf(path, sizeof path, "%s/world/%s", dir, names[i]);
        HemScene s;
        int ok = hem_scene_load_json(path, &s, err, sizeof err) == 0;
        HemWorld *w = ok ? hem_world_from_scene(&s, err, sizeof err) : NULL;
        if (ok) {
            hem_scene_free(&s);
        }
        void *st = state_of(w);
        ok = st && hem_world_step(w, 0.05) == 0;
        RbReport r;
        memset(&r, 0, sizeof r);
        if (ok) {
            rb_module_report(st, &r);
        }
        printf("  example %s: %s (%d bodies, %d joints, %ld steps)\n", names[i], ok ? "runs" : err,
               r.nbody, r.njoint, r.steps);
        CHECK(ok && r.steps >= 10 && r.nbody >= 3);
        hem_world_destroy(w);
    }
}

int main(int argc, char **argv) {
    test_examples(argc > 1 ? argv[1] : NULL);
    RUN_TEST(test_mass_properties);
    RUN_TEST(test_projectile);
    RUN_TEST(test_pendulum);
    RUN_TEST(test_double_pendulum);
    RUN_TEST(test_free_top);
    RUN_TEST(test_symmetric_top);
    RUN_TEST(test_bounce);
    RUN_TEST(test_sphere_on_box);
    RUN_TEST(test_friction);
    RUN_TEST(test_stack);
    RUN_TEST(test_spheres_collide);
    RUN_TEST(test_kinematic);
    RUN_TEST(test_fields);
    RUN_TEST(test_force_coupling);
    RUN_TEST(test_checkpoint);
    RUN_TEST(test_errors);
    return TEST_EXIT();
}
