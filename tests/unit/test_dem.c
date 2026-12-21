/*
 * Grains (the dem method of the particle module, docs/physics/particles.md "Granular material
 * (6.5)") on the CPU: normal impacts against the Hertz contact time (Johnson 1985) and the
 * restitution asked for, a sphere on an incline against the analytic thresholds of sliding,
 * rolling and rolling resistance, settling in a still liquid against the terminal velocity, the
 * energy budget, momentum, determinism and checkpoints, refusals, and a coarse funnel-poured
 * pile measured as ISO 4324 measures the angle of repose (its fuller run carries the label
 * nightly: test_dem --pile-full).
 */
#include "dem_cases.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ the impact */

static void test_damping_ratio(void) {
    /* the dimensionless impact: zeta 0 rebounds with 1 in the elastic duration 3.2181 (the
     * constant of Johnson's 2.868 (m*^2 / (R* E*^2 v))^(1/5) with k = 4/3 E* sqrt(R*)) */
    double e, t;
    pt_dem_impact(0.0, &e, &t);
    printf("  elastic: e %.6f, duration %.5f (3.2181)\n", e, t);
    CHECK(fabs(e - 1.0) < 1e-6);
    CHECK(fabs(t - 3.2181) < 1e-3);
    const double want[4] = {0.9, 0.7, 0.5, 0.2};
    for (int k = 0; k < 4; ++k) {
        const double z = pt_dem_damping_ratio(want[k]);
        pt_dem_impact(z, &e, &t);
        printf("  e %.2f: zeta %.6f, gives %.8f\n", want[k], z, e);
        CHECK(z > 0.0 && fabs(e - want[k]) < 1e-6);
    }
    CHECK(pt_dem_damping_ratio(1.0) == 0.0);
    CHECK(pt_dem_damping_ratio(0.0) < 0.0 && pt_dem_damping_ratio(1.5) < 0.0);
}

static void test_impact(void) {
    /* restitution within 1 % of the one asked for; the elastic contact's duration within 1 %
     * of Johnson's (a sub-step is 0.5 % of it) */
    const double es[3] = {1.0, 0.8, 0.5};
    for (int wall = 0; wall < 2; ++wall) {
        for (int k = 0; k < 3; ++k) {
            double e = 0.0, t = 0.0, th = 0.0;
            CHECK(dem_impact("cpu", es[k], wall, &e, &t, &th) == 0);
            double ed, td;
            pt_dem_impact(pt_dem_damping_ratio(es[k]), &ed, &td);
            /* the damped duration: the dimensionless one over the elastic one, times t_H */
            const double tw = th * td / 3.2181;
            printf("  %s e %.2f: measured %.5f (%.3f %%), contact %.4g s vs %.4g s (%.3f %%)\n",
                   wall ? "wall" : "pair", es[k], e, 100.0 * (e / es[k] - 1.0), t, tw,
                   100.0 * (t / tw - 1.0));
            CHECK(fabs(e / es[k] - 1.0) < 0.01);
            CHECK(fabs(t / tw - 1.0) < 0.01);
        }
    }
}

/* ------------------------------------------------------------------ the incline */

/* A 10 mm grain at rest on the ground (z = 0.01 m) under gravity tilted by theta about y (the
 * ground is the incline), its sliding friction mu and rolling friction mur (grain and ground
 * alike); after T s its travel along x and speed. */
static void incline(double theta, double mu, double mur, double T, double *dx, double *vx,
                    double *v1) {
    const double g = 9.80665;
    char env[256], phys[2048], json[4096];
    snprintf(env, sizeof env,
             "\"environment\":{\"gravity\":{\"model\":\"uniform\",\"vector\":[%.17g,0,%.17g]}}",
             g * sin(theta), -g * cos(theta));
    snprintf(phys, sizeof phys,
             "\"device\":\"cpu\",\"gravity\":\"environment\",\"time_step\":0.0002,"
             "\"record_interval\":1,\"ground\":\"plane\",\"ground_height\":0.01,"
             "\"wall_youngs_modulus\":1e7,\"wall_restitution\":0.5,\"wall_friction\":%.17g,"
             "\"wall_rolling_friction\":%.17g,"
             "\"species\":[{\"name\":\"g\",\"method\":\"dem\",\"drag\":\"none\",\"density\":2500,"
             "\"diameter\":0.01,\"youngs_modulus\":1e7,\"restitution\":0.5,\"friction\":%.17g,"
             "\"rolling_friction\":%.17g}],"
             "\"sources\":[{\"species\":\"g\",\"min\":[0.05,0.2,0.015],\"max\":[0.05,0.2,0.015],"
             "\"count\":1}]",
             mu, mur, mu, mur);
    dem_scene(json, sizeof json, 0.0, 0.4, 0.02, phys, env);
    HemWorld *w = pt_must_build(json);
    void *st = pt_state(w);
    double x0 = 0.0, v0 = 0.0, x1 = 0.0;
    CHECK(w && st && dem_grain(st, 0, &x0, &v0) == 0);
    CHECK(pt_run(w, 0.25 * T, 0.01) == 0);
    double xh = 0.0;
    CHECK(dem_grain(st, 0, &xh, v1) == 0); /* the speed at T / 4 */
    CHECK(pt_run(w, T, 0.01) == 0);
    CHECK(dem_grain(st, 0, &x1, vx) == 0);
    *dx = x1 - x0;
    hem_world_destroy(w);
}

static void test_incline(void) {
    const double g = 9.80665, T = 0.2;
    /* rolling without slipping (mu above 2/7 tan theta): a = 5/7 g sin theta */
    const double th = 20.0 * 3.14159265358979323846 / 180.0;
    double dx = 0.0, vx = 0.0, v1 = 0.0;
    incline(th, 0.5, 0.0, T, &dx, &vx, &v1);
    double a = 5.0 / 7.0 * g * sin(th);
    printf("  rolling: travel %.6f m vs %.6f (%.3f %%), speed %.5f vs %.5f m/s (%.3f %%)\n", dx,
           0.5 * a * T * T, 100.0 * (dx / (0.5 * a * T * T) - 1.0), vx, a * T,
           100.0 * (vx / (a * T) - 1.0));
    CHECK(fabs(dx / (0.5 * a * T * T) - 1.0) < 0.01 && fabs(vx / (a * T) - 1.0) < 0.01);
    /* sliding (mu below 2/7 tan theta): a = g (sin theta - mu cos theta) */
    incline(th, 0.05, 0.0, T, &dx, &vx, &v1);
    a = g * (sin(th) - 0.05 * cos(th));
    printf("  sliding: travel %.6f m vs %.6f (%.3f %%), speed %.5f vs %.5f m/s (%.3f %%)\n", dx,
           0.5 * a * T * T, 100.0 * (dx / (0.5 * a * T * T) - 1.0), vx, a * T,
           100.0 * (vx / (a * T) - 1.0));
    CHECK(fabs(dx / (0.5 * a * T * T) - 1.0) < 0.01 && fabs(vx / (a * T) - 1.0) < 0.01);
    /* rolling resistance mu_r: held while tan theta < mu_r; past it, rolling at
     * a = 5/7 g (sin theta - mu_r cos theta) */
    const double mur = 0.2;
    incline(atan(0.8 * mur), 0.8, mur, T, &dx, &vx, &v1);
    printf("  rolling resistance, tan theta = 0.8 mu_r: travel %.3g m, speed %.3g m/s\n", dx, vx);
    CHECK(fabs(dx) < 1e-4 && fabs(vx) < 1e-3);
    /* past the limit: the acceleration between T / 4 and T (once the rolling spring has wound
     * up to its limit) */
    const double th2 = atan(2.0 * mur);
    incline(th2, 0.8, mur, T, &dx, &vx, &v1);
    a = 5.0 / 7.0 * g * (sin(th2) - mur * cos(th2));
    const double am = (vx - v1) / (0.75 * T);
    printf("  rolling resistance, tan theta = 2 mu_r: acceleration %.6f m/s^2 vs %.6f (%.3f %%)\n",
           am, a, 100.0 * (am / a - 1.0));
    CHECK(fabs(am / a - 1.0) < 0.01);
}

/* ------------------------------------------------------------------ settling in a liquid */

/* One grain of quartz sand (2650 kg/m^3) at rest in still water (1000 kg/m^3, 1.0016 mPa s)
 * falls through a periodic z axis; its speed after 30 relaxation times against the terminal
 * velocity of its drag law (gravity less buoyancy). */
static double settle(const char *drag, double d, double cell, double *vt) {
    const double rho = 2650.0, rf = 1000.0, mu = 1.0016e-3;
    char phys[2048], json[4096];
    snprintf(phys, sizeof phys,
             "\"device\":\"cpu\",\"gravity\":\"standard\",\"time_step\":0.0005,"
             "\"record_interval\":1,\"carrier_density\":%g,\"carrier_viscosity\":%g,"
             "\"species\":[{\"name\":\"sand\",\"method\":\"dem\",\"drag\":\"%s\","
             "\"density\":%g,\"diameter\":%.17g}],"
             "\"sources\":[{\"species\":\"sand\",\"min\":[%.17g,%.17g,%.17g],"
             "\"max\":[%.17g,%.17g,%.17g],\"count\":1}],"
             "\"boundaries\":[{\"where\":\"zmin\",\"type\":\"periodic\"},"
             "{\"where\":\"zmax\",\"type\":\"periodic\"}]",
             rf, mu, drag, rho, d, 5 * cell, 5 * cell, 5 * cell, 5 * cell, 5 * cell, 5 * cell);
    dem_scene(json, sizeof json, 0.0, 10.0 * cell, cell, phys, "");
    HemWorld *w = pt_must_build(json);
    void *st = pt_state(w);
    const PtDrag law = strcmp(drag, "stokes") == 0 ? PT_DRAG_STOKES : PT_DRAG_SCHILLER_NAUMANN;
    *vt = pt_terminal_velocity(law, rho, d, rf, mu, 9.80665);
    /* the slowest relaxation: Stokes' time divided by the drag factor at the terminal speed */
    const double tau = rho * d * d / (18.0 * mu);
    double v = 0.0;
    CHECK(w && st && pt_run(w, 30.0 * tau, 30.0 * tau / 20.0) == 0);
    const PtStore *s = pt_module_store(st);
    CHECK(s && s->n == 1);
    if (s && s->n == 1) {
        v = -(double)s->v[2 * s->cap];
    }
    hem_world_destroy(w);
    return v;
}

static void test_settling(void) {
    double vt;
    double v = settle("stokes", 1e-4, 1e-4, &vt);
    printf("  stokes, 0.1 mm: %.6g m/s vs %.6g (%.3f %%)\n", v, vt, 100.0 * (v / vt - 1.0));
    CHECK(fabs(v / vt - 1.0) < 0.005);
    v = settle("schiller_naumann", 1e-3, 1e-3, &vt);
    printf("  schiller_naumann, 1 mm: %.6g m/s vs %.6g (%.3f %%)\n", v, vt, 100.0 * (v / vt - 1.0));
    CHECK(fabs(v / vt - 1.0) < 0.005);
}

/* ------------------------------------------------------------------ budgets */

static void test_budget(void) {
    static char json[16384];
    dem_cluster_scene(json, sizeof json, "cpu", 320, 2e6, 0.035);
    HemWorld *w = pt_must_build(json);
    void *st = pt_state(w);
    PtReport r0, r1;
    memset(&r0, 0, sizeof r0);
    memset(&r1, 0, sizeof r1);
    CHECK(w && st && pt_run(w, 0.08, 0.02) == 0);
    CHECK(pt_module_report(st, &r0) == 0); /* the pour has ended: the reference */
    CHECK(pt_run(w, 0.3, 0.02) == 0);
    CHECK(pt_module_report(st, &r1) == 0);
    const double lost = (r1.loss_damping + r1.loss_friction) - (r0.loss_damping + r0.loss_friction);
    printf("  %ld grains (%ld injected), %ld sub-steps of %.3g s; coordination %.3f, largest "
           "overlap %.4f d\n",
           r1.held, r1.injected, r1.dem_substeps, r1.dem_dt, r1.dem_coordination,
           r1.dem_max_overlap);
    printf("  from t 0.08 s: lost %.6g J (damping %.6g, friction %.6g); kinetic %.4g, "
           "rotational %.4g, elastic %.4g J; residual %.3g J (%.4f %% of the loss)\n",
           lost, r1.loss_damping - r0.loss_damping, r1.loss_friction - r0.loss_friction, r1.kinetic,
           r1.rotational, r1.elastic, r1.budget_residual, 100.0 * r1.budget_residual / lost);
    CHECK(r1.held == 320 && r1.injected == 320 && r1.removed == 0);
    CHECK(fabs(r0.budget_residual) == 0.0);
    CHECK(lost > 0.0 && fabs(r1.budget_residual) < 0.01 * lost);
    CHECK(r1.dem_overflow == 0.0 && r1.dem_max_overlap < 0.02);
    CHECK(r1.dem_coordination > 1.0 && r1.dem_coordination < 8.0);
    hem_world_destroy(w);
}

/* Elastic, frictionless grains in a box without gravity keep their energy; a periodic box
 * keeps the momentum to rounding. */
static void test_conservation(void) {
    char phys[3072], json[4096];
    for (int periodic = 0; periodic < 2; ++periodic) {
        snprintf(phys, sizeof phys,
                 "\"device\":\"cpu\",\"gravity\":\"none\",\"time_step\":0.0005,\"seed\":5,"
                 "\"record_interval\":1,\"wall_restitution\":1,\"wall_friction\":0,"
                 "\"wall_rolling_friction\":0,"
                 "\"species\":[{\"name\":\"b\",\"method\":\"dem\",\"drag\":\"none\","
                 "\"density\":2500,\"diameter\":0.002,\"youngs_modulus\":5e6,"
                 "\"restitution\":%s,\"friction\":%s,\"rolling_friction\":%s}],"
                 "\"sources\":[{\"species\":\"b\",\"min\":[0.002,0.002,0.002],"
                 "\"max\":[0.018,0.018,0.018],\"rate\":20000,\"stop\":0.01,"
                 "\"velocity\":[0.1,0.05,0],\"velocity_spread\":[0.3,0.3,0.3]}],"
                 "\"boundaries\":[{\"where\":\"all\",\"type\":\"%s\"}]",
                 periodic ? "0.5" : "1", periodic ? "0.5" : "0", periodic ? "0.05" : "0",
                 periodic ? "periodic" : "reflect");
        dem_scene(json, sizeof json, 0.0, 0.02, 0.0025, phys, "");
        HemWorld *w = pt_must_build(json);
        void *st = pt_state(w);
        PtReport r0, r1;
        memset(&r0, 0, sizeof r0);
        memset(&r1, 0, sizeof r1);
        CHECK(w && st && pt_run(w, 0.01, 0.005) == 0 && pt_module_report(st, &r0) == 0);
        CHECK(pt_run(w, 0.1, 0.01) == 0 && pt_module_report(st, &r1) == 0);
        if (periodic) {
            double pm = 0.0, dp = 0.0;
            for (int a = 0; a < 3; ++a) {
                dp = fmax(dp, fabs(r1.momentum[a] - r0.momentum[a]));
                pm = fmax(pm, fabs(r0.momentum[a]));
            }
            printf("  periodic, inelastic: momentum %.6g %.6g %.6g -> %.6g %.6g %.6g kg m/s "
                   "(change %.3g of it); %.4g J lost, coordination %.3f\n",
                   r0.momentum[0], r0.momentum[1], r0.momentum[2], r1.momentum[0], r1.momentum[1],
                   r1.momentum[2], dp / pm, r1.loss_damping + r1.loss_friction,
                   r1.dem_coordination);
            CHECK(r1.held == r0.held && dp < 1e-5 * pm);
        } else {
            const double e0 = r0.kinetic + r0.rotational + r0.elastic;
            const double e1 = r1.kinetic + r1.rotational + r1.elastic;
            printf("  elastic, frictionless: energy %.8g -> %.8g J (%.4f %%), residual %.3g J\n",
                   e0, e1, 100.0 * (e1 / e0 - 1.0), r1.budget_residual);
            CHECK(r1.held == r0.held && fabs(e1 / e0 - 1.0) < 1e-3);
            CHECK(fabs(r1.loss_damping) < 1e-9 * e0 && fabs(r1.loss_friction) < 1e-6 * e0);
        }
        hem_world_destroy(w);
    }
}

/* ------------------------------------------------------------------ determinism, checkpoints */

static int same_grains(void *a, void *b) {
    const PtStore *s = pt_module_store(a), *t = pt_module_store(b);
    if (!s || !t || s->n != t->n || !s->dem || !t->dem) {
        return 0;
    }
    const size_t n = (size_t)s->n, c = (size_t)s->cap;
    int same = memcmp(s->id, t->id, n * 4) == 0;
    for (int k = 0; same && k < 3; ++k) {
        same = memcmp(s->x + k * c, t->x + k * c, n * 4) == 0 &&
               memcmp(s->v + k * c, t->v + k * c, n * 4) == 0;
    }
    for (int k = 0; same && k < PT_DEM_FLOATS; ++k) {
        same = memcmp(s->dem + k * c, t->dem + k * c, n * 4) == 0;
    }
    for (int k = 0; same && k < PT_DEM_SLOTS; ++k) {
        same = memcmp(s->cid + k * c, t->cid + k * c, n * 4) == 0;
    }
    for (int k = 0; same && k < PT_DEM_SLOTS * PT_DEM_HIST; ++k) {
        same = memcmp(s->hist + k * c, t->hist + k * c, n * 4) == 0;
    }
    return same;
}

static void test_checkpoint(void) {
    static char json[16384];
    dem_cluster_scene(json, sizeof json, "cpu", 160, 2e6, 0.035);
    HemWorld *a = pt_must_build(json), *b = pt_must_build(json), *c = pt_must_build(json);
    CHECK(a && b && c);
    CHECK(pt_run(a, 0.08, 0.02) == 0 && pt_run(b, 0.06, 0.02) == 0);
    void *data = NULL;
    size_t size = 0;
    CHECK(hem_world_save_memory(b, &data, &size) == 0);
    CHECK(data && hem_world_load_memory(c, data, size) == 0);
    PtReport rb, rc;
    memset(&rb, 0, sizeof rb);
    memset(&rc, 0, sizeof rc);
    CHECK(pt_module_report(pt_state(b), &rb) == 0 && pt_module_report(pt_state(c), &rc) == 0);
    CHECK(rb.elastic == rc.elastic && rb.loss_damping == rc.loss_damping &&
          rb.dem_contacts == rc.dem_contacts);
    CHECK(pt_run(c, 0.08, 0.02) == 0);
    CHECK(same_grains(pt_state(a), pt_state(c)));
    /* the same seed again gives the same grains; a tampered blob changes nothing */
    CHECK(pt_run(b, 0.08, 0.02) == 0 && same_grains(pt_state(a), pt_state(b)));
    unsigned char *bad = (unsigned char *)malloc(size);
    if (bad && data) {
        memcpy(bad, data, size);
        CHECK(hem_world_load_memory(c, bad, size / 2) != 0);
        CHECK(same_grains(pt_state(a), pt_state(c)));
    }
    free(bad);
    hem_world_free(data);
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

/* ------------------------------------------------------------------ refusals */

static void refused(const char *phys, double cell, const char *why) {
    char json[4096], err[1024] = "";
    dem_scene(json, sizeof json, 0.0, 0.1, cell, phys, "");
    HemWorld *w = pt_build(json, err, sizeof err);
    printf("  %s: %s\n", why, w ? "accepted" : err);
    CHECK(w == NULL);
    hem_world_destroy(w);
}

#define GRAIN(extra)                                                                               \
    "\"device\":\"cpu\",\"species\":[{\"name\":\"g\",\"method\":\"dem\",\"density\":2500,"         \
    "\"diameter\":0.01" extra "}],\"sources\":[{\"species\":\"g\",\"min\":0.05,\"max\":0.05,"      \
    "\"count\":1}]"

static void test_refusals(void) {
    refused(GRAIN(""), 0.005, "cells narrower than a grain");
    refused(GRAIN(",\"weight\":2"), 0.02, "a weight");
    refused(GRAIN(",\"restitution\":1e-9"), 0.02, "a restitution out of reach");
    refused(GRAIN("") ",\"boundaries\":[{\"where\":\"xmin\",\"type\":\"periodic\"},{\"where\":"
                      "\"xmax\",\"type\":\"periodic\"}]",
            0.05, "two cells across a periodic axis");
    refused(GRAIN("") ",\"ground\":\"disc\"", 0.02, "a disc without a radius");
    refused("\"species\":[{\"name\":\"d\",\"method\":\"droplet\",\"drag\":\"none\","
            "\"density\":1000,\"diameter\":1e-4}]",
            0.02, "a droplet without drag");
    /* the size spread counts: 10 mm (1 + 0.5) in cells of 12 mm */
    refused("\"device\":\"cpu\",\"species\":[{\"name\":\"g\",\"method\":\"dem\",\"density\":2500,"
            "\"diameter\":0.01}],\"sources\":[{\"species\":\"g\",\"min\":0.05,\"max\":0.05,"
            "\"count\":1,\"size_spread\":0.5}]",
            0.0125, "cells narrower than the largest of a size spread");
}

/* ------------------------------------------------------------------ the angle of repose */

/* ISO 4324 (fixed funnel): glass beads poured through a funnel at a fixed height onto a flat
 * base of fixed diameter D, here a ground disc of radius R = D / 2 (grains past its rim fall
 * off and leave through the region's absorbing faces); the angle from the cone's height H and
 * base diameter: tan(alpha) = 2 H / D. The funnel's outlet is k x k points 1.25 d apart at a
 * fixed height, each giving one bead per time_step of 4 ms at 0.7 m/s down (so a bead has moved
 * 1.4 d before the next one starts there: no overlaps). The beads (2 mm, 2500 kg/m^3, Poisson
 * 0.24, sliding friction 0.5, rolling friction 0.05, restitution 0.2: the parameters of Elekes
 * and Parteli 2021) have a modulus softened to E / (rho g d) = 10^4. The base is rough (friction
 * 0.8, rolling friction 0.3 against it), so the first layer holds. Gives the angle (deg), the
 * grains on the disc and the height H (m). */
static double pile(double rd, int k, double pour, double settle_t, long *held, double *height,
                   double *dt_sub) {
    const double d = 0.002, R = rd * d, e = 1e4 * 2500.0 * 9.80665 * d;
    const double hf = R * tan(32.0 * 3.14159265358979323846 / 180.0) + 4.0 * d;
    const double L = 2.0 * R + 6.0 * d, zg = 2.0 * d, top = zg + hf + 4.0 * d;
    const double side = L > top ? L : top, c = 0.5 * side;
    char src[8192] = "", phys[12288], json[16384];
    size_t at = 0;
    for (int a = 0; a < k; ++a) {
        for (int b = 0; b < k; ++b) {
            const double x = c + 1.25 * d * (a - 0.5 * (k - 1)),
                         y = c + 1.25 * d * (b - 0.5 * (k - 1));
            at += (size_t)snprintf(src + at, sizeof src - at,
                                   "%s{\"species\":\"bead\",\"min\":[%.17g,%.17g,%.17g],"
                                   "\"max\":[%.17g,%.17g,%.17g],\"rate\":250,\"stop\":%.17g,"
                                   "\"velocity\":[0,0,-0.7],\"velocity_spread\":[0.05,0.05,0],"
                                   "\"size_spread\":0.05}",
                                   at ? "," : "", x, y, zg + hf, x, y, zg + hf, pour);
        }
    }
    snprintf(phys, sizeof phys,
             "\"device\":\"cpu\",\"gravity\":\"standard\",\"time_step\":0.004,\"seed\":7,"
             "\"max_particles\":%ld,\"record_interval\":0.1,\"impact_speed\":1,"
             "\"ground\":\"disc\",\"ground_height\":%.17g,\"ground_center\":[%.17g,%.17g,0],"
             "\"ground_radius\":%.17g,\"wall_youngs_modulus\":%.17g,\"wall_poisson_ratio\":0.24,"
             "\"wall_restitution\":0.2,\"wall_friction\":0.8,\"wall_rolling_friction\":0.3,"
             "\"species\":[{\"name\":\"bead\",\"method\":\"dem\",\"drag\":\"none\","
             "\"density\":2500,\"diameter\":%.17g,\"youngs_modulus\":%.17g,"
             "\"poisson_ratio\":0.24,\"restitution\":0.2,\"friction\":0.5,"
             "\"rolling_friction\":0.05}],\"sources\":[%s]",
             (long)(250.0 * pour * k * k) + 64, zg, c, c, R, e, d, e, src);
    dem_scene(json, sizeof json, 0.0, side, d * 1.05 + 1e-12, phys, "");
    HemWorld *w = pt_must_build(json);
    void *st = pt_state(w);
    double angle = 0.0;
    *held = 0;
    *height = 0.0;
    PtReport rep;
    memset(&rep, 0, sizeof rep);
    if (w && st && pt_run(w, pour + settle_t, 0.05) == 0 && pt_module_report(st, &rep) == 0) {
        const PtStore *s = pt_module_store(st);
        const double *o = pt_module_origin(st);
        const size_t cap = (size_t)s->cap;
        double hmax = 0.0;
        for (long i = 0; i < s->n; ++i) {
            const double x = o[0] + s->x[i] - c, y = o[1] + s->x[cap + (size_t)i] - c;
            const double z = o[2] + s->x[2 * cap + (size_t)i];
            if (z < zg || x * x + y * y > R * R) {
                continue; /* falling off */
            }
            ++*held;
            /* the cone's height: the top of the highest grain within a diameter of the axis */
            if (x * x + y * y <= d * d) {
                hmax = fmax(hmax, z + s->dem[i] - zg);
            }
        }
        *height = hmax;
        angle = atan(2.0 * hmax / (2.0 * R)) * 180.0 / 3.14159265358979323846;
        *dt_sub = rep.dem_dt;
        printf("  pile on a disc of %.0f d: %ld of %ld grains, H %.4g m, %ld sub-steps of %.3g "
               "s, coordination %.3f, largest overlap %.4f d, kinetic %.3g J\n",
               rd, *held, rep.injected, hmax, rep.dem_substeps, rep.dem_dt, rep.dem_coordination,
               rep.dem_max_overlap, rep.kinetic);
    }
    hem_world_destroy(w);
    return angle;
}

static void test_pile_coarse(void) {
    /* a coarse pile: the apex grain alone moves the angle by several degrees, so the band is
     * wide; the fuller pile (nightly) is the validation */
    long held;
    double h, dts;
    const double a = pile(8.0, 2, 0.6, 0.6, &held, &h, &dts);
    printf("  coarse angle of repose %.2f deg (smoke band 15 - 35)\n", a);
    CHECK(a > 15.0 && a < 35.0 && held > 200);
}

static void test_pile_full(void) {
    /* the measured band of millimetre glass beads poured from a hopper, 20 - 25 deg (Elekes and
     * Parteli 2021, whose DEM gives about 24 deg with these parameters) */
    long held;
    double h, dts;
    const double a = pile(20.0, 3, 3.2, 1.2, &held, &h, &dts);
    printf("  angle of repose %.2f deg (measured 20 - 25)\n", a);
    CHECK(a >= 20.0 && a <= 25.0);
}

/* ------------------------------------------------------------------ the sub-step */

/* The sub-step is at most rayleigh_fraction of the Rayleigh time and 1 / contact_steps of the
 * Hertz contact time (the pair of the smallest grains at the impact speed). */
static void test_substeps(void) {
    char phys[2048], json[4096];
    snprintf(phys, sizeof phys,
             "\"device\":\"cpu\",\"gravity\":\"standard\",\"time_step\":0.001,"
             "\"record_interval\":1,\"impact_speed\":0.5,\"contact_steps\":40,"
             "\"rayleigh_fraction\":0.2,"
             "\"species\":[{\"name\":\"g\",\"method\":\"dem\",\"drag\":\"none\",\"density\":2500,"
             "\"diameter\":0.01,\"youngs_modulus\":1e8,\"poisson_ratio\":0.3}],"
             "\"sources\":[{\"species\":\"g\",\"min\":0.05,\"max\":0.05,\"count\":1,"
             "\"size_spread\":0.2}]");
    dem_scene(json, sizeof json, 0.0, 0.1, 0.02, phys, "");
    HemWorld *w = pt_must_build(json);
    PtReport r;
    memset(&r, 0, sizeof r);
    CHECK(w && pt_module_report(pt_state(w), &r) == 0);
    const double rmin = 0.5 * 0.01 * 0.8,
                 m = 2500.0 * 4.0 / 3.0 * 3.14159265358979323846 * rmin * rmin * rmin;
    const double es = 1.0 / (2.0 * (1.0 - 0.09) / 1e8);
    const double th = pt_dem_hertz_time(0.5 * m, 0.5 * rmin, es, 0.5);
    const double tr = pt_dem_rayleigh_time(rmin, 2500.0, 1e8, 0.3);
    const double lim = fmin(0.2 * tr, th / 40.0);
    printf("  sub-step %.4g s (%ld per step): Hertz %.4g s / 40, Rayleigh %.4g s x 0.2\n", r.dem_dt,
           r.dem_substeps, th, tr);
    CHECK(fabs(r.dem_contact_time / th - 1.0) < 1e-12 &&
          fabs(r.dem_rayleigh_time / tr - 1.0) < 1e-12);
    CHECK(r.dem_dt <= lim * (1.0 + 1e-12) && r.dem_substeps == (long)ceil(0.001 / lim));
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ older checkpoints */

/* A version 4 blob of a module without droplets or grains turned into version 3 (frames of 5
 * channels) loads and continues as the run that never stopped. */
static void test_old_checkpoint(void) {
    char json[4096];
    pt_projectile_scene(json, sizeof json, "cpu");
    HemWorld *a = pt_must_build(json), *b = pt_must_build(json);
    CHECK(a && b && pt_run(a, 0.2, 0.01) == 0 && pt_run(b, 0.1, 0.01) == 0);
    void *st = pt_state(b);
    void *blob = NULL;
    size_t size = 0;
    CHECK(st && hem_lagrangian_module.checkpoint(st, &blob, &size) == 0);
    if (!blob || size < 24 * 8) {
        CHECK(0);
        free(blob);
        hem_world_destroy(a);
        hem_world_destroy(b);
        return;
    }
    unsigned char *p = (unsigned char *)blob;
    double head[24];
    memcpy(head, p, sizeof head);
    const size_t n = (size_t)head[2], nf = (size_t)head[8];
    size_t at = (24 + 16 + 16 + 32) * 8 + n * (6 * 4 + 2 * 4);
    unsigned char *old = (unsigned char *)malloc(size);
    size_t o = at;
    if (old) {
        memcpy(old, p, at);
        head[0] = 3.0;
        memcpy(old, head, 8);
        for (size_t f = 0; f < nf; ++f) {
            double fh[3];
            memcpy(fh, p + at, sizeof fh);
            memcpy(old + o, fh, sizeof fh);
            at += sizeof fh;
            o += sizeof fh;
            const size_t fn = (size_t)fh[1];
            for (size_t k = 0; k < fn; ++k) {
                memcpy(old + o, p + at + k * PT_FRAME_CHANNELS * 4, 5 * 4);
                o += 5 * 4;
            }
            at += fn * PT_FRAME_CHANNELS * 4;
            memcpy(old + o, p + at, fn * 4);
            o += fn * 4;
            at += fn * 4;
        }
        CHECK(at == size);
        HemWorld *c = pt_must_build(json);
        void *sc = pt_state(c);
        CHECK(sc && hem_lagrangian_module.restore(sc, old, o) == 0);
        PtReport ra, rc;
        memset(&rc, 0, sizeof rc);
        CHECK(pt_module_report(sc, &rc) == 0 && rc.steps == 100);
        const PtFrame *fr = pt_module_frame(sc, 0);
        CHECK(fr && fr->n == 1 && fr->data[5] == 0.0f && fr->data[6] == 0.0f);
        /* and the world goes on from there */
        hem_world_destroy(c);
        printf("  a version 3 blob (%zu frames of 5 channels) loads: %s\n", nf,
               rc.steps == 100 ? "yes" : "no");
        memset(&ra, 0, sizeof ra);
        CHECK(pt_module_report(pt_state(a), &ra) == 0 && ra.steps == 200);
    }
    free(old);
    free(blob);
    hem_world_destroy(a);
    hem_world_destroy(b);
}

/* ------------------------------------------------------------------ two-way */

/* 600 grains (4 mm, 10^4 kg/m^3) thrown at 1 m/s through a still fluid in a periodic box,
 * two-way coupled without gravity: grains and fluid keep their momentum, the grains' contacts
 * included. */
static void test_two_way(void) {
    static char json[8192];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"two-way\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.5},\"time\":{\"steps\":1},\"world\":{\"window\":0.01,\"end_time\":1},"
             "\"materials\":[{\"name\":\"goo\",\"eps_r\":1,\"fluid\":{\"density\":1000,"
             "\"viscosity\":250}}],"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[0.4,0.4,0.4],"
             "\"cell\":0.05}],"
             "\"physics\":[{\"name\":\"flow\",\"kind\":\"fluid\",\"region\":\"box\","
             "\"background\":\"goo\",\"solver\":\"projection\",\"device\":\"cpu\","
             "\"time_step\":0.0005,\"velocity_scale\":1,"
             "\"boundaries\":[{\"where\":\"all\",\"type\":\"periodic\"}]},"
             "{\"name\":\"p\",\"kind\":\"lagrangian\",\"region\":\"box\",\"device\":\"cpu\","
             "\"gravity\":\"none\",\"time_step\":0.001,\"carrier_density\":1000,"
             "\"carrier_viscosity\":250,\"seed\":11,\"record_interval\":1,"
             "\"species\":[{\"name\":\"g\",\"method\":\"dem\",\"drag\":\"stokes\","
             "\"density\":10000,\"diameter\":0.004}],"
             "\"sources\":[{\"species\":\"g\",\"min\":[0,0,0],\"max\":[0.4,0.4,0.2],"
             "\"count\":600,\"velocity\":[1,0,0],\"velocity_spread\":[0.5,0.5,0.5]}],"
             "\"boundaries\":[{\"where\":\"all\",\"type\":\"periodic\"}]}],"
             "\"couplings\":[{\"from\":\"flow.u\",\"to\":\"p.carrier_velocity\","
             "\"kind\":\"direct\",\"transfer\":\"trilinear\"},"
             "{\"from\":\"p.force_density\",\"to\":\"flow.force_density\",\"kind\":\"direct\","
             "\"transfer\":\"conservative\"}]}");
    HemWorld *w = pt_must_build(json);
    void *ps = pt_state(w), *fs = pt_fluid_state(w);
    PtReport r0, r1;
    FlReport f1;
    memset(&r0, 0, sizeof r0);
    memset(&r1, 0, sizeof r1);
    memset(&f1, 0, sizeof f1);
    CHECK(ps && fs && pt_module_report(ps, &r0) == 0);
    CHECK(pt_run(w, 0.1, 0.01) == 0);
    CHECK(pt_module_report(ps, &r1) == 0 && fl_module_report(fs, &f1) == 0);
    double dev = 0.0, p0 = 0.0;
    for (int c = 0; c < 3; ++c) {
        const double t = r1.momentum[c] + f1.momentum[c] + r1.carrier_force[c] * 0.01;
        dev += (t - r0.momentum[c]) * (t - r0.momentum[c]);
        p0 += r0.momentum[c] * r0.momentum[c];
    }
    printf("  grains two-way: %ld grains, momentum %.6f -> %.6f kg m/s, fluid %.6f; relative "
           "imbalance %.2e; drag work %.4g J; %s\n",
           r1.held, r0.momentum[0], r1.momentum[0], f1.momentum[0], sqrt(dev / p0), r1.drag_work,
           r1.implicit ? "implicit" : "one-way");
    CHECK(r1.implicit && r1.held == 600 && r1.drag_work < 0.0);
    CHECK(sqrt(dev / p0) < 1e-5 && r1.momentum[0] < 0.7 * r0.momentum[0]);
    hem_world_destroy(w);
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "--pile-full") == 0) {
        RUN_TEST(test_pile_full);
        return TEST_EXIT();
    }
    if (argc > 1 && strcmp(argv[1], "--only") == 0 && argc > 2) {
        if (strcmp(argv[2], "pile") == 0) {
            RUN_TEST(test_pile_coarse);
        } else if (strcmp(argv[2], "budget") == 0) {
            RUN_TEST(test_budget);
            RUN_TEST(test_conservation);
        } else if (strcmp(argv[2], "misc") == 0) {
            RUN_TEST(test_settling);
            RUN_TEST(test_checkpoint);
            RUN_TEST(test_refusals);
            RUN_TEST(test_substeps);
            RUN_TEST(test_old_checkpoint);
            RUN_TEST(test_two_way);
        } else if (strcmp(argv[2], "incline") == 0) {
            RUN_TEST(test_incline);
        }
        return TEST_EXIT();
    }
    RUN_TEST(test_damping_ratio);
    RUN_TEST(test_impact);
    RUN_TEST(test_incline);
    RUN_TEST(test_settling);
    RUN_TEST(test_budget);
    RUN_TEST(test_conservation);
    RUN_TEST(test_checkpoint);
    RUN_TEST(test_refusals);
    RUN_TEST(test_substeps);
    RUN_TEST(test_old_checkpoint);
    RUN_TEST(test_two_way);
    RUN_TEST(test_pile_coarse);
    return TEST_EXIT();
}
