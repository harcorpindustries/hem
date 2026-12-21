/*
 * V&V report cases: heat transfer, following ASME V&V 20-2009 (R2021). Code verification by the
 * observed order of accuracy against exact solutions; solution verification by the grid
 * convergence index (Celik et al. 2008); the validation comparison E = S - D with u_val. The
 * scenes and tolerances are those of the authoritative ctests unit.heat and unit.heat_em.
 */
#include "validation/vv.h"

#include "heat/heat.h"
#include "hem/hem.h"
#include "hem/world.h"
#include "world/module_em.h"
#include "world/modules.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double k_pi = 3.14159265358979323846;

static HemWorld *build(const char *json, VvResult *r) {
    HemScene s;
    char err[1024] = "";
    if (hem_scene_parse_json(json, &s, err, sizeof err) != 0) {
        vv_error(r, "scene refused: %.200s", err);
        return NULL;
    }
    HemWorld *w = hem_world_from_scene(&s, err, sizeof err);
    hem_scene_free(&s);
    if (!w) {
        vv_error(r, "world refused: %.200s", err);
    }
    return w;
}

static int steps(HemWorld *w, double dt, int n, VvResult *r) {
    for (int i = 0; i < n; ++i) {
        if (hem_world_step(w, dt) != 0) {
            return vv_error(r, "step failed: %.200s", hem_world_error(w));
        }
    }
    return 0;
}

static const float *field(HemWorld *w, const char *name) {
    return hem_world_field_data(w, hem_world_find_field(w, name));
}

/* u_num as a standard uncertainty from a study's fine-grid GCI (Celik 2008, factor 1.25). */
static double u_num(const VvStudy *st) {
    return st && st->gci.ok ? st->gci.gci21 * fabs(st->phi[0]) / 1.25 : NAN;
}

/* ------------------------------------------------------------------ erfc slab */

#define SLAB_K   50.0
#define SLAB_RHO 7800.0
#define SLAB_CP  500.0

/* A 0.1 m steel slab of n cells, face x = 0 held 100 K above the initial 300 K, Crank-Nicolson
 * windows of dt to t. Largest |T - exact| and the heat content per area, int (T - 300) dx. */
static int slab_run(int n, double dt, double t, VvResult *r, double *max_err, double *content) {
    char json[2048];
    const double h = 0.1 / n;
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"slab\",\"domain\":{\"min\":0,\"max\":0.1,"
             "\"cell\":0.01},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"steel\",\"eps_r\":1,\"thermal\":{\"density\":%g,"
             "\"conductivity\":%g,\"heat_capacity\":%g}}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.1,%.17g,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"background\":\"steel\",\"scheme\":\"crank_nicolson\",\"device\":\"cpu\","
             "\"initial_temperature\":300,\"tolerance\":1e-12,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"temperature\","
             "\"temperature\":400}]}]}",
             SLAB_RHO, SLAB_K, SLAB_CP, h, h, h);
    HemWorld *w = build(json, r);
    if (!w) {
        return -1;
    }
    const int windows = (int)floor(t / dt + 0.5);
    if (steps(w, dt, windows, r) != 0) {
        hem_world_destroy(w);
        return -1;
    }
    const float *T = field(w, "heat.T");
    const double alpha = SLAB_K / (SLAB_RHO * SLAB_CP);
    double e = 0.0, q = 0.0;
    for (int i = 0; i < n; ++i) {
        const double x = (i + 0.5) * h;
        const double ex = 400.0 - 100.0 * erf(x / (2.0 * sqrt(alpha * t)));
        e = fmax(e, fabs(T[i] - ex));
        q += ((double)T[i] - 300.0) * h;
    }
    hem_world_destroy(w);
    *max_err = e;
    *content = q;
    return 0;
}

static int run_slab(const VvContext *ctx, VvResult *r) {
    const double t = 20.0, alpha = SLAB_K / (SLAB_RHO * SLAB_CP);
    /* int_0^inf 100 erfc(x / 2 sqrt(alpha t)) dx = 200 sqrt(alpha t / pi); the slab's far face
     * at 0.1 m sees erfc(3.1), below 1e-5 */
    const double content_exact = 200.0 * sqrt(alpha * t / k_pi);
    const int quick = ctx->level == VV_QUICK;
    const int ns[3] = {200, 100, 50};
    double h[3] = {0}, err[3] = {0}, content[3] = {0};
    const int ng = quick ? 1 : 3;
    for (int g = 0; g < ng; ++g) {
        vv_progress(ctx, "erfc slab, %d cells", ns[g]);
        /* dt small enough that the time error (second order) is below the space error */
        if (slab_run(ns[g], 0.005, t, r, &err[g], &content[g]) != 0) {
            return -1;
        }
        h[g] = 0.1 / ns[g];
        if (ns[g] == 200) {
            vv_check(r, "largest |T - erfc solution|, 200 cells (0.5 mm)", "K", err[g], 0.0,
                     VV_ERR_ABS, 0.006, "unit.heat: Crank-Nicolson on 200 cells < 0.006 K");
        }
    }
    if (!quick) {
        VvStudy *st = vv_study(r, "largest error against erfc", "K", h, err, 3, 0.0, 2.0, 1.72,
                               "unit.heat: error ratio > 3.3 when the cells halve (p > 1.72)");
        if (st) {
            snprintf(st->h_label, sizeof st->h_label, "cell (mm)");
            st->h_scale = 1e3;
        }
        VvStudy *sc = vv_study(r, "heat content per area int (T - 300) dx", "K m", h, content, 3,
                               content_exact, 2.0, 0.0, "");
        if (sc) {
            snprintf(sc->h_label, sizeof sc->h_label, "cell (mm)");
            sc->h_scale = 1e3;
            vv_validation(r, "heat content per area", "K m", content[0], content_exact, u_num(sc),
                          0.0, 0.0, "GCI fine / 1.25 (Celik 2008)");
        }
        /* the profile on the finest grid against erfc, for FSV */
        vv_note(r, "Crank-Nicolson, dt 0.005 s for 20 s; T stored in float (about 3e-5 K).");
    }
    return 0;
}

/* ------------------------------------------------------------------ steady 3D */

/* Centre value of -lap u = 1 on the box a * b * c with u = 0 on the faces (series). */
static double box_centre(double a, double b, double c) {
    double s = 0.0;
    for (int l = 1; l < 400; l += 2) {
        const double sl = ((l - 1) / 2) % 2 ? -1.0 : 1.0;
        for (int m = 1; m < 400; m += 2) {
            const double sm = ((m - 1) / 2) % 2 ? -1.0 : 1.0;
            for (int n = 1; n < 400; n += 2) {
                const double sn = ((n - 1) / 2) % 2 ? -1.0 : 1.0;
                const double lam =
                    k_pi * k_pi *
                    ((double)l * l / (a * a) + (double)m * m / (b * b) + (double)n * n / (c * c));
                s += 64.0 / (k_pi * k_pi * k_pi * l * m * n) * sl * sm * sn / lam;
            }
        }
    }
    return s;
}

static int steady_run(int n, VvResult *r, double *rise) {
    char json[4096];
    const double h = 0.1 / n;
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"cube\",\"domain\":{\"min\":0,\"max\":0.1,"
             "\"cell\":0.01},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"m\",\"eps_r\":1,\"thermal\":{\"density\":1000,"
             "\"conductivity\":2,\"heat_capacity\":1000}}],"
             "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":0.1,\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"background\":\"m\",\"scheme\":\"steady\",\"device\":\"cpu\","
             "\"initial_temperature\":300,\"tolerance\":1e-13,\"newton_tolerance\":1e-9,"
             "\"anisotropy\":[{\"material\":\"m\",\"factors\":[1,4,9]}],"
             "\"sources\":[{\"power_density\":1e5}],"
             "\"boundaries\":[{\"where\":\"all\",\"type\":\"temperature\","
             "\"temperature\":300}]}]}",
             h);
    HemWorld *w = build(json, r);
    if (!w) {
        return -1;
    }
    if (steps(w, 1.0, 1, r) != 0) {
        hem_world_destroy(w);
        return -1;
    }
    const float *T = field(w, "heat.T");
    const int c = n / 2;
    *rise = T[c + n * (c + n * c)] - 300.0;
    hem_world_destroy(w);
    return 0;
}

static int run_steady(const VvContext *ctx, VvResult *r) {
    const double L = 0.1;
    /* k (u_xx + 4 u_yy + 9 u_zz) = -Q is the isotropic problem on L * L/2 * L/3 */
    const double want = 1e5 / 2.0 * box_centre(L, L / 2.0, L / 3.0);
    const int quick = ctx->level == VV_QUICK;
    const int ns[3] = {41, 21, 11};
    double h[3] = {0}, rise[3] = {0};
    const int first = quick ? 1 : 0;
    for (int g = first; g < 3; ++g) {
        vv_progress(ctx, "steady cube, %d^3 cells", ns[g]);
        if (steady_run(ns[g], r, &rise[g]) != 0) {
            return -1;
        }
        h[g] = L / ns[g];
        char q[112];
        snprintf(q, sizeof q, "centre temperature rise, %d^3 cells", ns[g]);
        const double tol = ns[g] == 21 ? 2.5e-3 : ns[g] == 11 ? 8e-3 : 2.5e-3;
        vv_check(r, q, "K", rise[g], want, VV_ERR_REL, tol,
                 ns[g] == 41 ? "the 21^3 bound of unit.heat (a finer grid does better)"
                             : "unit.heat");
    }
    if (!quick) {
        VvStudy *st = vv_study(r, "centre temperature rise", "K", h, rise, 3, want, 2.0, 1.70,
                               "unit.heat: error ratio > 3 from 11^3 to 21^3 (p > 1.70)");
        if (st) {
            snprintf(st->h_label, sizeof st->h_label, "cell (mm)");
            st->h_scale = 1e3;
            vv_validation(r, "centre temperature rise", "K", rise[0], want, u_num(st), 0.0, 0.0,
                          "GCI fine / 1.25 (Celik 2008)");
        }
    }
    vv_note(r, "Anisotropic conductivity (1, 4, 9) with a uniform source, steady solve; reference "
               "the triple Fourier series of the equivalent isotropic box (199^3 terms).");
    return 0;
}

/* ------------------------------------------------------------------ contact resistance */

static int run_contact(const VvContext *ctx, VvResult *r) {
    (void)ctx;
    const double R = 2e-4, ka = 10.0, kb = 200.0, h = 0.001;
    char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"wall\",\"domain\":{\"min\":0,\"max\":0.05,"
             "\"cell\":0.01},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"a\",\"eps_r\":1,\"thermal\":{\"density\":1000,"
             "\"conductivity\":%g,\"heat_capacity\":500}},{\"name\":\"b\",\"eps_r\":1,"
             "\"thermal\":{\"density\":2700,\"conductivity\":%g,\"heat_capacity\":900}}],"
             "\"objects\":[{\"name\":\"A\",\"type\":\"box\",\"material\":\"a\","
             "\"min\":[0,0,0],\"max\":[0.02,0.001,0.001]},{\"name\":\"B\",\"type\":\"box\","
             "\"material\":\"b\",\"min\":[0.02,0,0],\"max\":[0.05,0.001,0.001]}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.05,0.001,0.001],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"scheme\":\"steady\",\"device\":\"cpu\",\"tolerance\":1e-14,"
             "\"newton_tolerance\":1e-10,\"contacts\":[{\"a\":\"A\",\"b\":\"B\","
             "\"resistance\":%g}],\"boundaries\":[{\"where\":\"xmin\",\"type\":\"temperature\","
             "\"temperature\":400},{\"where\":\"xmax\",\"type\":\"temperature\","
             "\"temperature\":300}]}]}",
             ka, kb, R);
    HemWorld *w = build(json, r);
    if (!w) {
        return -1;
    }
    if (steps(w, 1.0, 1, r) != 0) {
        hem_world_destroy(w);
        return -1;
    }
    const float *T = field(w, "heat.T");
    const double q = 100.0 / (0.02 / ka + R + 0.03 / kb);
    double x[50], got[50], want[50], err = 0.0;
    for (int i = 0; i < 50; ++i) {
        x[i] = (i + 0.5) * h;
        want[i] = x[i] < 0.02 ? 400.0 - q * x[i] / ka : 300.0 + q * (0.05 - x[i]) / kb;
        got[i] = T[i];
        err = fmax(err, fabs(got[i] - want[i]));
    }
    vv_check(r, "largest |T - exact| through the composite wall", "K", err, 0.0, VV_ERR_ABS, 1e-4,
             "unit.heat: exact in 1D; T is stored in float");
    vv_check(r, "temperature jump across the joint", "K", (double)T[19] - T[20],
             q * (0.5 * h / ka + R + 0.5 * h / kb), VV_ERR_ABS, 2e-4,
             "unit.heat: two float values of about 350 K");
    vv_series(r, "temperature through the wall with a contact resistance", "x (m)", "T (K)", x, got,
              want, 50, 1);
    hem_world_destroy(w);
    vv_note(r, "The profile is piecewise linear, which the finite-volume scheme reproduces "
               "exactly on any grid: a grid study is not informative here.");
    return 0;
}

/* ------------------------------------------------------------------ Stefan problem */

static int stefan_run(int n, double h, VvResult *r, double *rel) {
    const double k = 0.2, rho = 800.0, cp = 2000.0, L = 2e5, tm = 300.0, ts = 310.0;
    const double mushy = 0.5, t = 3600.0, window = 60.0;
    char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"stefan\",\"domain\":{\"min\":0,\"max\":0.02,"
             "\"cell\":0.01},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"wax\",\"eps_r\":2,\"thermal\":{\"density\":%g,"
             "\"conductivity\":%g,\"heat_capacity\":%g},\"phase_change\":{\"melting_point\":%g,"
             "\"latent_fusion\":%g}}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[%.17g,%.17g,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"background\":\"wax\",\"scheme\":\"explicit\",\"device\":\"cpu\",\"mushy_range\":%g,"
             "\"initial_temperature\":%g,\"tolerance\":1e-12,\"newton_tolerance\":1e-7,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"temperature\",\"temperature\":%g}]}]}",
             rho, k, cp, tm, L, n * h, h, h, h, mushy, tm - 0.5 * mushy, ts);
    HemWorld *w = build(json, r);
    if (!w) {
        return -1;
    }
    if (steps(w, window, (int)(t / window + 0.5), r) != 0) {
        hem_world_destroy(w);
        return -1;
    }
    HeatReport rep;
    heat_module_report(hem_world_module_state(w, 0), &rep);
    const double front = rep.liquid_fraction * n * h;
    const double st_n = cp * (ts - tm) / L;
    double lo = 1e-6, hi = 3.0;
    for (int i = 0; i < 200; ++i) {
        const double mid = 0.5 * (lo + hi);
        if (mid * exp(mid * mid) * erf(mid) < st_n / sqrt(k_pi)) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    const double exact = 2.0 * lo * sqrt(k / (rho * cp) * t);
    *rel = (front - exact) / exact;
    hem_world_destroy(w);
    return 0;
}

static int run_stefan(const VvContext *ctx, VvResult *r) {
    const int quick = ctx->level == VV_QUICK;
    /* the same 20 mm column in 80, 160 and 40 cells */
    const int ns[3] = {160, 80, 40};
    double h[3] = {0}, rel[3] = {0}, one[3] = {0};
    const int ng = quick ? 1 : 3;
    for (int g = 0; g < ng; ++g) {
        const int n = quick ? 80 : ns[g];
        h[g] = 0.02 / n;
        vv_progress(ctx, "Stefan problem, %d cells", n);
        if (stefan_run(n, h[g], r, &rel[g]) != 0) {
            return -1;
        }
        one[g] = 1.0 + rel[g]; /* front / exact */
        char q[112];
        snprintf(q, sizeof q, "melt front after 1 h, %d cells (relative to exact)", n);
        vv_check(r, q, "1", one[g], 1.0, VV_ERR_ABS, 0.02,
                 "unit.heat: explicit enthalpy method within 2 % on 80 cells");
    }
    if (!quick) {
        VvStudy *st = vv_study(r, "melt front / exact", "1", h, one, 3, 1.0, 0.0, 0.0,
                               "enthalpy method with a 0.5 K mushy range: no design order");
        if (st) {
            snprintf(st->h_label, sizeof st->h_label, "cell (mm)");
            st->h_scale = 1e3;
            vv_validation(r, "melt front / exact", "1", one[0], 1.0, u_num(st), 0.0, 0.0,
                          "GCI fine / 1.25 (Celik 2008)");
        }
    }
    vv_note(r, "Neumann's solution: s = 2 lambda sqrt(alpha t), lambda e^{lambda^2} erf(lambda) = "
               "St / sqrt(pi). The mushy range and the front taken from the melted fraction "
               "bound the attainable accuracy; the order is reported, not required.");
    return 0;
}

/* ------------------------------------------------------------------ radiation */

static int run_plates(const VvContext *ctx, VvResult *r) {
    (void)ctx;
    const double k = 50.0, h = 0.001, e1 = 0.8, e2 = 0.5;
    char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"plates\",\"domain\":{\"min\":0,\"max\":0.01,"
             "\"cell\":0.001},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"a\",\"eps_r\":1,\"thermal\":{\"density\":3000,"
             "\"conductivity\":%g,\"heat_capacity\":500,\"emissivity\":%g}},{\"name\":\"b\","
             "\"eps_r\":1,\"thermal\":{\"density\":3000,\"conductivity\":%g,\"heat_capacity\":500,"
             "\"emissivity\":%g}}],"
             "\"objects\":[{\"name\":\"A\",\"type\":\"box\",\"material\":\"a\",\"min\":[0,0,0],"
             "\"max\":[0.004,0.004,0.002]},{\"name\":\"B\",\"type\":\"box\",\"material\":\"b\","
             "\"min\":[0,0,0.008],\"max\":[0.004,0.004,0.01]}],"
             "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":[0.004,0.004,0.01],\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"scheme\":\"steady\",\"device\":\"cpu\",\"initial_temperature\":750,"
             "\"tolerance\":1e-13,\"newton_tolerance\":1e-7,\"newton_iterations\":200,"
             "\"exchange_rays\":4096,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"periodic\"},{\"where\":\"xmax\","
             "\"type\":\"periodic\"},{\"where\":\"ymin\",\"type\":\"periodic\"},{\"where\":"
             "\"ymax\",\"type\":\"periodic\"},{\"where\":\"zmin\",\"type\":\"temperature\","
             "\"temperature\":1000},{\"where\":\"zmax\",\"type\":\"temperature\","
             "\"temperature\":500},{\"where\":\"surface\",\"type\":\"exchange\"}]}]}",
             k, e1, k, e2);
    HemWorld *w = build(json, r);
    if (!w) {
        return -1;
    }
    if (steps(w, 1.0, 1, r) != 0) {
        hem_world_destroy(w);
        return -1;
    }
    const float *T = field(w, "heat.T");
    const size_t layer = 16;
    double t1 = 0.0, t2 = 0.0, q_in = 0.0, q_out = 0.0;
    for (size_t c = 0; c < layer; ++c) {
        t1 += pow(T[1 * layer + c], 4.0) / layer;
        t2 += pow(T[8 * layer + c], 4.0) / layer;
        q_in += k * (1000.0 - T[c]) / (0.5 * h) / layer;
        q_out += k * (T[9 * layer + c] - 500.0) / (0.5 * h) / layer;
    }
    const double q_rad = HEAT_SIGMA * (t1 - t2) / (1.0 / e1 + 1.0 / e2 - 1.0);
    hem_world_destroy(w);
    const char *src = "unit.heat: 0.2 % (the surfaces' temperature taken half a cell in)";
    vv_check(r, "conducted flux into plate A against the gray-plates exchange", "W/m^2", q_in,
             q_rad, VV_ERR_REL, 2e-3, src);
    vv_check(r, "conducted flux out of plate B against the gray-plates exchange", "W/m^2", q_out,
             q_rad, VV_ERR_REL, 2e-3, src);
    vv_note(r, "q = sigma (T1^4 - T2^4) / (1/eps1 + 1/eps2 - 1) at the surface temperatures "
               "reached; ray-cast view factors (4096 rays).");
    return 0;
}

static int sphere_run(double cell, VvResult *r, double *rel) {
    const double r1 = 0.03, r2 = 0.08, e2 = 0.5, power = 50.0;
    char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"spheres\",\"domain\":{\"min\":-0.1,\"max\":0.1,"
             "\"cell\":0.01},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"shell\",\"eps_r\":1,\"thermal\":{\"density\":2700,"
             "\"conductivity\":200,\"heat_capacity\":900,\"emissivity\":%g}},{\"name\":\"core\","
             "\"eps_r\":1,\"thermal\":{\"density\":8900,\"conductivity\":400,\"heat_capacity\":385,"
             "\"emissivity\":1}},{\"name\":\"void\",\"eps_r\":1}],"
             "\"objects\":[{\"name\":\"cavity\",\"type\":\"sphere\",\"material\":\"void\","
             "\"center\":[0,0,0],\"radius\":%g},{\"name\":\"core\",\"type\":\"sphere\","
             "\"material\":\"core\",\"center\":[0,0,0],\"radius\":%g}],"
             "\"regions\":[{\"name\":\"r\",\"min\":-0.1,\"max\":0.1,\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"background\":\"shell\",\"scheme\":\"steady\",\"device\":\"cpu\","
             "\"initial_temperature\":400,\"tolerance\":1e-10,\"newton_tolerance\":1e-5,"
             "\"newton_iterations\":200,\"exchange_rays\":2000,"
             "\"sources\":[{\"entity\":\"core\",\"power\":%g}],"
             "\"boundaries\":[{\"where\":\"all\",\"type\":\"temperature\",\"temperature\":300},"
             "{\"where\":\"surface\",\"type\":\"exchange\"}]}]}",
             e2, r2, r1, cell, power);
    HemWorld *w = build(json, r);
    if (!w) {
        return -1;
    }
    if (steps(w, 1.0, 1, r) != 0) {
        hem_world_destroy(w);
        return -1;
    }
    void *st = hem_world_module_state(w, 0);
    const double hc = 0.5 * cell;
    const double c[3] = {hc, hc, hc}, wall[3] = {r2 + 1.2 * cell, hc, hc};
    const double t1 = heat_module_probe(st, c), t2 = heat_module_probe(st, wall);
    const double a1 = 4.0 * k_pi * r1 * r1, a2 = 4.0 * k_pi * r2 * r2;
    const double want =
        HEAT_SIGMA * a1 * (pow(t1, 4.0) - pow(t2, 4.0)) / (1.0 + (a1 / a2) * (1.0 / e2 - 1.0));
    *rel = (want - power) / power;
    hem_world_destroy(w);
    return 0;
}

static int run_spheres(const VvContext *ctx, VvResult *r) {
    const int quick = ctx->level == VV_QUICK;
    const double cells[3] = {0.005, 0.0066666666666666671, 0.01};
    double rel[3] = {0}, one[3] = {0};
    const int first = quick ? 2 : 0;
    for (int g = first; g < 3; ++g) {
        vv_progress(ctx, "concentric spheres, %.2f mm cells", cells[g] * 1e3);
        if (sphere_run(cells[g], r, &rel[g]) != 0) {
            return -1;
        }
        one[g] = 1.0 + rel[g];
    }
    if (quick) {
        vv_note(r, "10 mm cells: exchange / power %.4f.", one[2]);
    }
    if (!quick) {
        VvStudy *st =
            vv_study(r, "analytic exchange / heating power", "1", cells, one, 3, 1.0, 1.0, 0.58,
                     "unit.heat: error ratio > 1.5 when the cells halve (p > 0.58): "
                     "staircased surfaces sit within a cell");
        if (st) {
            snprintf(st->h_label, sizeof st->h_label, "cell (mm)");
            st->h_scale = 1e3;
            vv_validation(r, "analytic exchange / heating power", "1", one[0], 1.0, u_num(st), 0.0,
                          0.0, "GCI fine / 1.25 (Celik 2008)");
        }
    }
    vv_note(r, "P = sigma A1 (T1^4 - T2^4) / (1/eps1 + (A1/A2)(1/eps2 - 1)) at the temperatures "
               "reached; the voxelised spheres converge to the nominal ones at first order.");
    return 0;
}

/* ------------------------------------------------------------------ microwave heating */

#define MW_F0    2.45e9
#define MW_EPS   10.0
#define MW_SIGMA 0.5
#define MW_THICK 0.02
#define MW_RHO   1000.0
#define MW_CP    3600.0

typedef struct Cx {
    double re, im;
} Cx;

static Cx cx(double re, double im) {
    const Cx z = {re, im};
    return z;
}
static Cx cadd(Cx a, Cx b) {
    return cx(a.re + b.re, a.im + b.im);
}
static Cx csub(Cx a, Cx b) {
    return cx(a.re - b.re, a.im - b.im);
}
static Cx cmul(Cx a, Cx b) {
    return cx(a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re);
}
static Cx cdiv(Cx a, Cx b) {
    const double d = b.re * b.re + b.im * b.im;
    return cx((a.re * b.re + a.im * b.im) / d, (a.im * b.re - a.re * b.im) / d);
}
static Cx csqrt_(Cx a) {
    const double m = sqrt(sqrt(a.re * a.re + a.im * a.im));
    const double t = 0.5 * atan2(a.im, a.re);
    return cx(m * cos(t), m * sin(t));
}
static Cx cexp_(Cx a) {
    const double m = exp(a.re);
    return cx(m * cos(a.im), m * sin(a.im));
}
static double cabs2(Cx a) {
    return a.re * a.re + a.im * a.im;
}

/* Fraction of a normally incident plane wave the slab absorbs (transfer matrix). */
static double absorbed_fraction(double f, double eps_r, double sigma, double d) {
    const double c0 = HEM_C0, mu0 = HEM_MU0; /* CODATA 2022 (hem/scene.h) */
    const double eps0 = 1.0 / (mu0 * c0 * c0);
    const double w = 2.0 * k_pi * f;
    const Cx n = csqrt_(cx(eps_r, -sigma / (w * eps0)));
    const Cx one = cx(1.0, 0.0);
    const Cx r12 = cdiv(csub(one, n), cadd(one, n));
    const Cx r23 = cdiv(csub(n, one), cadd(n, one));
    const Cx t12 = cdiv(cx(2.0, 0.0), cadd(one, n));
    const Cx t23 = cdiv(cmul(cx(2.0, 0.0), n), cadd(n, one));
    const Cx kd = cmul(n, cx(0.0, -w / c0 * d));
    const Cx ph = cexp_(kd), ph2 = cmul(ph, ph);
    const Cx den = cadd(one, cmul(cmul(r12, r23), ph2));
    const Cx rr = cdiv(cadd(r12, cmul(r23, ph2)), den);
    const Cx tt = cdiv(cmul(cmul(t12, t23), ph), den);
    return 1.0 - cabs2(rr) - cabs2(tt);
}

static int find_module(HemWorld *w, const char *name) {
    for (int m = 0; m < hem_world_module_count(w); ++m) {
        if (strcmp(hem_world_module_name(w, m), name) == 0) {
            return m;
        }
    }
    return -1;
}

/* The slab heated for 60 s on cells of `cell`: the absorbed power and the mean rise. */
static int microwave_run(double cell, VvResult *r, double *power, double *rise) {
    const double e0 = 1000.0;
    char json[8192];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"microwave slab\","
             "\"domain\":{\"min\":[0,0,0],\"max\":[0.004,0.004,0.15],\"cell\":%.17g},"
             "\"time\":{\"steps\":1,\"courant\":0.99},"
             "\"boundaries\":{\"x-\":\"periodic\",\"x+\":\"periodic\",\"y-\":\"periodic\","
             "\"y+\":\"periodic\",\"z-\":\"cpml\",\"z+\":\"cpml\"},\"pml\":{\"cells\":12},"
             "\"materials\":[{\"name\":\"food\",\"eps_r\":%g,\"sigma\":%g,"
             "\"thermal\":{\"density\":%g,\"conductivity\":0.5,\"heat_capacity\":%g}}],"
             "\"objects\":[{\"name\":\"slab\",\"type\":\"box\",\"material\":\"food\","
             "\"min\":[0,0,0.06],\"max\":[0.004,0.004,%g]}],"
             "\"plane_wave\":{\"direction\":\"+z\",\"polarization\":\"x\","
             "\"box\":{\"min\":[0,0,0.03],\"max\":[0.004,0.004,10]},"
             "\"waveform\":{\"type\":\"sine\",\"f0\":%g,\"amplitude\":%g}},"
             "\"world\":{\"window\":10},"
             "\"physics\":[{\"name\":\"em\",\"kind\":\"em\",\"device\":\"cpu\"},"
             "{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"slab\",\"device\":\"cpu\","
             "\"background\":\"food\",\"scheme\":\"crank_nicolson\","
             "\"initial_temperature\":300,\"tolerance\":1e-12}],"
             "\"regions\":[{\"name\":\"slab\",\"min\":[0,0,0.06],\"max\":[0.004,0.004,0.08],"
             "\"cell\":%.17g}],"
             "\"couplings\":[{\"from\":\"em.loss_density\",\"to\":\"heat.source\","
             "\"kind\":\"time_averaged\",\"transfer\":\"conservative\"}]}",
             cell, MW_EPS, MW_SIGMA, MW_RHO, MW_CP, 0.06 + MW_THICK, MW_F0, e0, cell);
    HemWorld *w = build(json, r);
    if (!w) {
        return -1;
    }
    if (steps(w, 10.0, 6, r) != 0) {
        hem_world_destroy(w);
        return -1;
    }
    HemEmReport er;
    HeatReport hr;
    const int em = find_module(w, "em"), heat = find_module(w, "heat");
    if (em < 0 || heat < 0 || hem_em_module_report(w, em, &er) != 0 ||
        heat_module_report(hem_world_module_state(w, heat), &hr) != 0) {
        hem_world_destroy(w);
        return vv_error(r, "no module reports");
    }
    *power = er.power;
    *rise = hr.t_mean - 300.0;
    hem_world_destroy(w);
    return 0;
}

static int run_microwave(const VvContext *ctx, VvResult *r) {
    const double area = 0.004 * 0.004, e0 = 1000.0;
    const double eta0 = HEM_MU0 * HEM_C0;
    const double want =
        absorbed_fraction(MW_F0, MW_EPS, MW_SIGMA, MW_THICK) * e0 * e0 / (2.0 * eta0) * area;
    const double rise_want = want * 60.0 / (MW_RHO * MW_CP * area * MW_THICK);
    const int quick = ctx->level == VV_QUICK;
    const double cells[3] = {0.0005, 0.001, 0.002};
    double p[3] = {0}, rise[3] = {0};
    const int first = quick ? 1 : 0, last = quick ? 1 : 2;
    for (int g = first; g <= last; ++g) {
        vv_progress(ctx, "microwave slab, %.1f mm cells", cells[g] * 1e3);
        if (microwave_run(cells[g], r, &p[g], &rise[g]) != 0) {
            return -1;
        }
        /* unit.heat_em checks 3 % on 1 mm cells; the 2 mm grid only feeds the study */
        if (cells[g] <= 0.001 + 1e-12) {
            char q[112];
            snprintf(q, sizeof q, "absorbed power, %.1f mm cells", cells[g] * 1e3);
            vv_check(r, q, "W", p[g], want, VV_ERR_REL, 0.03, "unit.heat_em: 3 % on 1 mm cells");
            snprintf(q, sizeof q, "mean temperature rise after 60 s, %.1f mm cells",
                     cells[g] * 1e3);
            vv_check(r, q, "K", rise[g], rise_want, VV_ERR_REL, 0.03,
                     "unit.heat_em: 3 % (follows the absorbed power)");
        } else {
            vv_note(r,
                    "2 mm cells (grid study only): absorbed power %.6g W, %.2f %% from the "
                    "transfer matrix.",
                    p[g], 100.0 * (p[g] - want) / want);
        }
    }
    if (!quick) {
        VvStudy *st =
            vv_study(r, "absorbed power (EM -> heat)", "W", cells, p, 3, want, 2.0, 0.0, "");
        if (st) {
            snprintf(st->h_label, sizeof st->h_label, "cell (mm)");
            st->h_scale = 1e3;
            vv_validation(r, "absorbed power", "W", p[0], want, u_num(st), 0.0, 0.0,
                          "GCI fine / 1.25 (Celik 2008)");
        }
    }
    vv_note(r, "2.45 GHz plane wave on a 20 mm slab (eps_r 10, sigma 0.5 S/m); the reference is "
               "the transfer-matrix absorption and the rise P t / (rho cp V).");
    return 0;
}

/* ------------------------------------------------------------------ energy budget */

static int run_energy(const VvContext *ctx, VvResult *r) {
    (void)ctx;
    static const char *const schemes[3] = {"crank_nicolson", "backward_euler", "explicit"};
    for (int s = 0; s < 3; ++s) {
        char json[8192];
        snprintf(json, sizeof json,
                 "{\"schema_version\":2,\"name\":\"board\",\"domain\":{\"min\":0,\"max\":0.06,"
                 "\"cell\":0.01},\"time\":{\"steps\":1},"
                 "\"materials\":[{\"name\":\"al\",\"eps_r\":1,\"thermal\":{\"density\":2700,"
                 "\"conductivity\":200,\"heat_capacity\":900,\"emissivity\":0.3}},"
                 "{\"name\":\"pcb\",\"eps_r\":4,\"thermal\":{\"density\":1850,\"conductivity\":0.3,"
                 "\"heat_capacity\":1100,\"emissivity\":0.9}}],"
                 "\"objects\":[{\"name\":\"chip\",\"type\":\"box\",\"material\":\"al\","
                 "\"min\":[0.02,0.02,0.02],\"max\":[0.04,0.04,0.03]}],"
                 "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":[0.06,0.05,0.04],\"cell\":0.01}],"
                 "\"physics\":[{\"name\":\"q\",\"kind\":\"source\",\"region\":\"r\","
                 "\"power_density\":2e4},"
                 "{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\",\"background\":\"pcb\","
                 "\"scheme\":\"%s\",\"device\":\"cpu\",\"initial_temperature\":300,"
                 "\"tolerance\":1e-13,"
                 "\"sources\":[{\"entity\":\"chip\",\"power\":5}],"
                 "\"contacts\":[{\"a\":\"chip\",\"b\":\"pcb\",\"resistance\":1e-4}],"
                 "\"boundaries\":[{\"where\":\"all\",\"type\":\"convection_radiation\",\"h\":15,"
                 "\"ambient\":290,\"radiation_temperature\":250},{\"where\":\"zmin\","
                 "\"type\":\"temperature\",\"temperature\":310},{\"where\":\"xmax\","
                 "\"type\":\"flux\",\"flux\":-200}]}],"
                 "\"couplings\":[{\"from\":\"q.q\",\"to\":\"heat.source\","
                 "\"transfer\":\"conservative\"}]}",
                 schemes[s]);
        HemWorld *w = build(json, r);
        if (!w) {
            return -1;
        }
        if (steps(w, 2.0, 30, r) != 0) {
            hem_world_destroy(w);
            return -1;
        }
        HemModuleStats st;
        hem_world_module_stats(w, 1, &st);
        hem_world_destroy(w);
        const double bal = st.energy_in - st.energy_lost - st.energy_stored;
        const double scale = fabs(st.energy_in) + fabs(st.energy_lost) + fabs(st.energy_stored);
        char q[112];
        snprintf(q, sizeof q, "energy balance in - lost - stored / scale, %s", schemes[s]);
        vv_check(r, q, "1", bal / scale, 0.0, VV_ERR_ABS, 1e-10,
                 "unit.heat: conservation to round-off (1e-10 of the budget)");
    }
    vv_note(r, "A chip on a board: own and coupled sources, a contact resistance, convection and "
               "radiation, a fixed temperature and a flux; 60 s.");
    return 0;
}

const VvCase vv_cases_heat[] = {
    {.id = "heat.erfc_slab",
     .title = "Transient slab with a step in face temperature",
     .domain = "Heat transfer",
     .standard = "ASME V&V 20",
     .clause = "code verification: observed order against an exact solution; GCI; E and u_val",
     .reference = "T = T_s + (T_0 - T_s) erf(x / 2 sqrt(alpha t)) (semi-infinite solid)",
     .quantity = "largest |T - exact|; heat content int (T - T0) dx",
     .tolerance = "0.006 K on 200 cells (unit.heat); order >= 1.72 (ratio 3.3 on halving)",
     .grids = "quick: 200 cells; full: 50, 100, 200 cells (r = 2), dt 0.005 s",
     .ctest = "unit.heat",
     .quick = 1,
     .run = run_slab},
    {.id = "heat.steady_3d",
     .title = "Steady anisotropic conduction in a cube with a source",
     .domain = "Heat transfer",
     .standard = "ASME V&V 20",
     .clause = "code verification: observed order against an exact (series) solution; GCI",
     .reference = "triple Fourier series of -lap u = Q/k on the equivalent isotropic box",
     .quantity = "centre temperature rise",
     .tolerance = "0.25 % on 21^3, 0.8 % on 11^3 (unit.heat); order >= 1.70",
     .grids = "quick: 11^3, 21^3; full: 11^3, 21^3, 41^3",
     .ctest = "unit.heat",
     .quick = 1,
     .run = run_steady},
    {.id = "heat.contact",
     .title = "Composite wall with a contact resistance",
     .domain = "Heat transfer",
     .standard = "ASME V&V 20",
     .clause = "code verification: a solution the scheme reproduces exactly",
     .reference = "piecewise-linear profile, q = dT / (La/ka + R + Lb/kb)",
     .quantity = "temperature profile (FSV), jump across the joint",
     .tolerance = "1e-4 K and 2e-4 K: float storage of T (unit.heat)",
     .grids = "50 cells of 1 mm",
     .ctest = "unit.heat",
     .quick = 1,
     .run = run_contact},
    {.id = "heat.stefan",
     .title = "Stefan problem: melting from a hot face",
     .domain = "Heat transfer",
     .standard = "ASME V&V 20",
     .clause = "solution verification: GCI; E and u_val",
     .reference = "Neumann's similarity solution of the one-phase Stefan problem",
     .quantity = "melt-front position after 1 h, relative to exact",
     .tolerance = "2 % (unit.heat, explicit enthalpy method)",
     .grids = "quick: 80 cells; full: 40, 80, 160 cells over 20 mm",
     .ctest = "unit.heat",
     .quick = 1,
     .run = run_stefan},
    {.id = "heat.radiation_plates",
     .title = "Radiation between infinite gray parallel plates",
     .domain = "Heat transfer",
     .standard = "ASME V&V 20",
     .clause = "code verification against an exact exchange",
     .reference = "q = sigma (T1^4 - T2^4) / (1/eps1 + 1/eps2 - 1)",
     .quantity = "conducted flux in and out against the radiative exchange",
     .tolerance = "0.2 % (unit.heat)",
     .grids = "1 mm cells, periodic in x and y",
     .ctest = "unit.heat",
     .quick = 1,
     .run = run_plates},
    {.id = "heat.radiation_spheres",
     .title = "Radiation between concentric spheres",
     .domain = "Heat transfer",
     .standard = "ASME V&V 20",
     .clause = "code verification: observed order; GCI; E and u_val",
     .reference = "P = sigma A1 (T1^4 - T2^4) / (1/eps1 + (A1/A2)(1/eps2 - 1))",
     .quantity = "analytic exchange at the temperatures reached / heating power",
     .tolerance = "order >= 0.58 (unit.heat: ratio 1.5 on halving)",
     .grids = "quick: 10 mm; full: 5, 6.67, 10 mm",
     .ctest = "unit.heat",
     .quick = 0,
     .run = run_spheres},
    {.id = "heat.microwave",
     .title = "Microwave heating of a lossy slab (EM -> heat)",
     .domain = "Heat transfer",
     .standard = "ASME V&V 20",
     .clause = "coupled code verification; GCI; E and u_val",
     .reference = "transfer-matrix absorption of a plane wave; rise P t / (rho cp V)",
     .quantity = "absorbed power; mean temperature rise after 60 s",
     .tolerance = "3 % on the 1 mm grid of unit.heat_em and on 0.5 mm; 2 mm feeds the study",
     .grids = "quick: 1 mm; full: 0.5, 1, 2 mm",
     .ctest = "unit.heat_em",
     .quick = 0,
     .run = run_microwave},
    {.id = "heat.energy_budget",
     .title = "Energy conservation of a board with every boundary kind",
     .domain = "Heat transfer",
     .standard = "ASME V&V 20",
     .clause = "code verification: conservation",
     .reference = "energy in = lost + stored",
     .quantity = "relative balance, three time schemes",
     .tolerance = "1e-10 of the budget (unit.heat)",
     .grids = "10 mm cells",
     .ctest = "unit.heat",
     .quick = 1,
     .run = run_energy},
};

const int vv_cases_heat_count = (int)(sizeof vv_cases_heat / sizeof vv_cases_heat[0]);
