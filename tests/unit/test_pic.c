/*
 * Charged particles (particle-in-cell) on the CPU reference solver, against analytical
 * results:
 *   1. one electron in a uniform B: relativistic cyclotron frequency and radius
 *   2. E x B drift velocity
 *   3. cold plasma oscillation at the plasma frequency, and the growth rate of the cold
 *      two-stream instability
 *   4. charge conservation: eps0 div E = rho - rho0 to rounding (Esirkepov current)
 * plus the scene format, validation, pre-run checks and the solver API.
 */
#include "hem/hem.h"
#include "hem_test.h"

#include "fdtd/fdtd.h"
#include "fdtd/pic.h"
#include "fdtd/pic_id.h"
#include "io/run_state.h"
#include "scene/checks.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846

static int parse(const char *txt, HemScene *s) {
    char err[256] = "";
    const int rc = hem_scene_parse_json(txt, s, err, sizeof err);
    if (rc != 0) {
        fprintf(stderr, "parse: %s\n", err);
    }
    return rc;
}

/* A setup and CPU solver for a scene text. 0 on success. */
static int start(const char *txt, HemScene *s, HemFdtdSetup *g, HemFdtdCpu *cpu) {
    char err[256] = "";
    if (parse(txt, s) != 0) {
        return -1;
    }
    if (hem_fdtd_setup_build(s, g, err, sizeof err) != 0) {
        fprintf(stderr, "setup: %s\n", err);
        hem_scene_free(s);
        return -1;
    }
    if (hem_fdtd_cpu_init(cpu, g) != 0 || !cpu->pic) {
        fprintf(stderr, "cpu init failed\n");
        hem_fdtd_setup_free(g);
        hem_scene_free(s);
        return -1;
    }
    return 0;
}

static void stop(HemScene *s, HemFdtdSetup *g, HemFdtdCpu *cpu) {
    hem_fdtd_cpu_free(cpu);
    hem_fdtd_setup_free(g);
    hem_scene_free(s);
}

/* A 20 mm vacuum box of 1 mm cells with one electron species and uniform external fields. */
#define BOX_SCENE                                                                                  \
    "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.02,\"cell\":0.001},"                    \
    "\"time\":{\"steps\":4000},\"species\":[{\"name\":\"e\",\"preset\":\"electron\"}],"            \
    "\"particles\":{\"static_e\":[%g,0,0],\"static_b\":[0,0,%g]}}"

/* 1. Cyclotron motion: omega = |q| B / (gamma m), r = gamma m v / (|q| B). */
static void test_cyclotron(void) {
    char txt[1024];
    snprintf(txt, sizeof txt, BOX_SCENE, 0.0, 0.1);
    HemScene s;
    HemFdtdSetup g;
    HemFdtdCpu cpu;
    if (start(txt, &s, &g, &cpu) != 0) {
        CHECK(0);
        return;
    }
    const double B = 0.1, v = 1e8;
    const double gam = 1.0 / sqrt(1.0 - v * v / (HEM_C0 * HEM_C0));
    const double r = gam * HEM_ME * v / (HEM_QE * B);
    const double w = HEM_QE * B / (gam * HEM_ME);
    /* the force -e v x B points to -x for v along +y: the orbit centre is r to the left */
    const double pos[3] = {0.010 + r, 0.010, 0.010}, u[3] = {0.0, gam * v, 0.0};
    CHECK(hem_pic_add(cpu.pic, 0, pos, u) == 0);
    const uint32_t steps = 1200;
    double phase = 0.0, prev = atan2(u[1], u[0]), xmin = 1e9, xmax = -1e9;
    for (uint32_t n = 0; n < steps; ++n) {
        hem_fdtd_cpu_run(&cpu, 1);
        const double *uu = &cpu.pic->u[0], *xx = &cpu.pic->x[0];
        double a = atan2(uu[1], uu[0]), d = a - prev;
        d -= 2.0 * PI * floor((d + PI) / (2.0 * PI));
        phase += d;
        prev = a;
        xmin = fmin(xmin, xx[0]);
        xmax = fmax(xmax, xx[0]);
    }
    CHECK(cpu.pic->n == 1);
    const double w_meas = fabs(phase) / (steps * g.dt);
    const double r_meas = 0.5 * (xmax - xmin) * g.dx;
    const double ew = fabs(w_meas - w) / w, er = fabs(r_meas - r) / r;
    printf("  cyclotron: omega %.6e (expected %.6e, error %.2e), radius %.5e m (expected %.5e, "
           "error %.2e)\n",
           w_meas, w, ew, r_meas, r, er);
    CHECK(ew < 1e-3);
    CHECK(er < 1e-3);
    /* relativity matters here: the non-relativistic frequency is 6 % off */
    CHECK(fabs(w_meas - HEM_QE * B / HEM_ME) / w > 0.05);
    stop(&s, &g, &cpu);
}

/* 2. E x B drift: v = E x B / B^2, here (0, -Ex / Bz, 0). Measured over a whole number of
 *    (numerical) gyration periods so the cycloid's loops cancel. */
static void test_exb_drift(void) {
    const double Ex = 1e5, Bz = 0.1;
    char txt[1024];
    snprintf(txt, sizeof txt, BOX_SCENE, Ex, Bz);
    HemScene s;
    HemFdtdSetup g;
    HemFdtdCpu cpu;
    if (start(txt, &s, &g, &cpu) != 0) {
        CHECK(0);
        return;
    }
    const double pos[3] = {0.010, 0.016, 0.010}, u[3] = {0.0, 0.0, 0.0};
    CHECK(hem_pic_add(cpu.pic, 0, pos, u) == 0);
    const double w = HEM_QE * Bz / HEM_ME;
    const double per_period = 2.0 * PI / (2.0 * atan(0.5 * w * g.dt));
    const uint32_t steps = (uint32_t)floor(10.0 * per_period + 0.5);
    const double y0 = cpu.pic->x[1], x0 = cpu.pic->x[0];
    hem_fdtd_cpu_run(&cpu, steps);
    CHECK(cpu.pic->n == 1);
    const double t = steps * g.dt;
    const double vy = (cpu.pic->x[1] - y0) * g.dy / t, vx = (cpu.pic->x[0] - x0) * g.dx / t;
    const double expect = -Ex / Bz;
    const double err = fabs(vy - expect) / fabs(expect);
    printf("  ExB drift: vy %.6e m/s (expected %.6e, error %.2e), vx %.3e m/s\n", vy, expect, err,
           vx);
    CHECK(err < 1e-2);
    CHECK(fabs(vx) < 1e-2 * fabs(expect));
    stop(&s, &g, &cpu);
}

/* 3. Cold plasma oscillation: a periodic electron plasma (8 particles per cell on a lattice)
 *    with a small sinusoidal velocity along x oscillates at omega_p = sqrt(n e^2 / (eps0 m)). */
#define PLASMA_SCENE                                                                               \
    "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":[0.032,0.004,0.004],\"cell\":0.001},"     \
    "\"time\":{\"steps\":2000},\"boundaries\":\"periodic\","                                       \
    "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":%.17g}]}"

static void test_plasma_oscillation(void) {
    const double n0 = 8.5e17, dv = 1e-9;
    const double weight = n0 * dv / 8.0;
    char buf[1024];
    snprintf(buf, sizeof buf, PLASMA_SCENE, weight);
    HemScene s;
    HemFdtdSetup g;
    HemFdtdCpu cpu;
    if (start(buf, &s, &g, &cpu) != 0) {
        CHECK(0);
        return;
    }
    const double L = 0.032, v0 = 1e5;
    for (int i = 0; i < 32; ++i) {
        for (int j = 0; j < 4; ++j) {
            for (int k = 0; k < 4; ++k) {
                for (int c = 0; c < 8; ++c) {
                    const double pos[3] = {(i + 0.25 + 0.5 * (c & 1)) * 1e-3,
                                           (j + 0.25 + 0.5 * ((c >> 1) & 1)) * 1e-3,
                                           (k + 0.25 + 0.5 * ((c >> 2) & 1)) * 1e-3};
                    const double u[3] = {v0 * sin(2.0 * PI * pos[0] / L), 0.0, 0.0};
                    CHECK(hem_pic_add(cpu.pic, 0, pos, u) == 0);
                }
            }
        }
    }
    CHECK(cpu.pic->n == 4096);
    const double wp = sqrt(n0 * HEM_QE * HEM_QE / (HEM_EPS0 * HEM_ME));
    /* Ex on the edge at x = 8.5 mm, where sin(k x) peaks */
    const uint64_t c = 8;
    const uint32_t steps = 320;
    double prev = 0.0, first = -1.0, last = -1.0;
    int crossings = 0;
    for (uint32_t n = 0; n < steps; ++n) {
        hem_fdtd_cpu_run(&cpu, 1);
        const double e = cpu.E[c];
        const double t = (n + 1) * g.dt;
        if (n > 0 && ((prev < 0.0 && e >= 0.0) || (prev > 0.0 && e <= 0.0))) {
            const double tc = t - g.dt * e / (e - prev);
            if (first < 0.0) {
                first = tc;
            }
            last = tc;
            ++crossings;
        }
        prev = e;
    }
    CHECK(crossings >= 6);
    if (crossings >= 2) {
        const double w_meas = PI * (crossings - 1) / (last - first);
        const double err = fabs(w_meas - wp) / wp;
        printf("  plasma oscillation: omega %.6e rad/s (omega_p %.6e, error %.2e, wp dt %.3f, "
               "%d zero crossings)\n",
               w_meas, wp, err, wp * g.dt, crossings);
        CHECK(err < 1e-2);
    }
    stop(&s, &g, &cpu);
}

/* 3b. Two-stream instability: two cold, equal electron beams at +-v0 on an immobile neutralising
 *     background. The cold-fluid dispersion relation (e.g. Birdsall & Langdon, Plasma Physics
 *     via Computer Simulation, 1991)
 *       1 = wb^2 / (w - k v0)^2 + wb^2 / (w + k v0)^2,   wb^2 = nb e^2 / (eps0 gamma^3 m)
 *     (each beam's plasma frequency; gamma^3 m is the longitudinal mass of a relativistic beam)
 *     has the purely growing root w = i G with G^2 = sqrt(wb^4 + 4 k^2 v0^2 wb^2) - k^2 v0^2 -
 *     wb^2, largest at k v0 = (sqrt 3 / 2) wb, where G = wb / 2 = wp / (2 sqrt 2) for the total
 *     plasma frequency wp. The box holds one wavelength at that k (the next mode, 2k, is stable)
 *     and is loaded with the exact growing eigenmode: with X the displacement amplitude,
 *       xi(+v0) = X cos(k x + pi/3),   dv(+v0) = X wb cos(k x + 2 pi/3)
 *       xi(-v0) = X cos(k x - pi/3),   dv(-v0) = X wb cos(k x - 2 pi/3)
 *     and Ex set from the displaced charge by the discrete Gauss law (so the background is
 *     uniform). The growth rate of the k component of Ex over 4 e-foldings is checked against
 *     G. The grid changes the effective wb^2 by the linear-shape and difference-operator factors
 *     at k dx = 2 pi / 32 (about 1 %, so about 0.5 % in G; Birdsall & Langdon ch. 8); 3 %
 *     leaves room for that and for the half-step offset of the loaded velocities. */
static void test_two_stream(void) {
    const int ncell = 32, ppx = 4; /* cells along x; particles per cell along x, per beam */
    const double dx = 1e-3, L = ncell * dx, v0 = 2e7;
    const double k = 2.0 * PI / L;
    const double beta = v0 / HEM_C0, gam = 1.0 / sqrt(1.0 - beta * beta);
    const double wb = 2.0 * k * v0 / sqrt(3.0); /* k v0 / wb = sqrt(3) / 2 */
    const double growth = 0.5 * wb;
    const double nb = wb * wb * HEM_EPS0 * gam * gam * gam * HEM_ME / (HEM_QE * HEM_QE);
    const double weight = nb * dx * dx * dx / (4.0 * ppx); /* 2 x 2 across y and z */
    char buf[1024];
    snprintf(buf, sizeof buf, PLASMA_SCENE, weight);
    HemScene s;
    HemFdtdSetup g;
    HemFdtdCpu cpu;
    if (start(buf, &s, &g, &cpu) != 0) {
        CHECK(0);
        return;
    }
    CHECK(g.nx == (uint32_t)ncell + 1 && g.ny == 5 && g.nz == 5);
    const double X = 1e-4 * v0 / wb; /* velocity perturbation 1e-4 v0 */
    const double gam3 = gam * gam * gam;
    for (int beam = 0; beam < 2; ++beam) {
        const double sgn = beam == 0 ? 1.0 : -1.0;
        for (int i = 0; i < ncell * ppx; ++i) {
            const double x0 = (i + 0.5) * dx / ppx;
            const double xi = X * cos(k * x0 + sgn * PI / 3.0);
            const double dv = X * wb * cos(k * x0 + sgn * 2.0 * PI / 3.0);
            double x = x0 + xi;
            x = x < 0.0 ? x + L : (x >= L ? x - L : x);
            for (int j = 0; j < 4 * 2; ++j) {
                for (int kk = 0; kk < 4 * 2; ++kk) {
                    const double pos[3] = {x, (j + 0.5) * 0.5e-3, (kk + 0.5) * 0.5e-3};
                    /* u = gamma v; a small change dv of v along the motion changes u by
                     * gamma^3 dv */
                    const double u[3] = {sgn * gam * v0 + gam3 * dv, 0.0, 0.0};
                    CHECK(hem_pic_add(cpu.pic, 0, pos, u) == 0);
                }
            }
        }
    }
    CHECK(cpu.pic->n == 2L * ncell * ppx * 64);
    /* Ex from the discrete Gauss law: eps0 (Ex[i] - Ex[i-1]) / dx = rho[i] - mean(rho), the
     * same in every row (the load does not vary across y and z), zero mean */
    double *rho = (double *)calloc((size_t)g.n, sizeof(double));
    double *ex = (double *)calloc((size_t)ncell, sizeof(double));
    double *rx = (double *)calloc((size_t)ncell, sizeof(double));
    if (!rho || !ex || !rx) {
        CHECK(0);
        free(rho);
        free(ex);
        free(rx);
        stop(&s, &g, &cpu);
        return;
    }
    hem_pic_charge_density(cpu.pic, rho);
    const uint32_t nx = g.nx, ny = g.ny, nz = g.nz;
    double mean = 0.0;
    for (int i = 0; i < ncell; ++i) {
        for (uint32_t kz = 0; kz + 1 < nz; ++kz) {
            for (uint32_t jy = 0; jy + 1 < ny; ++jy) {
                rx[i] += rho[(uint64_t)i + (uint64_t)nx * (jy + (uint64_t)ny * kz)];
            }
        }
        rx[i] /= (double)((ny - 1) * (nz - 1));
        mean += rx[i] / ncell;
    }
    double ex_mean = 0.0;
    for (int i = 1; i < ncell; ++i) {
        ex[i] = ex[i - 1] + dx * (rx[i] - mean) / HEM_EPS0;
    }
    for (int i = 0; i < ncell; ++i) {
        ex_mean += ex[i] / ncell;
    }
    for (uint32_t kz = 0; kz < nz; ++kz) {
        for (uint32_t jy = 0; jy < ny; ++jy) {
            for (uint32_t ix = 0; ix < nx; ++ix) {
                cpu.E[ix + (uint64_t)nx * (jy + (uint64_t)ny * kz)] =
                    (float)(ex[ix % (uint32_t)ncell] - ex_mean);
            }
        }
    }
    /* run 4.5 e-folding times; fit ln |Ex(k)| from 0.5 to 4.5 */
    const uint32_t steps = (uint32_t)ceil(4.5 / (growth * g.dt));
    const uint32_t first = (uint32_t)(0.5 / (growth * g.dt));
    double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0, a0 = 0.0, a1 = 0.0;
    long m = 0;
    for (uint32_t step = 0; step < steps; ++step) {
        hem_fdtd_cpu_run(&cpu, 1);
        double re = 0.0, im = 0.0;
        for (int i = 0; i < ncell; ++i) { /* Ex on the edges at (i + 1/2) dx of row 0 */
            const double ph = k * (i + 0.5) * dx;
            re += cpu.E[i] * cos(ph);
            im -= cpu.E[i] * sin(ph);
        }
        const double amp = sqrt(re * re + im * im);
        if (step == 0) {
            a0 = amp;
        }
        a1 = amp;
        if (step >= first && amp > 0.0) {
            const double t = (step + 1) * g.dt, y = log(amp);
            sx += t;
            sy += y;
            sxx += t * t;
            sxy += t * y;
            ++m;
        }
    }
    const double den = (double)m * sxx - sx * sx;
    const double g_meas = m > 1 && den > 0.0 ? ((double)m * sxy - sx * sy) / den : 0.0;
    const double err = fabs(g_meas - growth) / growth;
    printf("  two-stream: growth %.5e 1/s (cold-fluid G = wb / 2 = %.5e, error %.2e), |Ex(k)| "
           "grew %.1f times over %u steps (wb dt %.4f, %ld particles)\n",
           g_meas, growth, err, a0 > 0.0 ? a1 / a0 : 0.0, steps, wb * g.dt, cpu.pic->n);
    CHECK(a0 > 0.0 && a1 > 20.0 * a0);
    CHECK(err < 0.03);
    free(rho);
    free(ex);
    free(rx);
    stop(&s, &g, &cpu);
}

/* 4. Charge conservation: with the Esirkepov current the discrete Gauss law holds node by
 *    node, eps0 div E = rho - rho0 (the fields start at zero), up to float rounding. */
static void test_charge_conservation(void) {
    const char *txt = "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.008,\"cell\":0.001},"
                      "\"time\":{\"steps\":1000},\"boundaries\":\"periodic\","
                      "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":1.25e5}],"
                      "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\","
                      "\"box\":{\"min\":0,\"max\":0.008},\"density\":1e15,"
                      "\"temperature_ev\":1000,\"drift\":[3e6,0,0]}],\"particles\":{\"seed\":7}}";
    HemScene s;
    HemFdtdSetup g;
    HemFdtdCpu cpu;
    if (start(txt, &s, &g, &cpu) != 0) {
        CHECK(0);
        return;
    }
    CHECK(cpu.pic->n > 4000 && cpu.pic->n < 4200);
    const uint64_t n = g.n;
    double *rho0 = (double *)calloc((size_t)n, sizeof(double));
    double *rho1 = (double *)calloc((size_t)n, sizeof(double));
    if (!rho0 || !rho1) {
        CHECK(0);
        free(rho0);
        free(rho1);
        stop(&s, &g, &cpu);
        return;
    }
    hem_pic_charge_density(cpu.pic, rho0);
    hem_fdtd_cpu_run(&cpu, 100);
    hem_pic_charge_density(cpu.pic, rho1);
    const uint32_t nx = g.nx, ny = g.ny, nz = g.nz;
    const float *Ex = cpu.E, *Ey = cpu.E + n, *Ez = cpu.E + 2 * n;
    double worst = 0.0, scale = 0.0;
    for (uint32_t k = 0; k + 1 < nz; ++k) {
        for (uint32_t j = 0; j + 1 < ny; ++j) {
            for (uint32_t i = 0; i + 1 < nx; ++i) {
                const uint32_t im = i ? i - 1 : nx - 2, jm = j ? j - 1 : ny - 2;
                const uint32_t km = k ? k - 1 : nz - 2;
                const uint64_t c = i + (uint64_t)nx * (j + (uint64_t)ny * k);
                const uint64_t cx = im + (uint64_t)nx * (j + (uint64_t)ny * k);
                const uint64_t cy = i + (uint64_t)nx * (jm + (uint64_t)ny * k);
                const uint64_t cz = i + (uint64_t)nx * (j + (uint64_t)ny * km);
                const double div = ((double)Ex[c] - Ex[cx]) / g.dx +
                                   ((double)Ey[c] - Ey[cy]) / g.dy +
                                   ((double)Ez[c] - Ez[cz]) / g.dz;
                const double drho = rho1[c] - rho0[c];
                worst = fmax(worst, fabs(HEM_EPS0 * div - drho));
                scale = fmax(scale, fabs(drho));
            }
        }
    }
    const double rel = scale > 0.0 ? worst / scale : 1.0;
    printf("  charge conservation: max |eps0 div E - (rho - rho0)| = %.3e C/m^3, %.2e of the "
           "largest charge change (%ld particles, %ld left)\n",
           worst, rel, cpu.pic->n, cpu.pic->removed);
    CHECK(scale > 0.0);
    CHECK(rel < 1e-3);
    free(rho0);
    free(rho1);
    stop(&s, &g, &cpu);
}

/* The scene format round-trips; bad particle input is refused. */
#define FULL_SCENE                                                                                 \
    "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.02,\"cell\":0.001},"                    \
    "\"time\":{\"steps\":300},\"boundaries\":\"cpml\","                                            \
    "\"objects\":[{\"name\":\"anode\",\"type\":\"box\",\"material\":\"pec\","                      \
    "\"min\":[0.002,0.002,0.016],\"max\":[0.018,0.018,0.018]}],"                                   \
    "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":1000},"                       \
    "{\"name\":\"ar\",\"preset\":\"ion\",\"mass_amu\":39.95,\"charge_state\":1,\"weight\":1000}]," \
    "\"particle_sources\":[{\"name\":\"gun\",\"type\":\"beam\",\"species\":\"e\","                 \
    "\"center\":[0.01,0.01,0.004],\"radius\":0.002,\"direction\":\"+z\",\"energy_ev\":2000,"       \
    "\"current\":%s},"                                                                             \
    "{\"name\":\"gas\",\"type\":\"plasma\",\"species\":\"ar\",\"box\":{\"min\":[0.004,0.004,"      \
    "0.006],\"max\":[0.016,0.016,0.012]},\"density\":1e12,\"temperature_ev\":0.5}],"               \
    "\"particles\":{\"max\":200000,\"seed\":3}}"

static void test_scene_format(void) {
    char txt[2048];
    snprintf(txt, sizeof txt, FULL_SCENE, "0.01");
    HemScene s;
    CHECK(parse(txt, &s) == 0);
    CHECK(hem_scene_has_particles(&s));
    CHECK(s.particles->n_species == 2 && s.particles->n_sources == 2);
    CHECK_NEAR(s.particles->species[0].charge, -HEM_QE, 1e-30);
    CHECK_NEAR(s.particles->species[1].mass, 39.95 * HEM_AMU, 1e-35);
    CHECK(s.particles->sources[0].type == HEM_PSRC_BEAM && s.particles->sources[0].axis == 2 &&
          s.particles->sources[0].direction == 1);
    CHECK(s.particles->max == 200000 && s.particles->seed == 3u);
    char *a = hem_scene_to_json(&s);
    HemScene back;
    CHECK(a && parse(a, &back) == 0);
    char *b = a ? hem_scene_to_json(&back) : NULL;
    CHECK(a && b && strcmp(a, b) == 0);
    free(a);
    free(b);
    hem_scene_free(&back);
    hem_scene_free(&s);

    /* refused */
    const char *bad[] = {
        "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":0.001},\"time\":"
        "{\"steps\":10},\"species\":[{\"name\":\"x\",\"charge\":0,\"mass\":1}]}",
        "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":0.001},\"time\":"
        "{\"steps\":10},\"species\":[{\"name\":\"e\",\"preset\":\"muon\"}]}",
        "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":0.001},\"time\":"
        "{\"steps\":10},\"species\":[{\"name\":\"e\",\"preset\":\"electron\"}],"
        "\"particle_sources\":[{\"type\":\"beam\",\"species\":\"p\",\"center\":0.005,"
        "\"direction\":\"+z\",\"energy_ev\":1,\"current\":1}]}",
        "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":0.001},\"time\":"
        "{\"steps\":10},\"species\":[{\"name\":\"e\",\"preset\":\"electron\"}],"
        "\"particle_sources\":[{\"type\":\"beam\",\"species\":\"e\",\"center\":0.005,"
        "\"direction\":\"+z\",\"energy_ev\":0,\"current\":1}]}",
        "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":0.001},\"time\":"
        "{\"steps\":10},\"species\":[{\"name\":\"e\",\"preset\":\"electron\"}],"
        "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\",\"box\":{\"min\":0,"
        "\"max\":0.01},\"density\":1e15,\"drift\":[4e8,0,0]}]}",
        "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":0.001},\"time\":"
        "{\"steps\":10},\"species\":[{\"name\":\"e\",\"preset\":\"electron\"}],"
        "\"particles\":{\"max\":0}}",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        HemScene t;
        char err[256] = "";
        const int rc = hem_scene_parse_json(bad[i], &t, err, sizeof err);
        CHECK(rc != 0 && err[0] != '\0');
        if (rc == 0) {
            fprintf(stderr, "accepted bad scene %d\n", (int)i);
            hem_scene_free(&t);
        }
    }
}

/* Pre-run checks: a plasma too dense for the time step is an error; particle sources count as
 * an excitation. */
#define CHECK_SCENE                                                                                \
    "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":0.001},"                    \
    "\"time\":{\"steps\":100},\"species\":[{\"name\":\"e\",\"preset\":\"electron\","               \
    "\"weight\":1e9}],\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\","               \
    "\"box\":{\"min\":0,\"max\":0.01},\"density\":%g,\"temperature_ev\":1}]}"

static void test_checks(void) {
    char buf[1024];
    HemScene s;
    HemCheckReport r;
    snprintf(buf, sizeof buf, CHECK_SCENE, 1e22); /* omega_p dt ~ 10 */
    CHECK(parse(buf, &s) == 0);
    hem_checks_run(&s, &r);
    int unstable = 0, nothing = 0;
    for (int i = 0; i < r.n; ++i) {
        unstable |= r.items[i].level == HEM_CHECK_ERROR && strstr(r.items[i].text, "too fast");
        nothing |= strstr(r.items[i].text, "Nothing excites") != NULL;
    }
    CHECK(unstable);
    CHECK(!nothing);
    hem_scene_free(&s);

    snprintf(buf, sizeof buf, CHECK_SCENE, 1e14);
    CHECK(parse(buf, &s) == 0);
    hem_checks_run(&s, &r);
    int errors = 0, info = 0;
    for (int i = 0; i < r.n; ++i) {
        errors += r.items[i].level == HEM_CHECK_ERROR;
        info |= strstr(r.items[i].text, "macro-particles") != NULL;
    }
    CHECK(errors == 0);
    CHECK(info);
    hem_scene_free(&s);
}

/* The solver API: a beam's charge ends up alive, on the anode or out of the domain. */
static void test_solver_api(void) {
    char txt[2048];
    snprintf(txt, sizeof txt, FULL_SCENE, "0.01");
    HemScene s;
    if (parse(txt, &s) != 0) {
        CHECK(0);
        return;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_CPU; /* the GPU path: tests/gpu/test_pic_backends.c */
    char err[256] = "";
    HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
    CHECK(sv != NULL);
    if (!sv) {
        hem_scene_free(&s);
        return;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    CHECK(info.backend == HEM_BACKEND_CPU);
    HemParticleStats st0, st;
    CHECK(hem_solver_particle_stats(sv, &st0) == 0);
    CHECK(st0.count > 0 && st0.injected == 0); /* the argon plasma */
    CHECK(hem_solver_run(sv, NULL, NULL) == 0);
    CHECK(hem_solver_particle_stats(sv, &st) == 0);
    CHECK(st.injected > 0 && st.removed > 0 && st.kinetic_energy > 0.0 && st.field_energy > 0.0);
    /* charge bookkeeping for the electrons: injected = alive + absorbed + escaped */
    const long n = st.count;
    float *pos = (float *)malloc((size_t)(n > 0 ? n : 1) * 3 * sizeof(float));
    int *spec = (int *)malloc((size_t)(n > 0 ? n : 1) * sizeof(int));
    CHECK(pos && spec && hem_solver_read_particles(sv, pos, NULL, spec, n) == n);
    long alive_e = 0;
    for (long i = 0; pos && spec && i < n; ++i) {
        alive_e += spec[i] == 0;
        CHECK(pos[3 * i + 2] >= 0.0f && pos[3 * i + 2] <= 0.02f);
    }
    double anode = 0.0;
    CHECK(hem_solver_collected_charge(sv, 0, &anode) == 0);
    CHECK(hem_solver_collected_charge(sv, 1, &anode) == -1); /* one object only */
    CHECK(hem_solver_collected_charge(sv, 0, &anode) == 0);
    /* the slow argon ions all stay; every injected electron is alive, on the anode or gone
     * through the boundary */
    CHECK(n - alive_e == st0.count);
    const double qe = -HEM_QE * 1000.0;
    const double accounted = (double)alive_e * qe + anode + st.escaped_charge;
    printf("  beam: %ld injected, %ld alive electrons, anode %.4e C, escaped %.4e C\n", st.injected,
           alive_e, anode, st.escaped_charge);
    CHECK(anode < 0.0); /* electrons reached the anode */
    CHECK(fabs(accounted - (double)st.injected * qe) <= 1e-6 * fabs((double)st.injected * qe));
    /* particles added through the API */
    const double p1[3] = {0.01, 0.01, 0.01}, u1[3] = {0.0, 0.0, 0.0};
    CHECK(hem_solver_add_particles(sv, 0, p1, u1, 1) == 1);
    const double p2[3] = {0.01, 0.01, 0.017}; /* inside the anode */
    CHECK(hem_solver_add_particles(sv, 0, p2, u1, 1) == 0);
    CHECK(hem_solver_add_particles(sv, 5, p1, u1, 1) == -1);
    free(pos);
    free(spec);
    hem_solver_destroy(sv);
    hem_scene_free(&s);
}

/* Permanent particle ids (fdtd/pic_id.h): their float encoding keeps every bit (a normal
 * number), derived ids lie in their own range, a plasma's particles count from 0, compaction
 * keeps each particle's id, and a run saved before ids existed loads with ids by index. */
static void test_particle_ids(void) {
    const uint32_t samples[] = {0u,
                                1u,
                                0x7FFFFFu,
                                0x800000u,
                                HEM_PIC_ID_HALF - 1u,
                                HEM_PIC_ID_HALF,
                                (uint32_t)(HEM_PIC_ID_LIMIT - 1u)};
    for (size_t i = 0; i < sizeof samples / sizeof samples[0]; ++i) {
        const float f = hem_pic_id_float(samples[i]);
        CHECK(isnormal(f));
        CHECK(hem_pic_id_of_float(f) == samples[i]);
    }
    /* every id below the limit has its own bits (spot checks across the range) */
    int distinct = 1;
    for (uint64_t id = 0; id + 1 < HEM_PIC_ID_LIMIT; id += 104729u) {
        distinct &= hem_pic_id_enc((uint32_t)id) != hem_pic_id_enc((uint32_t)id + 1u);
    }
    CHECK(distinct);

    const char *txt = "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.004,\"cell\":0.001},"
                      "\"time\":{\"steps\":10},\"boundaries\":{\"x-\":\"periodic\",\"x+\":"
                      "\"periodic\",\"y-\":\"periodic\",\"y+\":\"periodic\",\"z-\":\"pec\","
                      "\"z+\":\"pec\"},\"species\":[{\"name\":\"e\",\"preset\":\"electron\","
                      "\"weight\":1}],\"particle_sources\":[{\"type\":\"plasma\",\"species\":"
                      "\"e\",\"box\":{\"min\":0,\"max\":0.004},\"density\":1e11,"
                      "\"temperature_ev\":50}]}";
    HemScene s;
    HemFdtdSetup g;
    HemFdtdCpu cpu;
    if (start(txt, &s, &g, &cpu) != 0) {
        CHECK(0);
        return;
    }
    HemPic *p = cpu.pic;
    const long n0 = p->n;
    int ok = n0 > 0 && p->next_id == (uint64_t)n0;
    for (long i = 0; ok && i < n0; ++i) {
        ok = p->id[i] == (uint32_t)i;
    }
    CHECK(ok);
    /* hot electrons leave through the PEC faces: the rest keep their ids, in order */
    hem_fdtd_cpu_run(&cpu, 200);
    CHECK(p->n < n0 && p->n > 0);
    ok = 1;
    for (long i = 1; i < p->n; ++i) {
        ok &= p->id[i] > p->id[i - 1] && p->id[i] < (uint32_t)n0;
    }
    CHECK(ok);
    /* a state without ids (an older run) loads with ids by index */
    HemState st, old;
    hem_state_init(&st);
    hem_state_init(&old);
    CHECK(hem_pic_state_get(p, &st, "pic/") == 0);
    for (int k = 0; k < st.n; ++k) {
        if (strcmp(st.part[k].name, "pic/ids") != 0 &&
            strcmp(st.part[k].name, "pic/next_id") != 0) {
            hem_state_put(&old, "", st.part[k].name, st.part[k].f32, st.part[k].data,
                          st.part[k].bytes);
        }
    }
    char err[256] = "";
    CHECK(hem_pic_state_set(p, &old, "pic/", err, sizeof err) == 0);
    ok = p->next_id == (uint64_t)p->n;
    for (long i = 0; ok && i < p->n; ++i) {
        ok = p->id[i] == (uint32_t)i;
    }
    CHECK(ok);
    /* and the ids come back from a state that has them */
    CHECK(hem_pic_state_set(p, &st, "pic/", err, sizeof err) == 0);
    CHECK(p->id[p->n - 1] < (uint32_t)n0 && p->next_id == (uint64_t)n0);
    hem_state_free(&st);
    hem_state_free(&old);
    stop(&s, &g, &cpu);
}

int main(void) {
    RUN_TEST(test_cyclotron);
    RUN_TEST(test_exb_drift);
    RUN_TEST(test_plasma_oscillation);
    RUN_TEST(test_two_stream);
    RUN_TEST(test_charge_conservation);
    RUN_TEST(test_scene_format);
    RUN_TEST(test_checks);
    RUN_TEST(test_solver_api);
    RUN_TEST(test_particle_ids);
    return TEST_EXIT();
}
