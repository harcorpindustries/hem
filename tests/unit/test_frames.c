/*
 * Reference frames, floating local origins, unit scales and the environment of a world
 * (src/world/frames.c), and their scene keys built into a world (src/world/modules.c):
 *   - East-North-Up frames on the WGS84 ellipsoid against known points
 *   - rotating and moving frames over time, chains of frames, round trips at planetary scale
 *   - a region a hundred million kilometres out keeps sub-millimetre precision in float
 *   - gravity (uniform, point mass, J2, inside the body) and a dipole field against formulas,
 *     and modules that require them get them through the field registry
 *   - a module working in its own units gives the same physics as one working in SI
 */
#include "hem_test.h"

#include "hem/hem.h"
#include "hem/world.h"
#include "world/modules.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double k_pi = 3.14159265358979323846;

static HemFrameDef frame(const char *name, int parent, HemFrameKind kind) {
    HemFrameDef d;
    memset(&d, 0, sizeof d);
    snprintf(d.name, sizeof d.name, "%s", name);
    d.parent = parent;
    d.kind = kind;
    d.rotation[0] = 1.0;
    d.axis[2] = 1.0;
    d.equatorial_radius = 6378137.0;
    d.flattening = 1.0 / 298.257223563;
    return d;
}

static void check3(const double a[3], double x, double y, double z, double tol) {
    CHECK_NEAR(a[0], x, tol);
    CHECK_NEAR(a[1], y, tol);
    CHECK_NEAR(a[2], z, tol);
}

static void test_enu(void) {
    HemWorld *w = hem_world_create();
    const int earth = hem_world_add_frame(w, &(HemFrameDef){0}); /* refused: no name */
    CHECK(earth < 0);
    HemFrameDef d = frame("earth", 0, HEM_FRAME_FIXED);
    const int e = hem_world_add_frame(w, &d);
    d = frame("site", e, HEM_FRAME_ENU); /* lat 0, lon 0, height 0 */
    const int site = hem_world_add_frame(w, &d);
    d = frame("pole", e, HEM_FRAME_ENU);
    d.lat = 90.0;
    const int pole = hem_world_add_frame(w, &d);
    CHECK(e == 1 && site == 2 && pole == 3);
    const double o[3] = {0, 0, 0}, east[3] = {1, 0, 0}, north[3] = {0, 1, 0}, up[3] = {0, 0, 1};
    double r[3];
    hem_world_frame_point(w, site, 0, 0.0, o, r);
    check3(r, 6378137.0, 0.0, 0.0, 1e-6);
    hem_world_frame_vector(w, site, 0, 0.0, east, r);
    check3(r, 0, 1, 0, 1e-12);
    hem_world_frame_vector(w, site, 0, 0.0, north, r);
    check3(r, 0, 0, 1, 1e-12);
    hem_world_frame_vector(w, site, 0, 0.0, up, r);
    check3(r, 1, 0, 0, 1e-12);
    hem_world_frame_point(w, pole, 0, 0.0, o, r);
    check3(r, 0.0, 0.0, 6378137.0 * (1.0 - 1.0 / 298.257223563), 1e-6); /* polar radius */
    /* 100 m up at the site, seen from the pole's frame and back */
    const double p[3] = {0, 0, 100};
    double q[3], back[3];
    hem_world_frame_point(w, site, pole, 0.0, p, q);
    hem_world_frame_point(w, pole, site, 0.0, q, back);
    check3(back, 0, 0, 100, 1e-6);
    /* ENU latitude out of range is refused */
    d = frame("bad", e, HEM_FRAME_ENU);
    d.lat = 91.0;
    CHECK(hem_world_add_frame(w, &d) < 0);
    hem_world_destroy(w);
}

static void test_moving_and_rotating(void) {
    HemWorld *w = hem_world_create();
    HemFrameDef d = frame("spin", 0, HEM_FRAME_ROTATING);
    d.rate = 0.5 * k_pi; /* a quarter turn per second about z */
    const int spin = hem_world_add_frame(w, &d);
    d = frame("cart", spin, HEM_FRAME_MOVING);
    d.origin[0] = 10.0;
    d.velocity[1] = 2.0;
    const int cart = hem_world_add_frame(w, &d);
    const double x[3] = {1, 0, 0}, o[3] = {0, 0, 0};
    double r[3];
    hem_world_frame_point(w, spin, 0, 1.0, x, r);
    check3(r, 0, 1, 0, 1e-12);
    hem_world_frame_point(w, spin, 0, 2.0, x, r);
    check3(r, -1, 0, 0, 1e-12);
    /* the cart: at t = 1 its origin is (10, 2, 0) in the spinning frame, (-2, 10, 0) outside */
    hem_world_frame_point(w, cart, 0, 1.0, o, r);
    check3(r, -2, 10, 0, 1e-12);
    /* a fixed frame with an orientation: 90 degrees about x maps y to z */
    d = frame("tilt", 0, HEM_FRAME_FIXED);
    d.rotation[0] = cos(k_pi / 4);
    d.rotation[1] = sin(k_pi / 4);
    const int tilt = hem_world_add_frame(w, &d);
    const double y[3] = {0, 1, 0};
    hem_world_frame_vector(w, tilt, 0, 0.0, y, r);
    check3(r, 0, 0, 1, 1e-12);
    /* planetary scale round trip through every frame */
    const double far[3] = {1.5e11, -3e10, 7e9};
    double a[3], b[3];
    hem_world_frame_point(w, cart, tilt, 12345.6, far, a);
    hem_world_frame_point(w, tilt, cart, 12345.6, a, b);
    for (int k = 0; k < 3; ++k) {
        CHECK(fabs(b[k] - far[k]) <= 1e-15 * 1.5e11 * 8);
    }
    CHECK(hem_world_frame_point(w, 99, 0, 0.0, far, a) != 0);
    hem_world_destroy(w);
}

static void test_floating_origin(void) {
    HemWorld *w = hem_world_create();
    /* a 1 km box a hundred million kilometres from the root, 1 mm cells */
    HemGridSpec g = {{1e11, 2e11, -5e10}, {1e-3, 1e-3, 1e-3}, {16, 16, 16}};
    const int r = hem_world_add_region(w, "far", &g);
    CHECK(r == 0);
    const double p[3] = {1e11 + 0.0105, 2e11 + 0.0005, -5e10 + 0.0155};
    float q[3];
    hem_world_to_local(w, r, p, q);
    /* a double holds 1e11 m to about 1.5e-5 m: that is the precision of the absolute position,
     * and the local float keeps all of it */
    CHECK_NEAR(q[0], 0.0105, 3e-5);
    CHECK_NEAR(q[2], 0.0155, 3e-5);
    CHECK_NEAR(q[0], p[0] - 1e11, 1e-9);
    double back[3];
    hem_world_from_local(w, r, q, back);
    /* float at the absolute position would be off by kilometres */
    CHECK(fabs(back[0] - p[0]) < 1e-4 && fabs(back[2] - p[2]) < 1e-4);
    CHECK(fabs((double)(float)p[0] - p[0]) > 100.0);
    hem_world_destroy(w);
}

/* A module that needs gravity, the magnetic field, pressure and temperature. */
typedef struct Probe {
    int g, b, p, t;
} Probe;

static void *probe_make(HemWorld *w, int self, const void *cfg, char *err, size_t n) {
    (void)w;
    (void)self;
    (void)cfg;
    (void)err;
    (void)n;
    return calloc(1, sizeof(Probe));
}

static int probe_create(HemWorld *w, int self, const void *cfg, void **state, char *err, size_t n) {
    *state = probe_make(w, self, cfg, err, n);
    return *state ? 0 : -1;
}

static int probe_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    Probe *p = (Probe *)st;
    p->g = hem_world_require(w, self, "gravity", "m/s^2", HEM_LOC_CELL, 3);
    p->b = hem_world_require(w, self, "magnetic_field", "T", HEM_LOC_CELL, 3);
    p->p = hem_world_require(w, self, "pressure", "Pa", HEM_LOC_CELL, 1);
    p->t = hem_world_require(w, self, "temperature", "K", HEM_LOC_CELL, 1);
    (void)err;
    (void)n;
    return p->g < 0 || p->b < 0 || p->p < 0 || p->t < 0 ? -1 : 0;
}

static void probe_destroy(void *st) {
    free(st);
}

static const HemModuleClass k_probe = {HEM_MODULE_CLASS_HEADER, .name = "probe",
                                       .create = probe_create, .declare = probe_declare,
                                       .destroy = probe_destroy};

static void test_environment(void) {
    HemWorld *w = hem_world_create();
    HemEnvironment env;
    memset(&env, 0, sizeof env);
    env.gravity_model = HEM_GRAVITY_POINT_MASS;
    env.mu = 3.986004418e14;
    env.body_radius = 6378137.0;
    env.magnetic_model = HEM_MAGNETIC_DIPOLE;
    env.dipole_moment[2] = 8e22;
    env.pressure = 101325.0;
    env.temperature = 288.15;
    CHECK(hem_world_set_environment(w, &env) == 0);
    double v[3];
    /* point mass outside: mu / r^2 towards the centre */
    const double r1[3] = {7e6, 0, 0};
    CHECK(hem_world_environment_at(w, "gravity", 0, 0.0, r1, v) == 3);
    CHECK_NEAR(v[0], -3.986004418e14 / 4.9e13, 1e-12);
    /* inside the body: linear in r */
    const double r2[3] = {0, 3189068.5, 0};
    hem_world_environment_at(w, "gravity", 0, 0.0, r2, v);
    CHECK_NEAR(v[1], -3.986004418e14 / (6378137.0 * 6378137.0) * 0.5, 1e-9);
    /* dipole on its axis: mu0 m / (2 pi r^3) */
    const double r3[3] = {0, 0, 1e7};
    CHECK(hem_world_environment_at(w, "magnetic_field", 0, 0.0, r3, v) == 3);
    CHECK_NEAR(v[2] / (2e-7 * 8e22 / 1e21), 1.0, 1e-12);
    CHECK(hem_world_environment_at(w, "pressure", 0, 0.0, r3, v) == 1 && v[0] == 101325.0);
    CHECK(hem_world_environment_at(w, "colour", 0, 0.0, r3, v) < 0);
    /* J2 at the equator adds 3/2 J2 (R/r)^2 of the point-mass value, inward (an oblate body
     * pulls harder at its equator) */
    env.j2 = 1.08263e-3;
    hem_world_set_environment(w, &env);
    hem_world_environment_at(w, "gravity", 0, 0.0, r1, v);
    const double g0 = 3.986004418e14 / 4.9e13;
    CHECK_NEAR(v[0], -g0 - 1.5 * 1.08263e-3 * g0 * pow(6378137.0 / 7e6, 2), 1e-9);
    hem_world_destroy(w);

    /* a module on a region in an ENU frame at the equator gets 'down' gravity, by itself */
    w = hem_world_create();
    HemFrameDef d = frame("site", 0, HEM_FRAME_ENU);
    const int site = hem_world_add_frame(w, &d);
    HemGridSpec g = {{-1, -1, 0}, {1, 1, 1}, {2, 2, 2}};
    const int reg = hem_world_add_region(w, "lab", &g);
    hem_world_set_region_frame(w, reg, site);
    memset(&env, 0, sizeof env);
    env.gravity_model = HEM_GRAVITY_POINT_MASS;
    env.mu = 3.986004418e14;
    env.body_radius = 6378137.0;
    env.temperature = 288.15;
    hem_world_set_environment(w, &env);
    const int m = hem_world_add_module(w, &k_probe, "probe", reg, NULL);
    CHECK(m == 0);
    CHECK(hem_world_setup(w) == 0);
    const Probe *p = (const Probe *)hem_world_module_state(w, m);
    const float *gv = hem_world_field_data(w, p->g);
    HemFieldInfo fi;
    hem_world_field_info(w, p->g, &fi);
    const size_t per = fi.values / 3;
    /* down in ENU is -z: the third component block, about -9.8 */
    CHECK(gv[2 * per] < -9.7f && gv[2 * per] > -9.9f);
    CHECK(fabs(gv[0]) < 1e-2f && fabs(gv[per]) < 1e-2f);
    CHECK(hem_world_field_data(w, p->t)[0] == 288.15f);
    CHECK(hem_world_step(w, 1.0) == 0);
    HemCouplingStats cs;
    CHECK(hem_world_coupling_stats(w, 0, &cs) == 0 && cs.exchanges == 1);
    hem_world_destroy(w);

    /* a required field that is not an environment quantity still needs a coupling, and one
     * of the wrong unit is refused */
    w = hem_world_create();
    hem_world_add_region(w, "lab", &g);
    hem_world_set_environment(w, &env);
    hem_world_add_module(w, &k_probe, "probe", 0, NULL);
    CHECK(hem_world_setup(w) == 0); /* environment without a magnetic model: zeros */
    hem_world_destroy(w);
}

/* source -> relaxation, once in SI and once with the relaxation module in millimetres,
 * milliseconds and microjoules: the same physics in SI. */
static const char *k_units_scene =
    "{\"schema_version\":2,\"domain\":{\"min\":0,\"max\":1,\"cell\":0.5},\"time\":{\"steps\":1},"
    "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":1,\"cell\":0.25}],"
    "\"physics\":[{\"name\":\"a\",\"kind\":\"source\",\"region\":\"r\",\"power_density\":3e5,"
    "\"modulation\":0.4,\"frequency\":2,\"max_step\":0.01},"
    "{\"name\":\"b\",\"kind\":\"relaxation\",\"region\":\"r\",\"tau\":0.7,\"initial\":100,"
    "\"max_step\":0.004%s}],"
    "\"couplings\":[{\"from\":\"a.q\",\"to\":\"b.source\",\"kind\":\"time_averaged\","
    "\"transfer\":\"conservative\"}]}";

static double run_units(const char *units, double *stored) {
    char text[2048];
    snprintf(text, sizeof text, k_units_scene, units);
    HemScene s;
    char err[512] = "";
    const int rc = hem_scene_parse_json(text, &s, err, sizeof err);
    CHECK(rc == 0);
    if (rc != 0) {
        printf("parse: %s\n", err);
        return NAN;
    }
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    hem_scene_free(&s);
    CHECK(w != NULL);
    if (!w) {
        printf("world: %s\n", err);
        return NAN;
    }
    for (int i = 0; i < 20; ++i) {
        CHECK(hem_world_step(w, 0.05) == 0);
    }
    const int f = hem_world_find_field(w, "b.u");
    const double si = hem_world_field_data(w, f)[0] * hem_world_field_si_factor(w, f);
    HemModuleStats st;
    hem_world_module_stats(w, 1, &st);
    *stored = st.energy_stored;
    hem_world_destroy(w);
    return si;
}

static void test_unit_scales(void) {
    double s1 = 0.0, s2 = 0.0;
    const double u1 = run_units("", &s1);
    const double u2 = run_units(",\"units\":{\"length\":1e-3,\"time\":1e-3,\"energy\":1e-6}", &s2);
    printf("  u: SI %.9g, scaled module %.9g; stored %.9g J and %.9g J\n", u1, u2, s1, s2);
    CHECK(u1 > 100.0);
    CHECK_NEAR(u2 / u1, 1.0, 2e-6);
    CHECK_NEAR(s2 / s1, 1.0, 2e-6);
    /* the factor itself: J/m^3 with mm and uJ is 1e-6 / 1e-9 = 1e3 */
    HemWorld *w = hem_world_create();
    HemGridSpec g = {{0, 0, 0}, {1, 1, 1}, {1, 1, 1}};
    hem_world_add_region(w, "r", &g);
    CHECK(hem_world_set_unit_scales(w, 0, 1, 1, 1) != 0); /* no module yet */
    hem_world_destroy(w);
    HemScene s;
    char err[512];
    char text[2048];
    snprintf(text, sizeof text, k_units_scene,
             ",\"units\":{\"length\":1e-3,\"time\":1e-3,\"energy\":1e-6}");
    CHECK(hem_scene_parse_json(text, &s, err, sizeof err) == 0);
    w = hem_world_from_scene(&s, err, sizeof err);
    CHECK(w != NULL);
    if (w) {
        CHECK_NEAR(hem_world_field_si_factor(w, hem_world_find_field(w, "b.u")), 1e3, 1e-9);
        CHECK_NEAR(hem_world_field_si_factor(w, hem_world_find_field(w, "a.q")), 1.0, 0.0);
        double sc[3];
        CHECK(hem_world_get_unit_scales(w, 1, sc) == 0 && sc[1] == 1e-3);
        hem_world_destroy(w);
    }
    hem_scene_free(&s);
    /* bad units are refused by the schema */
    snprintf(text, sizeof text, k_units_scene, ",\"units\":{\"length\":-1}");
    CHECK(hem_scene_parse_json(text, &s, err, sizeof err) != 0);
    snprintf(text, sizeof text, k_units_scene, ",\"units\":{\"furlongs\":1}");
    CHECK(hem_scene_parse_json(text, &s, err, sizeof err) != 0);
}

/* frames, regions in frames and the environment through the scene format */
static void test_scene_keys(void) {
    static const char *text =
        "{\"schema_version\":2,\"domain\":{\"min\":0,\"max\":1,\"cell\":0.5},\"time\":{\"steps\":1}"
        ","
        "\"frames\":[{\"name\":\"earth\",\"kind\":\"rotating\",\"rate\":7.2921159e-5},"
        "{\"name\":\"site\",\"parent\":\"earth\",\"kind\":\"enu\",\"lat\":45,\"lon\":7,"
        "\"height\":300}],"
        "\"environment\":{\"frame\":\"earth\",\"gravity\":{\"model\":\"point_mass\","
        "\"mu\":3.986004418e14,\"radius\":6378137,\"j2\":1.08263e-3},"
        "\"ambient\":{\"pressure\":97700,\"temperature\":285,\"composition\":{\"N2\":0.78,"
        "\"O2\":0.21,\"Ar\":0.0093}},\"radiation\":{\"irradiance\":1000,\"direction\":[0,0,1]},"
        "\"magnetic_field\":{\"model\":\"uniform\",\"vector\":[0,2e-5,-4e-5]}},"
        "\"regions\":[{\"name\":\"lab\",\"min\":[-1,-1,0],\"max\":[1,1,2],\"cell\":0.5,"
        "\"frame\":\"site\"}],"
        "\"physics\":[{\"name\":\"a\",\"kind\":\"source\",\"region\":\"lab\"},"
        "{\"name\":\"b\",\"kind\":\"relaxation\",\"region\":\"lab\"}],"
        "\"couplings\":[{\"from\":\"a.q\",\"to\":\"b.source\"}]}";
    HemScene s;
    char err[512] = "";
    CHECK(hem_scene_parse_json(text, &s, err, sizeof err) == 0);
    CHECK(s.world && s.world->n_frames == 2 && s.world->environment.present);
    CHECK(s.world && s.world->environment.n_species == 3);
    char *json = hem_scene_to_json(&s);
    HemScene t;
    CHECK(json && hem_scene_parse_json(json, &t, err, sizeof err) == 0);
    char *json2 = json ? hem_scene_to_json(&t) : NULL;
    CHECK(json && json2 && strcmp(json, json2) == 0);
    free(json2);
    free(json);
    hem_scene_free(&t);
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    CHECK(w != NULL);
    if (w) {
        CHECK(hem_world_frame_count(w) == 3);
        const int site = hem_world_find_frame(w, "site");
        const double o[3] = {0, 0, 0};
        double v[3];
        CHECK(hem_world_environment_at(w, "gravity", site, 0.0, o, v) == 3);
        CHECK(v[2] < -9.7 && v[2] > -9.9); /* down, mostly */
        CHECK(hem_world_environment_at(w, "temperature", site, 0.0, o, v) == 1 && v[0] == 285.0);
        hem_world_destroy(w);
    }
    hem_scene_free(&s);
    /* errors: a parent defined later, a region in an unknown frame, fractions over 1 */
    static const char *const bad[] = {
        "\"frames\":[{\"name\":\"a\",\"parent\":\"b\"},{\"name\":\"b\"}]",
        "\"frames\":[{\"name\":\"a\",\"kind\":\"sideways\"}]",
        "\"frames\":[{\"name\":\"a\",\"lat\":100}]",
        "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":1,\"cell\":0.5,\"frame\":\"nowhere\"}]",
        "\"environment\":{\"ambient\":{\"composition\":{\"N2\":0.8,\"O2\":0.3}}}",
        "\"environment\":{\"gravity\":{\"model\":\"flat\"}}",
        "\"environment\":{\"gravity\":{\"strength\":1}}",
        "\"environment\":{\"frame\":\"nowhere\"}",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        char doc[1024];
        snprintf(doc, sizeof doc,
                 "{\"schema_version\":2,\"domain\":{\"min\":0,\"max\":1,\"cell\":0.5},"
                 "\"time\":{\"steps\":1},%s}",
                 bad[i]);
        const int rc = hem_scene_parse_json(doc, &s, err, sizeof err);
        CHECK(rc != 0);
        if (rc == 0) {
            printf("  accepted: %s\n", bad[i]);
            hem_scene_free(&s);
        }
    }
}

int main(void) {
    RUN_TEST(test_enu);
    RUN_TEST(test_moving_and_rotating);
    RUN_TEST(test_floating_origin);
    RUN_TEST(test_environment);
    RUN_TEST(test_unit_scales);
    RUN_TEST(test_scene_keys);
    return TEST_EXIT();
}
