/*
 * Weakly compressible smoothed particle hydrodynamics (SPH) of the particle module, the CPU
 * reference (particles.h, docs/physics/particles.md): Wendland C2 kernel, Tait equation of
 * state, continuity or summation density, Monaghan's artificial viscosity, density diffusion
 * (delta-SPH with its hydrostatic part taken out) and fixed boundary particles whose density
 * follows the liquid around them.
 *
 * Neighbours come from the cell ranges of the last sort: the 27 bins around a particle's bin
 * (periodic axes wrap), each bin's particles in the sorted order. Every particle sums its own
 * neighbours in that order, in binary32, as shaders/particles.wgsl does, so the sums do not
 * depend on threads and the GPU follows the CPU to rounding.
 */
#include "particles/particles.h"

#include <math.h>
#include <string.h>

float pt_sph_pressure(float rho, float rho0, float b) {
    const float r = rho / rho0;
    const float r2 = r * r;
    const float r4 = r2 * r2;
    return b * (r4 * r2 * r - 1.0f);
}

float pt_sph_kernel(const PtStep *st, float r2, float *F) {
    const float q = sqrtf(r2) / st->sh;
    const float t = 1.0f - 0.5f * q;
    const float t3 = t * t * t;
    *F = -5.0f * st->norm * t3 / (st->sh * st->sh);
    return st->norm * t3 * t * (2.0f * q + 1.0f);
}

static int is_sph(uint32_t m) {
    return m == PT_SPH || m == PT_SPH_BOUNDARY;
}

/* The bin of position x (as the sort's key). */
static void bin_of(const PtStep *st, const float x[3], int c[3]) {
    for (int a = 0; a < 3; ++a) {
        const float s = floorf(x[a] / st->h[a]);
        const int i = s > 0.0f ? (int)s : 0;
        c[a] = i < (int)st->n[a] ? i : (int)st->n[a] - 1;
    }
}

/* Neighbour bin of c along axis a shifted by d: its index, or -1 outside a closed face. */
static int shift(const PtStep *st, const int c[3], int a, int d) {
    int k = c[a] + d;
    const int n = (int)st->n[a];
    if (k < 0 || k >= n) {
        if (st->wall[2 * a] != PT_WALL_PERIODIC) {
            return -1;
        }
        k = k < 0 ? k + n : k - n;
    }
    return k;
}

/* x_i - x_j with the nearest periodic image; y is 0 in two dimensions. */
static void separation(const PtStep *st, const float xi[3], const float xj[3], float r[3]) {
    for (int a = 0; a < 3; ++a) {
        float d = xi[a] - xj[a];
        if (st->wall[2 * a] == PT_WALL_PERIODIC) {
            const float half = 0.5f * st->L[a];
            d = d > half ? d - st->L[a] : (d < -half ? d + st->L[a] : d);
        }
        r[a] = d;
    }
    if (st->dims == 2u) {
        r[1] = 0.0f;
    }
}

static void load(const PtStore *s, long i, float x[3], float v[3]) {
    const size_t cap = (size_t)s->cap;
    for (int a = 0; a < 3; ++a) {
        x[a] = s->x[(size_t)a * cap + (size_t)i];
        v[a] = s->v[(size_t)a * cap + (size_t)i];
    }
}

/* Visit the neighbour candidates of the particle at x: calls f for every j of the 27 bins
 * (order: z, then y, then x shift, each -1, 0, 1; within a bin the sorted order). */
typedef void (*Visit)(void *ctx, uint32_t j);

static void each_neighbour(const PtStep *st, const PtWork *w, const float x[3], Visit f,
                           void *ctx) {
    int c[3];
    bin_of(st, x, c);
    for (int dz = -1; dz <= 1; ++dz) {
        const int kz = shift(st, c, 2, dz);
        for (int dy = -1; dy <= 1 && kz >= 0; ++dy) {
            const int ky = shift(st, c, 1, dy);
            for (int dx = -1; dx <= 1 && ky >= 0; ++dx) {
                const int kx = shift(st, c, 0, dx);
                if (kx < 0) {
                    continue;
                }
                const size_t b = (size_t)kx + st->n[0] * ((size_t)ky + st->n[1] * (size_t)kz);
                for (uint32_t j = w->cell_start[b]; j < w->cell_start[b + 1]; ++j) {
                    f(ctx, j);
                }
            }
        }
    }
}

typedef struct Ctx {
    const PtStore *s;
    const PtStep *st;
    long i;
    uint32_t mi; /* method of i */
    uint32_t spi;
    float xi[3], vi[3], rhoi, pi, gi[3];
    int phase;    /* 0: the density rate, 1: the acceleration */
    float sum;    /* summation density */
    float drho;   /* density rate */
    float acc[3]; /* acceleration */
} Ctx;

static void density_visit(void *p, uint32_t j) {
    Ctx *c = (Ctx *)p;
    const PtStore *s = c->s;
    const uint32_t spj = s->sp[j];
    if ((long)j == c->i || !is_sph(c->st->method[spj])) {
        return;
    }
    float xj[3], vj[3], r[3];
    load(s, (long)j, xj, vj);
    separation(c->st, c->xi, xj, r);
    const float r2 = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
    const float h2 = 4.0f * c->st->sh * c->st->sh;
    if (r2 >= h2) {
        return;
    }
    float F;
    c->sum = c->sum + c->st->kmass[spj] * pt_sph_kernel(c->st, r2, &F);
}

static void rates_visit(void *p, uint32_t j) {
    Ctx *c = (Ctx *)p;
    const PtStore *s = c->s;
    const PtStep *st = c->st;
    const uint32_t spj = s->sp[j];
    const uint32_t mj = st->method[spj];
    if ((long)j == c->i || !is_sph(mj)) {
        return;
    }
    float xj[3], vj[3], r[3];
    load(s, (long)j, xj, vj);
    separation(st, c->xi, xj, r);
    const float r2 = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
    if (r2 >= 4.0f * st->sh * st->sh || r2 <= 0.0f) {
        return;
    }
    float F;
    (void)pt_sph_kernel(st, r2, &F);
    const float m = st->kmass[spj];
    const float rhoj = s->rho[j], pj = s->p[j];
    float vij[3];
    for (int a = 0; a < 3; ++a) {
        vij[a] = c->vi[a] - vj[a];
    }
    const float vr = vij[0] * r[0] + vij[1] * r[1] + vij[2] * r[2];
    const float eta2 = 0.01f * st->sh * st->sh;
    if (c->phase == 0) {
        /* continuity: m_j v_ij . grad W */
        c->drho = c->drho + m * F * vr;
    }
    if (c->phase == 0 && st->delta > 0.0f && c->mi == PT_SPH && mj == PT_SPH) {
        /* density diffusion: delta h c0 V_j 2 (rho_j - rho_i - rho_H) (x_j - x_i) . grad W /
         * (r^2 + eta^2), rho_H the hydrostatic difference -rho0 g . r / c0^2 */
        const float gr = c->gi[0] * r[0] + c->gi[1] * r[1] + c->gi[2] * r[2];
        const float rh = -st->rho0[c->spi] * gr / (st->c0 * st->c0);
        const float psi = 2.0f * ((rhoj - c->rhoi) - rh);
        c->drho =
            c->drho + st->delta * st->sh * st->c0 * (m / rhoj) * psi * (-F * r2) / (r2 + eta2);
    }
    if (c->phase == 0 || c->mi != PT_SPH) {
        return;
    }
    float term = c->pi / (c->rhoi * c->rhoi) + pj / (rhoj * rhoj);
    if (vr < 0.0f && st->alpha > 0.0f) {
        const float mu = st->sh * vr / (r2 + eta2);
        term = term - st->alpha * st->c0 * mu / (0.5f * (c->rhoi + rhoj));
    }
    const float k = -m * term * F;
    for (int a = 0; a < 3; ++a) {
        c->acc[a] = c->acc[a] + k * r[a];
    }
}

static void gravity_of(const PtStep *st, const float x[3], float g[3]) {
    if (st->gravity) {
        pt_sample(st->gravity, st->n, st->h, x, g);
    } else {
        g[0] = st->g[0];
        g[1] = st->g[1];
        g[2] = st->g[2];
    }
}

void pt_cpu_sph(PtStore *s, const PtStep *st, PtWork *w) {
    const size_t cap = (size_t)s->cap;
    const long n = s->n;
    /* 1. the density: the kernel sum, or the continuity rate from the velocities at the start
     *    of the sub-step (with the density diffusion) */
    for (long i = 0; i < n; ++i) {
        const uint32_t sp = s->sp[i];
        if (!is_sph(st->method[sp])) {
            w->drho[i] = 0.0f;
            continue;
        }
        Ctx c;
        memset(&c, 0, sizeof c);
        c.s = s;
        c.st = st;
        c.i = i;
        c.spi = sp;
        c.mi = st->method[sp];
        load(s, i, c.xi, c.vi);
        if (st->summation) {
            float F;
            c.sum = st->kmass[sp] * pt_sph_kernel(st, 0.0f, &F);
            each_neighbour(st, w, c.xi, density_visit, &c);
            w->drho[i] = c.sum;
        } else {
            c.rhoi = s->rho[i];
            gravity_of(st, c.xi, c.gi);
            each_neighbour(st, w, c.xi, rates_visit, &c);
            w->drho[i] = c.drho;
        }
    }
    /* 2. the new densities and pressures (walls never below rest): updating the density
     *    before the velocity makes the pair a symplectic Euler step of the acoustics */
    for (long i = 0; i < n; ++i) {
        const uint32_t sp = s->sp[i];
        if (!is_sph(st->method[sp])) {
            continue;
        }
        float r = st->summation ? w->drho[i] : s->rho[i] + st->dt * w->drho[i];
        if (st->method[sp] == PT_SPH_BOUNDARY && r < st->rho0[sp]) {
            r = st->rho0[sp];
        }
        s->rho[i] = r;
        s->p[i] = pt_sph_pressure(r, st->rho0[sp], st->bcoef[sp]);
    }
    /* 3. the acceleration of the liquid from the new pressures */
    for (long i = 0; i < n; ++i) {
        const uint32_t sp = s->sp[i];
        Ctx c;
        memset(&c, 0, sizeof c);
        c.mi = st->method[sp];
        c.phase = 1;
        if (c.mi == PT_SPH) {
            c.s = s;
            c.st = st;
            c.i = i;
            c.spi = sp;
            load(s, i, c.xi, c.vi);
            c.rhoi = s->rho[i];
            c.pi = s->p[i];
            each_neighbour(st, w, c.xi, rates_visit, &c);
        }
        for (int a = 0; a < 3; ++a) {
            w->acc[(size_t)a * cap + (size_t)i] = c.acc[a];
        }
    }
}
