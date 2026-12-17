/*
 * CPU reference implementation of the Yee update with CPML. Mirrors
 * shaders/fdtd.wgsl operation for operation; used to verify the GPU kernels
 * and for small runs.
 *
 * Speed: the H and E updates run row by row. In each row the cells away from the x faces
 * and outside the x PML go through plain per-component loops that compilers vectorise; the
 * rest takes the general per-cell path. Blocks of k planes run on a thread pool (HEM_THREADS
 * sets the count; see platform/pool.h). Every cell is computed with the same arithmetic
 * whatever the thread count, so the fields do not depend on it.
 */
#include "fdtd/dft_decim.h"
#include "fdtd/fdtd.h"
#include "fdtd/pic.h"
#include "io/run_state.h"
#include "platform/pool.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_MSC_VER)
#define HEM_RESTRICT __restrict
#else
#define HEM_RESTRICT restrict
#endif

/* Grids below this many nodes stay on one thread unless HEM_THREADS asks otherwise: the
 * hand-over costs more than the work. */
#define CPU_THREAD_MIN_NODES 65536u

int hem_fdtd_cpu_init(HemFdtdCpu *cpu, const HemFdtdSetup *s) {
    memset(cpu, 0, sizeof *cpu);
    cpu->s = s;
    cpu->E = (float *)calloc((size_t)(3 * s->n), sizeof(float));
    cpu->H = (float *)calloc((size_t)(3 * s->n), sizeof(float));
    size_t psi = s->psi_count ? (size_t)s->psi_count : 1u;
    cpu->psiE = (float *)calloc(psi, sizeof(float));
    cpu->psiH = (float *)calloc(psi, sizeof(float));
    if (s->nprobe) {
        cpu->probe_out = (float *)calloc((size_t)s->steps * s->nprobe, sizeof(float));
    }
    if (s->tfsf) {
        cpu->inc_e = (float *)calloc(s->inc_len, sizeof(float));
        cpu->inc_h = (float *)calloc(s->inc_len, sizeof(float));
    }
    if (s->dft_count) {
        cpu->dft = (float *)calloc((size_t)s->dft_count, sizeof(float));
    }
    if (s->nport) {
        cpu->port_v = (float *)calloc((size_t)s->steps * s->nport, sizeof(float));
    }
    if (s->ndisp) {
        cpu->disp_p = (float *)calloc((size_t)s->ndisp * 2u * HEM_MAX_POLES, sizeof(float));
        cpu->disp_dp = (float *)calloc((size_t)s->ndisp, sizeof(float));
    }
    const int threads = hem_threads_wanted();
    if (threads > 1 && (hem_threads_forced() || s->n >= CPU_THREAD_MIN_NODES || s->pic)) {
        cpu->pool = hem_pool_create(threads); /* NULL (serial) when threads cannot start */
    }
    if (s->pic) {
        cpu->pic = (HemPic *)calloc(1, sizeof *cpu->pic);
        cpu->J = (float *)calloc((size_t)(3 * s->n), sizeof(float));
        if (!cpu->pic || !cpu->J || hem_pic_init(cpu->pic, s->pic) != 0) {
            free(cpu->pic);
            cpu->pic = NULL;
            hem_fdtd_cpu_free(cpu);
            return -1;
        }
        cpu->pic->pool = cpu->pool;
    }
    if (!cpu->E || !cpu->H || !cpu->psiE || !cpu->psiH || (s->nprobe && !cpu->probe_out) ||
        (s->tfsf && (!cpu->inc_e || !cpu->inc_h)) || (s->dft_count && !cpu->dft) ||
        (s->ndisp && (!cpu->disp_p || !cpu->disp_dp)) || (s->nport && !cpu->port_v)) {
        hem_fdtd_cpu_free(cpu);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ run state */

/* The state arrays: name, where they live, how many floats (0: none). */
typedef struct CpuPart {
    const char *name;
    float *p;
    size_t n;
} CpuPart;

static int cpu_parts(const HemFdtdCpu *cpu, CpuPart *out) {
    const HemFdtdSetup *s = cpu->s;
    const size_t psi = (size_t)s->psi_count;
    const CpuPart parts[] = {
        {"E", cpu->E, 3 * (size_t)s->n},
        {"H", cpu->H, 3 * (size_t)s->n},
        {"psi_e", cpu->psiE, psi},
        {"psi_h", cpu->psiH, psi},
        {"inc_e", cpu->inc_e, s->tfsf ? (size_t)s->inc_len : 0},
        {"inc_h", cpu->inc_h, s->tfsf ? (size_t)s->inc_len : 0},
        {"disp_p", cpu->disp_p, (size_t)s->ndisp * 2u * HEM_MAX_POLES},
        {"disp_dp", cpu->disp_dp, (size_t)s->ndisp},
        {"port_v", cpu->port_v, (size_t)s->steps * s->nport},
        {"dft", cpu->dft, (size_t)s->dft_count},
        {"probes", cpu->probe_out, (size_t)s->steps * s->nprobe},
        {"J", cpu->J, cpu->pic ? 3 * (size_t)s->n : 0},
    };
    const int n = (int)(sizeof parts / sizeof parts[0]);
    memcpy(out, parts, sizeof parts);
    return n;
}

int hem_fdtd_cpu_state_get(const HemFdtdCpu *cpu, HemState *st, const char *prefix) {
    CpuPart parts[16];
    memset(parts, 0, sizeof parts);
    const int np = cpu_parts(cpu, parts);
    const uint64_t step = cpu->step;
    hem_state_put_u64(st, prefix, "step", &step, 1);
    for (int i = 0; i < np; ++i) {
        if (parts[i].n && parts[i].p) {
            hem_state_put_f32(st, prefix, parts[i].name, parts[i].p, parts[i].n);
        }
    }
    if (cpu->pic) {
        char pre[64];
        snprintf(pre, sizeof pre, "%spic/", prefix);
        hem_pic_state_get(cpu->pic, st, pre);
    }
    return st->oom ? -1 : 0;
}

int hem_fdtd_cpu_state_set(HemFdtdCpu *cpu, const HemState *st, const char *prefix, char *err,
                           size_t en) {
    CpuPart parts[16];
    memset(parts, 0, sizeof parts);
    const int np = cpu_parts(cpu, parts);
    uint64_t step = 0;
    if (hem_state_get_u64(st, prefix, "step", &step, 1, err, en) != 0) {
        return -1;
    }
    if (step > cpu->s->steps) {
        snprintf(err, en, "the saved run is at step %llu, past this scene's %u steps",
                 (unsigned long long)step, cpu->s->steps);
        return -1;
    }
    for (int i = 0; i < np; ++i) {
        if (parts[i].n && parts[i].p &&
            hem_state_check(st, prefix, parts[i].name, 1, parts[i].n * sizeof(float), err, en) !=
                0) {
            return -1;
        }
    }
    if (cpu->pic) {
        char pre[64];
        snprintf(pre, sizeof pre, "%spic/", prefix);
        if (hem_pic_state_set(cpu->pic, st, pre, err, en) != 0) {
            return -1;
        }
    }
    for (int i = 0; i < np; ++i) {
        if (parts[i].n && parts[i].p) {
            (void)hem_state_get_f32(st, prefix, parts[i].name, parts[i].p, parts[i].n, err, en);
        }
    }
    cpu->step = (uint32_t)step;
    return 0;
}

void hem_fdtd_cpu_free(HemFdtdCpu *cpu) {
    free(cpu->E);
    free(cpu->H);
    free(cpu->psiE);
    free(cpu->psiH);
    free(cpu->probe_out);
    free(cpu->inc_e);
    free(cpu->inc_h);
    free(cpu->dft);
    free(cpu->disp_p);
    free(cpu->disp_dp);
    free(cpu->port_v);
    if (cpu->pic) {
        hem_pic_free(cpu->pic);
        free(cpu->pic);
    }
    free(cpu->J);
    hem_pool_destroy(cpu->pool);
    memset(cpu, 0, sizeof *cpu);
}

/* Derivative term along one axis: d / kappa + psi (psi updated in place inside the PML). */
static inline float cpml(float d, const float *pr, float *psi, long slot, size_t idx) {
    float t = d * pr[2];
    if (slot >= 0) {
        float v = pr[0] * psi[idx] + pr[1] * d;
        psi[idx] = v;
        t += v;
    }
    return t;
}

typedef struct Layout {
    uint32_t nx, ny, nz;
    size_t n, sxy;
    size_t wx, wy, wz;          /* slab widths */
    size_t off[6];              /* psi block offsets */
    const float *pe[3], *ph[3]; /* profile base per axis */
    float idx, idy, idz;
    /* i in [xa, xb): away from the x faces and outside the x PML, so every update there has
     * the same form along a row (the fast loops); the rest goes cell by cell */
    uint32_t xa, xb;
} Layout;

static void make_layout(const HemFdtdSetup *s, Layout *L) {
    L->nx = s->nx;
    L->ny = s->ny;
    L->nz = s->nz;
    L->n = (size_t)s->n;
    L->sxy = (size_t)s->nx * s->ny;
    L->wx = s->np[0] ? 2u * s->np[0] + 1u : 0u;
    L->wy = s->np[1] ? 2u * s->np[1] + 1u : 0u;
    L->wz = s->np[2] ? 2u * s->np[2] + 1u : 0u;
    const size_t Sx = (size_t)s->slab[0], Sy = (size_t)s->slab[1], Sz = (size_t)s->slab[2];
    L->off[0] = 0;
    L->off[1] = Sx;
    L->off[2] = 2 * Sx;
    L->off[3] = 2 * Sx + Sy;
    L->off[4] = 2 * Sx + 2 * Sy;
    L->off[5] = 2 * Sx + 2 * Sy + Sz;
    const float *p = s->pml_prof;
    L->pe[0] = p;
    L->pe[1] = p + 4 * (size_t)s->nx;
    L->pe[2] = p + 4 * ((size_t)s->nx + s->ny);
    L->ph[0] = p + 4 * ((size_t)s->nx + s->ny + s->nz);
    L->ph[1] = L->ph[0] + 4 * (size_t)s->nx;
    L->ph[2] = L->ph[1] + 4 * (size_t)s->ny;
    L->idx = (float)(1.0 / s->dx);
    L->idy = (float)(1.0 / s->dy);
    L->idz = (float)(1.0 / s->dz);
    /* hem_pml_slot_at(i) < 0 exactly for np <= goff + i < gn - 1 - np (gn, goff: the whole
     * grid this one is part of; see fdtd.h); also keep 0 < i < n - 1 */
    const uint32_t np0 = s->np[0], off = s->gn[0] ? s->goff[0] : 0u;
    const uint32_t gn0 = s->gn[0] ? s->gn[0] : s->nx;
    const uint32_t lo = np0 > off ? np0 - off : 0u;
    L->xa = lo > 1u ? lo : 1u;
    const uint32_t hi = gn0 > np0 + 1u + off ? gn0 - 1u - np0 - off : 0u;
    L->xb = hi < s->nx - 1u ? hi : (s->nx > 0u ? s->nx - 1u : 0u);
    if (L->xb < L->xa) {
        L->xb = L->xa; /* no fast range */
    }
}

/* ------------------------------------------------------------------ H update */

/* One H node (all three components), the general form. */
static void h_cell(const HemFdtdSetup *s, const Layout *L, const float *E, float *H, float *psi,
                   uint32_t i, uint32_t j, uint32_t k) {
    const uint32_t nx = L->nx, ny = L->ny, nz = L->nz;
    const size_t n = L->n, sxy = L->sxy;
    const float *Ex = E, *Ey = E + n, *Ez = E + 2 * n;
    float *Hx = H, *Hy = H + n, *Hz = H + 2 * n;
    const long sk = hem_pml_slot_at(s, 2, k);
    const float *pz = L->ph[2] + 4 * (size_t)k;
    const long sj = hem_pml_slot_at(s, 1, j);
    const float *py = L->ph[1] + 4 * (size_t)j;
    const long si = hem_pml_slot_at(s, 0, i);
    const float *px = L->ph[0] + 4 * (size_t)i;
    const size_t c = i + nx * ((size_t)j + (size_t)ny * k);
    const size_t ix = (size_t)si + L->wx * ((size_t)j + (size_t)ny * k);
    const size_t iy = i + nx * ((size_t)sj + L->wy * k);
    const size_t iz = i + nx * ((size_t)j + (size_t)ny * (size_t)sk);
    const uint32_t m = s->mat_h[c];
    if (j + 1 < ny && k + 1 < nz) {
        const float *cf = &s->coef[(m & 0xFFu) * 4];
        float ty = cpml((Ez[c + nx] - Ez[c]) * L->idy, py, psi, sj, L->off[2] + iy);
        float tz = cpml((Ey[c + sxy] - Ey[c]) * L->idz, pz, psi, sk, L->off[4] + iz);
        Hx[c] = cf[2] * Hx[c] - cf[3] * (ty - tz);
    }
    if (i + 1 < nx && k + 1 < nz) {
        const float *cf = &s->coef[((m >> 8) & 0xFFu) * 4];
        float tz = cpml((Ex[c + sxy] - Ex[c]) * L->idz, pz, psi, sk, L->off[5] + iz);
        float tx = cpml((Ez[c + 1] - Ez[c]) * L->idx, px, psi, si, L->off[0] + ix);
        Hy[c] = cf[2] * Hy[c] - cf[3] * (tz - tx);
    }
    if (i + 1 < nx && j + 1 < ny) {
        const float *cf = &s->coef[((m >> 16) & 0xFFu) * 4];
        float tx = cpml((Ey[c + 1] - Ey[c]) * L->idx, px, psi, si, L->off[1] + ix);
        float ty = cpml((Ex[c + nx] - Ex[c]) * L->idy, py, psi, sj, L->off[3] + iy);
        Hz[c] = cf[2] * Hz[c] - cf[3] * (tx - ty);
    }
}

/* One row (j, k) of H: the edge cells one by one, the rest in three plain loops (one per
 * component). Same arithmetic as h_cell. */
static void h_row(const HemFdtdSetup *s, const Layout *L, const float *E, float *H, float *psi,
                  uint32_t j, uint32_t k) {
    const uint32_t nx = L->nx, ny = L->ny, nz = L->nz;
    const uint32_t xa = L->xa, xb = L->xb;
    for (uint32_t i = 0; i < xa && i < nx; ++i) {
        h_cell(s, L, E, H, psi, i, j, k);
    }
    for (uint32_t i = xb; i < nx; ++i) {
        h_cell(s, L, E, H, psi, i, j, k);
    }
    if (xb <= xa) {
        return;
    }
    const size_t n = L->n, sxy = L->sxy;
    const size_t cb = (size_t)nx * ((size_t)j + (size_t)ny * k);
    const float *HEM_RESTRICT Ex = E + cb;
    const float *HEM_RESTRICT Ey = E + n + cb;
    const float *HEM_RESTRICT Ez = E + 2 * n + cb;
    float *HEM_RESTRICT Hx = H + cb;
    float *HEM_RESTRICT Hy = H + n + cb;
    float *HEM_RESTRICT Hz = H + 2 * n + cb;
    const uint32_t *HEM_RESTRICT mat = s->mat_h + cb;
    const float *HEM_RESTRICT coef = s->coef;
    const float *HEM_RESTRICT px = L->ph[0];
    const long sk = hem_pml_slot_at(s, 2, k);
    const long sj = hem_pml_slot_at(s, 1, j);
    const float *py = L->ph[1] + 4 * (size_t)j;
    const float *pz = L->ph[2] + 4 * (size_t)k;
    const float py0 = py[0], py1 = py[1], py2 = py[2];
    const float pz0 = pz[0], pz1 = pz[1], pz2 = pz[2];
    const float idx = L->idx, idy = L->idy, idz = L->idz;
    /* psi rows, only inside the y / z PML */
    const size_t ry = sj >= 0 ? (size_t)nx * ((size_t)sj + L->wy * k) : 0;
    const size_t rz = sk >= 0 ? (size_t)nx * ((size_t)j + (size_t)ny * (size_t)sk) : 0;
    float *HEM_RESTRICT psy2 = sj >= 0 ? psi + L->off[2] + ry : NULL;
    float *HEM_RESTRICT psy3 = sj >= 0 ? psi + L->off[3] + ry : NULL;
    float *HEM_RESTRICT psz4 = sk >= 0 ? psi + L->off[4] + rz : NULL;
    float *HEM_RESTRICT psz5 = sk >= 0 ? psi + L->off[5] + rz : NULL;
    if (j + 1 < ny && k + 1 < nz) {
        for (uint32_t i = xa; i < xb; ++i) {
            const float *cf = &coef[(mat[i] & 0xFFu) * 4];
            const float dy = (Ez[i + nx] - Ez[i]) * idy;
            float ty = dy * py2;
            if (psy2) {
                const float v = py0 * psy2[i] + py1 * dy;
                psy2[i] = v;
                ty += v;
            }
            const float dz = (Ey[i + sxy] - Ey[i]) * idz;
            float tz = dz * pz2;
            if (psz4) {
                const float v = pz0 * psz4[i] + pz1 * dz;
                psz4[i] = v;
                tz += v;
            }
            Hx[i] = cf[2] * Hx[i] - cf[3] * (ty - tz);
        }
    }
    if (k + 1 < nz) {
        for (uint32_t i = xa; i < xb; ++i) {
            const float *cf = &coef[((mat[i] >> 8) & 0xFFu) * 4];
            const float dz = (Ex[i + sxy] - Ex[i]) * idz;
            float tz = dz * pz2;
            if (psz5) {
                const float v = pz0 * psz5[i] + pz1 * dz;
                psz5[i] = v;
                tz += v;
            }
            const float tx = (Ez[i + 1] - Ez[i]) * idx * px[4 * (size_t)i + 2];
            Hy[i] = cf[2] * Hy[i] - cf[3] * (tz - tx);
        }
    }
    if (j + 1 < ny) {
        for (uint32_t i = xa; i < xb; ++i) {
            const float *cf = &coef[((mat[i] >> 16) & 0xFFu) * 4];
            const float tx = (Ey[i + 1] - Ey[i]) * idx * px[4 * (size_t)i + 2];
            const float dy = (Ex[i + nx] - Ex[i]) * idy;
            float ty = dy * py2;
            if (psy3) {
                const float v = py0 * psy3[i] + py1 * dy;
                psy3[i] = v;
                ty += v;
            }
            Hz[i] = cf[2] * Hz[i] - cf[3] * (tx - ty);
        }
    }
}

/* ------------------------------------------------------------------ E update */

/* One E node (all three components), the general form. E^{n+1} = Ca E^n + Cb (curl H - J);
 * J is NULL without particles. */
static void e_cell(const HemFdtdSetup *s, const Layout *L, float *E, const float *H, float *psi,
                   const float *J, uint32_t i, uint32_t j, uint32_t k) {
    const uint32_t nx = L->nx, ny = L->ny, nz = L->nz;
    const size_t n = L->n, sxy = L->sxy;
    float *Ex = E, *Ey = E + n, *Ez = E + 2 * n;
    const float *Hx = H, *Hy = H + n, *Hz = H + 2 * n;
    const float *Jx = J, *Jy = J ? J + n : NULL, *Jz = J ? J + 2 * n : NULL;
    const int ik = (k > 0 || s->periodic[2]) && k + 1 < nz;
    const long sk = hem_pml_slot_at(s, 2, k);
    const float *pz = L->pe[2] + 4 * (size_t)k;
    /* offset to the k-1 plane (wraps to nz-2 on a periodic axis) */
    const size_t okm = k > 0 ? sxy : (size_t)0 - sxy * (nz - 2);
    const int ij = (j > 0 || s->periodic[1]) && j + 1 < ny;
    const long sj = hem_pml_slot_at(s, 1, j);
    const float *py = L->pe[1] + 4 * (size_t)j;
    const size_t ojm = j > 0 ? (size_t)nx : (size_t)0 - (size_t)nx * (ny - 2);
    const int ii = (i > 0 || s->periodic[0]) && i + 1 < nx;
    const size_t oim = i > 0 ? (size_t)1 : (size_t)0 - (size_t)(nx - 2);
    const long si = hem_pml_slot_at(s, 0, i);
    const float *px = L->pe[0] + 4 * (size_t)i;
    const size_t c = i + nx * ((size_t)j + (size_t)ny * k);
    const size_t ix = (size_t)si + L->wx * ((size_t)j + (size_t)ny * k);
    const size_t iy = i + nx * ((size_t)sj + L->wy * k);
    const size_t iz = i + nx * ((size_t)j + (size_t)ny * (size_t)sk);
    const uint32_t m = s->mat_e[c];
    if (i + 1 < nx && ij && ik) {
        const float *cf = &s->coef[(m & 0xFFu) * 4];
        float ty = cpml((Hz[c] - Hz[c - ojm]) * L->idy, py, psi, sj, L->off[2] + iy);
        float tz = cpml((Hy[c] - Hy[c - okm]) * L->idz, pz, psi, sk, L->off[4] + iz);
        Ex[c] = cf[0] * Ex[c] + cf[1] * (ty - tz - (Jx ? Jx[c] : 0.0f));
    }
    if (j + 1 < ny && ii && ik) {
        const float *cf = &s->coef[((m >> 8) & 0xFFu) * 4];
        float tz = cpml((Hx[c] - Hx[c - okm]) * L->idz, pz, psi, sk, L->off[5] + iz);
        float tx = cpml((Hz[c] - Hz[c - oim]) * L->idx, px, psi, si, L->off[0] + ix);
        Ey[c] = cf[0] * Ey[c] + cf[1] * (tz - tx - (Jy ? Jy[c] : 0.0f));
    }
    if (k + 1 < nz && ii && ij) {
        const float *cf = &s->coef[((m >> 16) & 0xFFu) * 4];
        float tx = cpml((Hy[c] - Hy[c - oim]) * L->idx, px, psi, si, L->off[1] + ix);
        float ty = cpml((Hx[c] - Hx[c - ojm]) * L->idy, py, psi, sj, L->off[3] + iy);
        Ez[c] = cf[0] * Ez[c] + cf[1] * (tx - ty - (Jz ? Jz[c] : 0.0f));
    }
}

/* One row (j, k) of E, like h_row. In [xa, xb) 0 < i < nx - 1, so the x neighbour is the
 * previous cell and every x condition holds. */
static void e_row(const HemFdtdSetup *s, const Layout *L, float *E, const float *H, float *psi,
                  const float *J, uint32_t j, uint32_t k) {
    const uint32_t nx = L->nx, ny = L->ny, nz = L->nz;
    const uint32_t xa = L->xa, xb = L->xb;
    for (uint32_t i = 0; i < xa && i < nx; ++i) {
        e_cell(s, L, E, H, psi, J, i, j, k);
    }
    for (uint32_t i = xb; i < nx; ++i) {
        e_cell(s, L, E, H, psi, J, i, j, k);
    }
    if (xb <= xa) {
        return;
    }
    const size_t n = L->n, sxy = L->sxy;
    const int ik = (k > 0 || s->periodic[2]) && k + 1 < nz;
    const int ij = (j > 0 || s->periodic[1]) && j + 1 < ny;
    const size_t okm = k > 0 ? sxy : (size_t)0 - sxy * (nz - 2);
    const size_t ojm = j > 0 ? (size_t)nx : (size_t)0 - (size_t)nx * (ny - 2);
    const size_t cb = (size_t)nx * ((size_t)j + (size_t)ny * k);
    float *HEM_RESTRICT Ex = E + cb;
    float *HEM_RESTRICT Ey = E + n + cb;
    float *HEM_RESTRICT Ez = E + 2 * n + cb;
    const float *HEM_RESTRICT Hx = H + cb;
    const float *HEM_RESTRICT Hy = H + n + cb;
    const float *HEM_RESTRICT Hz = H + 2 * n + cb;
    /* the rows one step back along y and z (wrapped on periodic axes); the offsets are taken
     * on the whole-grid index, which never goes below zero */
    const float *Hx_jm = H + (cb - ojm), *Hx_km = H + (cb - okm);
    const float *Hy_km = H + n + (cb - okm);
    const float *Hz_jm = H + 2 * n + (cb - ojm);
    const float *HEM_RESTRICT Jx = J ? J + cb : NULL;
    const float *HEM_RESTRICT Jy = J ? J + n + cb : NULL;
    const float *HEM_RESTRICT Jz = J ? J + 2 * n + cb : NULL;
    const uint32_t *HEM_RESTRICT mat = s->mat_e + cb;
    const float *HEM_RESTRICT coef = s->coef;
    const float *HEM_RESTRICT px = L->pe[0];
    const long sk = hem_pml_slot_at(s, 2, k);
    const long sj = hem_pml_slot_at(s, 1, j);
    const float *py = L->pe[1] + 4 * (size_t)j;
    const float *pz = L->pe[2] + 4 * (size_t)k;
    const float py0 = py[0], py1 = py[1], py2 = py[2];
    const float pz0 = pz[0], pz1 = pz[1], pz2 = pz[2];
    const float idx = L->idx, idy = L->idy, idz = L->idz;
    const size_t ry = sj >= 0 ? (size_t)nx * ((size_t)sj + L->wy * k) : 0;
    const size_t rz = sk >= 0 ? (size_t)nx * ((size_t)j + (size_t)ny * (size_t)sk) : 0;
    float *HEM_RESTRICT psy2 = sj >= 0 ? psi + L->off[2] + ry : NULL;
    float *HEM_RESTRICT psy3 = sj >= 0 ? psi + L->off[3] + ry : NULL;
    float *HEM_RESTRICT psz4 = sk >= 0 ? psi + L->off[4] + rz : NULL;
    float *HEM_RESTRICT psz5 = sk >= 0 ? psi + L->off[5] + rz : NULL;
    if (ij && ik) {
        for (uint32_t i = xa; i < xb; ++i) {
            const float *cf = &coef[(mat[i] & 0xFFu) * 4];
            const float dy = (Hz[i] - Hz_jm[i]) * idy;
            float ty = dy * py2;
            if (psy2) {
                const float v = py0 * psy2[i] + py1 * dy;
                psy2[i] = v;
                ty += v;
            }
            const float dz = (Hy[i] - Hy_km[i]) * idz;
            float tz = dz * pz2;
            if (psz4) {
                const float v = pz0 * psz4[i] + pz1 * dz;
                psz4[i] = v;
                tz += v;
            }
            Ex[i] = cf[0] * Ex[i] + cf[1] * (ty - tz - (Jx ? Jx[i] : 0.0f));
        }
    }
    if (j + 1 < ny && ik) {
        for (uint32_t i = xa; i < xb; ++i) {
            const float *cf = &coef[((mat[i] >> 8) & 0xFFu) * 4];
            const float dz = (Hx[i] - Hx_km[i]) * idz;
            float tz = dz * pz2;
            if (psz5) {
                const float v = pz0 * psz5[i] + pz1 * dz;
                psz5[i] = v;
                tz += v;
            }
            const float tx = (Hz[i] - Hz[i - 1]) * idx * px[4 * (size_t)i + 2];
            Ey[i] = cf[0] * Ey[i] + cf[1] * (tz - tx - (Jy ? Jy[i] : 0.0f));
        }
    }
    if (k + 1 < nz && ij) {
        for (uint32_t i = xa; i < xb; ++i) {
            const float *cf = &coef[((mat[i] >> 16) & 0xFFu) * 4];
            const float tx = (Hy[i] - Hy[i - 1]) * idx * px[4 * (size_t)i + 2];
            const float dy = (Hx[i] - Hx_jm[i]) * idy;
            float ty = dy * py2;
            if (psy3) {
                const float v = py0 * psy3[i] + py1 * dy;
                psy3[i] = v;
                ty += v;
            }
            Ez[i] = cf[0] * Ez[i] + cf[1] * (tx - ty - (Jz ? Jz[i] : 0.0f));
        }
    }
}

/* ------------------------------------------------------------------ threads */

/* One half-step: every thread takes a contiguous block of k planes. A row writes only its own
 * cells and psi entries, so the blocks are independent. */
typedef struct HalfStep {
    const HemFdtdSetup *s;
    const Layout *L;
    float *E, *H, *psi;
    const float *J;
    int is_h;
} HalfStep;

static void half_step_part(void *arg, int part, int parts) {
    const HalfStep *w = (const HalfStep *)arg;
    const uint32_t nz = w->L->nz, ny = w->L->ny;
    const uint32_t k0 = (uint32_t)((uint64_t)nz * (uint64_t)part / (uint64_t)parts);
    const uint32_t k1 = (uint32_t)((uint64_t)nz * (uint64_t)(part + 1) / (uint64_t)parts);
    for (uint32_t k = k0; k < k1; ++k) {
        for (uint32_t j = 0; j < ny; ++j) {
            if (w->is_h) {
                h_row(w->s, w->L, w->E, w->H, w->psi, j, k);
            } else {
                e_row(w->s, w->L, w->E, w->H, w->psi, w->J, j, k);
            }
        }
    }
}

static void update_h(HemFdtdCpu *cpu, const Layout *L) {
    HalfStep w = {cpu->s, L, cpu->E, cpu->H, cpu->psiH, NULL, 1};
    hem_pool_run(cpu->pool, half_step_part, &w);
}

static void update_e(HemFdtdCpu *cpu, const Layout *L, const float *J) {
    HalfStep w = {cpu->s, L, cpu->E, cpu->H, cpu->psiE, J, 0};
    hem_pool_run(cpu->pool, half_step_part, &w);
}

/* ------------------------------------------------------------------ boundaries, plane wave */

/* Copy node 0 onto node n-1 along every periodic axis (all three components). Only cells on a
 * periodic high face are visited; their sources never lie on such a face, so the order of the
 * copies does not matter. */
static void periodic_sync(const HemFdtdSetup *s, float *F) {
    if (!s->periodic[0] && !s->periodic[1] && !s->periodic[2]) {
        return;
    }
    const uint32_t n[3] = {s->nx, s->ny, s->nz};
    for (uint32_t k = 0; k < n[2]; ++k) {
        for (uint32_t j = 0; j < n[1]; ++j) {
            const int row = (s->periodic[2] && k == n[2] - 1) || (s->periodic[1] && j == n[1] - 1);
            if (!row && !s->periodic[0]) {
                continue;
            }
            /* the whole row is a target, or only its last cell (periodic x) */
            for (uint32_t i = row ? 0u : n[0] - 1u; i < n[0]; ++i) {
                const uint32_t q[3] = {i, j, k};
                uint32_t src[3] = {i, j, k};
                for (int a = 0; a < 3; ++a) {
                    if (s->periodic[a] && q[a] == n[a] - 1) {
                        src[a] = 0;
                    }
                }
                const size_t c = i + (size_t)n[0] * (j + (size_t)n[1] * k);
                const size_t c0 = src[0] + (size_t)n[0] * (src[1] + (size_t)n[1] * src[2]);
                for (int comp = 0; comp < 3; ++comp) {
                    F[(size_t)comp * s->n + c] = F[(size_t)comp * s->n + c0];
                }
            }
        }
    }
}

/* Incident field of component `comp` (E if !is_h) at a doubled coordinate. */
static float inc_value(const HemFdtdSetup *s, const float *inc, int is_h, int comp,
                       const int32_t x2[3]) {
    if ((uint32_t)comp != (is_h ? s->pw_h : s->pw_e)) {
        return 0.0f;
    }
    const uint32_t n[3] = {s->nx, s->ny, s->nz};
    const int32_t np2 = 2 * (int32_t)(n[s->pw_axis] - 1);
    const int32_t s2 = s->pw_dir > 0 ? x2[s->pw_axis] : np2 - x2[s->pw_axis];
    const int32_t m = (is_h ? (s2 - 1) / 2 : s2 / 2) + (int32_t)s->inc_off;
    const float v = inc[m];
    return is_h ? v * s->pw_hsign : v;
}

static int e_updated(const HemFdtdSetup *s, int a, const uint32_t q[3]) {
    const uint32_t n[3] = {s->nx, s->ny, s->nz};
    for (int b = 0; b < 3; ++b) {
        if (b == a) {
            if (q[b] + 1 >= n[b]) {
                return 0;
            }
        } else if (!((q[b] > 0 || s->periodic[b]) && q[b] + 1 < n[b])) {
            return 0;
        }
    }
    return 1;
}

static int h_updated(const HemFdtdSetup *s, int a, const uint32_t q[3]) {
    const uint32_t n[3] = {s->nx, s->ny, s->nz};
    for (int b = 0; b < 3; ++b) {
        if (b != a && q[b] + 1 >= n[b]) {
            return 0;
        }
    }
    return 1;
}

/* Within one node of a TFSF face along axis a. */
static int near_face_axis(const HemFdtdSetup *s, int a, int32_t v) {
    return (s->tf_face_lo[a] >= 0 && v >= s->tf_face_lo[a] - 1 && v <= s->tf_face_lo[a] + 1) ||
           (s->tf_face_hi[a] >= 0 && v >= s->tf_face_hi[a] - 1 && v <= s->tf_face_hi[a] + 1);
}

/* The TFSF correction at node (i, j, k) for every component it touches. */
static void tfsf_node(const HemFdtdSetup *s, float *F, const float *inc, int is_h, uint32_t i,
                      uint32_t j, uint32_t k) {
    const float inv[3] = {(float)(1.0 / s->dx), (float)(1.0 / s->dy), (float)(1.0 / s->dz)};
    const uint32_t *mat = is_h ? s->mat_h : s->mat_e;
    const uint32_t q[3] = {i, j, k};
    const size_t c = i + (size_t)s->nx * (j + (size_t)s->ny * k);
    for (int a = 0; a < 3; ++a) {
        if (is_h ? !h_updated(s, a, q) : !e_updated(s, a, q)) {
            continue;
        }
        const int b = (a + 1) % 3, cc = (a + 2) % 3;
        int32_t x2[3] = {2 * (int32_t)i, 2 * (int32_t)j, 2 * (int32_t)k};
        if (is_h) {
            x2[b] += 1;
            x2[cc] += 1;
        } else {
            x2[a] += 1;
        }
        const int self = hem_tfsf_inside(s, x2);
        /* neighbours: (component, axis, offset, sign, weight) */
        const int comp[4] = {cc, cc, b, b};
        const int ax[4] = {b, b, cc, cc};
        const int off[4] = {1, -1, 1, -1};
        const float sg[4] = {1.0f, -1.0f, -1.0f, 1.0f};
        float acc = 0.0f;
        for (int t = 0; t < 4; ++t) {
            int32_t y2[3] = {x2[0], x2[1], x2[2]};
            y2[ax[t]] += off[t];
            const int nb = hem_tfsf_inside(s, y2);
            if (nb != self) {
                acc +=
                    sg[t] * inv[ax[t]] * inc_value(s, inc, !is_h, comp[t], y2) * (float)(self - nb);
            }
        }
        if (acc != 0.0f) {
            const float *cf = &s->coef[((mat[c] >> (8 * a)) & 0xFFu) * 4];
            F[(size_t)a * s->n + c] += is_h ? -cf[3] * acc : cf[1] * acc;
        }
    }
}

/* TFSF consistency corrections. is_h selects the H pass (uses E_inc) or E pass (uses H_inc).
 * Only nodes within one node of a face need one: rows next to a y or z face are walked in
 * full, other rows only near the x faces. */
static void tfsf_correct(const HemFdtdSetup *s, float *F, const float *inc, int is_h) {
    const uint32_t i_lo = s->tf_rlo[0], i_hi = s->tf_rhi[0];
    for (uint32_t k = s->tf_rlo[2]; k <= s->tf_rhi[2]; ++k) {
        const int kn = near_face_axis(s, 2, (int32_t)k);
        for (uint32_t j = s->tf_rlo[1]; j <= s->tf_rhi[1]; ++j) {
            if (kn || near_face_axis(s, 1, (int32_t)j)) {
                for (uint32_t i = i_lo; i <= i_hi; ++i) {
                    tfsf_node(s, F, inc, is_h, i, j, k);
                }
                continue;
            }
            /* x faces only: the nodes within one of each face, in order, each once */
            for (uint32_t i = i_lo; i <= i_hi; ++i) {
                if (near_face_axis(s, 0, (int32_t)i)) {
                    tfsf_node(s, F, inc, is_h, i, j, k);
                } else {
                    /* skip ahead to the next x face window */
                    uint32_t next = i_hi + 1u;
                    const int32_t f[2] = {s->tf_face_lo[0], s->tf_face_hi[0]};
                    for (int t = 0; t < 2; ++t) {
                        if (f[t] >= 0 && (int64_t)f[t] - 1 > (int64_t)i &&
                            (uint32_t)(f[t] - 1) < next) {
                            next = (uint32_t)(f[t] - 1);
                        }
                    }
                    i = next - 1u; /* the loop's ++i lands on `next` */
                }
            }
        }
    }
}

static void inc_update_h(const HemFdtdSetup *s, const float *e, float *h) {
    for (uint32_t m = 0; m + 1 < s->inc_len; ++m) {
        h[m] -= s->inc_ch * (e[m + 1] - e[m]);
    }
}

static void inc_update_e(const HemFdtdSetup *s, float *e, const float *h, uint32_t step) {
    for (uint32_t m = 1; m + 1 < s->inc_len; ++m) {
        e[m] -= s->inc_ce * (h[m] - h[m - 1]);
    }
    e[s->inc_src] = s->inc_wave[step];
}

static void dft_accumulate(const HemFdtdSetup *s, const float *E, const float *H, float *dft,
                           uint32_t step, float w) {
    /* w: the step's weight in the sum (1 unless decimated, dft_decim.h) */
    for (uint32_t mi = 0; mi < s->nmon; ++mi) {
        const HemFdtdMonitor *m = &s->mon[mi];
        const size_t cells = (size_t)m->w * m->h;
        for (uint32_t f = 0; f < m->nfreq; ++f) {
            /* E is sampled at (step + 1) dt, H at (step + 1/2) dt; the phase is reduced to
             * whole cycles in double so long runs keep their accuracy */
            const double cyc = m->freq[f] * s->dt;
            const double ce = (double)(step + 1u) * cyc, ch = ((double)step + 0.5) * cyc;
            const float ph_e = (float)(6.283185307179586 * (ce - floor(ce)));
            const float ph_h = (float)(6.283185307179586 * (ch - floor(ch)));
            const float cr_e = w * cosf(ph_e), si_e = w * sinf(ph_e);
            const float cr_h = w * cosf(ph_h), si_h = w * sinf(ph_h);
            for (uint32_t v = 0; v < m->h; ++v) {
                for (uint32_t u = 0; u < m->w; ++u) {
                    uint32_t q[3];
                    const uint32_t uu = u + m->u0, vv = v + m->v0;
                    if (m->axis == 0) {
                        q[0] = m->index;
                        q[1] = uu;
                        q[2] = vv;
                    } else if (m->axis == 1) {
                        q[0] = uu;
                        q[1] = m->index;
                        q[2] = vv;
                    } else {
                        q[0] = uu;
                        q[1] = vv;
                        q[2] = m->index;
                    }
                    const size_t cell = u + (size_t)m->w * v;
                    for (uint32_t slot = 0; slot < m->ncomp; ++slot) {
                        const uint32_t code = m->code[slot];
                        const uint32_t comp = code & 7u;
                        uint32_t qq[3] = {q[0], q[1], q[2]};
                        if (code & HEM_MON_CODE_PREV) {
                            qq[m->axis] -= 1u;
                        }
                        const size_t c = qq[0] + (size_t)s->nx * (qq[1] + (size_t)s->ny * qq[2]);
                        const float val = comp < 3u ? E[(size_t)comp * s->n + c]
                                                    : H[(size_t)(comp - 3u) * s->n + c];
                        float *d = dft + m->offset + ((size_t)(f * m->ncomp + slot) * 2u) * cells;
                        const float cr = comp < 3u ? cr_e : cr_h;
                        const float si = comp < 3u ? si_e : si_h;
                        d[cell] += val * cr;
                        d[cells + cell] -= val * si;
                    }
                }
            }
        }
    }
}

/* Conformal PEC: replace the staircase curl on cut H faces (see conformal.c). */
static void conformal_h(const HemFdtdSetup *s, const float *E, float *H) {
    for (uint32_t f = 0; f < s->nconf; ++f) {
        const uint32_t *r = &s->conf[(size_t)f * HEM_CONF_STRIDE];
        float acc = 0.0f;
        for (int t = 0; t < 4; ++t) {
            float cf;
            memcpy(&cf, &r[5 + t], sizeof cf);
            acc += cf * E[r[1 + t]];
        }
        H[r[0]] += acc;
    }
}

/* ADE: advance the polarisation of every dispersive node from E^n (before the E update). */
static void disp_pre(const HemFdtdSetup *s, const float *E, float *P, float *dP) {
    for (uint32_t k = 0; k < s->ndisp; ++k) {
        const float e = E[s->disp_idx[k]];
        const float *tab = &s->pole_tab[(size_t)s->disp_mat[k] * HEM_MAX_POLES * 4];
        float *pk = &P[(size_t)k * 2u * HEM_MAX_POLES];
        float d = 0.0f;
        for (int p = 0; p < HEM_MAX_POLES; ++p) {
            const float *c = &tab[p * 4];
            const float pn = pk[2 * p], pm = pk[2 * p + 1];
            const float pnew = c[0] * pn + c[1] * pm + c[2] * e;
            d += pnew - pn;
            pk[2 * p + 1] = pn;
            pk[2 * p] = pnew;
        }
        dP[k] = d;
    }
}

/* ADE: E^{n+1} -= Cb (P^{n+1} - P^n) / dt (after the E update). */
static void disp_post(const HemFdtdSetup *s, float *E, const float *dP) {
    const float inv_dt = (float)(1.0 / s->dt);
    for (uint32_t k = 0; k < s->ndisp; ++k) {
        const float cb = s->coef[s->disp_mat[k] * 4 + 1];
        E[s->disp_idx[k]] -= cb * dP[k] * inv_dt;
    }
}

void hem_fdtd_cpu_run(HemFdtdCpu *cpu, uint32_t nsteps) {
    const HemFdtdSetup *s = cpu->s;
    Layout L;
    make_layout(s, &L);
    for (uint32_t it = 0; it < nsteps && cpu->step < s->steps; ++it) {
        const uint32_t step = cpu->step;
        if (cpu->pic) {
            hem_pic_gather_h(cpu->pic, cpu->H); /* H^{n-1/2} at the particles */
        }
        update_h(cpu, &L);
        if (s->nconf) {
            conformal_h(s, cpu->E, cpu->H);
        }
        if (s->tfsf) {
            tfsf_correct(s, cpu->H, cpu->inc_e, 1);
        }
        periodic_sync(s, cpu->H);
        if (s->tfsf) {
            inc_update_h(s, cpu->inc_e, cpu->inc_h);
        }
        if (cpu->pic) {
            hem_pic_advance(cpu->pic, cpu->E, cpu->H, cpu->J, step); /* J^{n+1/2} */
        }
        if (s->ndisp) {
            disp_pre(s, cpu->E, cpu->disp_p, cpu->disp_dp);
        }
        update_e(cpu, &L, cpu->pic ? cpu->J : NULL);
        if (s->ndisp) {
            disp_post(s, cpu->E, cpu->disp_dp);
        }
        if (s->tfsf) {
            tfsf_correct(s, cpu->E, cpu->inc_h, 0);
        }
        for (uint32_t q = 0; q < s->nsrc; ++q) {
            cpu->E[s->src_idx[q]] += s->src_wave[(size_t)step * s->nsrc + q];
        }
        periodic_sync(s, cpu->E);
        if (s->tfsf) {
            inc_update_e(s, cpu->inc_e, cpu->inc_h, step);
        }
        const double dft_w = s->dft_count ? hem_dft_weight(step, s->steps, s->dft_every) : 0.0;
        if (dft_w != 0.0) {
            dft_accumulate(s, cpu->E, cpu->H, cpu->dft, step, (float)dft_w);
        }
        for (uint32_t p = 0; p < s->nport; ++p) {
            float acc = 0.0f;
            for (uint32_t i = 0; i < s->port_cnt[p]; ++i) {
                acc += cpu->E[s->port_edge[s->port_off[p] + i]];
            }
            cpu->port_v[(size_t)step * s->nport + p] = acc * s->port_scale[p];
        }
        for (uint32_t p = 0; p < s->nprobe; ++p) {
            uint32_t code = s->probe_idx[p];
            float v = (code & HEM_PROBE_H_FLAG) ? cpu->H[code & ~HEM_PROBE_H_FLAG] : cpu->E[code];
            cpu->probe_out[(size_t)step * s->nprobe + p] = v;
        }
        cpu->step++;
    }
}
