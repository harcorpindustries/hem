/*
 * Linear acoustics on the CPU in double precision: the reference for the GPU kernels
 * (shaders/acoustics.wgsl), which do the same arithmetic in the same order.
 */
#include "acoustics/acoustics.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

size_t ac_state_doubles(const AcModel *m) {
    return 2 * m->ncell + m->nface + (size_t)m->npole * m->ncell +
           (m->has_cpml ? 3 * m->ncell + m->nface : 0) + (m->has_xi ? m->nface : 0);
}

int ac_state_alloc(AcState *st, const AcModel *m) {
    memset(st, 0, sizeof *st);
    const size_t total = ac_state_doubles(m) + (size_t)m->ntarget;
    double *b = (double *)calloc(total ? total : 1, sizeof(double));
    if (!b) {
        return -1;
    }
    st->p = b;
    st->p_prev = st->p + m->ncell;
    st->v = st->p_prev + m->ncell;
    st->r = st->v + m->nface;
    double *next = st->r + (size_t)m->npole * m->ncell;
    if (m->has_cpml) {
        st->psi_p = next;
        st->psi_v = st->psi_p + 3 * m->ncell;
        next = st->psi_v + m->nface;
    }
    if (m->has_xi) {
        st->xi = next;
        next += m->nface;
    }
    st->tmp = next;
    return 0;
}

void ac_state_free(AcState *st) {
    free(st->p);
    memset(st, 0, sizeof *st);
}

void ac_source_values(const AcConfig *cfg, double t_n, double dt, double *amp_v, double *amp_p) {
    for (int k = 0; k < cfg->nsrc; ++k) {
        const AcSourceDef *d = &cfg->src[k];
        amp_v[k] = amp_p[k] = 0.0;
        switch (d->kind) {
        case AC_SRC_DIPOLE: /* a force at t_n, in the velocity update */
            amp_v[k] = d->amplitude * ac_signal_value(&d->sig, t_n, dt);
            break;
        case AC_SRC_PISTON: /* the velocity at t_n+1/2 */
            amp_v[k] = d->amplitude * ac_signal_value(&d->sig, t_n + 0.5 * dt, dt);
            break;
        case AC_SRC_MONOPOLE: /* a flow over the step, at t_n+1/2 */
        case AC_SRC_PLANE:
            amp_p[k] = d->amplitude * ac_signal_value(&d->sig, t_n + 0.5 * dt, dt);
            break;
        case AC_SRC_PRESSURE: /* the pressure at t_n+1 */
            amp_p[k] = d->amplitude * ac_signal_value(&d->sig, t_n + dt, dt);
            break;
        }
    }
}

/* The cells on both sides of face (i, j, k) of axis a: lower and upper, -1 where there is none
 * (periodic axes wrap). */
static void face_cells(const AcModel *m, int a, const uint32_t ijk[3], long *lo, long *up) {
    uint32_t c[3] = {ijk[0], ijk[1], ijk[2]};
    const uint32_t na = m->n[a];
    const int wrap = (m->periodic >> a) & 1u;
    *lo = -1;
    *up = -1;
    if (ijk[a] > 0 || wrap) {
        c[a] = ijk[a] > 0 ? ijk[a] - 1 : na - 1;
        *lo = (long)((size_t)c[0] + (size_t)m->n[0] * ((size_t)c[1] + (size_t)m->n[1] * c[2]));
    }
    if (ijk[a] < na || wrap) {
        c[a] = ijk[a] < na ? ijk[a] : 0;
        *up = (long)((size_t)c[0] + (size_t)m->n[0] * ((size_t)c[1] + (size_t)m->n[1] * c[2]));
    }
}

static void update_face(const AcModel *m, AcState *st, int a, const uint32_t ijk[3], size_t f) {
    long lo, up;
    face_cells(m, a, ijk, &lo, &up);
    const int mlo = lo >= 0 && m->cell_medium[lo] >= 0;
    const int mup = up >= 0 && m->cell_medium[up] >= 0;
    const double dt = m->dt, h = m->h[a];
    if (mlo && mup) {
        double g = (st->p[up] - st->p[lo]) / h;
        if (m->has_cpml) {
            const double *pr = m->cpml_f[a] + 3 * (size_t)ijk[a];
            st->psi_v[f] = pr[0] * st->psi_v[f] + pr[1] * g;
            g = pr[2] * g + st->psi_v[f];
        }
        const double rho = 0.5 * (m->rho[lo] + m->rho[up]);
        const double sg = 0.25 * dt * (m->sigma[lo] + m->sigma[up]);
        st->v[f] = ((1.0 - sg) * st->v[f] - dt / rho * g) / (1.0 + sg);
        return;
    }
    if (!mlo && !mup) {
        st->v[f] = 0.0;
        return;
    }
    /* a boundary face: the medium on one side; s = +1 when the wall is on the + side */
    const long q = mlo ? lo : up;
    const double s = mlo ? 1.0 : -1.0;
    const long other = mlo ? up : lo;
    const int slot = other >= 0 ? -1 - m->cell_mat[other] : 2 * a + (mlo ? 1 : 0);
    const AcBoundary *bc = &m->slot[slot];
    if (bc->type != AC_BC_IMPEDANCE) {
        st->v[f] = 0.0;
        return;
    }
    const double rho = m->rho[q];
    const double u = s * st->v[f];
    const double xi = m->has_xi ? st->xi[f] : 0.0;
    const double ca = rho / dt + (bc->r + 2.0 * bc->m / dt) / h;
    const double cb = rho / dt - (bc->r - 2.0 * bc->m / dt) / h;
    const double un = (cb * u + (2.0 / h) * (st->p[q] - bc->k * xi)) / ca;
    if (m->has_xi) {
        st->xi[f] = xi + dt * un;
    }
    st->v[f] = s * un;
}

static void update_cell(const AcModel *m, AcState *st, const uint32_t ijk[3], size_t q) {
    if (m->cell_medium[q] < 0) {
        st->p[q] = 0.0;
        return;
    }
    const double dt = m->dt;
    double div = 0.0;
    for (int a = 0; a < 3; ++a) {
        const uint32_t d0 = m->n[0] + (a == 0), d1 = m->n[1] + (a == 1);
        uint32_t c[3] = {ijk[0], ijk[1], ijk[2]};
        const size_t flo =
            m->foff[a] + (size_t)c[0] + (size_t)d0 * ((size_t)c[1] + (size_t)d1 * c[2]);
        c[a] += 1;
        const size_t fup =
            m->foff[a] + (size_t)c[0] + (size_t)d0 * ((size_t)c[1] + (size_t)d1 * c[2]);
        double d = (st->v[fup] - st->v[flo]) / m->h[a];
        if (m->has_cpml) {
            const double *pr = m->cpml_c[a] + 3 * (size_t)ijk[a];
            double *psi = st->psi_p + (size_t)a * m->ncell + q;
            *psi = pr[0] * *psi + pr[1] * d;
            d = pr[2] * d + *psi;
        }
        div += d;
    }
    const double k0 = m->kmod[q];
    double rel = 0.0;
    for (int k = 0; k < m->npole; ++k) {
        const size_t at = (size_t)k * m->ncell + q;
        const double rn = m->pole_e[at] * st->r[at] - m->pole_t[at] * div;
        rel += m->pole_eps[at] * k0 * (rn - st->r[at]);
        st->r[at] = rn;
    }
    const double sg = 0.5 * dt * m->sigma[q];
    st->p[q] = ((1.0 - sg) * st->p[q] - dt * k0 * div + rel) / (1.0 + sg);
}

/* Density at a face (the mean of the media on both sides; one side's at a boundary). */
static double face_rho(const AcModel *m, size_t f) {
    int a = 0;
    while (a < 2 && f >= m->foff[a + 1]) {
        ++a;
    }
    const uint32_t d0 = m->n[0] + (a == 0), d1 = m->n[1] + (a == 1);
    size_t r = f - m->foff[a];
    uint32_t ijk[3];
    ijk[0] = (uint32_t)(r % d0);
    r /= d0;
    ijk[1] = (uint32_t)(r % d1);
    ijk[2] = (uint32_t)(r / d1);
    long lo, up;
    face_cells(m, a, ijk, &lo, &up);
    const int mlo = lo >= 0 && m->cell_medium[lo] >= 0;
    const int mup = up >= 0 && m->cell_medium[up] >= 0;
    if (mlo && mup) {
        return 0.5 * (m->rho[lo] + m->rho[up]);
    }
    return mlo ? m->rho[lo] : mup ? m->rho[up] : 0.0;
}

void ac_cpu_step(const AcModel *m, AcState *st, const double *amp_v, const double *amp_p,
                 const double *amp_p_prev, double *work) {
    const double dt = m->dt;
    /* velocity at the soft force targets before the step (energy put in) */
    for (int t = 0; t < m->ntarget; ++t) {
        const AcTarget *tg = &m->target[t];
        st->tmp[t] = tg->face ? st->v[tg->index] : 0.0;
    }
    for (int a = 0; a < 3; ++a) {
        const uint32_t d[3] = {m->n[0] + (a == 0), m->n[1] + (a == 1), m->n[2] + (a == 2)};
        size_t f = m->foff[a];
        uint32_t ijk[3];
        for (ijk[2] = 0; ijk[2] < d[2]; ++ijk[2]) {
            for (ijk[1] = 0; ijk[1] < d[1]; ++ijk[1]) {
                for (ijk[0] = 0; ijk[0] < d[0]; ++ijk[0], ++f) {
                    update_face(m, st, a, ijk, f);
                }
            }
        }
    }
    for (int t = 0; t < m->ntarget; ++t) {
        const AcTarget *tg = &m->target[t];
        if (!tg->face) {
            continue;
        }
        double sum = 0.0;
        for (uint32_t c = 0; c < tg->count; ++c) {
            const AcContribution *k = &m->contrib[tg->first + c];
            sum += k->weight * amp_v[k->source];
        }
        if (tg->hard) {
            st->v[tg->index] = sum;
        } else {
            const double rho = face_rho(m, tg->index);
            if (rho > 0.0) {
                st->v[tg->index] += dt / rho * sum;
                if (work) {
                    *work += dt * m->vol * sum * 0.5 * (st->tmp[t] + st->v[tg->index]);
                }
            }
        }
    }
    memcpy(st->p_prev, st->p, m->ncell * sizeof(double));
    size_t q = 0;
    uint32_t ijk[3];
    for (ijk[2] = 0; ijk[2] < m->n[2]; ++ijk[2]) {
        for (ijk[1] = 0; ijk[1] < m->n[1]; ++ijk[1]) {
            for (ijk[0] = 0; ijk[0] < m->n[0]; ++ijk[0], ++q) {
                update_cell(m, st, ijk, q);
            }
        }
    }
    for (int t = 0; t < m->ntarget; ++t) {
        const AcTarget *tg = &m->target[t];
        if (tg->face) {
            continue;
        }
        double sum = 0.0, prev = 0.0;
        for (uint32_t c = 0; c < tg->count; ++c) {
            const AcContribution *k = &m->contrib[tg->first + c];
            sum += k->weight * amp_p[k->source];
            prev += k->weight * (amp_p_prev ? amp_p_prev[k->source] : 0.0);
        }
        if (tg->hard) {
            st->p[tg->index] = sum;
        } else {
            st->p[tg->index] += dt * m->kmod[tg->index] * sum;
            if (work) {
                *work += dt * m->vol * st->p_prev[tg->index] * 0.5 * (prev + sum);
            }
        }
    }
}

double ac_probe_value(const AcModel *m, const double *p, int probe) {
    const AcProbePoint *pp = &m->probe[probe];
    double v = 0.0;
    for (int c = 0; c < 8; ++c) {
        v += pp->w[c] * p[pp->cell[c]];
    }
    return v;
}

void ac_cell_velocity(const AcModel *m, const double *v, size_t q, double out[3]) {
    const uint32_t i = (uint32_t)(q % m->n[0]);
    const uint32_t j = (uint32_t)((q / m->n[0]) % m->n[1]);
    const uint32_t k = (uint32_t)(q / ((size_t)m->n[0] * m->n[1]));
    for (int a = 0; a < 3; ++a) {
        const uint32_t d0 = m->n[0] + (a == 0), d1 = m->n[1] + (a == 1);
        uint32_t c[3] = {i, j, k};
        const size_t flo =
            m->foff[a] + (size_t)c[0] + (size_t)d0 * ((size_t)c[1] + (size_t)d1 * c[2]);
        c[a] += 1;
        const size_t fup =
            m->foff[a] + (size_t)c[0] + (size_t)d0 * ((size_t)c[1] + (size_t)d1 * c[2]);
        out[a] = 0.5 * (v[flo] + v[fup]);
    }
}

double ac_energy(const AcModel *m, const AcState *st) {
    /* H = sum p^n p^n+1 / (2 K) V + sum rho_f v^2 / 2 V_f: constant in a closed lossless box */
    double e = 0.0;
    for (size_t q = 0; q < m->ncell; ++q) {
        if (m->cell_medium[q] >= 0) {
            e += st->p_prev[q] * st->p[q] / (2.0 * m->kmod[q]) * m->vol;
        }
    }
    for (int a = 0; a < 3; ++a) {
        const uint32_t d[3] = {m->n[0] + (a == 0), m->n[1] + (a == 1), m->n[2] + (a == 2)};
        size_t f = m->foff[a];
        uint32_t ijk[3];
        for (ijk[2] = 0; ijk[2] < d[2]; ++ijk[2]) {
            for (ijk[1] = 0; ijk[1] < d[1]; ++ijk[1]) {
                for (ijk[0] = 0; ijk[0] < d[0]; ++ijk[0], ++f) {
                    const double v = st->v[f];
                    if (v == 0.0) {
                        continue;
                    }
                    long lo, up;
                    face_cells(m, a, ijk, &lo, &up);
                    const int mlo = lo >= 0 && m->cell_medium[lo] >= 0;
                    const int mup = up >= 0 && m->cell_medium[up] >= 0;
                    if (mlo && mup) {
                        /* a wrapped face is stored twice: count it once */
                        if (ijk[a] == m->n[a] && ((m->periodic >> a) & 1u)) {
                            continue;
                        }
                        e += 0.25 * (m->rho[lo] + m->rho[up]) * v * v * m->vol;
                    } else if (mlo || mup) {
                        e += 0.25 * m->rho[mlo ? lo : up] * v * v * m->vol; /* half a cell */
                    }
                }
            }
        }
    }
    return e;
}
