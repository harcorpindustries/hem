/*
 * Charged particles through the public solver API on either backend (--cpu or --gpu),
 * against analytical results with the same tolerances on both:
 *   1. relativistic cyclotron frequency and radius in a uniform B
 *   2. E x B drift velocity
 *   3. cold plasma oscillation at the plasma frequency (GPU: also against the CPU run)
 *   4. charge conservation (discrete Gauss law) with a hot periodic plasma
 *   5. Child-Langmuir space-charge-limited current in a planar diode (emission source)
 *   6. beam charge bookkeeping: injected = alive + on the anode + escaped
 *   7. wall heat: the kinetic energy carried into metal comes back as heat on its surface
 *   8. collisions with a gas (tests/pic_mcc_cases.h): elastic cooling at a constant collision
 *      frequency against E0 exp(-2 (m / M) nu t) and its energy budget; ionisation in argon
 *      with the count and energy budgets and a full store; on the GPU the totals against the
 *      CPU's (REQ-PIC-002 with collisions on: each process's count within 5 standard
 *      deviations of the difference of two Poisson counts), and a second run equal to the
 *      first bit for bit (random numbers keyed by the particles' permanent ids)
 * and, on the GPU, the speed of a one-million-particle plasma (reported, not checked).
 */
#include "hem/hem.h"
#include "hem_test.h"
#include "pic_mcc_cases.h"
#include "pic_see_cases.h"
#include "wall_heat_cases.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PI 3.14159265358979323846

static HemBackend g_backend = HEM_BACKEND_CPU;

static const char *name(HemBackend b) {
    return b == HEM_BACKEND_GPU ? "gpu" : "cpu";
}

static double now_s(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
}

/* Parse `txt` and create a solver on `backend`; NULL on failure (scene freed). */
static HemSolver *open_on(const char *txt, HemScene *s, HemBackend backend) {
    char err[512] = "";
    if (hem_scene_parse_json(txt, s, err, sizeof err) != 0) {
        fprintf(stderr, "parse: %s\n", err);
        return NULL;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = backend;
    HemSolver *sv = hem_solver_create(s, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "solver (%s): %s\n", name(backend), err);
        hem_scene_free(s);
        return NULL;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    if (info.backend != backend) {
        fprintf(stderr, "solver: wanted %s, got %s\n", name(backend), name(info.backend));
        hem_solver_destroy(sv);
        hem_scene_free(s);
        return NULL;
    }
    return sv;
}

static HemSolver *open_solver(const char *txt, HemScene *s) {
    return open_on(txt, s, g_backend);
}

static void close_solver(HemSolver *sv, HemScene *s) {
    hem_solver_destroy(sv);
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
    HemSolver *sv = open_solver(txt, &s);
    CHECK(sv != NULL);
    if (!sv) {
        return;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    const double B = 0.1, v = 1e8;
    const double gam = 1.0 / sqrt(1.0 - v * v / (HEM_C0 * HEM_C0));
    const double r = gam * HEM_ME * v / (HEM_QE * B);
    const double w = HEM_QE * B / (gam * HEM_ME);
    const double pos[3] = {0.010 + r, 0.010, 0.010}, u[3] = {0.0, gam * v, 0.0};
    CHECK(hem_solver_add_particles(sv, 0, pos, u, 1) == 1);
    const int steps = 1200;
    double phase = 0.0, prev = atan2(u[1], u[0]), xmin = 1e9, xmax = -1e9;
    long alive = 1;
    for (int n = 0; n < steps; ++n) {
        hem_solver_step(sv, 1);
        float p[3], m[3];
        alive = hem_solver_read_particles(sv, p, m, NULL, 1);
        if (alive != 1) {
            break;
        }
        double a = atan2((double)m[1], (double)m[0]), d = a - prev;
        d -= 2.0 * PI * floor((d + PI) / (2.0 * PI));
        phase += d;
        prev = a;
        xmin = fmin(xmin, (double)p[0]);
        xmax = fmax(xmax, (double)p[0]);
    }
    CHECK(alive == 1);
    const double w_meas = fabs(phase) / (steps * info.dt);
    const double r_meas = 0.5 * (xmax - xmin);
    const double ew = fabs(w_meas - w) / w, er = fabs(r_meas - r) / r;
    printf("  [%s] cyclotron: omega %.6e (expected %.6e, error %.2e), radius %.5e m (expected "
           "%.5e, error %.2e)\n",
           name(g_backend), w_meas, w, ew, r_meas, r, er);
    CHECK(ew < 1e-3);
    CHECK(er < 1e-3);
    close_solver(sv, &s);
}

/* 2. E x B drift: v = E x B / B^2 = (0, -Ex / Bz, 0), over a whole number of gyrations. */
static void test_exb_drift(void) {
    const double Ex = 1e5, Bz = 0.1;
    char txt[1024];
    snprintf(txt, sizeof txt, BOX_SCENE, Ex, Bz);
    HemScene s;
    HemSolver *sv = open_solver(txt, &s);
    CHECK(sv != NULL);
    if (!sv) {
        return;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    const double pos[3] = {0.010, 0.016, 0.010}, u[3] = {0.0, 0.0, 0.0};
    CHECK(hem_solver_add_particles(sv, 0, pos, u, 1) == 1);
    const double w = HEM_QE * Bz / HEM_ME;
    const double per_period = 2.0 * PI / (2.0 * atan(0.5 * w * info.dt));
    const long steps = (long)floor(10.0 * per_period + 0.5);
    hem_solver_step(sv, steps);
    float p[3];
    CHECK(hem_solver_read_particles(sv, p, NULL, NULL, 1) == 1);
    const double t = steps * info.dt;
    const double vy = ((double)p[1] - pos[1]) / t, vx = ((double)p[0] - pos[0]) / t;
    const double expect = -Ex / Bz;
    const double err = fabs(vy - expect) / fabs(expect);
    printf("  [%s] ExB drift: vy %.6e m/s (expected %.6e, error %.2e), vx %.3e m/s\n",
           name(g_backend), vy, expect, err, vx);
    CHECK(err < 1e-2);
    CHECK(fabs(vx) < 1e-2 * fabs(expect));
    close_solver(sv, &s);
}

/* 3. Cold plasma oscillation: 8 electrons per cell on a lattice with a sinusoidal velocity. */
#define PLASMA_SCENE                                                                               \
    "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":[0.032,0.004,0.004],\"cell\":0.001},"     \
    "\"time\":{\"steps\":2000},\"boundaries\":\"periodic\","                                       \
    "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":%.17g}]}"

#define PLASMA_STEPS 320

/* Ex at x = 8.5 mm over the steps; 0 on success. */
static int plasma_series(HemBackend backend, double *ex, double *dt) {
    const double n0 = 8.5e17, dv = 1e-9;
    char buf[1024];
    snprintf(buf, sizeof buf, PLASMA_SCENE, n0 * dv / 8.0);
    HemScene s;
    HemSolver *sv = open_on(buf, &s, backend);
    if (!sv) {
        return -1;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    *dt = info.dt;
    const double L = 0.032, v0 = 1e5;
    double *pos = (double *)malloc(4096 * 3 * sizeof(double));
    double *mom = (double *)calloc(4096 * 3, sizeof(double));
    const size_t n = (size_t)info.nodes[0] * info.nodes[1] * info.nodes[2];
    float *field = (float *)malloc(n * sizeof(float));
    int rc = pos && mom && field ? 0 : -1;
    for (int i = 0, k = 0; rc == 0 && i < 32; ++i) {
        for (int j = 0; j < 4; ++j) {
            for (int l = 0; l < 4; ++l) {
                for (int c = 0; c < 8; ++c, ++k) {
                    pos[3 * k] = (i + 0.25 + 0.5 * (c & 1)) * 1e-3;
                    pos[3 * k + 1] = (j + 0.25 + 0.5 * ((c >> 1) & 1)) * 1e-3;
                    pos[3 * k + 2] = (l + 0.25 + 0.5 * ((c >> 2) & 1)) * 1e-3;
                    mom[3 * k] = v0 * sin(2.0 * PI * pos[3 * k] / L);
                }
            }
        }
    }
    if (rc == 0 && hem_solver_add_particles(sv, 0, pos, mom, 4096) != 4096) {
        rc = -1;
    }
    for (int t = 0; rc == 0 && t < PLASMA_STEPS; ++t) {
        if (hem_solver_step(sv, 1) < 0 || hem_solver_read_field(sv, HEM_EX, field, n) != 0) {
            rc = -1;
            break;
        }
        ex[t] = field[8];
    }
    free(pos);
    free(mom);
    free(field);
    close_solver(sv, &s);
    return rc;
}

static void test_plasma_oscillation(void) {
    static double ex[PLASMA_STEPS], ref[PLASMA_STEPS];
    double dt = 0.0;
    CHECK(plasma_series(g_backend, ex, &dt) == 0);
    const double n0 = 8.5e17;
    const double wp = sqrt(n0 * HEM_QE * HEM_QE / (HEM_EPS0 * HEM_ME));
    double first = -1.0, last = -1.0;
    int crossings = 0;
    for (int t = 1; t < PLASMA_STEPS; ++t) {
        const double e = ex[t], prev = ex[t - 1];
        if ((prev < 0.0 && e >= 0.0) || (prev > 0.0 && e <= 0.0)) {
            const double tc = (t + 1) * dt - dt * e / (e - prev);
            if (first < 0.0) {
                first = tc;
            }
            last = tc;
            ++crossings;
        }
    }
    CHECK(crossings >= 6);
    if (crossings >= 2) {
        const double w_meas = PI * (crossings - 1) / (last - first);
        const double err = fabs(w_meas - wp) / wp;
        printf("  [%s] plasma oscillation: omega %.6e rad/s (omega_p %.6e, error %.2e, %d zero "
               "crossings)\n",
               name(g_backend), w_meas, wp, err, crossings);
        CHECK(err < 1e-2);
    }
    if (g_backend == HEM_BACKEND_GPU) {
        double d2 = 0.0;
        CHECK(plasma_series(HEM_BACKEND_CPU, ref, &d2) == 0);
        double peak = 0.0, diff = 0.0;
        for (int t = 0; t < PLASMA_STEPS; ++t) {
            peak = fmax(peak, fabs(ref[t]));
            diff = fmax(diff, fabs(ex[t] - ref[t]));
        }
        printf("  [gpu] plasma oscillation vs CPU: max |Ex_gpu - Ex_cpu| = %.3e of the peak\n",
               peak > 0.0 ? diff / peak : 1.0);
        CHECK(peak > 0.0 && diff < 2e-2 * peak);
    }
}

/* Linear (cloud-in-cell) charge density at the nodes from particle positions (m). */
static void charge_density(const HemSolverInfo *in, const float *pos, long n, double qw,
                           double *rho) {
    const int *N = in->nodes;
    const size_t nn = (size_t)N[0] * N[1] * N[2];
    memset(rho, 0, nn * sizeof(double));
    const double inv_v = 1.0 / (in->cell[0] * in->cell[1] * in->cell[2]);
    for (long i = 0; i < n; ++i) {
        long i0[3];
        double f[3];
        for (int a = 0; a < 3; ++a) {
            const double g = ((double)pos[3 * i + a] - in->origin[a]) / in->cell[a];
            const double fl = floor(g);
            i0[a] = (long)fl;
            f[a] = g - fl;
        }
        for (int c = 0; c < 8; ++c) {
            double w = qw * inv_v;
            long q[3];
            for (int a = 0; a < 3; ++a) {
                const int b = (c >> a) & 1;
                const long m = N[a] - 1; /* periodic: node n-1 is node 0 */
                w *= b ? f[a] : 1.0 - f[a];
                q[a] = ((i0[a] + b) % m + m) % m;
            }
            rho[q[0] + (size_t)N[0] * ((size_t)q[1] + (size_t)N[1] * (size_t)q[2])] += w;
        }
    }
}

/* 4. Gauss's law: eps0 div E = rho - rho0 node by node after 100 steps of a hot plasma. */
static void test_charge_conservation(void) {
    const char *txt = "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.008,\"cell\":0.001},"
                      "\"time\":{\"steps\":1000},\"boundaries\":\"periodic\","
                      "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":1.25e5}],"
                      "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\","
                      "\"box\":{\"min\":0,\"max\":0.008},\"density\":1e15,"
                      "\"temperature_ev\":1000,\"drift\":[3e6,0,0]}],\"particles\":{\"seed\":7}}";
    HemScene s;
    HemSolver *sv = open_solver(txt, &s);
    CHECK(sv != NULL);
    if (!sv) {
        return;
    }
    HemSolverInfo in;
    hem_solver_get_info(sv, &in);
    const int nx = in.nodes[0], ny = in.nodes[1], nz = in.nodes[2];
    const size_t nn = (size_t)nx * ny * nz;
    const double qw = -HEM_QE * 1.25e5;
    float *pos = (float *)malloc(5000 * 3 * sizeof(float));
    double *rho0 = (double *)calloc(nn, sizeof(double)),
           *rho1 = (double *)calloc(nn, sizeof(double));
    float *E = (float *)malloc(3 * nn * sizeof(float));
    if (!pos || !rho0 || !rho1 || !E) {
        CHECK(0);
    } else {
        const long n0 = hem_solver_read_particles(sv, pos, NULL, NULL, 5000);
        CHECK(n0 > 4000 && n0 < 4200);
        charge_density(&in, pos, n0, qw, rho0);
        hem_solver_step(sv, 100);
        const long n1 = hem_solver_read_particles(sv, pos, NULL, NULL, 5000);
        CHECK(n1 == n0);
        charge_density(&in, pos, n1, qw, rho1);
        CHECK(hem_solver_read_field(sv, HEM_EX, E, nn) == 0);
        CHECK(hem_solver_read_field(sv, HEM_EY, E + nn, nn) == 0);
        CHECK(hem_solver_read_field(sv, HEM_EZ, E + 2 * nn, nn) == 0);
        const float *Ex = E, *Ey = E + nn, *Ez = E + 2 * nn;
        double worst = 0.0, scale = 0.0;
        for (int k = 0; k + 1 < nz; ++k) {
            for (int j = 0; j + 1 < ny; ++j) {
                for (int i = 0; i + 1 < nx; ++i) {
                    const int im = i ? i - 1 : nx - 2, jm = j ? j - 1 : ny - 2;
                    const int km = k ? k - 1 : nz - 2;
                    const size_t c = (size_t)i + (size_t)nx * ((size_t)j + (size_t)ny * k);
                    const size_t cx = (size_t)im + (size_t)nx * ((size_t)j + (size_t)ny * k);
                    const size_t cy = (size_t)i + (size_t)nx * ((size_t)jm + (size_t)ny * k);
                    const size_t cz = (size_t)i + (size_t)nx * ((size_t)j + (size_t)ny * km);
                    const double div = ((double)Ex[c] - Ex[cx]) / in.cell[0] +
                                       ((double)Ey[c] - Ey[cy]) / in.cell[1] +
                                       ((double)Ez[c] - Ez[cz]) / in.cell[2];
                    const double drho = rho1[c] - rho0[c];
                    worst = fmax(worst, fabs(HEM_EPS0 * div - drho));
                    scale = fmax(scale, fabs(drho));
                }
            }
        }
        const double rel = scale > 0.0 ? worst / scale : 1.0;
        printf("  [%s] charge conservation: max |eps0 div E - (rho - rho0)| = %.3e C/m^3, %.2e "
               "of the largest charge change\n",
               name(g_backend), worst, rel);
        CHECK(scale > 0.0);
        /* float positions from the API and, on the GPU, f32 atomics in any order */
        CHECK(rel < (g_backend == HEM_BACKEND_GPU ? 1e-2 : 1e-3));
    }
    free(pos);
    free(rho0);
    free(rho1);
    free(E);
    close_solver(sv, &s);
}

/* 5. Child-Langmuir: a planar diode, 1 kV over the 31 mm between the emitting plane (1 mm in
 *    front of the cathode wall at z = 0) and the anode wall at z = 32 mm, periodic across;
 *    an ideal source holds the voltage (particles.hold_voltage).
 *    J = (4 eps0 / 9) sqrt(2 e / m) V^1.5 / d^2 in steady state. */
static void test_child_langmuir(void) {
    const double V = 1000.0, D = 0.032, d = 0.031, w = 4000.0;
    char txt[2048];
    snprintf(txt, sizeof txt,
             "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":[0.002,0.002,%g],"
             "\"cell\":0.001},\"time\":{\"steps\":12000},"
             "\"boundaries\":{\"x-\":\"periodic\",\"x+\":\"periodic\",\"y-\":\"periodic\","
             "\"y+\":\"periodic\",\"z-\":\"pec\",\"z+\":\"pec\"},"
             "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":%g}],"
             "\"particle_sources\":[{\"name\":\"cathode\",\"type\":\"emission\",\"species\":\"e\","
             "\"direction\":\"+z\",\"position\":0.001}],"
             "\"particles\":{\"static_e\":[0,0,%.17g],\"hold_voltage\":true,\"seed\":5}}",
             D, w, -V / D);
    HemScene s;
    HemSolver *sv = open_solver(txt, &s);
    CHECK(sv != NULL);
    if (!sv) {
        return;
    }
    HemSolverInfo in;
    hem_solver_get_info(sv, &in);
    const long settle = 6000, measure = 6000;
    HemParticleStats a, b;
    hem_solver_step(sv, settle);
    CHECK(hem_solver_particle_stats(sv, &a) == 0);
    hem_solver_step(sv, measure);
    CHECK(hem_solver_particle_stats(sv, &b) == 0);
    const double area = 0.002 * 0.002;
    const double j_meas = (double)(b.injected - a.injected) * HEM_QE * w / (measure * in.dt * area);
    const double j_cl = 4.0 * HEM_EPS0 / 9.0 * sqrt(2.0 * HEM_QE / HEM_ME) * pow(V, 1.5) / (d * d);
    const double err = fabs(j_meas - j_cl) / j_cl;
    printf("  [%s] Child-Langmuir: J %.4e A/m^2 (expected %.4e, error %.2e), %ld particles in "
           "flight, %ld emitted\n",
           name(g_backend), j_meas, j_cl, err, b.count, b.injected);
    CHECK(b.injected > a.injected && b.count > 0);
    CHECK(err < 0.10);
    close_solver(sv, &s);
}

/* 6. A beam onto a metal anode: every injected electron is alive, on the anode or escaped. */
static void test_beam_bookkeeping(void) {
    const char *txt =
        "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.02,\"cell\":0.001},"
        "\"time\":{\"steps\":300},\"boundaries\":\"cpml\","
        "\"objects\":[{\"name\":\"anode\",\"type\":\"box\",\"material\":\"pec\","
        "\"min\":[0.002,0.002,0.016],\"max\":[0.018,0.018,0.018]}],"
        "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":1000}],"
        "\"particle_sources\":[{\"name\":\"gun\",\"type\":\"beam\",\"species\":\"e\","
        "\"center\":[0.01,0.01,0.004],\"radius\":0.002,\"direction\":\"+z\",\"energy_ev\":2000,"
        "\"current\":0.01}],\"particles\":{\"max\":200000,\"seed\":3}}";
    HemScene s;
    HemSolver *sv = open_solver(txt, &s);
    CHECK(sv != NULL);
    if (!sv) {
        return;
    }
    CHECK(hem_solver_run(sv, NULL, NULL) == 0);
    HemParticleStats st;
    CHECK(hem_solver_particle_stats(sv, &st) == 0);
    double anode = 0.0;
    CHECK(hem_solver_collected_charge(sv, 0, &anode) == 0);
    CHECK(hem_solver_collected_charge(sv, 1, &anode) == -1);
    CHECK(hem_solver_collected_charge(sv, 0, &anode) == 0);
    const double qe = -HEM_QE * 1000.0;
    const double accounted = (double)st.count * qe + anode + st.escaped_charge;
    printf("  [%s] beam: %ld injected, %ld alive, anode %.4e C, escaped %.4e C, kinetic %.3e J, "
           "field %.3e J\n",
           name(g_backend), st.injected, st.count, anode, st.escaped_charge, st.kinetic_energy,
           st.field_energy);
    CHECK(st.injected > 0 && st.removed > 0 && st.kinetic_energy > 0.0 && st.field_energy > 0.0);
    CHECK(anode < 0.0);
    CHECK(fabs(accounted - (double)st.injected * qe) <= 1e-6 * fabs((double)st.injected * qe));
    const double p1[3] = {0.01, 0.01, 0.01}, u1[3] = {0.0, 0.0, 0.0};
    CHECK(hem_solver_add_particles(sv, 0, p1, u1, 1) == 1);
    const double p2[3] = {0.01, 0.01, 0.017}; /* inside the anode */
    CHECK(hem_solver_add_particles(sv, 0, p2, u1, 1) == 0);
    CHECK(hem_solver_add_particles(sv, 5, p1, u1, 1) == -1);
    close_solver(sv, &s);
}

/* 7. The current is summed in fixed point, so two runs of the same scene give the same fields
 *    bit for bit, whatever order the GPU's threads deposit in (a hot plasma: many particles
 *    share every edge). */
static int fields_after(const char *txt, long steps, float *out, size_t n) {
    HemScene s;
    HemSolver *sv = open_solver(txt, &s);
    if (!sv) {
        return -1;
    }
    int rc = hem_solver_step(sv, steps) < 0 ? -1 : 0;
    for (int c = 0; rc == 0 && c < 6; ++c) {
        rc = hem_solver_read_field(sv, (HemComponent)c, out + (size_t)c * n, n);
    }
    close_solver(sv, &s);
    return rc;
}

static void test_reproducible(void) {
    const char *txt = "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.008,\"cell\":0.001},"
                      "\"time\":{\"steps\":1000},\"boundaries\":\"periodic\","
                      "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":1.25e5}],"
                      "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\","
                      "\"box\":{\"min\":0,\"max\":0.008},\"density\":1e15,"
                      "\"temperature_ev\":1000,\"drift\":[3e6,0,0]}],\"particles\":{\"seed\":7}}";
    const size_t n = 9u * 9u * 9u;
    float *a = (float *)calloc(6u * n, sizeof(float));
    float *b = (float *)calloc(6u * n, sizeof(float));
    CHECK(a && b);
    if (a && b) {
        CHECK(fields_after(txt, 150, a, n) == 0);
        CHECK(fields_after(txt, 150, b, n) == 0);
        size_t diff = 0;
        double peak = 0.0;
        for (size_t i = 0; i < 6u * n; ++i) {
            diff += memcmp(&a[i], &b[i], sizeof(float)) != 0;
            peak = fabs(a[i]) > peak ? fabs(a[i]) : peak;
        }
        printf("  [%s] two runs: %zu of %zu field values differ (peak %.3e)\n", name(g_backend),
               diff, 6u * n, peak);
        CHECK(peak > 0.0);
        CHECK(diff == 0);
    }
    free(a);
    free(b);
}

/* The scene format keeps an emission source. */
static void test_emission_format(void) {
    const char *txt = "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":0.001},"
                      "\"time\":{\"steps\":10},\"species\":[{\"name\":\"e\",\"preset\":"
                      "\"electron\"}],\"particle_sources\":[{\"name\":\"k\",\"type\":\"emission\","
                      "\"species\":\"e\",\"direction\":\"-y\",\"position\":0.008,\"box\":{\"min\":"
                      "[0.002,0,0.003],\"max\":[0.006,0,0.007]},\"energy_ev\":0.5}]}";
    HemScene s, back;
    char err[256] = "";
    CHECK(hem_scene_parse_json(txt, &s, err, sizeof err) == 0);
    char *a = hem_scene_to_json(&s);
    CHECK(a && hem_scene_parse_json(a, &back, err, sizeof err) == 0);
    char *b = a ? hem_scene_to_json(&back) : NULL;
    CHECK(a && b && strcmp(a, b) == 0);
    CHECK(s.particles && s.particles->sources[0].type == HEM_PSRC_EMISSION &&
          s.particles->sources[0].axis == 1 && s.particles->sources[0].direction == -1);
    free(a);
    free(b);
    hem_scene_free(&back);
    hem_scene_free(&s);
    const char *bad = "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.01,\"cell\":0.001},"
                      "\"time\":{\"steps\":10},\"species\":[{\"name\":\"e\",\"preset\":"
                      "\"electron\"}],\"particle_sources\":[{\"type\":\"emission\",\"species\":"
                      "\"e\",\"direction\":\"+z\",\"position\":0.02}]}";
    HemScene t;
    CHECK(hem_scene_parse_json(bad, &t, err, sizeof err) != 0);
}

/* The speed of a one-million-particle thermal plasma (reported only). */
static void report_speed(void) {
    const char *txt = "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.032,\"cell\":0.001},"
                      "\"time\":{\"steps\":1000},\"boundaries\":\"periodic\","
                      "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":32768}],"
                      "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\","
                      "\"box\":{\"min\":0,\"max\":0.032},\"density\":1e15,"
                      "\"temperature_ev\":1}],\"particles\":{\"max\":1200000,\"seed\":1}}";
    const HemBackend backends[2] = {HEM_BACKEND_GPU, HEM_BACKEND_CPU};
    const long steps[2] = {20, 3};
    for (int k = 0; k < 2; ++k) {
        HemScene s;
        HemSolver *sv = open_on(txt, &s, backends[k]);
        if (!sv) {
            continue;
        }
        HemParticleStats st;
        hem_solver_particle_stats(sv, &st);
        hem_solver_step(sv, 1); /* warm-up */
        const double t0 = now_s();
        hem_solver_step(sv, steps[k]);
        const double t = now_s() - t0;
        printf("  [%s] speed: %ld particles, %.1f steps/s (%.3g particle pushes/s)\n",
               name(backends[k]), st.count, steps[k] / t, (double)st.count * steps[k] / t);
        close_solver(sv, &s);
    }
}

/* Kinetic energy carried into the anode and the PEC wall comes back as wall heat, joule for
 * joule, on the nodes of those two surfaces (tests/wall_heat_cases.h). */
static void test_wall_heat(void) {
    wall_heat_check(g_backend);
}

/* 8a. Elastic cooling at a constant collision frequency (LXCat file through the scene). */
static void test_collision_cooling(void) {
    const MccCoolResult r = mcc_cooling_case(g_backend);
    CHECK(r.ok);
    if (!r.ok) {
        return;
    }
    const double err = fabs(r.ratio - r.expected) / r.expected;
    const double budget = fabs((r.ke0 - r.ke1) - r.heat) / r.ke0;
    printf("  [%s] elastic cooling: E/E0 %.5f (exact %.5f, error %.2e); collisions %.0f "
           "(expected %.0f); kinetic energy lost - gas heat = %.2e of E0\n",
           name(g_backend), r.ratio, r.expected, err, r.collisions, r.expected_collisions, budget);
    CHECK(err < 1e-2);
    CHECK(fabs(r.collisions - r.expected_collisions) <
          1e-2 * r.expected_collisions + 5.0 * sqrt(r.expected_collisions));
    CHECK(budget < 1e-3);
    if (g_backend == HEM_BACKEND_GPU) {
        const MccCoolResult c = mcc_cooling_case(HEM_BACKEND_CPU);
        CHECK(c.ok);
        printf("  [gpu] elastic cooling vs CPU: E/E0 %.5f and %.5f, collisions %.0f and %.0f\n",
               r.ratio, c.ratio, r.collisions, c.collisions);
        CHECK(c.ok && fabs(r.ratio - c.ratio) < 1e-2 * c.ratio);
        CHECK(c.ok && mcc_counts_agree(r.collisions, c.collisions));
    }
}

static void check_ionisation(const MccIonResult *r, const char *what) {
    CHECK(r->ok);
    if (!r->ok) {
        return;
    }
    const double total0 = r->ke0 + r->fe0;
    const double total1 = r->ke1 + r->fe1 + r->heat + r->inelastic;
    const double budget = fabs(total1 - total0) / total0;
    printf("  [%s] %s: %ld -> %ld particles, %.0f collisions, %.0f ionisations, %ld dropped; "
           "energy budget %.2e of the start\n",
           name(g_backend), what, r->count0, r->count, r->collisions, r->ionisations, r->dropped,
           budget);
    CHECK(r->ionisations > 0.0);
    CHECK(r->removed == 0);
    CHECK((double)r->count == (double)r->count0 + 2.0 * r->ionisations - (double)r->dropped);
    CHECK(r->injected == r->count - r->count0);
    if (r->dropped == 0) {
        CHECK(budget < 1e-3); /* dropped particles take their energy with them */
    }
    CHECK(r->np_e == 3 && r->np_i == 2);
}

/* 8b. Ionisation in argon: budgets, then a store that fills up. */
static void test_collision_ionisation(void) {
    const MccIonResult r = mcc_ionisation_case(g_backend, 100000, 400);
    check_ionisation(&r, "ionisation");
    CHECK(r.dropped == 0);
    /* a second run repeats the first bit for bit: random numbers keyed by the particles' ids,
     * whatever slots the GPU stores new and removed particles in */
    const MccIonResult again = mcc_ionisation_case(g_backend, 100000, 400);
    const int same = again.ok && again.count == r.count && again.collisions == r.collisions &&
                     again.digest == r.digest && r.digest != 0ull &&
                     memcmp(&again.heat, &r.heat, sizeof r.heat) == 0;
    printf("  [%s] ionisation run twice: %s\n", name(g_backend), same ? "the same" : "different");
    CHECK(same);
    const MccIonResult f = mcc_ionisation_case(g_backend, 9000, 400);
    check_ionisation(&f, "ionisation, full store");
    CHECK(f.dropped > 0 && f.count <= 9000);
    if (g_backend == HEM_BACKEND_GPU) {
        const MccIonResult c = mcc_ionisation_case(HEM_BACKEND_CPU, 100000, 400);
        CHECK(c.ok && c.np_e == r.np_e && c.np_i == r.np_i);
        for (int k = 0; c.ok && k < r.np_e; ++k) {
            printf("  [gpu] electron process %d: %.0f (CPU %.0f)\n", r.kinds_e[k], r.counts_e[k],
                   c.counts_e[k]);
            CHECK(mcc_counts_agree(r.counts_e[k], c.counts_e[k]));
        }
        for (int k = 0; c.ok && k < r.np_i; ++k) {
            printf("  [gpu] ion process %d: %.0f (CPU %.0f)\n", r.kinds_i[k], r.counts_i[k],
                   c.counts_i[k]);
            CHECK(mcc_counts_agree(r.counts_i[k], c.counts_i[k]));
        }
        CHECK(c.ok && mcc_counts_agree((double)r.count, (double)c.count));
    }
}

/* 9. Secondary emission: yields, the count budget, the emitted distribution, Gauss's law. */
static void check_see(const SeeCaseResult *r, const char *what, double yield, double var1) {
    CHECK(r->ok);
    if (!r->ok) {
        return;
    }
    printf("  [%s] emission, %s: %.0f impacts, %.0f released (%.4f per impact, expected %.4f); "
           "%ld -> %ld particles, %ld removed, %ld dropped; Gauss %.2e\n",
           name(g_backend), what, r->impacts, r->emitted, r->emitted / fmax(r->impacts, 1.0), yield,
           r->count0, r->count, r->removed, r->dropped, r->gauss_rel);
    CHECK(r->impacts * 1e3 > 5000.0 * 0.8);
    /* the weights are 1e-3 for every species: real counts are 1000 times fewer */
    CHECK(see_ratio_agrees(r->emitted * 1e3, r->impacts * 1e3, yield, var1));
    CHECK(fabs(r->secondary - r->emitted * 1e3) < 0.5);
    CHECK(r->dropped == 0);
    CHECK(r->count == r->count0 + r->injected - r->removed);
    CHECK(r->injected == (long)(r->emitted * 1e3 + 0.5));
    CHECK(r->gauss_rel < (g_backend == HEM_BACKEND_GPU ? 1e-2 : 1e-3));
    CHECK(r->dup_ids == 0);
}

static void test_secondary_emission(void) {
    /* wall: constant 0.3, Bernoulli per impact */
    const SeeCaseResult a = see_case(g_backend, 0);
    check_see(&a, "wall, constant", 0.3, 0.3 * 0.7);
    if (a.ok) {
        /* Maxwellian flux of 2 eV: mean energy 2 T, variance 2 T^2; cosine law: mean cos 2/3,
         * variance 1/18 */
        const double ne = (double)a.electrons;
        printf("  [%s] released electrons: %ld, mean energy %.4f eV (4), mean cosine %.4f "
               "(2/3)\n",
               name(g_backend), a.electrons, a.mean_ev, a.mean_cos);
        CHECK(ne > 0.9 * a.emitted * 1e3);
        CHECK(fabs(a.mean_ev - 4.0) < 5.0 * sqrt(8.0 / ne));
        CHECK(fabs(a.mean_cos - 2.0 / 3.0) < 5.0 * sqrt(1.0 / 18.0 / ne));
    }
    /* object: the Ar+ fit for practical cathodes at 4 keV (Phelps and Petrovic 1999, corrected;
     * Derzsi et al. 2015, eq. (2)), written out here on its own */
    const double e = 4000.0;
    const double y1 =
        0.006 * e / (1.0 + e / 10.0) + 1.05e-4 * pow(e - 80.0, 1.2) / pow(1.0 + e / 8000.0, 1.5);
    const SeeCaseResult b = see_case(g_backend, 1);
    /* floor(Y + u) per impact: the variance of the rounding of Y's fraction (Y is above 1) */
    const double f1 = y1 - floor(y1);
    check_see(&b, "object, Ar+ fit", y1, f1 * (1.0 - f1));
    /* electrons at the energy of the largest yield: 1.5 per impact, rounded at random */
    const SeeCaseResult c = see_case(g_backend, 2);
    check_see(&c, "object, electron impact", 1.5, 0.25);
    if (g_backend == HEM_BACKEND_GPU) {
        const SeeCaseResult ca = see_case(HEM_BACKEND_CPU, 0);
        const SeeCaseResult cb = see_case(HEM_BACKEND_CPU, 1);
        printf("  [gpu] emission vs CPU: impacts %.0f / %.0f, %.0f / %.0f; released %.0f / %.0f, "
               "%.0f / %.0f\n",
               a.impacts * 1e3, ca.impacts * 1e3, b.impacts * 1e3, cb.impacts * 1e3,
               a.emitted * 1e3, ca.emitted * 1e3, b.emitted * 1e3, cb.emitted * 1e3);
        CHECK(ca.ok && cb.ok);
        CHECK(mcc_counts_agree(a.impacts * 1e3, ca.impacts * 1e3));
        CHECK(mcc_counts_agree(a.emitted * 1e3, ca.emitted * 1e3));
        CHECK(mcc_counts_agree(b.impacts * 1e3, cb.impacts * 1e3));
        CHECK(mcc_counts_agree(b.emitted * 1e3, cb.emitted * 1e3));
    }
}

/* 8c. Ids through many particles made (ionisation) and removed (absorbing walls): every live
 * id is unique, and the GPU holds exactly the CPU's ids. The second case makes thousands of
 * pairs in each step (100 eV electrons in argon at 10 Torr), so the GPU's sort of the pairs by
 * parent id runs over many blocks. */
static void ids_case(const char *what, int steps, double pressure, double t_ev, double density) {
    uint32_t *ids = NULL;
    long made = 0;
    const long n = mcc_ids_case(g_backend, steps, pressure, t_ev, density, &ids, &made);
    CHECK(n > 0 && made > 0);
    long dup = 0;
    for (long i = 1; i < n; ++i) {
        dup += ids[i] == ids[i - 1];
    }
    printf("  [%s] ids, %s: %ld live particles after %ld were made (%.0f per step), %ld "
           "duplicate ids\n",
           name(g_backend), what, n, made, (double)made / steps, dup);
    CHECK(dup == 0);
    if (g_backend == HEM_BACKEND_GPU && n > 0) {
        uint32_t *cpu = NULL;
        long cmade = 0;
        const long m = mcc_ids_case(HEM_BACKEND_CPU, steps, pressure, t_ev, density, &cpu, &cmade);
        const int same =
            m == n && cmade == made && cpu && memcmp(cpu, ids, (size_t)n * sizeof *ids) == 0;
        printf("  [gpu] ids, %s, against the CPU's: %s (%ld and %ld live)\n", what,
               same ? "the same" : "different", n, m);
        CHECK(same);
        free(cpu);
    }
    free(ids);
}

static void test_particle_ids(void) {
    ids_case("ionisation and absorption", 300, 266.6, 40.0, 1e9);
    ids_case("thousands of pairs a step", 12, 1333.22, 100.0, 1e10);
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--gpu") == 0) {
            g_backend = HEM_BACKEND_GPU;
        }
    }
    printf("backend: %s\n", name(g_backend));
    RUN_TEST(test_cyclotron);
    RUN_TEST(test_exb_drift);
    RUN_TEST(test_plasma_oscillation);
    RUN_TEST(test_charge_conservation);
    RUN_TEST(test_child_langmuir);
    RUN_TEST(test_beam_bookkeeping);
    RUN_TEST(test_reproducible);
    RUN_TEST(test_wall_heat);
    RUN_TEST(test_collision_cooling);
    RUN_TEST(test_collision_ionisation);
    RUN_TEST(test_secondary_emission);
    RUN_TEST(test_particle_ids);
    if (g_backend == HEM_BACKEND_CPU) {
        RUN_TEST(test_emission_format);
    } else {
        report_speed();
    }
    return TEST_EXIT();
}
