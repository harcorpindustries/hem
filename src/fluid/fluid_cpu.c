/*
 * The lattice Boltzmann step on the CPU in double precision: the reference the GPU kernel
 * (shaders/lbm.wgsl) follows operation for operation. Each cell pulls the post-collision
 * distributions of the step before from its upstream neighbours (boundary conditions where the
 * upstream cell is a wall or outside the box), collides and stores its own post-collision
 * values, so cells are independent and the result does not depend on the thread count.
 */
#include "fluid/fluid.h"

#include "platform/pool.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const double k_pi = 3.14159265358979323846;

#define KAPPA    0.41
#define LOG_B    5.2
#define YPLUS_TR 11.06 /* where the linear and logarithmic laws meet */

/* ------------------------------------------------------------------ state */

int fl_state_alloc(FlState *st, const FlModel *m) {
    memset(st, 0, sizeof *st);
    const size_t nf = (size_t)m->q * m->ncell, nm = (size_t)FL_NMAC(m) * m->ncell;
    const size_t ng = (size_t)m->nd * FL_TQ * m->ncell;
    for (int b = 0; b < 2; ++b) {
        st->f[b] = (double *)calloc(nf ? nf : 1, sizeof(double));
        st->g[b] = (double *)calloc(ng ? ng : 1, sizeof(double));
        st->mac[b] = (double *)calloc(nm ? nm : 1, sizeof(double));
        if (!st->f[b] || !st->g[b] || !st->mac[b]) {
            fl_state_free(st);
            return -1;
        }
    }
    return 0;
}

void fl_state_free(FlState *st) {
    for (int b = 0; b < 2; ++b) {
        free(st->f[b]);
        free(st->g[b]);
        free(st->mac[b]);
        st->f[b] = NULL;
        st->g[b] = NULL;
        st->mac[b] = NULL;
    }
}

/* D3Q7 weights (directions 0 .. 6 of the flow lattice: rest and the six faces) */
static double wt(int i) {
    return i == 0 ? 0.25 : 0.125;
}

/* Advection-diffusion equilibrium of direction i for value v at velocity u (cs^2 = 1/4). */
static double geq(const FlLatticeDef *lat, int i, double v, const double u[3]) {
    const double cu = lat->c[i][0] * u[0] + lat->c[i][1] * u[1] + lat->c[i][2] * u[2];
    return wt(i) * v * (1.0 + 4.0 * cu);
}

void fl_state_set_cell(const FlModel *m, FlState *st, size_t q, const double u[3],
                       const double *val) {
    const size_t n = m->ncell;
    const int fluid = (m->info[q] & 3u) == FL_KIND_FLUID;
    for (int b = 0; b < 2; ++b) {
        for (int i = 0; i < m->q; ++i) {
            st->f[b][(size_t)i * n + q] = fluid ? fl_feq(&m->lat, i, 1.0, u) : 0.0;
        }
        for (int k = 0; k < m->nd; ++k) {
            for (int i = 0; i < FL_TQ; ++i) {
                st->g[b][((size_t)k * FL_TQ + (size_t)i) * n + q] =
                    fluid && val ? geq(&m->lat, i, val[k], u) : 0.0;
            }
        }
        st->mac[b][q] = 0.0;
        for (int a = 0; a < 3; ++a) {
            st->mac[b][(size_t)(1 + a) * n + q] = fluid ? u[a] : 0.0;
        }
        st->mac[b][4 * n + q] = 0.0;
        for (int k = 0; k < m->nd; ++k) {
            st->mac[b][(size_t)(FL_MAC + k) * n + q] = fluid && val ? val[k] : 0.0;
        }
    }
}

double fl_feq(const FlLatticeDef *lat, int i, double rho, const double u[3]) {
    const double cu = lat->c[i][0] * u[0] + lat->c[i][1] * u[1] + lat->c[i][2] * u[2];
    const double uu = u[0] * u[0] + u[1] * u[1] + u[2] * u[2];
    return lat->w[i] * ((rho - 1.0) + rho * (3.0 * cu + 4.5 * cu * cu - 1.5 * uu));
}

void fl_state_init(const FlModel *m, FlState *st, const double u[3]) {
    st->cur = 0;
    for (size_t q = 0; q < m->ncell; ++q) {
        fl_state_set_cell(m, st, q, u, NULL);
    }
}

/* ------------------------------------------------------------------ wall functions */

double fl_wall_utau(double u, double y, double nu) {
    if (!(u > 0.0) || !(y > 0.0) || !(nu > 0.0)) {
        return 0.0;
    }
    const double lin = sqrt(nu * u / y);
    if (y * lin / nu <= YPLUS_TR) {
        return lin; /* viscous sublayer: u+ = y+ */
    }
    double ut = lin;
    for (int it = 0; it < 12; ++it) {
        const double l = log(y * ut / nu);
        const double g = ut * (l / KAPPA + LOG_B) - u;
        const double dg = l / KAPPA + LOG_B + 1.0 / KAPPA;
        ut -= g / dg;
        ut = ut < 1e-30 ? 1e-30 : ut;
    }
    return ut;
}

double fl_wall_slip(double u, double y, double nu) {
    const double ut = fl_wall_utau(u, y, nu);
    const double s = u - ut * ut * y / nu;
    return s < 0.0 ? 0.0 : s > u ? u : s;
}

/* ------------------------------------------------------------------ the step */

typedef struct Ctx {
    const FlModel *m;
    const double *src, *macp, *gsrc;
    double *dst, *macc, *gdst;
    double t; /* steps taken before this one */
} Ctx;

static double ramp_factor(double t, double ramp) {
    return ramp > 0.0 && t < ramp ? 0.5 * (1.0 - cos(k_pi * t / ramp)) : 1.0;
}

static size_t cell_index(const FlModel *m, const long x[3]) {
    return (size_t)x[0] + (size_t)m->n[0] * ((size_t)x[1] + (size_t)m->n[1] * (size_t)x[2]);
}

static double load(const Ctx *c, int i, size_t q) {
    return c->src[(size_t)i * c->m->ncell + q];
}

/* Set bits of mask below bit i: the index of direction i's link among the cell's links. */
static uint32_t bits_below(uint32_t mask, int i) {
    uint32_t v = mask & ((1u << i) - 1u), c = 0;
    while (v) {
        v &= v - 1u;
        ++c;
    }
    return c;
}

static int solid(const FlModel *m, size_t q) {
    return (m->info[q] & 3u) != FL_KIND_FLUID;
}

/* x + d with periodic wrapping; 0 when it leaves the box through a face that is not periodic. */
static int shift(const FlModel *m, const long x[3], const int d[3], int sign, long y[3]) {
    for (int a = 0; a < 3; ++a) {
        y[a] = x[a] + (long)sign * d[a];
        const long na = (long)m->n[a];
        if (y[a] < 0 || y[a] >= na) {
            if (!(m->periodic & (1u << a))) {
                return 0;
            }
            y[a] = (y[a] + na) % na;
        }
    }
    return 1;
}

/* The law-of-the-wall model of a wall-function wall under the flow u (lattice), for the unit
 * normal nrm pointing into the fluid and the wall's own velocity uw (nu: the molecular
 * viscosity; the first cell centre is half a cell from the wall): the slip velocity the wall
 * takes so it carries the law's shear, and, where the law asks for more shear than a wall at
 * rest gives (the log layer on a coarse grid), the rest as a force per mass on the cell (acc,
 * added). In the viscous sublayer both are zero: exactly a no-slip wall. */
static void wall_model(const double u[3], const double uw[3], const double nrm[3], double nu,
                       double slip[3], double acc[3]) {
    double r[3];
    for (int a = 0; a < 3; ++a) {
        r[a] = u[a] - uw[a];
    }
    const double un = r[0] * nrm[0] + r[1] * nrm[1] + r[2] * nrm[2];
    for (int a = 0; a < 3; ++a) {
        r[a] -= un * nrm[a];
    }
    const double ut = sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    slip[0] = slip[1] = slip[2] = 0.0;
    if (!(ut > 0.0)) {
        return;
    }
    const double utau = fl_wall_utau(ut, 0.5, nu);
    double sl = ut - utau * utau * 0.5 / nu;
    sl = sl < 0.0 ? 0.0 : sl > ut ? ut : sl;
    double extra = utau * utau - nu * ut / 0.5;
    extra = extra > 0.0 ? extra : 0.0;
    for (int a = 0; a < 3; ++a) {
        slip[a] = sl / ut * r[a];
        acc[a] -= extra / ut * r[a];
    }
}

static double nu_of(const FlModel *m, size_t q) {
    return (1.0 / m->omega[(m->info[q] >> 8) & 0xFFu] - 0.5) * FL_CS2;
}

static void mac_u(const Ctx *c, size_t q, double u[3]) {
    const size_t n = c->m->ncell;
    for (int a = 0; a < 3; ++a) {
        u[a] = c->macp[(size_t)(1 + a) * n + q];
    }
}

/* The wall velocity at link k of cell q (position x), with the surface's slip when it has a
 * wall function (surface_slip: the cell's slip vector, computed by the caller). */
static void link_wall_velocity(const Ctx *c, int k, const long x[3], const double surface_slip[3],
                               double uw[3]) {
    const FlModel *m = c->m;
    const int i = m->ldir[k], sl = m->lslot[k];
    const double qd = m->slot[sl].bouzidi ? (double)m->lq[k] : 0.5; /* where the wall is */
    const double rf = ramp_factor(c->t, m->slot[sl].ramp);
    double p[3], r[3];
    for (int a = 0; a < 3; ++a) {
        p[a] = (double)x[a] + 0.5 - qd * m->lat.c[i][a];
        r[a] = p[a] - m->slot[sl].c[a];
    }
    const double *w = m->slot[sl].w, *v = m->slot[sl].v;
    uw[0] = rf * (v[0] + w[1] * r[2] - w[2] * r[1]);
    uw[1] = rf * (v[1] + w[2] * r[0] - w[0] * r[2]);
    uw[2] = rf * (v[2] + w[0] * r[1] - w[1] * r[0]);
    if (m->slot[sl].wall_function) {
        for (int a = 0; a < 3; ++a) {
            uw[a] += surface_slip[a];
        }
    }
}

/* The distribution arriving along direction i at fluid cell q from the wall of link k. */
static double link_value(const Ctx *c, size_t q, const long x[3], int i, int k,
                         const double uw[3]) {
    const FlModel *m = c->m;
    const int o = m->lat.opp[i];
    const double qd = m->lq[k];
    const double fb = load(c, o, q);
    double df = fb, fac = 1.0;
    if (m->slot[m->lslot[k]].bouzidi) {
        if (qd < 0.5) {
            long y[3];
            if (shift(m, x, m->lat.c[i], 1, y) && !solid(m, cell_index(m, y))) {
                df = 2.0 * qd * fb + (1.0 - 2.0 * qd) * load(c, o, cell_index(m, y));
            }
        } else {
            df = fb / (2.0 * qd) + (2.0 * qd - 1.0) / (2.0 * qd) * load(c, i, q);
            fac = 1.0 / (2.0 * qd);
        }
    }
    const int *ci = m->lat.c[i];
    return df + 6.0 * m->lat.w[i] * fac * (ci[0] * uw[0] + ci[1] * uw[1] + ci[2] * uw[2]);
}

/* The wall model of the surfaces of cell q that have a wall function: their slip (zero when
 * none) and the extra force per mass (added to acc). */
static void surface_model(const Ctx *c, size_t q, double out[3], double acc[3]) {
    const FlModel *m = c->m;
    out[0] = out[1] = out[2] = 0.0;
    const uint32_t mask = m->mask[q];
    if (!mask) {
        return;
    }
    double nrm[3] = {0.0, 0.0, 0.0}, uw[3] = {0.0, 0.0, 0.0};
    int any = 0;
    uint32_t k = m->lbase[q];
    for (int i = 0; i < m->q; ++i) {
        if (!((mask >> i) & 1u)) {
            continue;
        }
        const int sl = m->lslot[k];
        if (m->slot[sl].wall_function) {
            for (int a = 0; a < 3; ++a) {
                nrm[a] += m->lat.c[i][a];
            }
            if (!any) {
                const double rf = ramp_factor(c->t, m->slot[sl].ramp);
                for (int a = 0; a < 3; ++a) {
                    uw[a] = rf * m->slot[sl].v[a];
                }
            }
            any = 1;
        }
        ++k;
    }
    const double len = sqrt(nrm[0] * nrm[0] + nrm[1] * nrm[1] + nrm[2] * nrm[2]);
    if (!any || !(len > 0.0)) {
        return;
    }
    for (int a = 0; a < 3; ++a) {
        nrm[a] /= len;
    }
    double u[3];
    mac_u(c, q, u);
    wall_model(u, uw, nrm, nu_of(m, q), out, acc);
}

/* The wall model of the faces of the box next to cell x that are wall-function walls: their
 * slip (fslip[f]) and the extra force per mass (added to acc). */
static void face_model(const Ctx *c, size_t q, const long x[3], double fslip[6][3], double acc[3]) {
    const FlModel *m = c->m;
    for (int f = 0; f < 6; ++f) {
        fslip[f][0] = fslip[f][1] = fslip[f][2] = 0.0;
        const int a = f / 2;
        const long edge = (f & 1) ? (long)m->n[a] - 1 : 0;
        if (!m->face[f].wall_function || x[a] != edge || ((m->periodic >> a) & 1u)) {
            continue;
        }
        const double rf = ramp_factor(c->t, m->face[f].ramp);
        double uw[3], nrm[3] = {0.0, 0.0, 0.0}, u[3];
        for (int b = 0; b < 3; ++b) {
            uw[b] = rf * m->face[f].v[b];
        }
        nrm[a] = (f & 1) ? -1.0 : 1.0;
        mac_u(c, q, u);
        wall_model(u, uw, nrm, nu_of(m, q), fslip[f], acc);
    }
}

static double profile(const FlModel *m, const long x[3], int f) {
    if (m->face[f].profile != FL_PROFILE_PARABOLIC) {
        return 1.0;
    }
    double p = 1.0;
    for (int b = 0; b < 3; ++b) {
        if (b != f / 2 && m->n[b] > 1 && !(m->periodic & (1u << b))) {
            const double s = ((double)x[b] + 0.5) / (double)m->n[b];
            p *= 4.0 * s * (1.0 - s);
        }
    }
    return p;
}

static double loadg(const Ctx *c, int k, int i, size_t q) {
    return c->gsrc[((size_t)k * FL_TQ + (size_t)i) * c->m->ncell + q];
}

/* What returns along direction i into cell q of field k from a boundary of condition t and
 * value v (theta, a value, or a flux per step); s: the cell a zero gradient copies from. */
static double field_bc(const Ctx *c, int k, int i, size_t q, FlTBc t, double v, size_t s) {
    const int o = c->m->lat.opp[i];
    switch (t) {
    case FL_TBC_VALUE:
    case FL_TBC_COUPLED:
        return -loadg(c, k, o, q) + 2.0 * wt(i) * v;
    case FL_TBC_FLUX:
        return loadg(c, k, o, q) + v;
    case FL_TBC_ZERO_GRADIENT:
        return s != (size_t)-1 ? loadg(c, k, i, s) : loadg(c, k, o, q);
    case FL_TBC_ZERO_FLUX:
    default:
        return loadg(c, k, o, q);
    }
}

/* The advection-diffusion distribution of field k arriving at fluid cell q (position x) along
 * D3Q7 direction i (0 .. 6). */
static double pull_g(const Ctx *c, size_t q, const long x[3], int k, int i) {
    const FlModel *m = c->m;
    if (i == 0) {
        return loadg(c, k, 0, q);
    }
    const int *ci = m->lat.c[i];
    if ((m->mask[q] >> i) & 1u) {
        const int lk = (int)(m->lbase[q] + bits_below(m->mask[q], i));
        const int sl = m->lslot[lk];
        FlTBc t = m->tslot[sl].type[k];
        double v = m->tslot[sl].value[k];
        if (t == FL_TBC_COUPLED) {
            long y[3];
            v = m->wall_theta && shift(m, x, ci, -1, y) ? m->wall_theta[cell_index(m, y)] : 0.0;
        }
        return field_bc(c, k, i, q, t, v, (size_t)-1);
    }
    long u[3];
    int lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0}, any = 0;
    for (int a = 0; a < 3; ++a) {
        u[a] = x[a] - ci[a];
        const long na = (long)m->n[a];
        if (u[a] < 0 || u[a] >= na) {
            if (m->periodic & (1u << a)) {
                u[a] = (u[a] + na) % na;
            } else {
                lo[a] = u[a] < 0;
                hi[a] = u[a] >= na;
                any = 1;
            }
        }
    }
    if (!any) {
        return loadg(c, k, i, cell_index(m, u));
    }
    int best = -1;
    for (int a = 0; a < 3; ++a) {
        const int f = lo[a] ? 2 * a : hi[a] ? 2 * a + 1 : -1;
        if (f >= 0 && (best < 0 || (int)m->face[f].type < (int)m->face[best].type)) {
            best = f;
        }
    }
    if (best < 0) {
        return loadg(c, k, m->lat.opp[i], q);
    }
    /* zero gradient copies from the cell one step back inside, if it is fluid */
    long s[3];
    for (int a = 0; a < 3; ++a) {
        s[a] = lo[a] || hi[a] ? x[a] : u[a];
    }
    const size_t sq = cell_index(m, s);
    return field_bc(c, k, i, q, m->tface[best].type[k], m->tface[best].value[k],
                    solid(m, sq) ? (size_t)-1 : sq);
}

/* The distribution arriving at fluid cell q (position x) along direction i. */
static double pull(const Ctx *c, size_t q, const long x[3], int i, const double sslip[3],
                   double fslip[6][3]) {
    const FlModel *m = c->m;
    const int *ci = m->lat.c[i];
    const int o = m->lat.opp[i];
    if ((m->mask[q] >> i) & 1u) {
        const int k = (int)(m->lbase[q] + bits_below(m->mask[q], i));
        double uw[3];
        link_wall_velocity(c, k, x, sslip, uw);
        return link_value(c, q, x, i, k, uw);
    }
    long u[3];
    int lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0}, any = 0;
    for (int a = 0; a < 3; ++a) {
        u[a] = x[a] - ci[a];
        const long na = (long)m->n[a];
        if (u[a] < 0) {
            if (m->periodic & (1u << a)) {
                u[a] += na;
            } else {
                lo[a] = 1;
                any = 1;
            }
        } else if (u[a] >= na) {
            if (m->periodic & (1u << a)) {
                u[a] -= na;
            } else {
                hi[a] = 1;
                any = 1;
            }
        }
    }
    if (!any) {
        return load(c, i, cell_index(m, u));
    }
    int best = -1;
    for (int a = 0; a < 3; ++a) {
        const int f = lo[a] ? 2 * a : hi[a] ? 2 * a + 1 : -1;
        if (f >= 0 && (best < 0 || (int)m->face[f].type < (int)m->face[best].type)) {
            best = f;
        }
    }
    if (best < 0) {
        return load(c, o, q);
    }
    const double w = m->lat.w[i];
    switch (m->face[best].type) {
    case FL_FACE_WALL: {
        const double rf = ramp_factor(c->t, m->face[best].ramp);
        double uw[3];
        for (int a = 0; a < 3; ++a) {
            uw[a] = rf * m->face[best].v[a];
        }
        for (int a = 0; a < 3; ++a) {
            uw[a] += fslip[best][a];
        }
        return load(c, o, q) + 6.0 * w * (ci[0] * uw[0] + ci[1] * uw[1] + ci[2] * uw[2]);
    }
    case FL_FACE_VELOCITY: {
        const double s = ramp_factor(c->t, m->face[best].ramp) * profile(m, x, best);
        const double *v = m->face[best].v;
        return load(c, o, q) + 6.0 * w * s * (ci[0] * v[0] + ci[1] * v[1] + ci[2] * v[2]);
    }
    case FL_FACE_PRESSURE:
    case FL_FACE_OUTFLOW:
    case FL_FACE_SYMMETRY:
    default: {
        long s[3];
        int j = i;
        for (int a = 0; a < 3; ++a) {
            const int crossed = lo[a] || hi[a];
            s[a] = crossed ? x[a] : u[a];
            if (crossed && m->face[best].type == FL_FACE_SYMMETRY) {
                j = m->lat.refl[a][j];
            }
        }
        const size_t sq = cell_index(m, s);
        if (solid(m, sq)) {
            return load(c, o, q);
        }
        /* a pressure face takes the zero-gradient populations too; its cells' density is set
         * after the pull (pressure_reset) */
        return load(c, j, sq);
    }
    }
}

/* The density a pressure face holds at a cell of the box's layer next to it, or 0. */
static double pressure_target(const FlModel *m, const long x[3]) {
    for (int a = 0; a < 3; ++a) {
        if ((m->periodic >> a) & 1u) {
            continue;
        }
        if (x[a] == 0 && m->face[2 * a].type == FL_FACE_PRESSURE) {
            return m->face[2 * a].rho;
        }
        if (x[a] == (long)m->n[a] - 1 && m->face[2 * a + 1].type == FL_FACE_PRESSURE) {
            return m->face[2 * a + 1].rho;
        }
    }
    return 0.0;
}

/* Velocity of the step before at x + d (own value outside the box). */
static void neighbour_u(const Ctx *c, const long x[3], int axis, int sign, const double own[3],
                        double out[3]) {
    int d[3] = {0, 0, 0};
    d[axis] = 1;
    long y[3];
    if (!shift(c->m, x, d, sign, y)) {
        memcpy(out, own, 3 * sizeof(double));
        return;
    }
    mac_u(c, cell_index(c->m, y), out);
}

/* WALE eddy viscosity (lattice units) from the velocity gradient of the step before. */
static double wale_nut(const Ctx *c, size_t q, const long x[3]) {
    double own[3], g[3][3];
    mac_u(c, q, own);
    for (int b = 0; b < 3; ++b) {
        double up[3], dn[3];
        neighbour_u(c, x, b, 1, own, up);
        neighbour_u(c, x, b, -1, own, dn);
        for (int a = 0; a < 3; ++a) {
            g[a][b] = 0.5 * (up[a] - dn[a]); /* du_a / dx_b */
        }
    }
    double g2[3][3], ss = 0.0, sdsd = 0.0;
    for (int a = 0; a < 3; ++a) {
        for (int b = 0; b < 3; ++b) {
            g2[a][b] = g[a][0] * g[0][b] + g[a][1] * g[1][b] + g[a][2] * g[2][b];
        }
    }
    const double tr = (g2[0][0] + g2[1][1] + g2[2][2]) / 3.0;
    for (int a = 0; a < 3; ++a) {
        for (int b = 0; b < 3; ++b) {
            const double s = 0.5 * (g[a][b] + g[b][a]);
            const double sd = 0.5 * (g2[a][b] + g2[b][a]) - (a == b ? tr : 0.0);
            ss += s * s;
            sdsd += sd * sd;
        }
    }
    const double rs = sqrt(sdsd);
    const double den = ss * ss * sqrt(ss) + rs * sqrt(rs);
    if (!(den > 1e-300)) {
        return 0.0;
    }
    const double cw = c->m->c_les;
    return cw * cw * sdsd * rs / den;
}

/* The offset of direction i's upstream cell away from walls and faces. */
static long goff(const FlLatticeDef *L, const long stride[3], int i) {
    return L->c[i][0] * stride[0] + L->c[i][1] * stride[1] + L->c[i][2] * stride[2];
}

static void collide_cell(const Ctx *c, size_t q) {
    const FlModel *m = c->m;
    const size_t n = m->ncell;
    const FlLatticeDef *L = &m->lat;
    if (solid(m, q)) {
        for (int i = 0; i < m->q; ++i) {
            c->dst[(size_t)i * n + q] = 0.0;
        }
        for (size_t i = 0; i < (size_t)m->nd * FL_TQ; ++i) {
            c->gdst[i * n + q] = 0.0;
        }
        for (int a = 0; a < FL_NMAC(m); ++a) {
            c->macc[(size_t)a * n + q] = 0.0;
        }
        return;
    }
    const long x[3] = {(long)(q % m->n[0]), (long)((q / m->n[0]) % m->n[1]),
                       (long)(q / ((size_t)m->n[0] * m->n[1]))};
    double sslip[3], fslip[6][3], wacc[3] = {0.0, 0.0, 0.0};
    surface_model(c, q, sslip, wacc);
    face_model(c, q, x, fslip, wacc);
    /* away from walls and faces every upstream cell is at a fixed offset */
    int interior = m->mask[q] == 0u;
    long stride[3];
    for (int a = 0; a < 3; ++a) {
        stride[a] = a == 0 ? 1 : a == 1 ? (long)m->n[0] : (long)m->n[0] * (long)m->n[1];
        if (m->n[a] == 1) {
            interior &= (m->periodic >> a) & 1u ? 1 : 0;
            stride[a] = 0;
        } else {
            interior &= x[a] >= 1 && x[a] <= (long)m->n[a] - 2;
        }
    }
    double f[FL_QMAX];
    double rho = 1.0, j[3] = {0.0, 0.0, 0.0};
    for (int i = 0; i < m->q; ++i) {
        if (interior) {
            const long off =
                L->c[i][0] * stride[0] + L->c[i][1] * stride[1] + L->c[i][2] * stride[2];
            f[i] = load(c, i, (size_t)((long)q - off));
        } else {
            f[i] = pull(c, q, x, i, sslip, fslip);
        }
        rho += f[i];
        for (int a = 0; a < 3; ++a) {
            j[a] += L->c[i][a] * f[i];
        }
    }
    /* pressure outlets: the zero-gradient populations moved, every direction alike, to the
     * face's density at the cell's velocity. Anti-bounce-back of the unknown populations alone,
     * used before, reflected the vortices' non-equilibrium back in and blew up BGK and the
     * regularised collision near tau 1/2; a correction of the unknown populations alone gives
     * the regularised collision a one-sided stress it spreads over the cell */
    if (!interior) {
        const double pt = pressure_target(m, x);
        if (pt > 0.0) {
            const double ub[3] = {j[0] / rho, j[1] / rho, j[2] / rho};
            const double uu = ub[0] * ub[0] + ub[1] * ub[1] + ub[2] * ub[2];
            const double dr = pt - rho;
            for (int i = 0; i < m->q; ++i) {
                const int *ci = L->c[i];
                const double cu = ci[0] * ub[0] + ci[1] * ub[1] + ci[2] * ub[2];
                f[i] += L->w[i] * dr * (1.0 + 3.0 * cu + 4.5 * cu * cu - 1.5 * uu);
            }
            for (int a = 0; a < 3; ++a) {
                j[a] = ub[a] * pt;
            }
            rho = pt;
        }
    }
    /* temperature first: its buoyancy -beta theta g drives the flow (Boussinesq) */
    double gT[FL_TQ] = {0.0}, theta = 0.0;
    if (m->field0) {
        for (int i = 0; i < FL_TQ; ++i) {
            gT[i] = interior ? loadg(c, 0, i, (size_t)((long)q - goff(L, stride, i)))
                             : pull_g(c, q, x, 0, i);
            theta += gT[i];
        }
    }
    const int mat = (int)((m->info[q] >> 8) & 0xFFu);
    double F[3], u[3];
    for (int a = 0; a < 3; ++a) {
        const double b = m->grav ? -m->beta[mat] * theta * m->grav[(size_t)a * n + q] : 0.0;
        F[a] = rho * (m->force[a] + wacc[a]) + b + (m->fext ? m->fext[(size_t)a * n + q] : 0.0);
        u[a] = (j[a] + 0.5 * F[a]) / rho;
    }
    double feq[FL_QMAX], fneq[FL_QMAX];
    double P[6] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0}; /* xx yy zz xy xz yz */
    for (int i = 0; i < m->q; ++i) {
        feq[i] = fl_feq(L, i, rho, u);
        fneq[i] = f[i] - feq[i];
        const int *ci = L->c[i];
        P[0] += ci[0] * ci[0] * fneq[i];
        P[1] += ci[1] * ci[1] * fneq[i];
        P[2] += ci[2] * ci[2] * fneq[i];
        P[3] += ci[0] * ci[1] * fneq[i];
        P[4] += ci[0] * ci[2] * fneq[i];
        P[5] += ci[1] * ci[2] * fneq[i];
    }
    P[0] += u[0] * F[0];
    P[1] += u[1] * F[1];
    P[2] += u[2] * F[2];
    P[3] += 0.5 * (u[0] * F[1] + u[1] * F[0]);
    P[4] += 0.5 * (u[0] * F[2] + u[2] * F[0]);
    P[5] += 0.5 * (u[1] * F[2] + u[2] * F[1]);
    const double pp =
        P[0] * P[0] + P[1] * P[1] + P[2] * P[2] + 2.0 * (P[3] * P[3] + P[4] * P[4] + P[5] * P[5]);
    double omega = m->omega[(m->info[q] >> 8) & 0xFFu];
    if (m->sponge) {
        omega = 1.0 / (1.0 / omega + m->sponge[q]); /* an open face's absorbing layer */
    }
    const double tau0 = 1.0 / omega;
    if (m->turbulence == FL_LES_SMAGORINSKY) {
        const double cs = m->c_les;
        const double tau =
            0.5 * (tau0 + sqrt(tau0 * tau0 + 18.0 * sqrt(2.0) * cs * cs * sqrt(pp) / rho));
        omega = 1.0 / tau;
    } else if (m->turbulence == FL_LES_WALE) {
        omega = 1.0 / (tau0 + 3.0 * wale_nut(c, q, x));
    }
    /* the odd (antisymmetric) part relaxes at the rate the magic parameter gives (TRT, and the
     * regularised collision, whose walls are then half way as TRT's) */
    const double om_m =
        m->collision != FL_BGK ? 1.0 / (m->magic / (1.0 / omega - 0.5) + 0.5) : omega;
    const double uF = u[0] * F[0] + u[1] * F[1] + u[2] * F[2];
    for (int i = 0; i < m->q; ++i) {
        const int *ci = L->c[i];
        const double cu = ci[0] * u[0] + ci[1] * u[1] + ci[2] * u[2];
        const double cF = ci[0] * F[0] + ci[1] * F[1] + ci[2] * F[2];
        const double Fi = L->w[i] * ((1.0 - 0.5 * omega) * (9.0 * cu * cF - 3.0 * uF) +
                                     (1.0 - 0.5 * om_m) * 3.0 * cF);
        double post;
        if (m->collision == FL_REGULARIZED) {
            const double reg =
                4.5 * L->w[i] *
                ((ci[0] * ci[0] - FL_CS2) * P[0] + (ci[1] * ci[1] - FL_CS2) * P[1] +
                 (ci[2] * ci[2] - FL_CS2) * P[2] +
                 2.0 * (ci[0] * ci[1] * P[3] + ci[0] * ci[2] * P[4] + ci[1] * ci[2] * P[5]));
            const double fm = 0.5 * (fneq[i] - fneq[L->opp[i]]);
            post = feq[i] + (1.0 - omega) * reg + (1.0 - om_m) * fm + Fi;
        } else if (m->collision == FL_TRT) {
            const int o = L->opp[i];
            const double fp = 0.5 * (fneq[i] + fneq[o]), fm = 0.5 * (fneq[i] - fneq[o]);
            post = f[i] - omega * fp - om_m * fm + Fi;
        } else {
            post = f[i] - omega * fneq[i] + Fi;
        }
        c->dst[(size_t)i * n + q] = post;
    }
    /* viscous dissipation 2 rho nu S:S with S = -3 Pi / (2 rho tau) */
    const double tau = 1.0 / omega;
    const double k = 3.0 / (2.0 * rho * tau);
    const double diss = 2.0 * rho * ((tau - 0.5) * FL_CS2) * k * k * pp;
    c->macc[q] = rho - 1.0;
    for (int a = 0; a < 3; ++a) {
        c->macc[(size_t)(1 + a) * n + q] = u[a];
    }
    c->macc[4 * n + q] = diss;
    /* heat and scalars on D3Q7, with the eddy diffusivity nu_t / Pr_t of the turbulence model */
    const double nut = (1.0 / omega - tau0) * FL_CS2;
    for (int kf = 0; kf < m->nd; ++kf) {
        double g[FL_TQ], v = 0.0;
        for (int i = 0; i < FL_TQ; ++i) {
            g[i] = kf == 0 && m->field0 ? gT[i]
                   : interior           ? loadg(c, kf, i, (size_t)((long)q - goff(L, stride, i)))
                                        : pull_g(c, q, x, kf, i);
            v += g[i];
        }
        const double og = 1.0 / (1.0 / m->omega_g[kf][mat] + m->turb_g[kf] * nut);
        const double src = m->gsrc ? m->gsrc[(size_t)kf * n + q] : 0.0;
        for (int i = 0; i < FL_TQ; ++i) {
            c->gdst[((size_t)kf * FL_TQ + (size_t)i) * n + q] =
                g[i] - og * (g[i] - geq(L, i, v, u)) + wt(i) * src;
        }
        c->macc[(size_t)(FL_MAC + kf) * n + q] = v + src;
    }
}

static void run_part(void *ctx, int part, int parts) {
    const Ctx *c = (const Ctx *)ctx;
    const size_t n = c->m->ncell;
    const size_t q0 = n * (size_t)part / (size_t)parts, q1 = n * ((size_t)part + 1) / (size_t)parts;
    for (size_t q = q0; q < q1; ++q) {
        collide_cell(c, q);
    }
}

void fl_cpu_step(const FlModel *m, FlState *st, long step, void *pool) {
    Ctx c;
    c.m = m;
    c.src = st->f[st->cur];
    c.dst = st->f[1 - st->cur];
    c.gsrc = st->g[st->cur];
    c.gdst = st->g[1 - st->cur];
    c.macp = st->mac[st->cur];
    c.macc = st->mac[1 - st->cur];
    c.t = (double)step;
    hem_pool_run((HemPool *)pool, run_part, &c);
    st->cur = 1 - st->cur;
}

void fl_cpu_force(const FlModel *m, const FlState *st, int k, long step, double out[3]) {
    Ctx c;
    c.m = m;
    c.src = st->f[1 - st->cur]; /* the input of the step just taken */
    c.dst = NULL;
    c.gsrc = st->g[1 - st->cur];
    c.gdst = NULL;
    c.macp = st->mac[1 - st->cur];
    c.macc = NULL;
    c.t = (double)step;
    out[0] = out[1] = out[2] = 0.0;
    if (k < 0 || k >= m->nforce) {
        return;
    }
    for (int e = 0; e < m->force_count[k]; ++e) {
        const int lk = m->force_link[m->force_first[k] + e];
        const size_t q = m->lcell[lk];
        const int i = m->ldir[lk], o = m->lat.opp[i];
        const long x[3] = {(long)(q % m->n[0]), (long)((q / m->n[0]) % m->n[1]),
                           (long)(q / ((size_t)m->n[0] * m->n[1]))};
        double sslip[3], uw[3], wacc[3] = {0.0, 0.0, 0.0};
        surface_model(&c, q, sslip, wacc);
        link_wall_velocity(&c, lk, x, sslip, uw);
        const double f_out = load(&c, o, q) + m->lat.w[o];
        const double f_in = link_value(&c, q, x, i, lk, uw) + m->lat.w[i];
        for (int a = 0; a < 3; ++a) {
            out[a] += m->lat.c[o][a] * (f_out + f_in) - uw[a] * (f_out - f_in);
        }
    }
}

void fl_cpu_wall_heat(const FlModel *m, const FlState *st, long step, double *acc) {
    if (!m->field0 || m->nwall == 0) {
        return;
    }
    Ctx c;
    memset(&c, 0, sizeof c);
    c.m = m;
    c.src = st->f[1 - st->cur];
    c.gsrc = st->g[1 - st->cur];
    c.macp = st->mac[1 - st->cur];
    c.t = (double)step;
    const double dv = m->units.dx * m->units.dx * m->units.dx;
    for (int w = 0; w < m->nwall; ++w) {
        const size_t s = m->wall_cell[w];
        const long sx[3] = {(long)(s % m->n[0]), (long)((s / m->n[0]) % m->n[1]),
                            (long)(s / ((size_t)m->n[0] * m->n[1]))};
        double e = 0.0;
        for (int j = 1; j <= 6; ++j) {
            long x[3];
            if (!shift(m, sx, m->lat.c[j], 1, x)) {
                continue;
            }
            const size_t q = cell_index(m, x);
            if (solid(m, q)) {
                continue;
            }
            /* the fluid cell's link along j comes from this solid cell: what went out towards
             * it, less what came back */
            const int mat = (int)((m->info[q] >> 8) & 0xFFu);
            const double out = loadg(&c, 0, m->lat.opp[j], q);
            const double back = pull_g(&c, q, x, 0, j);
            e += (out - back) * m->rhocp[mat] * dv;
        }
        acc[w] += e;
    }
}

void fl_probe_values(const FlModel *m, const double *mac, int k, double out[4]) {
    const size_t n = m->ncell;
    for (int v = 0; v < 4; ++v) {
        double s = 0.0;
        for (int c = 0; c < 8; ++c) {
            s += m->probe_w[k][c] * mac[(size_t)v * n + m->probe_cell[k][c]];
        }
        out[v] = s;
    }
}
