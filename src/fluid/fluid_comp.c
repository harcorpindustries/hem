/*
 * Compressible flow by finite volumes, the fluid module's third solver (solver: compressible;
 * docs/physics/fluids.md, "The compressible solver"). The CPU reference, in double precision.
 *
 * Unknowns: the conserved values of each cell, U = (rho, rho u, rho v, rho w, E, rho phi_k), with
 * E = p / (gamma - 1) + rho |u|^2 / 2 (a calorically perfect ideal gas whose gamma and molar mass
 * come from the thermodynamics library: the environment's gas mixture or a material's ideal-gas
 * group). A step of the semi-discrete form dU/dt = L(U):
 *   - reconstruction of the primitive values (rho, u, v, w, p, phi) to both sides of every face:
 *     first order, MUSCL with a slope limiter (van Leer 1979; minmod, van Leer, monotonised
 *     central) or fifth-order WENO (Jiang and Shu 1996); a face whose reconstructed density or
 *     pressure is not positive falls back to first order;
 *   - the inviscid flux from an approximate Riemann solver: HLLC (Toro, Spruce and Speares
 *     1994) with Einfeldt's wave speeds, HLL, or Rusanov;
 *   - with the Navier-Stokes equations, the viscous stresses (Stokes's hypothesis) and Fourier
 *     heat conduction by central differences on the faces;
 *   - strong-stability-preserving Runge-Kutta in time, third order (Shu and Osher 1988) or
 *     second, on a step from the Courant number of the fastest wave |u| + c (and the explicit
 *     diffusion limit).
 * Each face's flux leaves one cell and enters the other, and walls pass no mass or energy, so
 * mass, momentum (but for the walls' pressure) and energy are conserved to round-off.
 *
 * Everything runs in units of the cell (length), the reference density rho0 and the reference
 * sound speed c0 (velocity), so time is in dx / c0 and pressure in rho0 c0^2; the temperature
 * is T / T0 = gamma p / rho. The GPU (fluid_comp_gpu.c) runs the same algorithm in single
 * precision.
 *
 * Boundaries: the faces of the box and the walls of bodies (staircases of cells) give the
 * reconstruction ghost values: walls and symmetry faces the mirror image (the normal velocity
 * reversed), outflow faces the cell next to them, pressure outlets that cell at the outlet's
 * pressure while the outflow is subsonic, and velocity inlets the inflow at its velocity and
 * temperature (with the pressure of the cell inside while the inflow is subsonic, the reference
 * pressure when it is supersonic).
 */
#include "fluid/fluid.h"

#include "thermo/thermo.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NV_MAX (5 + FL_MAX_SCALARS)

static const double k_pi = 3.14159265358979323846;

struct FlComp {
    const FlModel *m;
    const FlSetup *s;
    const FlConfig *cfg;
    uint32_t n[3];
    size_t nc;
    int per[3];
    int dims; /* axes with more than one cell */
    int nv, ns;
    /* the gas and the references */
    double gamma, molar_mass;
    double rho0, c0, p0, t0, dx; /* SI */
    double mu, kappa;            /* dimensionless: mu / (rho0 c0 dx), k T0 / (rho0 c0^3 dx) */
    double dif[FL_MAX_SCALARS];  /* dimensionless: D / (c0 dx) */
    double g[3];                 /* body acceleration, dimensionless */
    int viscous;
    FlReconstruction recon;
    FlLimiter limiter;
    FlRiemann riemann;
    FlTimeScheme rk;
    double cfl;
    double fixed_dt; /* dimensionless; 0: from the Courant number */
    /* state */
    double *U, *U0, *L, *W, *G; /* conserved, stage start, right side, primitive, gradients */
    double *esrc;               /* energy source per cell (dimensionless rate), or NULL */
    double *ssrc;               /* scalar sources per cell (ns n), or NULL */
    double t;                   /* dimensionless */
    double *wheat;              /* J per wall cell since the last take */
    int *wall_of;
    char err[256];
};

/* ------------------------------------------------------------------ indexing */

static size_t cidx(const FlComp *C, const long x[3]) {
    return (size_t)x[0] + (size_t)C->n[0] * ((size_t)x[1] + (size_t)C->n[1] * (size_t)x[2]);
}

static int solid(const FlComp *C, size_t q) {
    return (C->m->info[q] & 3u) != FL_KIND_FLUID;
}

static double ramp_of(double t, double ramp) {
    return ramp > 0.0 && t < ramp ? 0.5 * (1.0 - cos(k_pi * t / ramp)) : 1.0;
}

/* ------------------------------------------------------------------ the gas */

static void to_prim(const FlComp *C, const double *u, double *w) {
    const double rho = u[0];
    const double ir = 1.0 / rho;
    w[0] = rho;
    w[1] = u[1] * ir;
    w[2] = u[2] * ir;
    w[3] = u[3] * ir;
    w[4] = (C->gamma - 1.0) * (u[4] - 0.5 * rho * (w[1] * w[1] + w[2] * w[2] + w[3] * w[3]));
    for (int k = 0; k < C->ns; ++k) {
        w[5 + k] = u[5 + k] * ir;
    }
}

static void to_cons(const FlComp *C, const double *w, double *u) {
    u[0] = w[0];
    u[1] = w[0] * w[1];
    u[2] = w[0] * w[2];
    u[3] = w[0] * w[3];
    u[4] = w[4] / (C->gamma - 1.0) + 0.5 * w[0] * (w[1] * w[1] + w[2] * w[2] + w[3] * w[3]);
    for (int k = 0; k < C->ns; ++k) {
        u[5 + k] = w[0] * w[5 + k];
    }
}

static double sound(const FlComp *C, const double *w) {
    return sqrt(C->gamma * w[4] / w[0]);
}

/* T / T0 of a primitive state */
static double temp_of(const FlComp *C, const double *w) {
    return C->gamma * w[4] / w[0];
}

/* ------------------------------------------------------------------ boundaries */

/* The inflow state of velocity face f at the box-face cell x (primitive, dimensionless), with
 * the pressure p_in of the cell inside. */
static void inlet_state(const FlComp *C, int f, const long x[3], double p_in, double *w) {
    const FlConfig *cfg = C->cfg;
    const FlFace *fc = &cfg->face[f];
    double prof = 1.0;
    if (fc->profile == FL_PROFILE_PARABOLIC) {
        for (int b = 0; b < 3; ++b) {
            if (b != f / 2 && C->n[b] > 1 && !C->per[b]) {
                const double s = ((double)x[b] + 0.5) / (double)C->n[b];
                prof *= 4.0 * s * (1.0 - s);
            }
        }
    }
    const double r = ramp_of(C->t * C->dx / C->c0, fc->ramp) * prof / C->c0;
    const double tin =
        fc->t_type[0] == FL_TBC_VALUE && fc->t_value[0] > 0.0 ? fc->t_value[0] : C->t0;
    const double tn = tin / C->t0;
    double un = 0.0;
    for (int a = 0; a < 3; ++a) {
        w[1 + a] = fc->velocity[a] * r;
        un += w[1 + a] * w[1 + a];
    }
    /* subsonic inflow: the pressure of the cell inside (a characteristic leaves); supersonic:
     * the reference pressure */
    double p = p_in;
    if (sqrt(un) >= sqrt(tn)) { /* c / c0 = sqrt(T / T0) */
        p = 1.0 / C->gamma;     /* p0 / (rho0 c0^2) */
    }
    w[4] = p;
    w[0] = C->gamma * p / tn;
    for (int k = 0; k < C->ns; ++k) {
        w[5 + k] = fc->t_type[1 + k] == FL_TBC_VALUE ? fc->t_value[1 + k] : 0.0;
    }
}

/* Gauge pressure of a pressure face, dimensionless absolute. */
static double outlet_pressure(const FlComp *C, int f) {
    return (C->p0 + C->cfg->face[f].pressure) / (C->rho0 * C->c0 * C->c0);
}

/* The primitive state at offset s (nonzero) from fluid cell x along axis a: inside the fluid the
 * cell's, past a wall or a face of the box the boundary's ghost value. */
static void stencil_state(const FlComp *C, const long x[3], int a, int s, double *out) {
    long cur[3] = {x[0], x[1], x[2]};
    const int dir = s > 0 ? 1 : -1;
    const int steps = s > 0 ? s : -s;
    int taken = 0;
    int face = -1; /* the box face hit, or -1 for a body's wall */
    int hit = 0;
    for (int k = 1; k <= steps; ++k) {
        long y[3] = {cur[0], cur[1], cur[2]};
        y[a] += dir;
        int outside = y[a] < 0 || y[a] >= (long)C->n[a];
        if (outside && C->per[a]) {
            y[a] = (y[a] + (long)C->n[a]) % (long)C->n[a];
            outside = 0;
        }
        if (!outside && !solid(C, cidx(C, y))) {
            cur[0] = y[0];
            cur[1] = y[1];
            cur[2] = y[2];
            taken = k;
            continue;
        }
        face = outside ? 2 * a + (dir > 0 ? 1 : 0) : -1;
        hit = 1;
        break;
    }
    const size_t qb = cidx(C, cur);
    if (!hit) {
        memcpy(out, C->W + (size_t)C->nv * qb, (size_t)C->nv * sizeof(double));
        return;
    }
    const int depth = steps - taken;
    const FlFaceType ft = face >= 0 ? C->m->face[face].type : FL_FACE_WALL;
    if (ft == FL_FACE_WALL || ft == FL_FACE_SYMMETRY) {
        /* the mirror image: the cell depth - 1 back from the wall */
        long mc[3] = {cur[0], cur[1], cur[2]};
        for (int j = 1; j < depth; ++j) {
            long y[3] = {mc[0], mc[1], mc[2]};
            y[a] -= dir;
            int outside = y[a] < 0 || y[a] >= (long)C->n[a];
            if (outside && C->per[a]) {
                y[a] = (y[a] + (long)C->n[a]) % (long)C->n[a];
                outside = 0;
            }
            if (outside || solid(C, cidx(C, y))) {
                break;
            }
            mc[0] = y[0];
            mc[1] = y[1];
            mc[2] = y[2];
        }
        memcpy(out, C->W + (size_t)C->nv * cidx(C, mc), (size_t)C->nv * sizeof(double));
        out[1 + a] = -out[1 + a];
        return;
    }
    memcpy(out, C->W + (size_t)C->nv * qb, (size_t)C->nv * sizeof(double));
    if (ft == FL_FACE_PRESSURE) {
        const double c = sound(C, out);
        if (fabs(out[1 + a]) < c) {
            out[4] = outlet_pressure(C, face);
        }
    } else if (ft == FL_FACE_VELOCITY) {
        double w[NV_MAX];
        inlet_state(C, face, cur, out[4], w);
        memcpy(out, w, (size_t)C->nv * sizeof(double));
    }
    /* outflow: zero gradient, the cell itself */
}

/* ------------------------------------------------------------------ reconstruction */

static double minmod(double a, double b) {
    return a * b <= 0.0 ? 0.0 : fabs(a) < fabs(b) ? a : b;
}

static double limited(FlLimiter l, double dm, double dp) {
    switch (l) {
    case FL_LIMITER_MINMOD:
        return minmod(dm, dp);
    case FL_LIMITER_MC:
        return dm * dp <= 0.0 ? 0.0 : minmod(0.5 * (dm + dp), minmod(2.0 * dm, 2.0 * dp));
    case FL_LIMITER_VAN_LEER:
    default:
        return dm * dp <= 0.0 ? 0.0 : 2.0 * dm * dp / (dm + dp);
    }
}

/* Fifth-order WENO value at the right edge of cell 2 from v[0 .. 5) (Jiang and Shu 1996). */
static double weno5(const double *v) {
    const double eps = 1e-6;
    const double b0 = 13.0 / 12.0 * (v[0] - 2.0 * v[1] + v[2]) * (v[0] - 2.0 * v[1] + v[2]) +
                      0.25 * (v[0] - 4.0 * v[1] + 3.0 * v[2]) * (v[0] - 4.0 * v[1] + 3.0 * v[2]);
    const double b1 = 13.0 / 12.0 * (v[1] - 2.0 * v[2] + v[3]) * (v[1] - 2.0 * v[2] + v[3]) +
                      0.25 * (v[1] - v[3]) * (v[1] - v[3]);
    const double b2 = 13.0 / 12.0 * (v[2] - 2.0 * v[3] + v[4]) * (v[2] - 2.0 * v[3] + v[4]) +
                      0.25 * (3.0 * v[2] - 4.0 * v[3] + v[4]) * (3.0 * v[2] - 4.0 * v[3] + v[4]);
    const double a0 = 0.1 / ((eps + b0) * (eps + b0));
    const double a1 = 0.6 / ((eps + b1) * (eps + b1));
    const double a2 = 0.3 / ((eps + b2) * (eps + b2));
    const double q0 = (2.0 * v[0] - 7.0 * v[1] + 11.0 * v[2]) / 6.0;
    const double q1 = (-v[1] + 5.0 * v[2] + 2.0 * v[3]) / 6.0;
    const double q2 = (2.0 * v[2] + 5.0 * v[3] - v[4]) / 6.0;
    return (a0 * q0 + a1 * q1 + a2 * q2) / (a0 + a1 + a2);
}

/* The left and right states at the face between stencil entries 2 and 3 of st (six states,
 * entries -3 .. 2 about the face). */
static void reconstruct(const FlComp *C, double st[6][NV_MAX], double *wl, double *wr) {
    const int nv = C->nv;
    if (C->recon == FL_RECON_FIRST) {
        memcpy(wl, st[2], (size_t)nv * sizeof(double));
        memcpy(wr, st[3], (size_t)nv * sizeof(double));
        return;
    }
    for (int v = 0; v < nv; ++v) {
        if (C->recon == FL_RECON_WENO5) {
            const double l[5] = {st[0][v], st[1][v], st[2][v], st[3][v], st[4][v]};
            const double r[5] = {st[5][v], st[4][v], st[3][v], st[2][v], st[1][v]};
            wl[v] = weno5(l);
            wr[v] = weno5(r);
        } else {
            const double sl = limited(C->limiter, st[2][v] - st[1][v], st[3][v] - st[2][v]);
            const double sr = limited(C->limiter, st[3][v] - st[2][v], st[4][v] - st[3][v]);
            wl[v] = st[2][v] + 0.5 * sl;
            wr[v] = st[3][v] - 0.5 * sr;
        }
    }
    if (!(wl[0] > 0.0) || !(wl[4] > 0.0) || !(wr[0] > 0.0) || !(wr[4] > 0.0)) {
        /* positivity: first order at this face */
        memcpy(wl, st[2], (size_t)nv * sizeof(double));
        memcpy(wr, st[3], (size_t)nv * sizeof(double));
    }
}

/* ------------------------------------------------------------------ Riemann solvers */

static void phys_flux(const FlComp *C, int a, const double *w, const double *u, double *f) {
    const double un = w[1 + a];
    f[0] = u[0] * un;
    f[1] = u[1] * un;
    f[2] = u[2] * un;
    f[3] = u[3] * un;
    f[1 + a] += w[4];
    f[4] = (u[4] + w[4]) * un;
    for (int k = 0; k < C->ns; ++k) {
        f[5 + k] = u[5 + k] * un;
    }
}

/* The inviscid flux through a face of axis a from the left and right states. */
static void riemann(const FlComp *C, int a, const double *wl, const double *wr, double *f) {
    const int nv = C->nv;
    double ul[NV_MAX], ur[NV_MAX], fl[NV_MAX], fr[NV_MAX];
    to_cons(C, wl, ul);
    to_cons(C, wr, ur);
    phys_flux(C, a, wl, ul, fl);
    phys_flux(C, a, wr, ur, fr);
    const double cl = sound(C, wl), cr = sound(C, wr);
    const double unl = wl[1 + a], unr = wr[1 + a];
    if (C->riemann == FL_RIEMANN_RUSANOV) {
        const double s = fmax(fabs(unl) + cl, fabs(unr) + cr);
        for (int v = 0; v < nv; ++v) {
            f[v] = 0.5 * (fl[v] + fr[v]) - 0.5 * s * (ur[v] - ul[v]);
        }
        return;
    }
    /* Einfeldt's wave speeds from the Roe averages (Davis's when the average is not physical) */
    const double sl_ = sqrt(wl[0]), sr_ = sqrt(wr[0]), d = sl_ + sr_;
    const double hl = (ul[4] + wl[4]) / wl[0], hr = (ur[4] + wr[4]) / wr[0];
    double uu = 0.0, unroe = 0.0;
    for (int b = 0; b < 3; ++b) {
        const double ub = (sl_ * wl[1 + b] + sr_ * wr[1 + b]) / d;
        uu += ub * ub;
        if (b == a) {
            unroe = ub;
        }
    }
    const double h = (sl_ * hl + sr_ * hr) / d;
    const double c2 = (C->gamma - 1.0) * (h - 0.5 * uu);
    double SL, SR;
    if (c2 > 0.0) {
        const double c = sqrt(c2);
        SL = fmin(unl - cl, unroe - c);
        SR = fmax(unr + cr, unroe + c);
    } else {
        SL = fmin(unl - cl, unr - cr);
        SR = fmax(unl + cl, unr + cr);
    }
    if (SL >= 0.0) {
        memcpy(f, fl, (size_t)nv * sizeof(double));
        return;
    }
    if (SR <= 0.0) {
        memcpy(f, fr, (size_t)nv * sizeof(double));
        return;
    }
    if (C->riemann == FL_RIEMANN_HLL) {
        for (int v = 0; v < nv; ++v) {
            f[v] = (SR * fl[v] - SL * fr[v] + SL * SR * (ur[v] - ul[v])) / (SR - SL);
        }
        return;
    }
    /* HLLC: the contact's speed, then the star state on its side */
    const double ml = wl[0] * (SL - unl), mr = wr[0] * (SR - unr);
    const double sm =
        (wr[4] - wl[4] + wl[0] * unl * (SL - unl) - wr[0] * unr * (SR - unr)) / (ml - mr);
    const int left = sm >= 0.0;
    const double *w = left ? wl : wr, *u = left ? ul : ur, *fk = left ? fl : fr;
    const double S = left ? SL : SR, un = left ? unl : unr;
    const double fac = w[0] * (S - un) / (S - sm);
    double us[NV_MAX];
    us[0] = fac;
    for (int b = 0; b < 3; ++b) {
        us[1 + b] = fac * (b == a ? sm : w[1 + b]);
    }
    us[4] = fac * (u[4] / w[0] + (sm - un) * (sm + w[4] / (w[0] * (S - un))));
    for (int k = 0; k < C->ns; ++k) {
        us[5 + k] = fac * w[5 + k];
    }
    for (int v = 0; v < nv; ++v) {
        f[v] = fk[v] + S * (us[v] - u[v]);
    }
}

/* ------------------------------------------------------------------ viscous terms */

/* The kind of the cell one step along axis a from x in direction d: 0 a fluid cell (its index in
 * *q), 1 a body's wall, 2 + f the box face f. */
static int neighbour(const FlComp *C, const long x[3], int a, int d, size_t *q) {
    long y[3] = {x[0], x[1], x[2]};
    y[a] += d;
    if (y[a] < 0 || y[a] >= (long)C->n[a]) {
        if (!C->per[a]) {
            return 2 + 2 * a + (d > 0 ? 1 : 0);
        }
        y[a] = (y[a] + (long)C->n[a]) % (long)C->n[a];
    }
    *q = cidx(C, y);
    return solid(C, *q) ? 1 : 0;
}

/* The wall's velocity (dimensionless) and its thermal condition for the wall of fluid cell x on
 * side d of axis a: kind 1 a body (its link's slot), 2 + f a face of the box. tw: T / T0 of a
 * held temperature (or of the coupled solid), qw: a heat flux into the fluid (dimensionless). */
static FlTBc wall_of(const FlComp *C, const long x[3], int a, int d, int kind, double uw[3],
                     double *tw, double *qw) {
    const FlModel *m = C->m;
    const FlConfig *cfg = C->cfg;
    FlTBc t = FL_TBC_ZERO_FLUX;
    double v = 0.0;
    uw[0] = uw[1] = uw[2] = 0.0;
    if (kind >= 2) {
        const int f = kind - 2;
        const FlFace *fc = &cfg->face[f];
        if (fc->type == FL_FACE_WALL) {
            const double r = ramp_of(C->t * C->dx / C->c0, fc->ramp) / C->c0;
            for (int b = 0; b < 3; ++b) {
                uw[b] = b == a ? 0.0 : fc->velocity[b] * r;
            }
            t = fc->t_type[0];
            v = fc->t_value[0];
        }
    } else {
        const size_t q = cidx(C, x);
        const int dir = 1 + 2 * a + (d > 0 ? 1 : 0);
        if ((m->mask[q] >> dir) & 1u) {
            uint32_t below = m->mask[q] & ((1u << dir) - 1u);
            int cnt = 0;
            while (below) {
                below &= below - 1u;
                ++cnt;
            }
            const int sl = m->lslot[m->lbase[q] + (uint32_t)cnt];
            const FlSlot *ss = &cfg->slot[sl];
            const double r = ramp_of(C->t * C->dx / C->c0, ss->ramp) / C->c0;
            double pos[3];
            for (int b = 0; b < 3; ++b) {
                pos[b] = C->s->grid.origin[b] + ((double)x[b] + 0.5) * C->dx;
            }
            pos[a] += 0.5 * d * C->dx;
            const double rr[3] = {pos[0] - ss->centre[0], pos[1] - ss->centre[1],
                                  pos[2] - ss->centre[2]};
            const double *w = ss->angular;
            const double wx[3] = {w[1] * rr[2] - w[2] * rr[1], w[2] * rr[0] - w[0] * rr[2],
                                  w[0] * rr[1] - w[1] * rr[0]};
            for (int b = 0; b < 3; ++b) {
                uw[b] = b == a ? 0.0 : (ss->velocity[b] + wx[b]) * r;
            }
            t = ss->t_type[0];
            v = ss->t_value[0];
            if (t == FL_TBC_COUPLED) {
                long y[3] = {x[0], x[1], x[2]};
                y[a] += d;
                y[a] = (y[a] + (long)C->n[a]) % (long)C->n[a];
                v = m->wall_theta ? C->t0 + m->wall_theta[cidx(C, y)] : C->t0;
            }
        }
    }
    *tw = t == FL_TBC_VALUE || t == FL_TBC_COUPLED ? (v > 0.0 ? v : C->t0) / C->t0 : 0.0;
    *qw = t == FL_TBC_FLUX ? v / (C->rho0 * C->c0 * C->c0 * C->c0) : 0.0;
    return t;
}

/* Cell gradients of u, v, w and T / T0 (12 per cell: d(var)/dx_b at 3 var + b), central, with
 * the walls' ghost values (no slip, the held or the cell's temperature). */
static void gradients(FlComp *C) {
    const size_t nv = (size_t)C->nv;
    for (long k = 0; k < (long)C->n[2]; ++k) {
        for (long j = 0; j < (long)C->n[1]; ++j) {
            for (long i = 0; i < (long)C->n[0]; ++i) {
                const long x[3] = {i, j, k};
                const size_t q = cidx(C, x);
                double *g = C->G + 12u * q;
                memset(g, 0, 12 * sizeof(double));
                if (solid(C, q)) {
                    continue;
                }
                const double *w = C->W + nv * q;
                const double own[4] = {w[1], w[2], w[3], temp_of(C, w)};
                for (int b = 0; b < 3; ++b) {
                    if (C->n[b] == 1) {
                        continue;
                    }
                    double val[2][4];
                    double h = 0.0;
                    for (int side = 0; side < 2; ++side) {
                        const int d = side ? 1 : -1;
                        size_t qn = 0;
                        const int kind = neighbour(C, x, b, d, &qn);
                        if (kind == 0) {
                            const double *wn = C->W + nv * qn;
                            val[side][0] = wn[1];
                            val[side][1] = wn[2];
                            val[side][2] = wn[3];
                            val[side][3] = temp_of(C, wn);
                            h += 1.0;
                            continue;
                        }
                        const FlFaceType ft = kind >= 2 ? C->m->face[kind - 2].type : FL_FACE_WALL;
                        if (ft == FL_FACE_WALL) {
                            double uw[3] = {0.0, 0.0, 0.0}, tw = 0.0, qw = 0.0;
                            const FlTBc t = wall_of(C, x, b, d, kind, uw, &tw, &qw);
                            for (int c = 0; c < 3; ++c) {
                                val[side][c] = uw[c];
                            }
                            val[side][3] = t == FL_TBC_VALUE || t == FL_TBC_COUPLED ? tw : own[3];
                            h += 0.5; /* the wall half a cell away */
                        } else {
                            /* symmetry and open faces: the cell itself (zero gradient) */
                            for (int c = 0; c < 4; ++c) {
                                val[side][c] = own[c];
                            }
                            if (ft == FL_FACE_SYMMETRY) {
                                val[side][b] = 0.0;
                                h += 0.5;
                            } else {
                                h += 0.0;
                            }
                        }
                    }
                    for (int c = 0; c < 4; ++c) {
                        g[3 * c + b] = h > 0.0 ? (val[1][c] - val[0][c]) / h : 0.0;
                    }
                }
            }
        }
    }
}

/* The viscous flux (momentum, energy; scalars' diffusion) through the face of axis a between
 * states wl and wr (cells gl, gr of the gradients; either may be a ghost), for the distance h
 * between the two values. Added to f. */
static void viscous_flux(const FlComp *C, int a, const double *wl, const double *wr,
                         const double *gl, const double *gr, double h, double *f) {
    double grad[3][3]; /* d u_c / d x_b on the face */
    const double vl[4] = {wl[1], wl[2], wl[3], temp_of(C, wl)};
    const double vr[4] = {wr[1], wr[2], wr[3], temp_of(C, wr)};
    for (int c = 0; c < 3; ++c) {
        for (int b = 0; b < 3; ++b) {
            grad[c][b] = b == a ? (vr[c] - vl[c]) / h : 0.5 * (gl[3 * c + b] + gr[3 * c + b]);
        }
    }
    const double div = grad[0][0] + grad[1][1] + grad[2][2];
    double tau[3];
    for (int b = 0; b < 3; ++b) {
        tau[b] = C->mu * (grad[a][b] + grad[b][a]) - (b == a ? 2.0 / 3.0 * C->mu * div : 0.0);
    }
    const double um[3] = {0.5 * (vl[0] + vr[0]), 0.5 * (vl[1] + vr[1]), 0.5 * (vl[2] + vr[2])};
    for (int b = 0; b < 3; ++b) {
        f[1 + b] -= tau[b];
    }
    f[4] -= um[0] * tau[0] + um[1] * tau[1] + um[2] * tau[2];
    f[4] -= C->kappa * (vr[3] - vl[3]) / h;
    const double rho = 0.5 * (wl[0] + wr[0]);
    for (int k = 0; k < C->ns; ++k) {
        f[5 + k] -= rho * C->dif[k] * (wr[5 + k] - wl[5 + k]) / h;
    }
}

/* ------------------------------------------------------------------ the right side */

static void primitives(FlComp *C, const double *U) {
    const size_t nv = (size_t)C->nv;
    for (size_t q = 0; q < C->nc; ++q) {
        if (solid(C, q)) {
            memset(C->W + nv * q, 0, nv * sizeof(double));
            C->W[nv * q] = 1.0;
            C->W[nv * q + 4] = 1.0 / C->gamma;
            continue;
        }
        to_prim(C, U + nv * q, C->W + nv * q);
    }
}

/* The face fluxes of axis a into L (and the heat into walls when acc is given, J per wall cell
 * for a step of dt). */
static void face_fluxes(FlComp *C, int a, double *L, double *acc, double dt) {
    const size_t nv = (size_t)C->nv;
    const long nf = C->per[a] ? (long)C->n[a] : (long)C->n[a] + 1;
    const long d[3] = {a == 0 ? nf : (long)C->n[0], a == 1 ? nf : (long)C->n[1],
                       a == 2 ? nf : (long)C->n[2]};
    for (long k = 0; k < d[2]; ++k) {
        for (long j = 0; j < d[1]; ++j) {
            for (long i = 0; i < d[0]; ++i) {
                const long x[3] = {i, j, k};
                long lx[3] = {i, j, k};
                lx[a] = x[a] - 1;
                if (lx[a] < 0 && C->per[a]) {
                    lx[a] += (long)C->n[a];
                }
                const long lo = lx[a] >= 0 ? (long)cidx(C, lx) : -1;
                const long hi = x[a] < (long)C->n[a] ? (long)cidx(C, x) : -1;
                const int lf = lo >= 0 && !solid(C, (size_t)lo);
                const int hf = hi >= 0 && !solid(C, (size_t)hi);
                if (!lf && !hf) {
                    continue;
                }
                /* the stencil about the face: entries 0 .. 5 are cells -3 .. 2, the face between
                 * 2 (lo) and 3 (hi) */
                double st[6][NV_MAX];
                const long *anchor = lf ? lx : x;
                for (int e = 0; e < 6; ++e) {
                    const int off = lf ? e - 2 : e - 3;
                    if (off == 0) {
                        memcpy(st[e], C->W + nv * cidx(C, anchor), nv * sizeof(double));
                    } else {
                        stencil_state(C, anchor, a, off, st[e]);
                    }
                }
                double wl[NV_MAX], wr[NV_MAX], f[NV_MAX];
                reconstruct(C, st, wl, wr);
                riemann(C, a, wl, wr, f);
                /* a wall: no mass, energy or scalar through it, only its pressure */
                const int box = lf != hf && (lo < 0 || hi < 0);
                const FlFaceType ft = box ? C->m->face[2 * a + (lf ? 1 : 0)].type : FL_FACE_WALL;
                const int wall = lf != hf && (ft == FL_FACE_WALL || ft == FL_FACE_SYMMETRY);
                if (wall) {
                    const double pn = f[1 + a];
                    memset(f, 0, nv * sizeof(double));
                    f[1 + a] = pn;
                }
                if (C->viscous) {
                    const double *gl = C->G + 12u * (size_t)(lf ? lo : hi);
                    const double *gr = C->G + 12u * (size_t)(hf ? hi : lo);
                    if (lf && hf) {
                        viscous_flux(C, a, st[2], st[3], gl, gr, 1.0, f);
                    } else if (wall) {
                        /* no slip at the wall half a cell away; its heat */
                        const int side = lf ? 1 : -1;
                        const long *fx = lf ? lx : x;
                        const int kind = box ? 2 + 2 * a + (lf ? 1 : 0) : 1;
                        double uw[3] = {0.0, 0.0, 0.0}, tw = 0.0, qw = 0.0;
                        const FlTBc t = ft == FL_FACE_WALL
                                            ? wall_of(C, fx, a, side, kind, uw, &tw, &qw)
                                            : FL_TBC_ZERO_FLUX;
                        const double *wf = lf ? st[2] : st[3];
                        double wg[NV_MAX];
                        memcpy(wg, wf, nv * sizeof(double));
                        if (ft == FL_FACE_WALL) {
                            for (int b = 0; b < 3; ++b) {
                                wg[1 + b] = uw[b];
                            }
                        } else {
                            wg[1 + a] = 0.0; /* symmetry: only the normal velocity vanishes */
                        }
                        /* the wall's own temperature where it is held, else the cell's */
                        if (t == FL_TBC_VALUE || t == FL_TBC_COUPLED) {
                            wg[4] = tw * wg[0] / C->gamma;
                        }
                        for (int s2 = 0; s2 < C->ns; ++s2) {
                            wg[5 + s2] = wf[5 + s2];
                        }
                        double fv[NV_MAX] = {0.0};
                        if (lf) {
                            viscous_flux(C, a, wf, wg, gl, gl, 0.5, fv);
                        } else {
                            viscous_flux(C, a, wg, wf, gl, gl, 0.5, fv);
                        }
                        for (int b = 0; b < 3; ++b) {
                            f[1 + b] += fv[1 + b];
                        }
                        /* the wall does no work (the moving lid's aside): heat only */
                        double qin = 0.0; /* into the fluid */
                        if (t == FL_TBC_VALUE || t == FL_TBC_COUPLED) {
                            qin = C->kappa * (tw - temp_of(C, wf)) / 0.5;
                        } else if (t == FL_TBC_FLUX) {
                            qin = qw;
                        }
                        const double wk = uw[0] * fv[1] + uw[1] * fv[2] + uw[2] * fv[3];
                        f[4] = lf ? -qin + wk : qin + wk;
                        if (acc && !box) {
                            long y[3] = {fx[0], fx[1], fx[2]};
                            y[a] = (y[a] + side + (long)C->n[a]) % (long)C->n[a];
                            const size_t qs = cidx(C, y);
                            if (C->wall_of[qs] >= 0) {
                                acc[C->wall_of[qs]] -= qin * C->rho0 * C->c0 * C->c0 * C->c0 *
                                                       C->dx * C->dx * dt * C->dx / C->c0;
                            }
                        }
                    }
                }
                for (size_t v = 0; v < nv; ++v) {
                    if (lf) {
                        L[nv * (size_t)lo + v] -= f[v];
                    }
                    if (hf) {
                        L[nv * (size_t)hi + v] += f[v];
                    }
                }
            }
        }
    }
}

static void rhs(FlComp *C, const double *U, double *L, double *acc, double dt) {
    const size_t nv = (size_t)C->nv;
    primitives(C, U);
    if (C->viscous) {
        gradients(C);
    }
    memset(L, 0, nv * C->nc * sizeof(double));
    for (int a = 0; a < 3; ++a) {
        if (C->n[a] > 1) {
            face_fluxes(C, a, L, acc, dt);
        }
    }
    for (size_t q = 0; q < C->nc; ++q) {
        if (solid(C, q)) {
            continue;
        }
        double *l = L + nv * q;
        const double *u = U + nv * q;
        for (int b = 0; b < 3; ++b) {
            l[1 + b] += u[0] * C->g[b];
            l[4] += u[1 + b] * C->g[b];
        }
        if (C->esrc) {
            l[4] += C->esrc[q];
        }
        for (int k = 0; C->ssrc && k < C->ns; ++k) {
            l[5 + k] += u[0] * C->ssrc[(size_t)k * C->nc + q];
        }
    }
}

/* ------------------------------------------------------------------ set-up */

void fl_comp_destroy(FlComp *C) {
    if (!C) {
        return;
    }
    free(C->U);
    free(C->U0);
    free(C->L);
    free(C->W);
    free(C->G);
    free(C->esrc);
    free(C->ssrc);
    free(C->wheat);
    free(C->wall_of);
    free(C);
}

/* The reference fluid's gas: gamma and molar mass. */
static int gas_of(const FlSetup *s, const FlConfig *cfg, int *ref, double *gamma, double *mm,
                  char *err, size_t n) {
    const size_t cells = (size_t)s->grid.n[0] * s->grid.n[1] * s->grid.n[2];
    int r = -1;
    for (size_t q = 0; q < cells; ++q) {
        const int i = s->cell_mat[q];
        if (i < 0) {
            continue;
        }
        if (r >= 0 && i != r) {
            snprintf(err, n,
                     "fluid: the compressible solver takes one gas per region; '%s' and '%s' "
                     "both flow here",
                     s->mat[r].name, s->mat[i].name);
            return -1;
        }
        r = i;
    }
    if (r < 0) {
        snprintf(err, n, "fluid: no cell of the region holds a fluid");
        return -1;
    }
    const FlMaterial *mt = &s->mat[r];
    if (!mt->gas || !(mt->gamma > 1.0) || !(mt->molar_mass > 0.0)) {
        snprintf(err, n,
                 "fluid: the compressible solver needs an ideal gas with its heat capacity ratio "
                 "and molar mass ('%s' is %s); use the environment's gas or a material whose "
                 "fluid group has eos ideal_gas, gamma and molar_mass",
                 mt->name, mt->gas ? "a gas without them" : "a liquid");
        return -1;
    }
    (void)cfg;
    *ref = r;
    *gamma = mt->gamma;
    *mm = mt->molar_mass;
    return 0;
}

int fl_comp_reference(const FlSetup *s, const FlConfig *cfg, double *rho0, double *c0,
                      double *gamma, char *err, size_t n) {
    int ref = -1;
    double mm = 0.0;
    if (gas_of(s, cfg, &ref, gamma, &mm, err, n) != 0) {
        return -1;
    }
    const double T0 = cfg->temperature, p0 = cfg->pressure;
    *rho0 = p0 * mm / (HEM_R_UNIVERSAL * T0);
    *c0 = sqrt(*gamma * HEM_R_UNIVERSAL * T0 / mm);
    return 0;
}

FlComp *fl_comp_create(const FlModel *m, const FlSetup *s, const FlConfig *cfg, char *err,
                       size_t n) {
    FlComp *C = (FlComp *)calloc(1, sizeof *C);
    if (!C) {
        snprintf(err, n, "out of memory");
        return NULL;
    }
    C->m = m;
    C->s = s;
    C->cfg = cfg;
    memcpy(C->n, m->n, sizeof C->n);
    C->nc = m->ncell;
    for (int a = 0; a < 3; ++a) {
        C->per[a] = (m->periodic >> a) & 1u;
        C->dims += C->n[a] > 1;
    }
    C->dims = C->dims ? C->dims : 1;
    C->ns = cfg->nscalar;
    C->nv = 5 + C->ns;
    int ref = -1;
    if (gas_of(s, cfg, &ref, &C->gamma, &C->molar_mass, err, n) != 0) {
        fl_comp_destroy(C);
        return NULL;
    }
    C->t0 = cfg->temperature;
    C->p0 = cfg->pressure;
    C->rho0 = C->p0 * C->molar_mass / (HEM_R_UNIVERSAL * C->t0);
    C->c0 = sqrt(C->gamma * HEM_R_UNIVERSAL * C->t0 / C->molar_mass);
    C->dx = s->grid.cell[0];
    const FlMaterial *mt = &s->mat[ref];
    C->viscous = cfg->equations == FL_EQ_NAVIER_STOKES;
    C->mu = C->viscous ? mt->mu / (C->rho0 * C->c0 * C->dx) : 0.0;
    C->kappa = C->viscous ? mt->k * C->t0 / (C->rho0 * C->c0 * C->c0 * C->c0 * C->dx) : 0.0;
    for (int k = 0; k < C->ns; ++k) {
        C->dif[k] = C->viscous ? cfg->scalar[k].diffusivity / (C->c0 * C->dx) : 0.0;
    }
    for (int a = 0; a < 3; ++a) {
        C->g[a] = cfg->body_force[a] * C->dx / (C->c0 * C->c0);
    }
    C->recon = cfg->reconstruction;
    C->limiter = cfg->limiter;
    C->riemann = cfg->riemann;
    C->rk = cfg->time_scheme;
    C->cfl = cfg->cfl;
    C->fixed_dt = cfg->time_step > 0.0 ? cfg->time_step * C->c0 / C->dx : 0.0;
    const size_t nv = (size_t)C->nv, nc = C->nc ? C->nc : 1;
    C->U = (double *)calloc(nv * nc, sizeof(double));
    C->U0 = (double *)calloc(nv * nc, sizeof(double));
    C->L = (double *)calloc(nv * nc, sizeof(double));
    C->W = (double *)calloc(nv * nc, sizeof(double));
    C->G = (double *)calloc(12u * nc, sizeof(double));
    C->wall_of = (int *)malloc(nc * sizeof(int));
    C->wheat = (double *)calloc(m->nwall > 0 ? (size_t)m->nwall : 1u, sizeof(double));
    if (!C->U || !C->U0 || !C->L || !C->W || !C->G || !C->wall_of || !C->wheat) {
        fl_comp_destroy(C);
        snprintf(err, n, "out of memory for the compressible solver");
        return NULL;
    }
    for (size_t q = 0; q < C->nc; ++q) {
        C->wall_of[q] = -1;
    }
    for (int w = 0; w < m->nwall; ++w) {
        C->wall_of[m->wall_cell[w]] = w;
    }
    /* sources: heat (W) and scalars (their unit times m^3/s) over their places */
    for (int k = 0; k < cfg->nsource; ++k) {
        const FlSourceDef *sd = &cfg->source[k];
        size_t cnt = 0;
        for (size_t q = 0; q < C->nc; ++q) {
            cnt += !solid(C, q) && fl_place_has(s, &sd->at, q);
        }
        if (cnt == 0) {
            snprintf(err, n, "fluid: sources[%d] covers no fluid cell", k);
            fl_comp_destroy(C);
            return NULL;
        }
        double **dst = sd->field == 0 ? &C->esrc : &C->ssrc;
        if (!*dst) {
            *dst = (double *)calloc(sd->field == 0 ? nc : (size_t)C->ns * nc, sizeof(double));
            if (!*dst) {
                fl_comp_destroy(C);
                snprintf(err, n, "out of memory");
                return NULL;
            }
        }
        const double vol = (double)cnt * C->dx * C->dx * C->dx;
        for (size_t q = 0; q < C->nc; ++q) {
            if (solid(C, q) || !fl_place_has(s, &sd->at, q)) {
                continue;
            }
            if (sd->field == 0) {
                /* W/m^3 in rho0 c0^3 / dx */
                C->esrc[q] += sd->rate / vol * C->dx / (C->rho0 * C->c0 * C->c0 * C->c0);
            } else {
                /* per second in c0 / dx */
                C->ssrc[(size_t)(sd->field - 1) * C->nc + q] += sd->rate / vol * C->dx / C->c0;
            }
        }
    }
    return C;
}

/* The initial state from the options: the reference pressure and temperature and the initial
 * velocity, then the initial conditions over places (later ones win). */
void fl_comp_init(FlComp *C) {
    const FlConfig *cfg = C->cfg;
    const size_t nv = (size_t)C->nv;
    for (size_t q = 0; q < C->nc; ++q) {
        double w[NV_MAX];
        double T = cfg->temperature, p = C->p0;
        w[1] = cfg->initial_velocity[0];
        w[2] = cfg->initial_velocity[1];
        w[3] = cfg->initial_velocity[2];
        for (int k = 0; k < C->ns; ++k) {
            w[5 + k] = cfg->scalar[k].initial;
        }
        for (int e = 0; e < cfg->ninit; ++e) {
            const FlInitDef *d = &cfg->init[e];
            if (!fl_place_has(C->s, &d->at, q)) {
                continue;
            }
            if (d->temperature > 0.0) {
                T = d->temperature;
            }
            if (d->pressure > 0.0) {
                p = d->pressure;
            }
            if (d->has_velocity) {
                w[1] = d->velocity[0];
                w[2] = d->velocity[1];
                w[3] = d->velocity[2];
            }
            for (int k = 0; k < C->ns; ++k) {
                if ((d->scalar_set >> k) & 1u) {
                    w[5 + k] = d->scalar[k];
                }
            }
        }
        if (solid(C, q)) {
            memset(C->U + nv * q, 0, nv * sizeof(double));
            continue;
        }
        const double pn = p / (C->rho0 * C->c0 * C->c0), tn = T / C->t0;
        w[0] = C->gamma * pn / tn;
        w[4] = pn;
        for (int a = 0; a < 3; ++a) {
            w[1 + a] /= C->c0;
        }
        to_cons(C, w, C->U + nv * q);
    }
    C->t = 0.0;
}

/* ------------------------------------------------------------------ stepping */

/* The largest stable step (dimensionless) of the state now: the Courant number of the fastest
 * wave, and the explicit limit of the diffusion. */
static double stable_dt(FlComp *C) {
    const size_t nv = (size_t)C->nv;
    double smax = 0.0, dmax = 0.0;
    double dsc = 0.0;
    for (int k = 0; k < C->ns; ++k) {
        dsc = fmax(dsc, C->dif[k]);
    }
    for (size_t q = 0; q < C->nc; ++q) {
        if (solid(C, q)) {
            continue;
        }
        double w[NV_MAX];
        to_prim(C, C->U + nv * q, w);
        if (!(w[0] > 0.0) || !(w[4] > 0.0)) {
            return NAN;
        }
        const double c = sound(C, w);
        double s = 0.0;
        for (int a = 0; a < 3; ++a) {
            if (C->n[a] > 1) {
                s += fabs(w[1 + a]) + c;
            }
        }
        smax = fmax(smax, s);
        if (C->viscous) {
            dmax = fmax(dmax, fmax(4.0 / 3.0 * C->mu / w[0],
                                   fmax(C->gamma * (C->gamma - 1.0) * C->kappa / w[0], dsc)));
        }
    }
    double dt = smax > 0.0 ? C->cfl / smax : INFINITY;
    if (dmax > 0.0) {
        dt = fmin(dt, 0.5 / ((double)C->dims * dmax));
    }
    return dt;
}

double fl_comp_next_dt(FlComp *C) {
    const double s = stable_dt(C);
    if (C->fixed_dt > 0.0) {
        return s >= C->fixed_dt * (1.0 - 1e-12) ? C->fixed_dt * C->dx / C->c0 : -C->fixed_dt;
    }
    return isfinite(s) && s > 0.0 ? s * C->dx / C->c0 : NAN;
}

int fl_comp_step(FlComp *C, double dt_si, double *acc) {
    const size_t N = (size_t)C->nv * C->nc;
    const double dt = dt_si * C->c0 / C->dx;
    double *U = C->U, *U0 = C->U0, *L = C->L;
    memcpy(U0, U, N * sizeof(double));
    const int stages = C->rk == FL_RK_SSP3 ? 3 : C->rk == FL_RK_SSP2 ? 2 : 1;
    /* Shu-Osher form: U_k = a U0 + b (U_{k-1} + dt L(U_{k-1})) */
    static const double a3[3] = {0.0, 0.75, 1.0 / 3.0}, b3[3] = {1.0, 0.25, 2.0 / 3.0};
    static const double a2[2] = {0.0, 0.5}, b2[2] = {1.0, 0.5};
    const double t_start = C->t;
    for (int s = 0; s < stages; ++s) {
        static const double c3[3] = {0.0, 1.0, 0.5}, c2[2] = {0.0, 1.0};
        C->t = t_start + dt * (stages == 3 ? c3[s] : stages == 2 ? c2[s] : 0.0);
        const double av = stages == 3 ? a3[s] : stages == 2 ? a2[s] : 0.0;
        const double bv = stages == 3 ? b3[s] : stages == 2 ? b2[s] : 1.0;
        /* the heat into walls: each stage's share, weighted as the stage enters the result */
        const double wgt = stages == 3   ? (s == 0   ? 1.0 / 6.0
                                            : s == 1 ? 1.0 / 6.0
                                                     : 2.0 / 3.0)
                           : stages == 2 ? 0.5
                                         : 1.0;
        rhs(C, U, L, acc ? C->wheat : NULL, dt * wgt);
        /* a U0 + b (U + dt L) with a = 1 - b, written so the weights sum to one exactly in
         * any precision (in single precision 1/3 + 2/3 rounds above one, and the totals would
         * grow by that each step) */
        (void)av;
        for (size_t i = 0; i < N; ++i) {
            U[i] = U0[i] + bv * (U[i] + dt * L[i] - U0[i]);
        }
    }
    C->t = t_start + dt;
    for (size_t q = 0; q < C->nc; ++q) {
        if (solid(C, q)) {
            continue;
        }
        double w[NV_MAX];
        to_prim(C, U + (size_t)C->nv * q, w);
        if (!(w[0] > 0.0) || !(w[4] > 0.0) || !isfinite(w[1] + w[2] + w[3])) {
            snprintf(C->err, sizeof C->err,
                     "the density or pressure of cell %zu became %s (%.4g kg/m^3, %.4g Pa)", q,
                     !(w[0] > 0.0) ? "negative" : "negative or not finite", w[0] * C->rho0,
                     w[4] * C->rho0 * C->c0 * C->c0);
            return -1;
        }
    }
    if (acc) {
        for (int w = 0; w < C->m->nwall; ++w) {
            acc[w] += C->wheat[w];
            C->wheat[w] = 0.0;
        }
    }
    return 0;
}

const char *fl_comp_error(const FlComp *C) {
    return C->err;
}

double fl_comp_time(const FlComp *C) {
    return C->t * C->dx / C->c0;
}

double fl_comp_sound_speed(const FlComp *C) {
    return C->c0;
}

double fl_comp_gamma(const FlComp *C) {
    return C->gamma;
}

/* The module's values: mac in the model's lattice units (rho / rho0 - 1, u dt / dx, the viscous
 * dissipation, theta = T - t0, the scalars), the gauge pressure (Pa), the Mach number. */
void fl_comp_write(FlComp *C, double *mac, double *pg, double *mach) {
    const FlModel *m = C->m;
    const size_t n = C->nc, nv = (size_t)C->nv;
    const double vl = C->c0 * m->units.dt / C->dx; /* lattice velocity per c0 */
    const double ps = C->rho0 * C->c0 * C->c0;
    primitives(C, C->U);
    if (C->viscous) {
        gradients(C);
    }
    /* dissipation 2 mu S:S - 2/3 mu div^2 (W/m^3), in the module's lattice units */
    const double vs = C->dx / m->units.dt;
    const double ds = m->units.rho0 * vs * vs / m->units.dt;
    const double dsi = C->rho0 * C->c0 * C->c0 * C->c0 / C->dx;
    for (size_t q = 0; q < n; ++q) {
        const double *w = C->W + nv * q;
        if (solid(C, q)) {
            for (int v = 0; v < FL_NMAC(m); ++v) {
                mac[(size_t)v * n + q] = 0.0;
            }
            pg[q] = 0.0;
            mach[q] = 0.0;
            continue;
        }
        mac[q] = w[0] * C->rho0 / m->units.rho0 - 1.0;
        double uu = 0.0;
        for (int a = 0; a < 3; ++a) {
            mac[(size_t)(1 + a) * n + q] = w[1 + a] * vl;
            uu += w[1 + a] * w[1 + a];
        }
        double diss = 0.0;
        if (C->viscous) {
            const double *g = C->G + 12u * q;
            const double div = g[0] + g[4] + g[8];
            for (int c = 0; c < 3; ++c) {
                for (int b = 0; b < 3; ++b) {
                    const double sc = 0.5 * (g[3 * c + b] + g[3 * b + c]);
                    diss += 2.0 * C->mu * sc * sc;
                }
            }
            diss -= 2.0 / 3.0 * C->mu * div * div;
        }
        mac[4 * n + q] = diss * dsi / ds;
        mac[(size_t)FL_MAC * n + q] = temp_of(C, w) * C->t0 - m->units.t0;
        for (int k = 0; k < C->ns && FL_MAC + 1 + k < FL_NMAC(m); ++k) {
            mac[(size_t)(FL_MAC + 1 + k) * n + q] = w[5 + k];
        }
        pg[q] = w[4] * ps - C->p0;
        mach[q] = sqrt(uu) / sound(C, w);
    }
}

/* Mass (kg), momentum (kg m/s) and total energy (J) in the region. */
void fl_comp_totals(const FlComp *C, double *mass, double mom[3], double *energy) {
    const size_t nv = (size_t)C->nv;
    const double dv = C->dx * C->dx * C->dx;
    double s[5] = {0.0, 0.0, 0.0, 0.0, 0.0};
    for (size_t q = 0; q < C->nc; ++q) {
        if (solid(C, q)) {
            continue;
        }
        for (int v = 0; v < 5; ++v) {
            s[v] += C->U[nv * q + (size_t)v];
        }
    }
    *mass = s[0] * C->rho0 * dv;
    for (int a = 0; a < 3; ++a) {
        mom[a] = s[1 + a] * C->rho0 * C->c0 * dv;
    }
    *energy = s[4] * C->rho0 * C->c0 * C->c0 * dv;
}

/* The force (N) of the fluid on the walls of force definition k: the gauge pressure and the
 * viscous shear on the faces between its walls and the fluid. */
void fl_comp_force(FlComp *C, int k, double out[3]) {
    const FlModel *m = C->m;
    const size_t nv = (size_t)C->nv;
    out[0] = out[1] = out[2] = 0.0;
    if (k < 0 || k >= m->nforce) {
        return;
    }
    primitives(C, C->U);
    const double ps = C->rho0 * C->c0 * C->c0, da = C->dx * C->dx;
    for (int e = 0; e < m->force_count[k]; ++e) {
        const int l = m->force_link[m->force_first[k] + e];
        const int *c = m->lat.c[m->ldir[l]];
        int axis = -1, nz = 0;
        for (int a = 0; a < 3; ++a) {
            if (c[a] != 0) {
                axis = a;
                ++nz;
            }
        }
        if (nz != 1) {
            continue;
        }
        const size_t q = m->lcell[l];
        const double *w = C->W + nv * q;
        const double sgn = -(double)c[axis];
        out[axis] += (w[4] * ps - C->p0) * sgn * da;
        for (int b = 0; b < 3 && C->viscous; ++b) {
            if (b != axis) {
                out[b] += C->mu * ps * w[1 + b] / 0.5 * da;
            }
        }
    }
}

/* Probe values: density deviation, velocity (lattice) are the module's; here the gauge
 * pressure (Pa) interpolated with the probe's weights. */
double fl_comp_probe_pressure(FlComp *C, int k) {
    const FlModel *m = C->m;
    const size_t nv = (size_t)C->nv;
    double s = 0.0;
    for (int c = 0; c < 8; ++c) {
        const size_t q = m->probe_cell[k][c];
        double w[NV_MAX];
        if (solid(C, q)) {
            continue;
        }
        to_prim(C, C->U + nv * q, w);
        s += m->probe_w[k][c] * (w[4] * C->rho0 * C->c0 * C->c0 - C->p0);
    }
    return s;
}

size_t fl_comp_state_size(const FlComp *C) {
    return (size_t)C->nv * C->nc + 1u;
}

void fl_comp_pack(const FlComp *C, double *dst) {
    memcpy(dst, C->U, (size_t)C->nv * C->nc * sizeof(double));
    dst[(size_t)C->nv * C->nc] = C->t;
}

void fl_comp_unpack(FlComp *C, const double *src) {
    memcpy(C->U, src, (size_t)C->nv * C->nc * sizeof(double));
    C->t = src[(size_t)C->nv * C->nc];
}

/* The conserved values (nv per cell, dimensionless) and the time, for the GPU. */
double *fl_comp_state(FlComp *C, int *nv) {
    *nv = C->nv;
    return C->U;
}

void fl_comp_set_time(FlComp *C, double t_si) {
    C->t = t_si * C->c0 / C->dx;
}

void fl_comp_view(FlComp *C, FlCompView *v) {
    memset(v, 0, sizeof *v);
    memcpy(v->n, C->n, sizeof v->n);
    memcpy(v->per, C->per, sizeof v->per);
    v->nc = C->nc;
    v->nv = C->nv;
    v->ns = C->ns;
    v->gamma = C->gamma;
    v->rho0 = C->rho0;
    v->c0 = C->c0;
    v->p0 = C->p0;
    v->t0 = C->t0;
    v->dx = C->dx;
    v->mu = C->mu;
    v->kappa = C->kappa;
    memcpy(v->dif, C->dif, sizeof v->dif);
    memcpy(v->g, C->g, sizeof v->g);
    v->viscous = C->viscous;
    v->recon = (int)C->recon;
    v->limiter = (int)C->limiter;
    v->riemann = (int)C->riemann;
    v->rk = (int)C->rk;
    v->cfl = C->cfl;
    v->fixed_dt = C->fixed_dt;
    v->dims = C->dims;
    v->U = C->U;
    v->esrc = C->esrc;
    v->ssrc = C->ssrc;
    v->t = &C->t;
    v->cfg = C->cfg;
    v->setup = C->s;
}
