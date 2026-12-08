/*
 * CPU reference implementation of the Yee update with CPML. Mirrors
 * shaders/fdtd.wgsl operation for operation; used to verify the GPU kernels
 * and for small runs.
 */
#include "fdtd/fdtd.h"
#include "fdtd/pic.h"

#include <math.h>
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
    if (s->pic) {
        cpu->pic = (HemPic *)calloc(1, sizeof *cpu->pic);
        cpu->J = (float *)calloc((size_t)(3 * s->n), sizeof(float));
        if (!cpu->pic || !cpu->J || hem_pic_init(cpu->pic, s->pic) != 0) {
            free(cpu->pic);
            cpu->pic = NULL;
            hem_fdtd_cpu_free(cpu);
            return -1;
        }
    }
    if (!cpu->E || !cpu->H || !cpu->psiE || !cpu->psiH || (s->nprobe && !cpu->probe_out) ||
        (s->tfsf && (!cpu->inc_e || !cpu->inc_h)) || (s->dft_count && !cpu->dft) ||
        (s->ndisp && (!cpu->disp_p || !cpu->disp_dp)) || (s->nport && !cpu->port_v)) {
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

static void update_h(const HemFdtdSetup *s, const Layout *L, const float *E, float *H, float *psi) {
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

/* E^{n+1} = Ca E^n + Cb (curl H^{n+1/2} - J^{n+1/2}); J is NULL without particles. */
static void update_e(const HemFdtdSetup *s, const Layout *L, float *E, const float *H, float *psi,
                     const float *J) {
    const uint32_t nx = L->nx, ny = L->ny, nz = L->nz;
    const size_t n = L->n, sxy = L->sxy;
    float *Ex = E, *Ey = E + n, *Ez = E + 2 * n;
    const float *Hx = H, *Hy = H + n, *Hz = H + 2 * n;
    const float *Jx = J, *Jy = J ? J + n : NULL, *Jz = J ? J + 2 * n : NULL;
    for (uint32_t k = 0; k < nz; ++k) {
        const int ik = (k > 0 || s->periodic[2]) && k + 1 < nz;
        const long sk = hem_pml_slot(k, nz, s->np[2]);
        const float *pz = L->pe[2] + 4 * (size_t)k;
        /* offset to the k-1 plane (wraps to nz-2 on a periodic axis) */
        const size_t okm = k > 0 ? sxy : (size_t)0 - sxy * (nz - 2);
        for (uint32_t j = 0; j < ny; ++j) {
            const int ij = (j > 0 || s->periodic[1]) && j + 1 < ny;
            const long sj = hem_pml_slot(j, ny, s->np[1]);
            const float *py = L->pe[1] + 4 * (size_t)j;
            const size_t ojm = j > 0 ? (size_t)nx : (size_t)0 - (size_t)nx * (ny - 2);
            for (uint32_t i = 0; i < nx; ++i) {
                const int ii = (i > 0 || s->periodic[0]) && i + 1 < nx;
                const size_t oim = i > 0 ? (size_t)1 : (size_t)0 - (size_t)(nx - 2);
                const long si = hem_pml_slot(i, nx, s->np[0]);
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
        }
    }
}

/* Copy node 0 onto node n-1 along every periodic axis (all three components). */
static void periodic_sync(const HemFdtdSetup *s, float *F) {
    if (!s->periodic[0] && !s->periodic[1] && !s->periodic[2]) {
        return;
    }
    const uint32_t n[3] = {s->nx, s->ny, s->nz};
    for (uint32_t k = 0; k < n[2]; ++k) {
        for (uint32_t j = 0; j < n[1]; ++j) {
            for (uint32_t i = 0; i < n[0]; ++i) {
                const uint32_t q[3] = {i, j, k};
                uint32_t src[3] = {i, j, k};
                int target = 0;
                for (int a = 0; a < 3; ++a) {
                    if (s->periodic[a] && q[a] == n[a] - 1) {
                        src[a] = 0;
                        target = 1;
                    }
                }
                if (!target) {
                    continue;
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

static int near_face(const HemFdtdSetup *s, const uint32_t q[3]) {
    for (int a = 0; a < 3; ++a) {
        const int32_t v = (int32_t)q[a];
        if ((s->tf_face_lo[a] >= 0 && v >= s->tf_face_lo[a] - 1 && v <= s->tf_face_lo[a] + 1) ||
            (s->tf_face_hi[a] >= 0 && v >= s->tf_face_hi[a] - 1 && v <= s->tf_face_hi[a] + 1)) {
            return 1;
        }
    }
    return 0;
}

/* TFSF consistency corrections. is_h selects the H pass (uses E_inc) or E pass (uses H_inc). */
static void tfsf_correct(const HemFdtdSetup *s, float *F, const float *inc, int is_h) {
    const float inv[3] = {(float)(1.0 / s->dx), (float)(1.0 / s->dy), (float)(1.0 / s->dz)};
    const uint32_t *mat = is_h ? s->mat_h : s->mat_e;
    for (uint32_t k = s->tf_rlo[2]; k <= s->tf_rhi[2]; ++k) {
        for (uint32_t j = s->tf_rlo[1]; j <= s->tf_rhi[1]; ++j) {
            for (uint32_t i = s->tf_rlo[0]; i <= s->tf_rhi[0]; ++i) {
                const uint32_t q[3] = {i, j, k};
                if (!near_face(s, q)) {
                    continue;
                }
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
                            acc += sg[t] * inv[ax[t]] * inc_value(s, inc, !is_h, comp[t], y2) *
                                   (float)(self - nb);
                        }
                    }
                    if (acc != 0.0f) {
                        const float *cf = &s->coef[((mat[c] >> (8 * a)) & 0xFFu) * 4];
                        F[(size_t)a * s->n + c] += is_h ? -cf[3] * acc : cf[1] * acc;
                    }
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
                           uint32_t step) {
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
            const float cr_e = cosf(ph_e), si_e = sinf(ph_e);
            const float cr_h = cosf(ph_h), si_h = sinf(ph_h);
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
        update_h(s, &L, cpu->E, cpu->H, cpu->psiH);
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
        update_e(s, &L, cpu->E, cpu->H, cpu->psiE, cpu->pic ? cpu->J : NULL);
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
        if (s->dft_count) {
            dft_accumulate(s, cpu->E, cpu->H, cpu->dft, step);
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
