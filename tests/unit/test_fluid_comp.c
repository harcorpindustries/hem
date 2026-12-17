/*
 * The compressible solver (solver: compressible; docs/physics/fluids.md, "The compressible
 * solver") on the CPU reference. Verification and validation follow ASME V&V 20:
 *
 *   - Sod's shock tube against the exact solution of the Riemann problem (Toro, Riemann Solvers
 *     and Numerical Methods for Fluid Dynamics, ch. 4): the density's L1 error, the star
 *     state's pressure and velocity, the shock's place; MUSCL, WENO5 and first order, and the
 *     HLL and Rusanov fluxes
 *   - a smooth density wave carried by uniform flow: the observed orders of accuracy of MUSCL
 *     and WENO5 on three grids
 *   - a sound pulse in the environment's air: its speed against the thermodynamics library's
 *     ideal-gas sound speed
 *   - compressible Couette flow (Navier-Stokes): the linear velocity profile
 *   - conservation of mass, momentum and energy to round-off (a blast in a periodic box, and in a
 *     closed box with a body)
 *   - checkpoints and repeated runs bit for bit; set-up refusals
 *
 * Tolerances are fixed here, before the runs, from the schemes' known accuracy; they are not to
 * be loosened.
 */
#include "fluid_cases.h"

#include "thermo/thermo.h"

#define M_AIR 0.0289647
#define GAS                                                                                        \
    "{\"name\":\"gas\",\"eps_r\":1,\"fluid\":{\"eos\":\"ideal_gas\",\"gamma\":1.4,"                \
    "\"molar_mass\":0.0289647,\"viscosity\":%.17g},\"thermal\":{\"conductivity\":%.17g}}"

/* ------------------------------------------------------------------ the exact Riemann problem */

typedef struct Side {
    double rho, u, p, c;
} Side;

/* Toro's pressure function f_K(p) and its derivative */
static void fk(double p, const Side *s, double g, double *f, double *df) {
    if (p > s->p) {
        const double A = 2.0 / ((g + 1.0) * s->rho), B = (g - 1.0) / (g + 1.0) * s->p;
        const double q = sqrt(A / (p + B));
        *f = (p - s->p) * q;
        *df = q * (1.0 - 0.5 * (p - s->p) / (B + p));
    } else {
        const double r = p / s->p;
        *f = 2.0 * s->c / (g - 1.0) * (pow(r, (g - 1.0) / (2.0 * g)) - 1.0);
        *df = pow(r, -(g + 1.0) / (2.0 * g)) / (s->rho * s->c);
    }
}

/* the star pressure and velocity */
static void star(const Side *L, const Side *R, double g, double *ps, double *us) {
    double p = 0.5 * (L->p + R->p);
    for (int it = 0; it < 100; ++it) {
        double fl, dfl, fr, dfr;
        fk(p, L, g, &fl, &dfl);
        fk(p, R, g, &fr, &dfr);
        const double pn = p - (fl + fr + R->u - L->u) / (dfl + dfr);
        if (fabs(pn - p) < 1e-14 * p) {
            p = pn;
            break;
        }
        p = pn > 0.0 ? pn : 1e-8 * p;
    }
    double fl, dfl, fr, dfr;
    fk(p, L, g, &fl, &dfl);
    fk(p, R, g, &fr, &dfr);
    *ps = p;
    *us = 0.5 * (L->u + R->u) + 0.5 * (fr - fl);
}

/* the exact density, velocity and pressure at s = x / t (left rarefaction, right shock: Sod) */
static void sample(const Side *L, const Side *R, double g, double s, double *rho, double *u,
                   double *p) {
    double ps, us;
    star(L, R, g, &ps, &us);
    if (s <= us) {
        if (ps <= L->p) { /* rarefaction */
            const double shl = L->u - L->c;
            const double csl = L->c * pow(ps / L->p, (g - 1.0) / (2.0 * g));
            const double stl = us - csl;
            if (s <= shl) {
                *rho = L->rho, *u = L->u, *p = L->p;
            } else if (s >= stl) {
                *rho = L->rho * pow(ps / L->p, 1.0 / g), *u = us, *p = ps;
            } else {
                const double c = 2.0 / (g + 1.0) * (L->c + 0.5 * (g - 1.0) * (L->u - s));
                *u = 2.0 / (g + 1.0) * (L->c + 0.5 * (g - 1.0) * L->u + s);
                *rho = L->rho * pow(c / L->c, 2.0 / (g - 1.0));
                *p = L->p * pow(c / L->c, 2.0 * g / (g - 1.0));
            }
        } else { /* shock */
            const double sl =
                L->u - L->c * sqrt((g + 1.0) / (2.0 * g) * ps / L->p + (g - 1.0) / (2.0 * g));
            if (s <= sl) {
                *rho = L->rho, *u = L->u, *p = L->p;
            } else {
                const double r = ps / L->p, gg = (g - 1.0) / (g + 1.0);
                *rho = L->rho * (r + gg) / (gg * r + 1.0), *u = us, *p = ps;
            }
        }
    } else {
        if (ps > R->p) { /* shock */
            const double sr =
                R->u + R->c * sqrt((g + 1.0) / (2.0 * g) * ps / R->p + (g - 1.0) / (2.0 * g));
            if (s >= sr) {
                *rho = R->rho, *u = R->u, *p = R->p;
            } else {
                const double r = ps / R->p, gg = (g - 1.0) / (g + 1.0);
                *rho = R->rho * (r + gg) / (gg * r + 1.0), *u = us, *p = ps;
            }
        } else { /* rarefaction */
            const double shr = R->u + R->c;
            const double csr = R->c * pow(ps / R->p, (g - 1.0) / (2.0 * g));
            const double str = us + csr;
            if (s >= shr) {
                *rho = R->rho, *u = R->u, *p = R->p;
            } else if (s <= str) {
                *rho = R->rho * pow(ps / R->p, 1.0 / g), *u = us, *p = ps;
            } else {
                const double c = 2.0 / (g + 1.0) * (R->c - 0.5 * (g - 1.0) * (R->u - s));
                *u = 2.0 / (g + 1.0) * (-R->c + 0.5 * (g - 1.0) * R->u + s);
                *rho = R->rho * pow(c / R->c, 2.0 / (g - 1.0));
                *p = R->p * pow(c / R->c, 2.0 * g / (g - 1.0));
            }
        }
    }
}

/* ------------------------------------------------------------------ Sod */

typedef struct SodResult {
    double l1;           /* L1 error of the density, kg/m^3 times m */
    double pstar, ustar; /* relative errors in the middle of the star region */
    double shock_cells;  /* the shock's place, in cells from the exact */
    double t;
} SodResult;

/* The shock tube on n cells of a 1 m tube: rho 1 and 0.125 kg/m^3, p 1e5 and 1e4 Pa, at rest;
 * Sod's time 0.2 in units of 1 m / sqrt(1e5 Pa / 1 kg/m^3). */
static int sod(int n, const char *extra, SodResult *res) {
    static char json[8192];
    const double R = HEM_R_UNIVERSAL;
    const double TL = 1e5 * M_AIR / (1.0 * R), TR = 1e4 * M_AIR / (0.125 * R);
    const double dx = 1.0 / n;
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"sod\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},\"materials\":[" GAS "],"
             "\"regions\":[{\"name\":\"tube\",\"min\":[0,0,0],\"max\":[1,%.17g,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"tube\","
             "\"background\":\"gas\",\"device\":\"cpu\",\"solver\":\"compressible\","
             "\"equations\":\"euler\",\"temperature\":%.17g,\"pressure\":1e5,\"cfl\":0.45%s,"
             "\"initial\":[{\"min\":[0.5,-1,-1],\"max\":[2,2,2],\"temperature\":%.17g,"
             "\"pressure\":1e4}],"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"outflow\"},{\"where\":\"xmax\","
             "\"type\":\"outflow\"},{\"where\":\"ymin\",\"type\":\"periodic\"},{\"where\":"
             "\"ymax\",\"type\":\"periodic\"},{\"where\":\"zmin\",\"type\":\"periodic\"},"
             "{\"where\":\"zmax\",\"type\":\"periodic\"}]}]}",
             1.8e-5, 0.0262, dx, dx, dx, TL, extra ? extra : "", TR);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return -1;
    }
    const double t_end = 0.2 / sqrt(1e5);
    if (fl_run(w, t_end, t_end / 4.0) != 0) {
        hem_world_destroy(w);
        return -1;
    }
    FlReport r;
    memset(&r, 0, sizeof r);
    fl_module_report(fl_state(w, "fl"), &r);
    const double t = r.time;
    const int fr = hem_world_find_field(w, "fl.rho"), fu = hem_world_find_field(w, "fl.u");
    const int fp = hem_world_find_field(w, "fl.p");
    const float *rho = hem_world_field_data(w, fr), *u = hem_world_field_data(w, fu);
    const float *p = hem_world_field_data(w, fp);
    const double g = 1.4;
    Side L = {1.0, 0.0, 1e5, sqrt(g * 1e5 / 1.0)}, Rs = {0.125, 0.0, 1e4, sqrt(g * 1e4 / 0.125)};
    double ps, us;
    star(&L, &Rs, g, &ps, &us);
    /* the contact moves at u*, the shock at Toro's shock speed */
    const double rstar = 0.125 * (ps / 1e4 + 1.0 / 6.0) / (1.0 / 6.0 * ps / 1e4 + 1.0);
    const double ss = Rs.u + Rs.c * sqrt(2.4 / 2.8 * ps / 1e4 + 0.4 / 2.8);
    const double xc = 0.5 + us * t, xs = 0.5 + ss * t;
    double l1 = 0.0;
    int is = -1;
    for (int i = 0; i < n; ++i) {
        const double x = (i + 0.5) * dx;
        double re, ue, pe;
        sample(&L, &Rs, g, (x - 0.5) / t, &re, &ue, &pe);
        l1 += fabs((double)rho[i] - re) * dx;
        if (is < 0 && x > xc && (double)rho[i] < 0.5 * (rstar + 0.125)) {
            is = i; /* the first cell past the contact below the shock's mid-density */
        }
    }
    /* the middle of the star region between the contact and the shock */
    const int im = (int)floor(0.5 * (xc + xs) / dx);
    res->l1 = l1;
    res->pstar = fabs((double)p[im] + 1e5 - ps) / ps;
    res->ustar = fabs((double)u[im] - us) / us;
    res->shock_cells = is >= 0 ? (is - 0.5) - (xs / dx - 0.5) : INFINITY;
    res->t = t;
    hem_world_destroy(w);
    return 0;
}

static void test_sod(void) {
    static const struct {
        const char *label, *extra;
        double l1_max;
    } runs[] = {
        {"MUSCL (van Leer), HLLC", "", 0.006},
        {"WENO5, HLLC", ",\"reconstruction\":\"weno5\"", 0.006},
        {"MUSCL (minmod), HLL", ",\"limiter\":\"minmod\",\"riemann\":\"hll\"", 0.009},
        {"MUSCL (MC), Rusanov, SSP-RK2",
         ",\"limiter\":\"mc\",\"riemann\":\"rusanov\",\"time_integration\":\"ssp_rk2\"", 0.009},
        {"first order, HLLC", ",\"reconstruction\":\"first_order\"", 0.015},
    };
    double l1_muscl = NAN, l1_first = NAN;
    for (size_t k = 0; k < sizeof runs / sizeof runs[0]; ++k) {
        SodResult r;
        CHECK(sod(200, runs[k].extra, &r) == 0);
        printf("  Sod, 200 cells, %s: L1(rho) %.5f kg/m^2; star pressure %.3f %%, velocity "
               "%.3f %% off; shock %.2f cells off (t = %.6g s)\n",
               runs[k].label, r.l1, 100.0 * r.pstar, 100.0 * r.ustar, r.shock_cells, r.t);
        /* the schemes' accuracy on 200 cells (Toro, ch. 13-14: second-order schemes about half
         * the first-order error at a discontinuity); plateaus to 1 %, the shock within 2 cells */
        CHECK(r.l1 < runs[k].l1_max);
        CHECK(r.pstar < 0.01 && r.ustar < 0.01);
        CHECK(fabs(r.shock_cells) <= 2.0);
        if (k == 0) {
            l1_muscl = r.l1;
        }
        if (k == 4) {
            l1_first = r.l1;
        }
    }
    CHECK(l1_first > 1.3 * l1_muscl);
}

/* ------------------------------------------------------------------ a smooth wave */

/* A density wave 1 + 0.2 sin(2 pi x) carried at 0.2 c0 through a periodic 1 m tube for one
 * crossing (pressure and velocity uniform: an exact solution of the Euler equations); the L1
 * error of the density. */
static double wave(int n, const char *recon) {
    static char json[32768];
    const double R = HEM_R_UNIVERSAL, T0 = 300.0, p0 = 1e5;
    const double c0 = sqrt(1.4 * R * T0 / M_AIR), U = 0.2 * c0;
    const double dx = 1.0 / n;
    static char init[24576];
    init[0] = 0;
    size_t len = 0;
    /* the wave by the temperature of each cell (p uniform: rho = p M / (R T)) */
    for (int i = 0; i < n; ++i) {
        const double x0 = i * dx, x1 = (i + 1) * dx;
        /* the cell average of 1 + 0.2 sin(2 pi x) */
        const double avg =
            1.0 + 0.2 * (cos(2.0 * FL_PI * x0) - cos(2.0 * FL_PI * x1)) / (2.0 * FL_PI * dx);
        const double T = T0 / avg;
        len +=
            (size_t)snprintf(init + len, sizeof init - len,
                             "%s{\"min\":[%.17g,-1,-1],\"max\":[%.17g,2,2],\"temperature\":%.17g}",
                             i ? "," : "", x0 + 0.25 * dx, x1 - 0.25 * dx, T);
        if (len >= sizeof init) {
            return INFINITY;
        }
    }
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"wave\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},\"materials\":[" GAS "],"
             "\"regions\":[{\"name\":\"tube\",\"min\":[0,0,0],\"max\":[1,%.17g,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"tube\","
             "\"background\":\"gas\",\"device\":\"cpu\",\"solver\":\"compressible\","
             "\"equations\":\"euler\",\"reconstruction\":\"%s\",\"temperature\":%.17g,"
             "\"pressure\":%.17g,\"initial_velocity\":[%.17g,0,0],\"cfl\":0.2,"
             "\"initial\":[%s],\"boundaries\":[{\"where\":\"all\",\"type\":\"periodic\"}]}]}",
             1.8e-5, 0.0262, dx, dx, dx, recon, T0, p0, U, init);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return INFINITY;
    }
    const double t_end = 1.0 / U;
    double e = INFINITY;
    if (fl_run(w, t_end, t_end / 2.0) == 0) {
        FlReport r;
        memset(&r, 0, sizeof r);
        fl_module_report(fl_state(w, "fl"), &r);
        const int fr = hem_world_find_field(w, "fl.rho");
        const float *rho = hem_world_field_data(w, fr);
        const double rho0 = p0 * M_AIR / (R * T0);
        e = 0.0;
        for (int i = 0; i < n; ++i) {
            /* the exact cell average at the module's time */
            const double s = U * r.time;
            const double x0 = i * dx - s, x1 = (i + 1) * dx - s;
            const double avg =
                1.0 + 0.2 * (cos(2.0 * FL_PI * x0) - cos(2.0 * FL_PI * x1)) / (2.0 * FL_PI * dx);
            e += fabs((double)rho[i] / rho0 - avg) * dx;
        }
    }
    hem_world_destroy(w);
    return e;
}

static void test_orders(void) {
    static const struct {
        const char *recon;
        double order_min;
    } k_runs[] = {{"muscl", 1.6}, {"weno5", 2.7}};
    for (size_t k = 0; k < 2; ++k) {
        const double e1 = wave(32, k_runs[k].recon), e2 = wave(64, k_runs[k].recon),
                     e3 = wave(128, k_runs[k].recon);
        const double p1 = log(e1 / e2) / log(2.0), p2 = log(e2 / e3) / log(2.0);
        printf("  smooth wave, %s: L1 errors %.3e, %.3e, %.3e on 32, 64, 128 cells; observed "
               "orders %.2f, %.2f\n",
               k_runs[k].recon, e1, e2, e3, p1, p2);
        /* code verification (ASME V&V 20): MUSCL is second order away from its limiter's clipped
         * extrema (L1 order 1.6 or more), WENO5 with SSP-RK3 at a fixed Courant number third
         * order or more */
        CHECK(p2 >= k_runs[k].order_min);
    }
}

/* ------------------------------------------------------------------ sound */

static void test_sound(void) {
    /* a 1 kPa pulse in the environment's air at 293.15 K and 1 atm; where its right-going half
     * is after 1 ms, against the ideal-gas sound speed of the thermodynamics library */
    static char json[4096];
    const int n = 400;
    const double Lx = 1.0, dx = Lx / n;
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"sound\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},"
             "\"environment\":{\"ambient\":{\"pressure\":101325,\"temperature\":293.15}},"
             "\"regions\":[{\"name\":\"tube\",\"min\":[0,0,0],\"max\":[1,%.17g,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"tube\","
             "\"device\":\"cpu\",\"solver\":\"compressible\",\"equations\":\"euler\","
             "\"reconstruction\":\"weno5\",\"cfl\":0.4,"
             "\"initial\":[{\"min\":[0.245,-1,-1],\"max\":[0.255,2,2],\"pressure\":102325,"
             "\"temperature\":293.15}],"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"outflow\"},{\"where\":\"xmax\","
             "\"type\":\"outflow\"},{\"where\":\"ymin\",\"type\":\"periodic\"},{\"where\":"
             "\"ymax\",\"type\":\"periodic\"},{\"where\":\"zmin\",\"type\":\"periodic\"},"
             "{\"where\":\"zmax\",\"type\":\"periodic\"}]}]}",
             dx, dx, dx);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    CHECK(fl_run(w, 1e-3, 2.5e-4) == 0);
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(w, "fl"), &r) == 0);
    const int fp = hem_world_find_field(w, "fl.p");
    const float *p = hem_world_field_data(w, fp);
    /* the centroid of the right-going pulse (x > 0.25) */
    double s0 = 0.0, s1 = 0.0;
    for (int i = 0; p && i < n; ++i) {
        const double x = (i + 0.5) * dx;
        if (x > 0.3 && p[i] > 0.0f) {
            s0 += p[i];
            s1 += p[i] * x;
        }
    }
    const double speed = (s1 / s0 - 0.25) / r.time;
    HemGasMixture gm;
    char err[256];
    CHECK(hem_gas_mixture(0, NULL, NULL, 293.15, &gm, err, sizeof err) == 0);
    const double c = sqrt(gm.gamma * HEM_R_UNIVERSAL * 293.15 / gm.molar_mass);
    printf("  sound in air at 293.15 K: the pulse travels at %.2f m/s; the thermodynamics "
           "library's ideal-gas sound speed %.2f m/s (report %.2f m/s, gamma %.4f)\n",
           speed, c, r.sound_speed, r.gamma);
    /* a 1 % overpressure is nearly linear: its speed is c (1 + (gamma + 1) / (4 gamma) dp / p)
     * to first order, 0.4 % above c; the centroid to 1 % */
    CHECK(fabs(speed / c - 1.0) < 0.01);
    CHECK(fabs(r.sound_speed / c - 1.0) < 1e-12);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ viscous Couette flow */

static void test_couette(void) {
    /* walls at y = 0 (at rest) and y = H moving at 0.1 c0 (Mach 0.1), periodic along x and z, a
     * viscous gas: the steady velocity is the line u = U y / H (constant viscosity) */
    static char json[4096];
    const int ny = 16;
    const double mu = 2e-3, H = 1e-3, dx = H / ny, T0 = 300.0, p0 = 1e5;
    const double c0 = sqrt(1.4 * HEM_R_UNIVERSAL * T0 / M_AIR), U = 0.1 * c0;
    const double rho0 = p0 * M_AIR / (HEM_R_UNIVERSAL * T0), nu = mu / rho0;
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"couette\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},\"materials\":[" GAS "],"
             "\"regions\":[{\"name\":\"gap\",\"min\":[0,0,0],\"max\":[%.17g,%.17g,%.17g],"
             "\"cell\":%.17g}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"gap\","
             "\"background\":\"gas\",\"device\":\"cpu\",\"solver\":\"compressible\","
             "\"temperature\":%.17g,\"pressure\":%.17g,\"cfl\":0.4,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"periodic\"},{\"where\":\"xmax\","
             "\"type\":\"periodic\"},{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":"
             "\"zmax\",\"type\":\"periodic\"},{\"where\":\"ymax\",\"type\":\"wall\","
             "\"velocity\":[%.17g,0,0]}]}]}",
             mu, 0.0262, dx, H, dx, dx, T0, p0, U);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    /* 6 viscous times H^2 / (pi^2 nu): the slowest mode is down by e^-6 ... and further by the
     * walls' heating, which leaves the velocity line unchanged */
    CHECK(fl_run(w, 12.0 * H * H / (FL_PI * FL_PI * nu), 2.0 * H * H / (FL_PI * FL_PI * nu)) == 0);
    double e = 0.0;
    for (int j = 0; j < ny; ++j) {
        const double y = (j + 0.5) * dx;
        e = fmax(e, fabs(fl_u(w, "fl", 0, 0, (unsigned)j, 0) - U * y / H));
    }
    printf("  compressible Couette flow at Mach 0.1, 16 cells: largest error %.3e of the wall "
           "speed\n",
           e / U);
    /* second-order viscous fluxes with the wall half a cell away: the line to 1 % */
    CHECK(e < 0.01 * U);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ conservation */

static void conservation(const char *walls, const char *obj, const char *label, int momentum) {
    static char json[8192];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"blast\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},\"materials\":[" GAS
             ",{\"name\":\"steel\",\"eps_r\":1}],\"objects\":[%s],"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[0.032,0.032,0.001],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"box\","
             "\"background\":\"gas\",\"device\":\"cpu\",\"solver\":\"compressible\","
             "\"temperature\":300,\"pressure\":1e5,\"initial_velocity\":[30,-20,0],"
             "\"initial\":[{\"min\":[0.006,0.006,-1],\"max\":[0.012,0.012,1],\"pressure\":5e5,"
             "\"temperature\":600}],"
             "\"boundaries\":[%s{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\","
             "\"type\":\"periodic\"}]}]}",
             2e-5, 0.0262, obj, walls);
    HemWorld *w = fl_must_build(json);
    if (!w) {
        return;
    }
    FlReport a, b;
    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    CHECK(fl_module_report(fl_state(w, "fl"), &a) == 0);
    CHECK(fl_run(w, 1e-4, 2.5e-5) == 0);
    CHECK(fl_module_report(fl_state(w, "fl"), &b) == 0);
    const double dm = fabs(b.mass / a.mass - 1.0), de = fabs(b.energy_total / a.energy_total - 1.0);
    const double pm = sqrt(a.momentum[0] * a.momentum[0] + a.momentum[1] * a.momentum[1]);
    const double dp = fabs(b.momentum[0] - a.momentum[0]) + fabs(b.momentum[1] - a.momentum[1]);
    printf("  blast, %s: %ld steps, Mach up to %.2f; mass kept to %.1e, energy to %.1e, momentum "
           "to %.1e\n",
           label, b.steps, b.mach_max, dm, de, dp / pm);
    /* finite volumes: every face's flux leaves one cell and enters the other, walls pass no mass
     * or energy: conserved to round-off */
    CHECK(dm < 1e-12);
    CHECK(de < 1e-12);
    if (momentum) {
        CHECK(dp < 1e-12 * pm);
    }
    hem_world_destroy(w);
}

static void test_conservation(void) {
    conservation("{\"where\":\"all\",\"type\":\"periodic\"},", "", "periodic box", 1);
    conservation("",
                 "{\"name\":\"post\",\"type\":\"box\",\"material\":\"steel\",\"min\":[0.02,"
                 "0.01,-1],\"max\":[0.026,0.02,1]}",
                 "closed box with a body", 0);
}

/* ------------------------------------------------------------------ checkpoints */

static void test_checkpoint(void) {
    static char json[8192];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"ck\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.1},\"time\":{\"steps\":1},\"materials\":[" GAS
             ",{\"name\":\"steel\",\"eps_r\":1}],"
             "\"objects\":[{\"name\":\"post\",\"type\":\"box\",\"material\":\"steel\","
             "\"min\":[0.012,0.01,-1],\"max\":[0.016,0.016,1]}],"
             "\"regions\":[{\"name\":\"box\",\"min\":[0,0,0],\"max\":[0.032,0.024,0.001],"
             "\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\",\"region\":\"box\","
             "\"background\":\"gas\",\"device\":\"cpu\",\"solver\":\"compressible\","
             "\"temperature\":300,\"pressure\":1e5,\"reconstruction\":\"weno5\","
             "\"scalars\":[{\"name\":\"smoke\",\"diffusivity\":1e-5}],"
             "\"sources\":[{\"quantity\":\"smoke\",\"rate\":1e-9,\"position\":[0.005,0.012,"
             "0.0005]},{\"quantity\":\"temperature\",\"rate\":5,\"position\":[0.022,0.012,"
             "0.0005]}],"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"velocity\",\"velocity\":[60,0,0],"
             "\"ramp_time\":2e-5},{\"where\":\"xmax\",\"type\":\"pressure\"},"
             "{\"where\":\"ymin\",\"type\":\"wall\",\"thermal\":\"temperature\",\"temperature\":"
             "350},{\"where\":\"zmin\",\"type\":\"periodic\"},{\"where\":\"zmax\",\"type\":"
             "\"periodic\"}],\"forces\":[{\"name\":\"post\",\"entity\":\"post\"}],"
             "\"probes\":[{\"name\":\"a\",\"position\":[0.02,0.012,0.0005]}]}]}",
             2e-5, 0.0262);
    HemWorld *a = fl_must_build(json);
    HemWorld *b = fl_must_build(json);
    HemWorld *c = fl_must_build(json);
    if (!a || !b || !c) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        hem_world_destroy(c);
        return;
    }
    CHECK(fl_run(a, 5e-5, 1e-5) == 0);
    void *mid = NULL, *ea = NULL, *eb = NULL, *ec = NULL;
    size_t nm = 0, na = 0, nb = 0, nc = 0;
    CHECK(hem_world_save_memory(a, &mid, &nm) == 0);
    CHECK(fl_run(a, 1e-4, 1e-5) == 0);
    CHECK(hem_world_load_memory(b, mid, nm) == 0);
    CHECK(fl_run(b, 1e-4, 1e-5) == 0);
    CHECK(fl_run(c, 1e-4, 1e-5) == 0);
    CHECK(hem_world_save_memory(a, &ea, &na) == 0);
    CHECK(hem_world_save_memory(b, &eb, &nb) == 0);
    CHECK(hem_world_save_memory(c, &ec, &nc) == 0);
    const int same_b = na == nb && ea && eb && memcmp(ea, eb, na) == 0;
    const int same_c = na == nc && ea && ec && memcmp(ea, ec, na) == 0;
    FlReport r;
    memset(&r, 0, sizeof r);
    CHECK(fl_module_report(fl_state(a, "fl"), &r) == 0);
    printf("  compressible with an inlet, an outlet, a hot wall, a body, a scalar and sources: "
           "restored run %s, repeated run %s; force on the post %.4g N, T %.1f to %.1f K, Mach "
           "%.3f, %zu samples\n",
           same_b ? "bit for bit" : "differs", same_c ? "bit for bit" : "differs",
           r.nforce ? r.force[0].force[0] : 0.0, r.t_min, r.t_max, r.mach_max, r.samples);
    CHECK(same_b);
    CHECK(same_c);
    /* the inflow pushes the post downstream */
    CHECK(r.nforce == 1 && r.force[0].force[0] > 0.0);
    hem_world_free(mid);
    hem_world_free(ea);
    hem_world_free(eb);
    hem_world_free(ec);
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

/* ------------------------------------------------------------------ refusals */

static int refused_with(const char *json, const char *words) {
    char err[1024] = "";
    HemWorld *w = fl_build(json, err, sizeof err);
    if (w) {
        hem_world_destroy(w);
        printf("  accepted, but should be refused for '%s'\n", words);
        return 0;
    }
    if (!strstr(err, words)) {
        printf("  refused with '%s' (wanted '%s')\n", err, words);
        return 0;
    }
    printf("  refused: %s\n", err);
    return 1;
}

static void test_refusals(void) {
    static char json[4096];
    const char *head =
        "{\"schema_version\":2,\"name\":\"x\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.1},"
        "\"time\":{\"steps\":1},\"materials\":[{\"name\":\"oil\",\"eps_r\":1,\"fluid\":{"
        "\"density\":1000,\"viscosity\":0.1}}],\"regions\":[{\"name\":\"r\",\"min\":0,"
        "\"max\":0.008,\"cell\":0.001}],\"physics\":[{\"name\":\"fl\",\"kind\":\"fluid\","
        "\"region\":\"r\",\"solver\":\"compressible\",";
    snprintf(json, sizeof json, "%s\"background\":\"oil\"}]}", head);
    CHECK(refused_with(json, "ideal gas"));
    snprintf(json, sizeof json, "%s\"thermal\":\"boussinesq\"}]}", head);
    CHECK(refused_with(json, "Boussinesq"));
    snprintf(json, sizeof json, "%s\"turbulence\":\"wale\"}]}", head);
    CHECK(refused_with(json, "turbulence"));
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    RUN_TEST(test_refusals);
    RUN_TEST(test_conservation);
    RUN_TEST(test_checkpoint);
    RUN_TEST(test_sound);
    RUN_TEST(test_sod);
    RUN_TEST(test_orders);
    RUN_TEST(test_couette);
    return TEST_EXIT();
}
