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
    return pt_store_init_aux(s, cap, 0);
}

int pt_store_init_aux(PtStore *s, long cap, int naux) {
    memset(s, 0, sizeof *s);
    const size_t c = cap > 0 ? (size_t)cap : 1u;
    s->x = (float *)calloc(3 * c, sizeof(float));
    s->v = (float *)calloc(3 * c, sizeof(float));
    s->sp = (uint32_t *)calloc(c, sizeof(uint32_t));
    s->id = (uint32_t *)calloc(c, sizeof(uint32_t));
    s->naux = naux > 0 ? naux : 0;
    s->aux = s->naux ? (float *)calloc((size_t)s->naux * c, sizeof(float)) : NULL;
    if (!s->x || !s->v || !s->sp || !s->id || (s->naux && !s->aux)) {
        pt_store_free(s);
        return -1;
    }
    s->cap = cap > 0 ? cap : 1;
    return 0;
}

void pt_store_free(PtStore *s) {
    free(s->x);
    free(s->v);
    free(s->sp);
    free(s->id);
    free(s->aux);
    memset(s, 0, sizeof *s);
}

int pt_work_init(PtWork *w, long cap, size_t ncell) {
    return pt_work_init_aux(w, cap, ncell, 0);
}

int pt_work_init_aux(PtWork *w, long cap, size_t ncell, int naux) {
    memset(w, 0, sizeof *w);
    const size_t c = cap > 0 ? (size_t)cap : 1u;
    w->keys = (uint32_t *)calloc(c, sizeof(uint32_t));
    w->vals = (uint32_t *)calloc(c, sizeof(uint32_t));
    w->keys2 = (uint32_t *)calloc(c, sizeof(uint32_t));
    w->vals2 = (uint32_t *)calloc(c, sizeof(uint32_t));
    w->cell_start = (uint32_t *)calloc(ncell + 3, sizeof(uint32_t));
    w->imp = (float *)calloc(3 * c, sizeof(float));
    w->facc = (float *)calloc(3 * (ncell ? ncell : 1u), sizeof(float));
    if (naux > 0) {
        w->q = (float *)calloc(9 * c, sizeof(float));
        w->grid = (float *)calloc(4 * (ncell ? ncell : 1u), sizeof(float));
    }
    if (!w->keys || !w->vals || !w->keys2 || !w->vals2 || !w->cell_start || !w->imp || !w->facc ||
        (naux > 0 && (!w->q || !w->grid)) || pt_store_init_aux(&w->tmp, cap, naux) != 0) {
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
    free(w->q);
    free(w->grid);
    free(w->imp);
    free(w->facc);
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

/* Over a step the carrier velocity u, its density, gravity and the relaxation time tau (from
 * the Reynolds number at the start) are held, and
 *
 *   dv/dt = (u - v) / tau + (1 - rho_f / rho_p) g
 *
 * is integrated exactly: with w = u + tau (1 - rho_f / rho_p) g (the terminal velocity) and
 * h = dt / tau,
 *
 *   v <- w + (v - w) e^-h,   x <- x + dt w + (v - w) tau (1 - e^-h),
 *
 * unconditionally stable and exact for Stokes drag in a uniform carrier whatever tau / dt.
 * 1 - e^-h comes from its series below h = 0.1 (no cancellation). */
void pt_droplet_step(const PtStep *st, uint32_t sp, const float u[3], float rho_f, const float g[3],
                     float x[3], float v[3], float imp[3]) {
    float r2 = 0.0f;
    for (int a = 0; a < 3; ++a) {
        const float r = u[a] - v[a];
        r2 = r2 + r * r;
    }
    const float re = rho_f * sqrtf(r2) * st->diam[sp] / st->mu_f;
    const float tau = st->tau_s[sp] / pt_drag_factor(st->drag[sp], re);
    const float b = 1.0f - rho_f / st->rho_p[sp];
    const float h = st->dt / tau;
    const float e = expf(-h);
    float om = 1.0f - e;
    if (h < 0.1f) {
        om = h *
             (1.0f -
              h * 0.5f *
                  (1.0f - h * (1.0f / 3.0f) *
                              (1.0f - h * 0.25f * (1.0f - h * 0.2f * (1.0f - h * (1.0f / 6.0f))))));
    }
    const float tom = tau * om;
    for (int a = 0; a < 3; ++a) {
        const float gb = b * g[a];
        const float wv = u[a] + tau * gb;
        const float d0 = v[a] - wv;
        const float vn = wv + d0 * e;
        x[a] = x[a] + st->dt * wv + d0 * tom;
        imp[a] = st->mass[sp] * ((vn - v[a]) - gb * st->dt);
        v[a] = vn;
    }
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
    for (long i = 0; i < s->n; ++i) {
        float x[3], v[3];
        for (int a = 0; a < 3; ++a) {
            x[a] = s->x[(size_t)a * cap + (size_t)i];
            v[a] = s->v[(size_t)a * cap + (size_t)i];
        }
        const uint32_t sp = s->sp[i];
        float imp[3] = {0.0f, 0.0f, 0.0f};
        if (st->method[sp] == PT_MPM) {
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
        if (st->method[sp] == PT_DROPLET) {
            float u[3] = {0.0f, 0.0f, 0.0f}, g[3];
            if (st->carrier) {
                pt_sample(st->carrier, st->n, st->h, x, u);
            }
            const float rf =
                st->carrier_rho ? pt_sample1(st->carrier_rho, st->n, st->h, x) : st->rho_f;
            gravity_at(st, x, g);
            pt_droplet_step(st, sp, u, rf, g, x, v, imp);
        } else if (st->method[sp] == PT_TRACER) {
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
