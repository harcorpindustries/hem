/*
 * CPU reference implementation of the Yee update with CPML. Mirrors
 * shaders/fdtd.wgsl operation for operation; used to verify the GPU kernels
 * and for small runs.
 */
#include "fdtd/fdtd.h"

#include <stdlib.h>
#include <string.h>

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
    if (!cpu->E || !cpu->H || !cpu->psiE || !cpu->psiH || (s->nprobe && !cpu->probe_out)) {
        hem_fdtd_cpu_free(cpu);
        return -1;
    }
    return 0;
}

void hem_fdtd_cpu_free(HemFdtdCpu *cpu) {
    free(cpu->E);
    free(cpu->H);
    free(cpu->psiE);
    free(cpu->psiH);
    free(cpu->probe_out);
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
    size_t wx, wy, wz;              /* slab widths */
    size_t off[6];                  /* psi block offsets */
    const float *pe[3], *ph[3];     /* profile base per axis */
    float idx, idy, idz;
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
}

static void update_h(const HemFdtdSetup *s, const Layout *L, const float *E, float *H,
                     float *psi) {
    const uint32_t nx = L->nx, ny = L->ny, nz = L->nz;
    const size_t n = L->n, sxy = L->sxy;
    const float *Ex = E, *Ey = E + n, *Ez = E + 2 * n;
    float *Hx = H, *Hy = H + n, *Hz = H + 2 * n;
    for (uint32_t k = 0; k < nz; ++k) {
        const long sk = hem_pml_slot(k, nz, s->np[2]);
        const float *pz = L->ph[2] + 4 * (size_t)k;
        for (uint32_t j = 0; j < ny; ++j) {
            const long sj = hem_pml_slot(j, ny, s->np[1]);
            const float *py = L->ph[1] + 4 * (size_t)j;
            for (uint32_t i = 0; i < nx; ++i) {
                const long si = hem_pml_slot(i, nx, s->np[0]);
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
        }
    }
}

static void update_e(const HemFdtdSetup *s, const Layout *L, float *E, const float *H,
                     float *psi) {
    const uint32_t nx = L->nx, ny = L->ny, nz = L->nz;
    const size_t n = L->n, sxy = L->sxy;
    float *Ex = E, *Ey = E + n, *Ez = E + 2 * n;
    const float *Hx = H, *Hy = H + n, *Hz = H + 2 * n;
    for (uint32_t k = 0; k < nz; ++k) {
        const int ik = k > 0 && k + 1 < nz;
        const long sk = hem_pml_slot(k, nz, s->np[2]);
        const float *pz = L->pe[2] + 4 * (size_t)k;
        for (uint32_t j = 0; j < ny; ++j) {
            const int ij = j > 0 && j + 1 < ny;
            const long sj = hem_pml_slot(j, ny, s->np[1]);
            const float *py = L->pe[1] + 4 * (size_t)j;
            for (uint32_t i = 0; i < nx; ++i) {
                const int ii = i > 0 && i + 1 < nx;
                const long si = hem_pml_slot(i, nx, s->np[0]);
                const float *px = L->pe[0] + 4 * (size_t)i;
                const size_t c = i + nx * ((size_t)j + (size_t)ny * k);
                const size_t ix = (size_t)si + L->wx * ((size_t)j + (size_t)ny * k);
                const size_t iy = i + nx * ((size_t)sj + L->wy * k);
                const size_t iz = i + nx * ((size_t)j + (size_t)ny * (size_t)sk);
                const uint32_t m = s->mat_e[c];
                if (i + 1 < nx && ij && ik) {
                    const float *cf = &s->coef[(m & 0xFFu) * 4];
                    float ty = cpml((Hz[c] - Hz[c - nx]) * L->idy, py, psi, sj, L->off[2] + iy);
                    float tz = cpml((Hy[c] - Hy[c - sxy]) * L->idz, pz, psi, sk, L->off[4] + iz);
                    Ex[c] = cf[0] * Ex[c] + cf[1] * (ty - tz);
                }
                if (j + 1 < ny && ii && ik) {
                    const float *cf = &s->coef[((m >> 8) & 0xFFu) * 4];
                    float tz = cpml((Hx[c] - Hx[c - sxy]) * L->idz, pz, psi, sk, L->off[5] + iz);
                    float tx = cpml((Hz[c] - Hz[c - 1]) * L->idx, px, psi, si, L->off[0] + ix);
                    Ey[c] = cf[0] * Ey[c] + cf[1] * (tz - tx);
                }
                if (k + 1 < nz && ii && ij) {
                    const float *cf = &s->coef[((m >> 16) & 0xFFu) * 4];
                    float tx = cpml((Hy[c] - Hy[c - 1]) * L->idx, px, psi, si, L->off[1] + ix);
                    float ty = cpml((Hx[c] - Hx[c - nx]) * L->idy, py, psi, sj, L->off[3] + iy);
                    Ez[c] = cf[0] * Ez[c] + cf[1] * (tx - ty);
                }
            }
        }
    }
}

void hem_fdtd_cpu_run(HemFdtdCpu *cpu, uint32_t nsteps) {
    const HemFdtdSetup *s = cpu->s;
    Layout L;
    make_layout(s, &L);
    for (uint32_t it = 0; it < nsteps && cpu->step < s->steps; ++it) {
        const uint32_t step = cpu->step;
        update_h(s, &L, cpu->E, cpu->H, cpu->psiH);
        update_e(s, &L, cpu->E, cpu->H, cpu->psiE);
        for (uint32_t q = 0; q < s->nsrc; ++q) {
            cpu->E[s->src_idx[q]] += s->src_wave[(size_t)step * s->nsrc + q];
        }
        for (uint32_t p = 0; p < s->nprobe; ++p) {
            uint32_t code = s->probe_idx[p];
            float v = (code & HEM_PROBE_H_FLAG) ? cpu->H[code & ~HEM_PROBE_H_FLAG] : cpu->E[code];
            cpu->probe_out[(size_t)step * s->nprobe + p] = v;
        }
        cpu->step++;
    }
}
