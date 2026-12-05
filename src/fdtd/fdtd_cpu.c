/*
 * CPU reference implementation of the Yee update. Mirrors shaders/fdtd.wgsl
 * operation for operation; used to verify the GPU kernels and for small runs.
 */
#include "fdtd/fdtd.h"

#include <stdlib.h>
#include <string.h>

int hem_fdtd_cpu_init(HemFdtdCpu *cpu, const HemFdtdSetup *s) {
    memset(cpu, 0, sizeof *cpu);
    cpu->s = s;
    cpu->E = (float *)calloc((size_t)(3 * s->n), sizeof(float));
    cpu->H = (float *)calloc((size_t)(3 * s->n), sizeof(float));
    if (s->nprobe) {
        cpu->probe_out = (float *)calloc((size_t)s->steps * s->nprobe, sizeof(float));
    }
    if (!cpu->E || !cpu->H || (s->nprobe && !cpu->probe_out)) {
        hem_fdtd_cpu_free(cpu);
        return -1;
    }
    return 0;
}

void hem_fdtd_cpu_free(HemFdtdCpu *cpu) {
    free(cpu->E);
    free(cpu->H);
    free(cpu->probe_out);
    memset(cpu, 0, sizeof *cpu);
}

static void update_h(const HemFdtdSetup *s, const float *E, float *H) {
    const uint32_t nx = s->nx, ny = s->ny, nz = s->nz;
    const size_t n = (size_t)s->n, sxy = (size_t)nx * ny;
    const float idx = (float)(1.0 / s->dx), idy = (float)(1.0 / s->dy),
                idz = (float)(1.0 / s->dz);
    const float *Ex = E, *Ey = E + n, *Ez = E + 2 * n;
    float *Hx = H, *Hy = H + n, *Hz = H + 2 * n;
    for (uint32_t k = 0; k < nz; ++k) {
        for (uint32_t j = 0; j < ny; ++j) {
            for (uint32_t i = 0; i < nx; ++i) {
                size_t c = i + nx * ((size_t)j + (size_t)ny * k);
                uint32_t m = s->mat_h[c];
                if (j + 1 < ny && k + 1 < nz) {
                    const float *cf = &s->coef[(m & 0xFFu) * 4];
                    float curl = (Ez[c + nx] - Ez[c]) * idy - (Ey[c + sxy] - Ey[c]) * idz;
                    Hx[c] = cf[2] * Hx[c] - cf[3] * curl;
                }
                if (i + 1 < nx && k + 1 < nz) {
                    const float *cf = &s->coef[((m >> 8) & 0xFFu) * 4];
                    float curl = (Ex[c + sxy] - Ex[c]) * idz - (Ez[c + 1] - Ez[c]) * idx;
                    Hy[c] = cf[2] * Hy[c] - cf[3] * curl;
                }
                if (i + 1 < nx && j + 1 < ny) {
                    const float *cf = &s->coef[((m >> 16) & 0xFFu) * 4];
                    float curl = (Ey[c + 1] - Ey[c]) * idx - (Ex[c + nx] - Ex[c]) * idy;
                    Hz[c] = cf[2] * Hz[c] - cf[3] * curl;
                }
            }
        }
    }
}

static void update_e(const HemFdtdSetup *s, float *E, const float *H) {
    const uint32_t nx = s->nx, ny = s->ny, nz = s->nz;
    const size_t n = (size_t)s->n, sxy = (size_t)nx * ny;
    const float idx = (float)(1.0 / s->dx), idy = (float)(1.0 / s->dy),
                idz = (float)(1.0 / s->dz);
    float *Ex = E, *Ey = E + n, *Ez = E + 2 * n;
    const float *Hx = H, *Hy = H + n, *Hz = H + 2 * n;
    for (uint32_t k = 0; k < nz; ++k) {
        const int ik = k > 0 && k + 1 < nz;
        for (uint32_t j = 0; j < ny; ++j) {
            const int ij = j > 0 && j + 1 < ny;
            for (uint32_t i = 0; i < nx; ++i) {
                const int ii = i > 0 && i + 1 < nx;
                size_t c = i + nx * ((size_t)j + (size_t)ny * k);
                uint32_t m = s->mat_e[c];
                if (i + 1 < nx && ij && ik) {
                    const float *cf = &s->coef[(m & 0xFFu) * 4];
                    float curl = (Hz[c] - Hz[c - nx]) * idy - (Hy[c] - Hy[c - sxy]) * idz;
                    Ex[c] = cf[0] * Ex[c] + cf[1] * curl;
                }
                if (j + 1 < ny && ii && ik) {
                    const float *cf = &s->coef[((m >> 8) & 0xFFu) * 4];
                    float curl = (Hx[c] - Hx[c - sxy]) * idz - (Hz[c] - Hz[c - 1]) * idx;
                    Ey[c] = cf[0] * Ey[c] + cf[1] * curl;
                }
                if (k + 1 < nz && ii && ij) {
                    const float *cf = &s->coef[((m >> 16) & 0xFFu) * 4];
                    float curl = (Hy[c] - Hy[c - 1]) * idx - (Hx[c] - Hx[c - nx]) * idy;
                    Ez[c] = cf[0] * Ez[c] + cf[1] * curl;
                }
            }
        }
    }
}

void hem_fdtd_cpu_run(HemFdtdCpu *cpu, uint32_t nsteps) {
    const HemFdtdSetup *s = cpu->s;
    for (uint32_t it = 0; it < nsteps && cpu->step < s->steps; ++it) {
        const uint32_t step = cpu->step;
        update_h(s, cpu->E, cpu->H);
        update_e(s, cpu->E, cpu->H);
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
