/*
 * The CPU reference of the particle step (particles.h): store, random numbers, injection,
 * push (tracers, ballistic points and droplets with drag), radix sort, cell ranges, gather,
 * deposits and the drag on the carrier. Arithmetic is binary32 in the order
 * shaders/particles.wgsl uses, so the GPU follows it to rounding and the sort to the bit.
 */
#include "particles/particles.h"

#include "numerics/philox.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ store */

int pt_store_init(PtStore *s, long cap) {
    return pt_store_init_aux(s, cap, 0, 0);
}

int pt_store_init_aux(PtStore *s, long cap, int naux, int sph) {
    memset(s, 0, sizeof *s);
    const size_t c = cap > 0 ? (size_t)cap : 1u;
    s->x = (float *)calloc(3 * c, sizeof(float));
    s->v = (float *)calloc(3 * c, sizeof(float));
    s->sp = (uint32_t *)calloc(c, sizeof(uint32_t));
    s->id = (uint32_t *)calloc(c, sizeof(uint32_t));
    s->naux = naux > 0 ? naux : 0;
    s->aux = s->naux ? (float *)calloc((size_t)s->naux * c, sizeof(float)) : NULL;
    if (!s->x || !s->v || !s->sp || !s->id || (s->naux && !s->aux) ||
        (sph && s->naux < PT_SPH_AUX)) {
        pt_store_free(s);
        return -1;
    }
    if (sph) {
        /* density and pressure: the last side arrays */
        s->rho = s->aux + (size_t)(s->naux - PT_SPH_AUX) * c;
        s->p = s->rho + c;
    }
    s->cap = cap > 0 ? cap : 1;
    return 0;
}

int pt_work_init_dem(PtWork *w) {
    const size_t c = w->cap > 0 ? (size_t)w->cap : 1u, nc = w->ncell ? w->ncell : 1u;
    w->dps = (float *)calloc((size_t)PT_DEM_PS * c, sizeof(float));
    w->dtal = (float *)calloc((size_t)PT_DEM_TALLY * nc, sizeof(float));
    return w->dps && w->dtal && pt_store_init_dem(&w->tmp) == 0 ? 0 : -1;
}

int pt_store_init_dem(PtStore *s) {
    const size_t c = (size_t)s->cap;
    s->dem = (float *)calloc((size_t)PT_DEM_FLOATS * c, sizeof(float));
    s->cid = (uint32_t *)malloc((size_t)PT_DEM_SLOTS * c * sizeof(uint32_t));
    s->hist = (float *)calloc((size_t)PT_DEM_SLOTS * PT_DEM_HIST * c, sizeof(float));
    if (!s->dem || !s->cid || !s->hist) {
        return -1;
    }
    for (size_t i = 0; i < (size_t)PT_DEM_SLOTS * c; ++i) {
        s->cid[i] = PT_DEM_FREE;
    }
    return 0;
}

void pt_store_free(PtStore *s) {
    free(s->x);
    free(s->v);
    free(s->sp);
    free(s->id);
    free(s->dem);
    free(s->cid);
    free(s->hist);
    free(s->aux);
    memset(s, 0, sizeof *s);
}

int pt_work_init(PtWork *w, long cap, size_t ncell) {
    return pt_work_init_aux(w, cap, ncell, 0, 0);
}

int pt_work_init_aux(PtWork *w, long cap, size_t ncell, int naux, int sph) {
    memset(w, 0, sizeof *w);
    const size_t c = cap > 0 ? (size_t)cap : 1u;
    w->keys = (uint32_t *)calloc(c, sizeof(uint32_t));
    w->vals = (uint32_t *)calloc(c, sizeof(uint32_t));
    w->keys2 = (uint32_t *)calloc(c, sizeof(uint32_t));
    w->vals2 = (uint32_t *)calloc(c, sizeof(uint32_t));
    w->cell_start = (uint32_t *)calloc(ncell + 3, sizeof(uint32_t));
    w->imp = (float *)calloc(3 * c, sizeof(float));
    w->facc = (float *)calloc(3 * (ncell ? ncell : 1u), sizeof(float));
    w->jpub = (float *)calloc(3 * (ncell ? ncell : 1u), sizeof(float));
    if (naux >= PT_MPM_AUX) {
        w->q = (float *)calloc(9 * c, sizeof(float));
        w->grid = (float *)calloc(4 * (ncell ? ncell : 1u), sizeof(float));
    }
    if (sph) {
        w->acc = (float *)calloc(3 * c, sizeof(float));
        w->drho = (float *)calloc(c, sizeof(float));
    }
    if (!w->keys || !w->vals || !w->keys2 || !w->vals2 || !w->cell_start || !w->imp || !w->facc ||
        !w->jpub || (naux >= PT_MPM_AUX && (!w->q || !w->grid)) || (sph && (!w->acc || !w->drho)) ||
        pt_store_init_aux(&w->tmp, cap, naux, sph) != 0) {
        pt_work_free(w);
        return -1;
    }
    w->cap = cap;
    w->ncell = ncell;
    return 0;
}

void pt_work_free(PtWork *w) {
    free(w->keys);
    free(w->vals);
    free(w->keys2);
    free(w->vals2);
    free(w->cell_start);
    free(w->acc);
    free(w->drho);
    free(w->q);
    free(w->grid);
    free(w->imp);
    free(w->facc);
    free(w->jpub);
    free(w->dps);
    free(w->dtal);
    pt_store_free(&w->tmp);
    memset(w, 0, sizeof *w);
}

/* ------------------------------------------------------------------ random numbers */

void pt_rand4(uint64_t seed, uint32_t id, uint32_t purpose, uint32_t out[4]) {
    HemPhilox4 c = {{id, purpose, 0u, 0u}};
    const HemPhilox4 r = hem_philox4x32_10(c, (uint32_t)seed, (uint32_t)(seed >> 32));
    memcpy(out, r.v, sizeof r.v);
}

/* ------------------------------------------------------------------ injection */

long pt_cpu_inject(PtStore *s, const PtInject *inj, uint64_t seed) {
    long added = 0;
    for (uint32_t j = 0; j < inj->count; ++j) {
        const long slot = s->n + (long)j;
        if (slot >= s->cap) {
            break;
        }
        const uint32_t id = inj->first_id + j;
        uint32_t rp[4], rv[4];
        pt_rand4(seed, id, PT_RNG_POSITION, rp);
        pt_rand4(seed, id, PT_RNG_VELOCITY, rv);
        uint32_t site[3] = {0u, 0u, 0u};
        if (inj->lattice) {
            site[0] = j % inj->sites[0];
            site[1] = (j / inj->sites[0]) % inj->sites[1];
            site[2] = j / (inj->sites[0] * inj->sites[1]);
        }
        for (int a = 0; a < 3; ++a) {
            /* a lattice: the centres of its cells (a flat axis: on lo) */
            s->x[(size_t)a * (size_t)s->cap + (size_t)slot] =
                inj->lattice
                    ? inj->lo[a] +
                          (inj->ext[a] > 0.0f ? ((float)site[a] + 0.5f) * inj->spacing[a] : 0.0f)
                    : inj->lo[a] + inj->ext[a] * hem_u01(rp[a]);
            const float u = 2.0f * hem_u01(rv[a]) - 1.0f;
            s->v[(size_t)a * (size_t)s->cap + (size_t)slot] = inj->vel[a] + inj->spread[a] * u;
        }
        s->sp[slot] = inj->species;
        s->id[slot] = id;
        if (s->naux >= PT_MPM_AUX) {
            const size_t c = (size_t)s->cap;
            for (int k = 0; k < PT_MPM_AUX; ++k) {
                s->aux[(size_t)k * c + (size_t)slot] = 0.0f;
            }
            s->aux[(size_t)(PT_AUX_F + 0) * c + (size_t)slot] = 1.0f;
            s->aux[(size_t)(PT_AUX_F + 4) * c + (size_t)slot] = 1.0f;
            s->aux[(size_t)(PT_AUX_F + 8) * c + (size_t)slot] = 1.0f;
            s->aux[(size_t)PT_AUX_V0 * c + (size_t)slot] = inj->vol;
        }
        if (s->rho) {
            s->rho[slot] = inj->rho;
            s->p[slot] = 0.0f;
        }
        if (s->dem) {
            /* a grain: its radius from a third word, everything else at rest, no contacts */
            uint32_t rs[4];
            pt_rand4(seed, id, PT_RNG_SIZE, rs);
            const float u = 2.0f * hem_u01(rs[0]) - 1.0f;
            const size_t c = (size_t)s->cap, q = (size_t)slot;
            s->dem[q] = inj->radius * (1.0f + inj->size_spread * u);
            for (int k = 1; k < PT_DEM_FLOATS; ++k) {
                s->dem[(size_t)k * c + q] = 0.0f;
            }
            for (int k = 0; k < PT_DEM_SLOTS; ++k) {
                s->cid[(size_t)k * c + q] = PT_DEM_FREE;
            }
            for (int k = 0; k < PT_DEM_SLOTS * PT_DEM_HIST; ++k) {
                s->hist[(size_t)k * c + q] = 0.0f;
            }
        }
        ++added;
    }
    s->n += added;
    return added;
}

/* ------------------------------------------------------------------ fields */

void pt_sample(const float *f, const uint32_t n[3], const float h[3], const float x[3],
               float out[3]) {
    uint32_t i0[3], i1[3];
    float t[3];
    for (int k = 0; k < 3; ++k) {
        float s = x[k] / h[k] - 0.5f;
        const float top = (float)(n[k] - 1u);
        s = s < 0.0f ? 0.0f : (s > top ? top : s);
        i0[k] = (uint32_t)floorf(s);
        i1[k] = i0[k] + 1u < n[k] ? i0[k] + 1u : i0[k];
        t[k] = s - (float)i0[k];
    }
    const size_t nc = (size_t)n[0] * n[1] * n[2];
    for (int c = 0; c < 3; ++c) {
        float v = 0.0f;
        for (int e = 0; e < 8; ++e) {
            const uint32_t ii = (e & 1) ? i1[0] : i0[0], jj = (e & 2) ? i1[1] : i0[1];
            const uint32_t kk = (e & 4) ? i1[2] : i0[2];
            const float wx = (e & 1) ? t[0] : 1.0f - t[0];
            const float wy = (e & 2) ? t[1] : 1.0f - t[1];
            const float wz = (e & 4) ? t[2] : 1.0f - t[2];
            const float wt = wx * wy * wz;
            v = v + wt * f[(size_t)c * nc + ii + (size_t)n[0] * (jj + (size_t)n[1] * kk)];
        }
        out[c] = v;
    }
}

float pt_sample1(const float *f, const uint32_t n[3], const float h[3], const float x[3]) {
    uint32_t i0[3], i1[3];
    float t[3];
    for (int k = 0; k < 3; ++k) {
        float s = x[k] / h[k] - 0.5f;
        const float top = (float)(n[k] - 1u);
        s = s < 0.0f ? 0.0f : (s > top ? top : s);
        i0[k] = (uint32_t)floorf(s);
        i1[k] = i0[k] + 1u < n[k] ? i0[k] + 1u : i0[k];
        t[k] = s - (float)i0[k];
    }
    float v = 0.0f;
    for (int e = 0; e < 8; ++e) {
        const uint32_t ii = (e & 1) ? i1[0] : i0[0], jj = (e & 2) ? i1[1] : i0[1];
        const uint32_t kk = (e & 4) ? i1[2] : i0[2];
        const float wx = (e & 1) ? t[0] : 1.0f - t[0];
        const float wy = (e & 2) ? t[1] : 1.0f - t[1];
        const float wz = (e & 4) ? t[2] : 1.0f - t[2];
        const float wt = wx * wy * wz;
        v = v + wt * f[ii + (size_t)n[0] * (jj + (size_t)n[1] * kk)];
    }
    return v;
}

static void gravity_at(const PtStep *st, const float x[3], float g[3]) {
    if (st->gravity) {
        pt_sample(st->gravity, st->n, st->h, x, g);
    } else {
        g[0] = st->g[0];
        g[1] = st->g[1];
        g[2] = st->g[2];
    }
}

void pt_dem_gravity(const PtStep *st, uint32_t sp, const float x[3], float g[3]) {
    gravity_at(st, x, g);
    if (st->drag[sp] != PT_DRAG_NONE) {
        /* buoyancy: the carrier's weight displaced */
        const float rf = st->carrier_rho ? pt_sample1(st->carrier_rho, st->n, st->h, x) : st->rho_f;
        const float b = 1.0f - rf / st->rho_p[sp];
        for (int a = 0; a < 3; ++a) {
            g[a] = b * g[a];
        }
    }
}

/* ------------------------------------------------------------------ droplets */

float pt_drag_factor(uint32_t drag, float re) {
    if (drag == PT_DRAG_STOKES || !(re > 0.0f)) {
        return 1.0f;
    }
    if (re > 1000.0f) {
        return re * (0.44f / 24.0f); /* Newton's regime: Cd = 0.44 */
    }
    return 1.0f + 0.15f * powf(re, 0.687f);
}

/* The relaxation time tau of a droplet (from its Reynolds number against the carrier velocity
 * u at the start of the step) and its gravity less buoyancy gb. */
static float drop_prep(const PtStep *st, uint32_t sp, const float u[3], const float v[3], float rf,
                       const float g[3], float gb[3]) {
    float r2 = 0.0f;
    for (int a = 0; a < 3; ++a) {
        const float r = u[a] - v[a];
        r2 = r2 + r * r;
    }
    const float re = rf * sqrtf(r2) * st->diam[sp] / st->mu_f;
    const float b = 1.0f - rf / st->rho_p[sp];
    for (int a = 0; a < 3; ++a) {
        gb[a] = b * g[a];
    }
    return st->tau_s[sp] / pt_drag_factor(st->drag[sp], re);
}

/* 1 - e^-h, from its series below h = 0.1 (no cancellation) */
static float one_minus_exp(float h, float e) {
    if (h < 0.1f) {
        return h * (1.0f -
                    h * 0.5f *
                        (1.0f -
                         h * (1.0f / 3.0f) *
                             (1.0f - h * 0.25f * (1.0f - h * 0.2f * (1.0f - h * (1.0f / 6.0f))))));
    }
    return 1.0f - e;
}

/* (1 - e^-x) / x for x >= 0 */
static float phi1(float x) {
    if (x < 0.1f) {
        return 1.0f -
               x * 0.5f * (1.0f - x * (1.0f / 3.0f) * (1.0f - x * 0.25f * (1.0f - x * 0.2f)));
    }
    return (1.0f - expf(-x)) / x;
}

/* Over a step the carrier velocity u, its density, gravity and the relaxation time tau (from
 * the Reynolds number at the start) are held, and
 *
 *   dv/dt = (u + d(t) - v) / tau + (1 - rho_f / rho_p) g,   d(t) = a t + c (1 - e^-lambda t)
 *
 * is integrated exactly; d is the drift of the cell's fluid under the droplets' drag (two-way
 * coupling, pt_cpu_exchange; 0 for one-way). With K = u + c + tau (1 - rho_f / rho_p) g and
 * h = dt / tau,
 *
 *   v <- K + (v - K) e^-h + a (dt - tau (1 - e^-h)) - c Q,
 *   Q = (e^-(lambda dt) - e^-h) / (1 - lambda tau) = h e^-min(h, lambda dt) phi(|h - lambda dt|),
 *   x <- x + dt K + (v - K) tau (1 - e^-h) + dt/2 (the a and c terms of v at the end),
 *
 * with phi(D) = (1 - e^-D) / D. Unconditionally stable; without coupling it is exact for Stokes
 * drag in a uniform carrier whatever tau / dt. 1 - e^-h comes from its series below h = 0.1. */
static void relax(const PtStep *st, float tau, const float gb[3], float mass, const float u[3],
                  const float ad[3], const float cd[3], float lambda, float x[3], float v[3],
                  float imp[3]) {
    const float dt = st->dt;
    const float h = dt / tau;
    const float e = expf(-h);
    const float om = one_minus_exp(h, e);
    const float tom = tau * om;
    const float h1 = lambda * dt;
    const float mn = h < h1 ? h : h1;
    const float q = h * expf(-mn) * phi1(fabsf(h - h1));
    for (int a = 0; a < 3; ++a) {
        const float kv = u[a] + cd[a] + tau * gb[a];
        const float d0 = v[a] - kv;
        const float vx = ad[a] * (dt - tom) - cd[a] * q;
        const float vn = kv + d0 * e + vx;
        if (x) {
            x[a] = x[a] + dt * kv + d0 * tom + 0.5f * dt * vx;
        }
        imp[a] = mass * ((vn - v[a]) - gb[a] * dt);
        v[a] = vn;
    }
}

void pt_droplet_coupled(const PtStep *st, uint32_t sp, const float u[3], float rf, const float g[3],
                        const float ad[3], const float cd[3], float lambda, float x[3], float v[3],
                        float imp[3]) {
    float gb[3];
    const float tau = drop_prep(st, sp, u, v, rf, g, gb);
    relax(st, tau, gb, st->mass[sp], u, ad, cd, lambda, x, v, imp);
}

/* The relaxation time of a grain of radius r (its own diameter 2 r in the Stokes time and the
 * Reynolds number). */
static float grain_tau(const PtStep *st, uint32_t sp, float r, const float u[3], const float v[3],
                       float rf) {
    float r2 = 0.0f;
    for (int a = 0; a < 3; ++a) {
        const float q = u[a] - v[a];
        r2 = r2 + q * q;
    }
    const float d = 2.0f * r;
    const float re = rf * sqrtf(r2) * d / st->mu_f;
    const float taus = st->rho_p[sp] * d * d / (18.0f * st->mu_f);
    return taus / pt_drag_factor(st->drag[sp], re);
}

void pt_grain_drag(const PtStep *st, uint32_t sp, float r, const float u[3], float rf,
                   const float ad[3], const float cd[3], float lambda, float v[3], float imp[3]) {
    const float gb[3] = {0.0f, 0.0f, 0.0f};
    const float tau = grain_tau(st, sp, r, u, v, rf);
    relax(st, tau, gb, pt_dem_mass(st, sp, r), u, ad, cd, lambda, NULL, v, imp);
}

void pt_droplet_step(const PtStep *st, uint32_t sp, const float u[3], float rho_f, const float g[3],
                     float x[3], float v[3], float imp[3]) {
    const float z[3] = {0.0f, 0.0f, 0.0f};
    pt_droplet_coupled(st, sp, u, rho_f, g, z, z, 0.0f, x, v, imp);
}

double pt_relaxation_time(const PtSpecies *s, double mu) {
    return s->density * s->diameter * s->diameter / (18.0 * mu);
}

static double drag_factor_d(PtDrag drag, double re) {
    if (drag == PT_DRAG_STOKES || !(re > 0.0)) {
        return 1.0;
    }
    return re > 1000.0 ? re * (0.44 / 24.0) : 1.0 + 0.15 * pow(re, 0.687);
}

double pt_terminal_velocity(PtDrag drag, double rho_p, double d, double rho_f, double mu,
                            double g) {
    const double ts = rho_p * d * d / (18.0 * mu);
    const double a = ts * g * (1.0 - rho_f / rho_p); /* the Stokes settling velocity */
    const double s = fabs(a);
    if (!(s > 0.0) || !isfinite(s)) {
        return 0.0;
    }
    /* v f(Re(v)) rises monotonically from 0: bisect on [0, s] (f >= 1) */
    double lo = 0.0, hi = s;
    for (int it = 0; it < 200; ++it) {
        const double v = 0.5 * (lo + hi);
        if (v * drag_factor_d(drag, rho_f * v * d / mu) < s) {
            lo = v;
        } else {
            hi = v;
        }
    }
    const double v = 0.5 * (lo + hi);
    return a < 0.0 ? -v : v;
}

/* ------------------------------------------------------------------ push */

/* The walls on axis a: 0 kept, 1 removed. */
static int walls(const PtStep *st, int a, float *x, float *v) {
    const float L = st->L[a];
    if (*x < 0.0f) {
        const uint32_t w = st->wall[2 * a];
        if (w == PT_WALL_PERIODIC) {
            *x = *x + L;
        } else if (w == PT_WALL_REFLECT) {
            *x = -*x;
            *v = -*v;
        } else {
            return 1;
        }
    } else if (*x >= L) {
        const uint32_t w = st->wall[2 * a + 1];
        if (w == PT_WALL_PERIODIC) {
            *x = *x - L;
        } else if (w == PT_WALL_REFLECT) {
            *x = L + L - *x;
            *v = -*v;
        } else {
            return 1;
        }
    }
    /* a step longer than the region, or a reflection onto the far face: removed */
    return !(*x >= 0.0f) || !(*x <= L);
}

static uint32_t key_of(const PtStep *st, const float x[3]) {
    uint32_t c[3];
    for (int a = 0; a < 3; ++a) {
        const float s = floorf(x[a] / st->h[a]);
        const uint32_t i = s > 0.0f ? (uint32_t)s : 0u;
        c[a] = i < st->n[a] ? i : st->n[a] - 1u;
    }
    return c[0] + st->n[0] * (c[1] + st->n[1] * c[2]);
}

void pt_cpu_push(PtStore *s, const PtStep *st, PtWork *w, long *removed) {
    const size_t cap = (size_t)s->cap;
    const uint32_t dead = st->n[0] * st->n[1] * st->n[2];
    const float dt = st->dt, half = 0.5f * st->dt;
    const long binned = (long)w->cell_start[w->ncell]; /* the particles the last sort binned */
    for (long i = 0; i < s->n; ++i) {
        float x[3], v[3];
        for (int a = 0; a < 3; ++a) {
            x[a] = s->x[(size_t)a * cap + (size_t)i];
            v[a] = s->v[(size_t)a * cap + (size_t)i];
        }
        const uint32_t sp = s->sp[i];
        const uint32_t method = st->method[sp];
        float imp[3] = {0.0f, 0.0f, 0.0f};
        if (method == PT_MPM) {
            /* moved by the grid; kept inside it (never removed) */
            if (st->grid) {
                pt_cpu_mpm_particle(s, st, i, x, v);
            } else {
                for (int a = 0; a < 3; ++a) {
                    const float lo = st->h[a], hi = st->L[a] - st->h[a];
                    x[a] = x[a] < lo ? lo : (x[a] > hi ? hi : x[a]);
                }
            }
            for (int a = 0; a < 3; ++a) {
                s->x[(size_t)a * cap + (size_t)i] = x[a];
                s->v[(size_t)a * cap + (size_t)i] = v[a];
                w->imp[(size_t)a * cap + (size_t)i] = 0.0f;
            }
            w->keys[i] = key_of(st, x);
            w->vals[i] = (uint32_t)i;
            continue;
        }
        if (method == PT_DEM) {
            /* a grain: the first half kick (contact force, torque, gravity less buoyancy) and
             * the drift of velocity Verlet */
            float g[3];
            pt_dem_gravity(st, sp, x, g);
            const float r = s->dem[(size_t)i];
            const float m = pt_dem_mass(st, sp, r);
            const float hi = half / (0.4f * m * (r * r));
            for (int a = 0; a < 3; ++a) {
                const size_t q = (size_t)a * cap + (size_t)i;
                v[a] = v[a] + half * (s->dem[4 * cap + q] / m + g[a]);
                s->dem[cap + q] = s->dem[cap + q] + hi * s->dem[7 * cap + q];
                x[a] = x[a] + dt * v[a];
            }
        } else if (method == PT_SPH) {
            /* kick then drift (symplectic Euler: v is the mid-step velocity of leapfrog) */
            float g[3];
            gravity_at(st, x, g);
            for (int a = 0; a < 3; ++a) {
                v[a] = v[a] + dt * (w->acc[(size_t)a * cap + (size_t)i] + g[a]);
            }
            if (st->dims == 2u) {
                v[1] = 0.0f;
            }
            for (int a = 0; a < 3; ++a) {
                x[a] = x[a] + dt * v[a];
            }
        } else if (method == PT_SPH_BOUNDARY) {
            /* fixed (its density and pressure come from pt_cpu_sph) */
            v[0] = v[1] = v[2] = 0.0f;
        } else if (method == PT_DROPLET && st->two_way && i < binned) {
            /* moved by pt_cpu_exchange: only the faces */
        } else if (method == PT_DROPLET) {
            float u[3] = {0.0f, 0.0f, 0.0f}, g[3];
            if (st->carrier) {
                pt_sample(st->carrier, st->n, st->h, x, u);
            }
            const float rf =
                st->carrier_rho ? pt_sample1(st->carrier_rho, st->n, st->h, x) : st->rho_f;
            gravity_at(st, x, g);
            pt_droplet_step(st, sp, u, rf, g, x, v, imp);
        } else if (method == PT_TRACER) {
            if (st->carrier) {
                float u1[3], xm[3], u2[3];
                pt_sample(st->carrier, st->n, st->h, x, u1);
                for (int a = 0; a < 3; ++a) {
                    xm[a] = x[a] + half * u1[a];
                }
                pt_sample(st->carrier, st->n, st->h, xm, u2);
                for (int a = 0; a < 3; ++a) {
                    v[a] = u2[a];
                    x[a] = x[a] + dt * u2[a];
                }
            } else {
                for (int a = 0; a < 3; ++a) {
                    x[a] = x[a] + dt * v[a];
                }
            }
        } else {
            float g[3];
            gravity_at(st, x, g);
            for (int a = 0; a < 3; ++a) {
                v[a] = v[a] + half * g[a];
                x[a] = x[a] + dt * v[a];
            }
            gravity_at(st, x, g);
            for (int a = 0; a < 3; ++a) {
                v[a] = v[a] + half * g[a];
            }
        }
        int out = 0;
        for (int a = 0; a < 3; ++a) {
            out |= walls(st, a, &x[a], &v[a]);
        }
        for (int a = 0; a < 3; ++a) {
            s->x[(size_t)a * cap + (size_t)i] = x[a];
            s->v[(size_t)a * cap + (size_t)i] = v[a];
            w->imp[(size_t)a * cap + (size_t)i] = imp[a];
        }
        if (out) {
            ++removed[sp];
        }
        w->keys[i] = out ? dead : key_of(st, x);
        w->vals[i] = (uint32_t)i;
    }
}

/* ------------------------------------------------------------------ sort and bins */

int pt_key_bits(size_t max_key) {
    int b = 2;
    while (b < 32 && ((size_t)1 << b) <= max_key) {
        b += 2; /* even: the GPU's passes end in the buffer they started from */
    }
    return b;
}

void pt_radix_sort(uint32_t *keys, uint32_t *vals, uint32_t *keys2, uint32_t *vals2, uint32_t n,
                   int bits) {
    uint32_t *k = keys, *v = vals, *k2 = keys2, *v2 = vals2;
    for (int b = 0; b < bits; ++b) {
        /* zeros keep their order at the front, ones after them (the GPU: flag, scan,
         * scatter) */
        uint32_t zeros = 0;
        for (uint32_t i = 0; i < n; ++i) {
            zeros += ((k[i] >> b) & 1u) ? 0u : 1u;
        }
        uint32_t z = 0, o = zeros;
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t pos = ((k[i] >> b) & 1u) ? o++ : z++;
            k2[pos] = k[i];
            v2[pos] = v[i];
        }
        uint32_t *t = k;
        k = k2;
        k2 = t;
        t = v;
        v = v2;
        v2 = t;
    }
    if (k != keys) {
        memcpy(keys, k, (size_t)n * sizeof(uint32_t));
        memcpy(vals, v, (size_t)n * sizeof(uint32_t));
    }
}

void pt_cell_ranges(const uint32_t *keys, uint32_t n, size_t nkeys, uint32_t *start) {
    /* item t (0 .. n) fills the keys between its left neighbour's and its own */
    for (uint32_t t = 0; t <= n; ++t) {
        const size_t lo = t == 0 ? 0 : (size_t)keys[t - 1] + 1;
        const size_t hi = t == n ? nkeys : (size_t)keys[t];
        for (size_t c = lo; c <= hi && c <= nkeys; ++c) {
            start[c] = t;
        }
    }
}

static void gather(const PtStore *src, PtStore *dst, const uint32_t *vals, uint32_t n) {
    const size_t sc = (size_t)src->cap, dc = (size_t)dst->cap;
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t j = vals[i];
        for (int a = 0; a < 3; ++a) {
            dst->x[(size_t)a * dc + i] = src->x[(size_t)a * sc + j];
            dst->v[(size_t)a * dc + i] = src->v[(size_t)a * sc + j];
        }
        dst->sp[i] = src->sp[j];
        dst->id[i] = src->id[j];
        for (int k = 0; k < src->naux && k < dst->naux; ++k) {
            dst->aux[(size_t)k * dc + i] = src->aux[(size_t)k * sc + j];
        }
    }
    if (!src->dem || !dst->dem) {
        return;
    }
    for (int k = 0; k < PT_DEM_FLOATS; ++k) {
        const float *a = src->dem + (size_t)k * sc;
        float *b = dst->dem + (size_t)k * dc;
        for (uint32_t i = 0; i < n; ++i) {
            b[i] = a[vals[i]];
        }
    }
    for (int k = 0; k < PT_DEM_SLOTS; ++k) {
        const uint32_t *a = src->cid + (size_t)k * sc;
        uint32_t *b = dst->cid + (size_t)k * dc;
        for (uint32_t i = 0; i < n; ++i) {
            b[i] = a[vals[i]];
        }
    }
    for (int k = 0; k < PT_DEM_SLOTS * PT_DEM_HIST; ++k) {
        const float *a = src->hist + (size_t)k * sc;
        float *b = dst->hist + (size_t)k * dc;
        for (uint32_t i = 0; i < n; ++i) {
            b[i] = a[vals[i]];
        }
    }
}

void pt_cpu_sort(PtStore *s, PtWork *w) {
    const uint32_t n = (uint32_t)s->n;
    pt_radix_sort(w->keys, w->vals, w->keys2, w->vals2, n, pt_key_bits(w->ncell + 1));
    pt_cell_ranges(w->keys, n, w->ncell + 2, w->cell_start);
    gather(s, &w->tmp, w->vals, n);
    const PtStore t = *s;
    *s = w->tmp;
    w->tmp = t;
    s->n = (long)w->cell_start[w->ncell];
    w->tmp.n = 0;
}

void pt_cpu_rebin(PtStore *s, const PtStep *st, PtWork *w) {
    const size_t cap = (size_t)s->cap;
    for (long i = 0; i < s->n; ++i) {
        const float x[3] = {s->x[(size_t)i], s->x[cap + (size_t)i], s->x[2 * cap + (size_t)i]};
        w->keys[i] = key_of(st, x);
        w->vals[i] = (uint32_t)i;
    }
    pt_cpu_sort(s, w);
}

void pt_cpu_deposit(const PtStore *s, const PtWork *w, const PtStep *st, float *dep) {
    const size_t cap = (size_t)s->cap;
    for (size_t c = 0; c < w->ncell; ++c) {
        float d[PT_DEPOSIT] = {0};
        for (uint32_t i = w->cell_start[c]; i < w->cell_start[c + 1]; ++i) {
            const uint32_t sp = s->sp[i];
            float m = st->mass[sp], vol = st->volume[sp];
            if (st->method[sp] == PT_DEM) {
                const float r = s->dem[i];
                vol = PT_FOUR_PI_3 * (r * r * r);
                m = st->rho_p[sp] * vol;
            }
            if (st->method[sp] == PT_MPM) {
                float F[9];
                for (int k = 0; k < 9; ++k) {
                    F[k] = s->aux[(size_t)(PT_AUX_F + k) * cap + i];
                }
                const float v0 = s->aux[(size_t)PT_AUX_V0 * cap + i];
                m = st->mat[sp][3] * v0;
                vol =
                    v0 * (F[0] * (F[4] * F[8] - F[5] * F[7]) - F[1] * (F[3] * F[8] - F[5] * F[6]) +
                          F[2] * (F[3] * F[7] - F[4] * F[6]));
            }
            float v[3], x[3];
            for (int a = 0; a < 3; ++a) {
                v[a] = s->v[(size_t)a * cap + i];
                x[a] = s->x[(size_t)a * cap + i];
            }
            d[0] = d[0] + 1.0f;
            d[1] = d[1] + m;
            for (int a = 0; a < 3; ++a) {
                d[2 + a] = d[2 + a] + m * v[a];
            }
            const float vv = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
            d[5] = d[5] + 0.5f * m * vv;
            for (int a = 0; a < 3; ++a) {
                d[6 + a] = d[6 + a] + m * x[a];
            }
            d[9] = d[9] + vol;
        }
        memcpy(dep + c * PT_DEPOSIT, d, sizeof d);
    }
}

void pt_cpu_force(PtWork *w) {
    const size_t cap = (size_t)w->cap, nc = w->ncell;
    for (size_t c = 0; c < nc; ++c) {
        float sum[3] = {0.0f, 0.0f, 0.0f};
        for (uint32_t i = w->cell_start[c]; i < w->cell_start[c + 1]; ++i) {
            const size_t j = w->vals[i];
            for (int a = 0; a < 3; ++a) {
                sum[a] = sum[a] + w->imp[(size_t)a * cap + j];
            }
        }
        for (int a = 0; a < 3; ++a) {
            w->facc[(size_t)a * nc + c] = w->facc[(size_t)a * nc + c] - sum[a];
        }
    }
}

/* The inputs of droplet i of cell c: its position, velocity, the carrier velocity (with the
 * cell fluid's offset du), the carrier density and gravity at it. */
static void drop_inputs(const PtStore *s, const PtStep *st, size_t i, const float du[3], float x[3],
                        float v[3], float u[3], float *rf, float g[3]) {
    const size_t cap = (size_t)s->cap;
    for (int a = 0; a < 3; ++a) {
        x[a] = s->x[(size_t)a * cap + i];
        v[a] = s->v[(size_t)a * cap + i];
        u[a] = 0.0f;
    }
    if (st->carrier) {
        pt_sample(st->carrier, st->n, st->h, x, u);
    }
    for (int a = 0; a < 3; ++a) {
        u[a] = u[a] + du[a];
    }
    *rf = st->carrier_rho ? pt_sample1(st->carrier_rho, st->n, st->h, x) : st->rho_f;
    gravity_at(st, x, g);
}

/* Each cell's droplets as one cloud (mass Mp, drag coefficient B = sum m / tau, mean slip r0,
 * mean gravity less buoyancy gm) and the cell's fluid (mass Mf): the slip r = cloud - fluid
 * relaxes as dr/dt = -lambda r + gm, lambda = B (1/Mp + 1/Mf), so the fluid drifts by
 * d(t) = a t + c (1 - e^-lambda t) with kappa = Mp / (Mp + Mf), a = kappa gm and
 * c = kappa (r0 - gm / lambda); exact for droplets of one relaxation time. Each droplet then
 * follows u + d(t) exactly with its own tau (pt_droplet_coupled), and the fluid takes minus
 * their drag impulses, summed in the sorted order: momentum is kept exactly. */
void pt_cpu_exchange(PtStore *s, const PtStep *st, PtWork *w) {
    const size_t nc = w->ncell;
    for (size_t c = 0; c < nc; ++c) {
        const uint32_t i0 = w->cell_start[c], i1 = w->cell_start[c + 1];
        if (i0 == i1) {
            continue;
        }
        const float rc = st->carrier_rho ? st->carrier_rho[c] : st->rho_f;
        const float mf = rc * st->vol;
        float du[3];
        for (int a = 0; a < 3; ++a) {
            du[a] = (w->jpub[(size_t)a * nc + c] + w->facc[(size_t)a * nc + c]) / mf;
        }
        float mp = 0.0f, bsum = 0.0f, p[3] = {0.0f, 0.0f, 0.0f}, gs[3] = {0.0f, 0.0f, 0.0f};
        for (uint32_t i = i0; i < i1; ++i) {
            const uint32_t sp = s->sp[i];
            const int grain = st->method[sp] == PT_DEM && st->drag[sp] != PT_DRAG_NONE;
            if (st->method[sp] != PT_DROPLET && !grain) {
                continue;
            }
            float x[3], v[3], u[3], g[3], gb[3], rf, tau, m;
            drop_inputs(s, st, i, du, x, v, u, &rf, g);
            if (grain) {
                /* a grain: drag only (its sub-steps carry gravity and buoyancy) */
                const float r = s->dem[i];
                tau = grain_tau(st, sp, r, u, v, rf);
                m = pt_dem_mass(st, sp, r);
                gb[0] = gb[1] = gb[2] = 0.0f;
            } else {
                tau = drop_prep(st, sp, u, v, rf, g, gb);
                m = st->mass[sp];
            }
            mp = mp + m;
            bsum = bsum + m / tau;
            for (int a = 0; a < 3; ++a) {
                p[a] = p[a] + m * (v[a] - u[a]);
                gs[a] = gs[a] + m * gb[a];
            }
        }
        if (!(mp > 0.0f)) {
            continue;
        }
        const float lambda = bsum * (1.0f / mp + 1.0f / mf);
        const float kappa = mp / (mp + mf);
        float ad[3], cd[3];
        for (int a = 0; a < 3; ++a) {
            const float gm = gs[a] / mp;
            ad[a] = kappa * gm;
            cd[a] = kappa * (p[a] / mp - gm / lambda);
        }
        float sum[3] = {0.0f, 0.0f, 0.0f}, work = 0.0f;
        const size_t cap = (size_t)s->cap;
        for (uint32_t i = i0; i < i1; ++i) {
            const uint32_t sp = s->sp[i];
            const int grain = st->method[sp] == PT_DEM && st->drag[sp] != PT_DRAG_NONE;
            if (st->method[sp] != PT_DROPLET && !grain) {
                continue;
            }
            float x[3], v[3], u[3], g[3], rf, imp[3];
            drop_inputs(s, st, i, du, x, v, u, &rf, g);
            if (grain) {
                /* the velocity only: the grain drifts in its own push */
                const float r = s->dem[i];
                const float v0 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
                pt_grain_drag(st, sp, r, u, rf, ad, cd, lambda, v, imp);
                const float v1 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
                work = work + 0.5f * pt_dem_mass(st, sp, r) * (v1 - v0);
                for (int a = 0; a < 3; ++a) {
                    s->v[(size_t)a * cap + i] = v[a];
                    sum[a] = sum[a] + imp[a];
                }
                continue;
            }
            pt_droplet_coupled(st, sp, u, rf, g, ad, cd, lambda, x, v, imp);
            for (int a = 0; a < 3; ++a) {
                s->x[(size_t)a * cap + i] = x[a];
                s->v[(size_t)a * cap + i] = v[a];
                sum[a] = sum[a] + imp[a];
            }
        }
        if (w->dtal) {
            w->dtal[2 * nc + c] = w->dtal[2 * nc + c] + work;
        }
        for (int a = 0; a < 3; ++a) {
            w->facc[(size_t)a * nc + c] = w->facc[(size_t)a * nc + c] - sum[a];
        }
    }
}
