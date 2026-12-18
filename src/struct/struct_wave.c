/*
 * Elastodynamics on the CPU in double precision: the reference for the GPU kernels
 * (shaders/struct.wgsl), which do the same arithmetic in the same order.
 *
 * Padded index p = i + s1 j + s2 k over (nx+1)(ny+1)(nz+1) points; the point (i, j, k) of each
 * family sits at
 *   normal stresses   (i+1/2, j+1/2, k+1/2) h   i < nx, j < ny, k < nz (cell centres)
 *   v_x               (i,     j+1/2, k+1/2) h   i <= nx
 *   v_y               (i+1/2, j,     k+1/2) h   j <= ny
 *   v_z               (i+1/2, j+1/2, k    ) h   k <= nz
 *   sigma_yz          (i+1/2, j,     k    ) h   (edges along x)
 *   sigma_xz          (i,     j+1/2, k    ) h   (edges along y)
 *   sigma_xy          (i,     j,     k+1/2) h   (edges along z)
 * A shear stress on a face of the box reads the tangential velocity half a cell outside as
 * vimg times the one inside (a fixed face: -1, so the wall does not move); on free and
 * symmetry faces its shear modulus is zero and it stays zero.
 *
 * Time levels: the stresses at half steps, the velocities at whole steps. A step takes
 * sigma^(n-1/2) -> sigma^(n+1/2) from v^n, then v^n -> v^(n+1) from sigma^(n+1/2); after it the
 * state holds sigma^(n+1/2), v_prev = v^n, v = v^(n+1). The energy
 *   E = 1/2 sum m v^n . v^(n+1) + 1/2 sum V sigma : S : sigma
 * is then exactly conserved without sources and losses.
 */
#include "struct/struct.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

size_t sm_state_doubles(const SmModel *m) {
    return m->np * (3 + 3 + 3 + 6 + 6 * (size_t)m->nmech + (m->has_cpml ? 18u : 0u));
}

int sm_state_alloc(SmState *st, const SmModel *m) {
    memset(st, 0, sizeof *st);
    const size_t total = sm_state_doubles(m);
    double *b = (double *)calloc(total ? total : 1, sizeof(double));
    if (!b) {
        return -1;
    }
    const size_t np = m->np;
    st->v = b;
    st->v_prev = st->v + 3 * np;
    st->u = st->v_prev + 3 * np;
    st->s = st->u + 3 * np;
    st->r = st->s + 6 * np;
    double *next = st->r + 6 * (size_t)m->nmech * np;
    if (m->has_cpml) {
        st->psi_v = next;
        st->psi_s = st->psi_v + 9 * np;
    }
    return 0;
}

void sm_state_free(SmState *st) {
    free(st->v);
    memset(st, 0, sizeof *st);
}

void sm_source_values(const SmConfig *cfg, double t_n, double dt, double *amp_v, double *amp_s) {
    const double t = t_n + 0.5 * dt;
    for (int k = 0; k < cfg->nsrc; ++k) {
        const SmSourceDef *d = &cfg->src[k];
        const double v = d->amplitude * hem_signal_value(&d->sig, t, dt);
        const int on_velocity =
            d->kind == SM_SRC_FORCE || d->kind == SM_SRC_TRANSDUCER || d->kind == SM_SRC_PLANE;
        amp_v[k] = on_velocity ? v : 0.0;
        amp_s[k] = on_velocity ? 0.0 : v;
    }
}

/* The CPML-corrected derivative: d / kappa + psi, psi <- b psi + a d (prof: b, a, 1/kappa). */
static double cpml(const double *prof, double *psi, double d) {
    *psi = prof[0] * *psi + prof[1] * d;
    return d * prof[2] + *psi;
}

/* A tangential velocity across the low or high face of axis a: inside, or mirrored. */
static double vt(const SmModel *m, const double *v, long i, long j, long k, int a, size_t p) {
    const long c = a == 0 ? i : (a == 1 ? j : k);
    if (c < 0) {
        return m->vimg[2 * a] * v[p + m->s[a]];
    }
    if (c >= (long)m->n[a]) {
        return m->vimg[2 * a + 1] * v[p - m->s[a]];
    }
    return v[p];
}

/* ------------------------------------------------------------------ stress update */

static void stress_update(const SmModel *m, SmState *st) {
    const size_t np = m->np;
    const double dt = m->dt;
    const double ih[3] = {1.0 / m->h[0], 1.0 / m->h[1], 1.0 / m->h[2]};
    const double *vx = st->v, *vy = st->v + np, *vz = st->v + 2 * np;
    double *s = st->s;
    const int L = m->nmech;
    for (long k = 0; k <= (long)m->n[2]; ++k) {
        for (long j = 0; j <= (long)m->n[1]; ++j) {
            for (long i = 0; i <= (long)m->n[0]; ++i) {
                const size_t p = (size_t)i + m->s[1] * (size_t)j + m->s[2] * (size_t)k;
                /* normal stresses at the cell centre */
                if (i < (long)m->n[0] && j < (long)m->n[1] && k < (long)m->n[2] && m->mu[p] > 0.0) {
                    double dx = (vx[p + 1] - vx[p]) * ih[0];
                    double dy = (vy[p + m->s[1]] - vy[p]) * ih[1];
                    double dz = (vz[p + m->s[2]] - vz[p]) * ih[2];
                    if (m->has_cpml) {
                        dx = cpml(m->cpml_h[0] + 3 * i, &st->psi_s[p], dx);
                        dy = cpml(m->cpml_h[1] + 3 * j, &st->psi_s[np + p], dy);
                        dz = cpml(m->cpml_h[2] + 3 * k, &st->psi_s[2 * np + p], dz);
                    }
                    const double th = dx + dy + dz;
                    const double lam = m->lam[p], mu2 = 2.0 * m->mu[p];
                    double rs[3] = {0.0, 0.0, 0.0};
                    const double e[3] = {dx, dy, dz};
                    for (int l = 0; l < L; ++l) {
                        const double yp = m->yp[(size_t)l * np + p];
                        const double ys2 = 2.0 * m->ys[(size_t)l * np + p];
                        for (int c = 0; c < 3; ++c) {
                            double *r = &st->r[((size_t)l * 6 + (size_t)c) * np + p];
                            const double old = *r;
                            *r = m->ra[l] * old + m->rb[l] * (yp * th - ys2 * (th - e[c]));
                            rs[c] += 0.5 * (old + *r);
                        }
                    }
                    for (int c = 0; c < 3; ++c) {
                        s[(size_t)c * np + p] += dt * (lam * th + mu2 * e[c] - rs[c]);
                    }
                }
                /* shear stresses on the edges: yz along x, xz along y, xy along z */
                for (int e = 0; e < 3; ++e) {
                    const double mu = m->mue[e][p];
                    if (!(mu > 0.0)) {
                        continue;
                    }
                    /* sigma_ab with {a, b} the two axes other than e: d v_a / d b + d v_b / d a */
                    const int a = (e + 1) % 3, b = (e + 2) % 3;
                    const double *va = st->v + (size_t)a * np, *vb = st->v + (size_t)b * np;
                    const long ijk[3] = {i, j, k};
                    long lo[3] = {i, j, k};
                    lo[b] -= 1;
                    const double vab = vt(m, va, lo[0], lo[1], lo[2], b, p - m->s[b]);
                    double d1 = (vt(m, va, i, j, k, b, p) - vab) * ih[b];
                    long lo2[3] = {i, j, k};
                    lo2[a] -= 1;
                    const double vba = vt(m, vb, lo2[0], lo2[1], lo2[2], a, p - m->s[a]);
                    double d2 = (vt(m, vb, i, j, k, a, p) - vba) * ih[a];
                    if (m->has_cpml) {
                        d1 = cpml(m->cpml_i[b] + 3 * ijk[b],
                                  &st->psi_s[(3 + 2 * (size_t)e) * np + p], d1);
                        d2 = cpml(m->cpml_i[a] + 3 * ijk[a],
                                  &st->psi_s[(4 + 2 * (size_t)e) * np + p], d2);
                    }
                    const double g = d1 + d2;
                    double rs = 0.0;
                    for (int l = 0; l < L; ++l) {
                        double *r = &st->r[((size_t)l * 6 + 3 + (size_t)e) * np + p];
                        const double old = *r;
                        *r = m->ra[l] * old + m->rb[l] * m->yse[e][(size_t)l * np + p] * g;
                        rs += 0.5 * (old + *r);
                    }
                    s[(3 + (size_t)e) * np + p] += dt * (mu * g - rs);
                }
            }
        }
    }
}

/* ------------------------------------------------------------------ velocity update */

static void velocity_update(const SmModel *m, SmState *st) {
    const size_t np = m->np;
    const double dt = m->dt;
    const double ih[3] = {1.0 / m->h[0], 1.0 / m->h[1], 1.0 / m->h[2]};
    const double *s = st->s;
    for (long k = 0; k <= (long)m->n[2]; ++k) {
        for (long j = 0; j <= (long)m->n[1]; ++j) {
            for (long i = 0; i <= (long)m->n[0]; ++i) {
                const size_t p = (size_t)i + m->s[1] * (size_t)j + m->s[2] * (size_t)k;
                const long ijk[3] = {i, j, k};
                for (int c = 0; c < 3; ++c) {
                    const double ir = m->irho[c][p];
                    if (!(ir > 0.0)) {
                        continue;
                    }
                    /* d sigma_cc / d c (normal stress, cells on both sides: missing ones are 0) */
                    const double *sn = s + (size_t)c * np;
                    const double up = ijk[c] < (long)m->n[c] ? sn[p] : 0.0;
                    const double dn = ijk[c] > 0 ? sn[p - m->s[c]] : 0.0;
                    double d[3];
                    d[c] = (up - dn) * ih[c];
                    /* the shear stresses sigma_cb on the edges at +b and the point */
                    for (int t = 1; t < 3; ++t) {
                        const int b = (c + t) % 3;
                        const int e = 3 - c - b; /* the edge family of the pair {c, b} */
                        const double *se = s + (3 + (size_t)e) * np;
                        d[b] = (se[p + m->s[b]] - se[p]) * ih[b];
                    }
                    if (m->has_cpml) {
                        for (int a = 0; a < 3; ++a) {
                            const double *prof =
                                (a == c ? m->cpml_i[a] : m->cpml_h[a]) + 3 * ijk[a];
                            d[a] =
                                cpml(prof, &st->psi_v[(3 * (size_t)c + (size_t)a) * np + p], d[a]);
                        }
                    }
                    st->v[(size_t)c * np + p] += dt * ir * (d[0] + d[1] + d[2]);
                }
            }
        }
    }
}

/* ------------------------------------------------------------------ energy */

/* The compliance energy density of normal stresses s with unrelaxed lambda, mu: 1/2 s . S s. */
static double normal_energy(double lam, double mu, const double s[3]) {
    const double E = mu * (3.0 * lam + 2.0 * mu) / (lam + mu);
    const double nu = lam / (2.0 * (lam + mu));
    double w = 0.0;
    for (int c = 0; c < 3; ++c) {
        const double e = (s[c] - nu * (s[(c + 1) % 3] + s[(c + 2) % 3])) / E;
        w += s[c] * e;
    }
    return 0.5 * w;
}

/* The share of an edge (or face) point lying on faces of the box: 1/2 per face it lies on. */
static double share(const SmModel *m, const long ijk[3], int a) {
    return ijk[a] == 0 || ijk[a] == (long)m->n[a] ? 0.5 : 1.0;
}

double sm_energy(const SmModel *m, const SmState *st) {
    const size_t np = m->np;
    double kin = 0.0, pot = 0.0;
    for (long k = 0; k <= (long)m->n[2]; ++k) {
        for (long j = 0; j <= (long)m->n[1]; ++j) {
            for (long i = 0; i <= (long)m->n[0]; ++i) {
                const size_t p = (size_t)i + m->s[1] * (size_t)j + m->s[2] * (size_t)k;
                const long ijk[3] = {i, j, k};
                for (int c = 0; c < 3; ++c) {
                    const double ir = m->irho[c][p];
                    if (ir > 0.0) {
                        kin += st->v_prev[(size_t)c * np + p] * st->v[(size_t)c * np + p] / ir;
                    }
                }
                if (m->mu[p] > 0.0 && i < (long)m->n[0] && j < (long)m->n[1] && k < (long)m->n[2]) {
                    const double sn[3] = {st->s[p], st->s[np + p], st->s[2 * np + p]};
                    pot += normal_energy(m->lam[p], m->mu[p], sn);
                }
                for (int e = 0; e < 3; ++e) {
                    const double mu = m->mue[e][p];
                    if (mu > 0.0) {
                        const double sv = st->s[(3 + (size_t)e) * np + p];
                        const double w = share(m, ijk, (e + 1) % 3) * share(m, ijk, (e + 2) % 3);
                        pot += w * 0.5 * sv * sv / mu;
                    }
                }
            }
        }
    }
    return m->vol * (0.5 * kin + pot);
}

/* ------------------------------------------------------------------ step */

void sm_cpu_step(const SmModel *m, SmState *st, const double *amp_v, const double *amp_v_prev,
                 const double *amp_s, const double *amp_s_prev, double *work) {
    const size_t np = m->np;
    /* stresses: sigma^(n+1/2) from v^n, then the moment sources' change; the work of a change
     * dS is 1/2 V dS . S (sigma^(n-1/2) + sigma^(n+1/2)), so the targets' stresses before the
     * update are kept */
    double *pre =
        work && m->ntarget ? (double *)malloc(3 * (size_t)m->ntarget * sizeof(double)) : NULL;
    for (int t = 0; pre && t < m->ntarget; ++t) {
        const SmTarget *tg = &m->target[t];
        for (int q = 0; q < 3; ++q) {
            const size_t comp = tg->comp == 3 ? (size_t)q : (tg->comp >= 4 ? tg->comp - 1 : 0);
            pre[3 * t + q] = tg->comp >= 3 ? st->s[comp * np + tg->index] : 0.0;
        }
    }
    stress_update(m, st);
    for (int t = 0; t < m->ntarget; ++t) {
        const SmTarget *tg = &m->target[t];
        if (tg->comp < 3) {
            continue;
        }
        const size_t p = tg->index;
        double inc[3] = {0.0, 0.0, 0.0};
        for (uint32_t c = 0; c < tg->count; ++c) {
            const SmContribution *k = &m->contrib[tg->first + c];
            const double dM = amp_s[k->source] - (amp_s_prev ? amp_s_prev[k->source] : 0.0);
            for (int q = 0; q < 3; ++q) {
                inc[q] += k->w[q] * dM;
            }
        }
        if (tg->comp == 3) {
            double after[3];
            for (int q = 0; q < 3; ++q) {
                after[q] = st->s[(size_t)q * np + p] + inc[q];
                st->s[(size_t)q * np + p] = after[q];
            }
            if (pre) {
                const double *before = pre + 3 * t;
                /* 1/2 V inc . S (before + after) */
                const double lam = m->lam[p], mu = m->mu[p];
                const double E = mu * (3.0 * lam + 2.0 * mu) / (lam + mu);
                const double nu = lam / (2.0 * (lam + mu));
                double w = 0.0;
                for (int q = 0; q < 3; ++q) {
                    const double sum = before[q] + after[q];
                    const double oth = before[(q + 1) % 3] + after[(q + 1) % 3] +
                                       before[(q + 2) % 3] + after[(q + 2) % 3];
                    w += inc[q] * (sum - nu * oth) / E;
                }
                *work += 0.5 * m->vol * w;
            }
        } else {
            const int e = (int)tg->comp - 4;
            double *sv = &st->s[(3 + (size_t)e) * np + p];
            *sv += inc[0];
            if (pre) {
                *work += 0.5 * m->vol * inc[0] * (pre[3 * t] + *sv) / m->mue[e][p];
            }
        }
    }
    free(pre);
    /* velocities: v^(n+1) from sigma^(n+1/2), then the forces */
    memcpy(st->v_prev, st->v, 3 * np * sizeof(double));
    velocity_update(m, st);
    for (int t = 0; t < m->ntarget; ++t) {
        const SmTarget *tg = &m->target[t];
        if (tg->comp >= 3) {
            continue;
        }
        const size_t p = (size_t)tg->comp * np + tg->index;
        double now = 0.0, before = 0.0;
        for (uint32_t c = 0; c < tg->count; ++c) {
            const SmContribution *k = &m->contrib[tg->first + c];
            now += k->w[0] * amp_v[k->source];
            before += k->w[0] * (amp_v_prev ? amp_v_prev[k->source] : 0.0);
        }
        st->v[p] += now;
        if (work) {
            /* 1/2 m v^n (dv^(n+1/2) + dv^(n-1/2)) */
            *work += 0.5 * m->vol / m->irho[tg->comp][tg->index] * st->v_prev[p] * (now + before);
        }
    }
    /* displacements, trapezoidal in time */
    for (size_t q = 0; q < 3 * np; ++q) {
        st->u[q] += 0.5 * m->dt * (st->v_prev[q] + st->v[q]);
    }
}

/* ------------------------------------------------------------------ probes and cells */

void sm_probe_value(const SmModel *m, const SmState *st, int probe, double vel[3], double disp[3]) {
    const SmProbePoint *pp = &m->probe[probe];
    for (int c = 0; c < 3; ++c) {
        double v = 0.0, u = 0.0;
        for (int q = 0; q < 8; ++q) {
            const size_t i = (size_t)c * m->np + pp->idx[c][q];
            v += pp->w[c][q] * st->v[i];
            u += pp->w[c][q] * st->u[i];
        }
        vel[c] = v;
        disp[c] = u;
    }
}

void sm_cell_values(const SmModel *m, const SmState *st, size_t cell, double u[3], double v[3],
                    double s[6], double *von_mises) {
    const size_t np = m->np;
    const size_t i = cell % m->n[0], j = (cell / m->n[0]) % m->n[1],
                 k = cell / ((size_t)m->n[0] * m->n[1]);
    const size_t p = i + m->s[1] * j + m->s[2] * k;
    if (!(m->mu[p] > 0.0)) {
        for (int c = 0; c < 3; ++c) {
            u[c] = v[c] = 0.0;
        }
        for (int c = 0; c < 6; ++c) {
            s[c] = 0.0;
        }
        *von_mises = 0.0;
        return;
    }
    for (int c = 0; c < 3; ++c) {
        /* the mean of the two faces (a pinned face does not move) */
        const size_t q = (size_t)c * np + p, q1 = q + m->s[c];
        u[c] = 0.5 * (st->u[q] + st->u[q1]);
        v[c] = 0.5 * (st->v[q] + st->v[q1]);
    }
    for (int c = 0; c < 3; ++c) {
        s[c] = st->s[(size_t)c * np + p];
    }
    for (int e = 0; e < 3; ++e) {
        const int a = (e + 1) % 3, b = (e + 2) % 3;
        const double *se = st->s + (3 + (size_t)e) * np;
        s[3 + e] = 0.25 * (se[p] + se[p + m->s[a]] + se[p + m->s[b]] + se[p + m->s[a] + m->s[b]]);
    }
    const double d1 = s[0] - s[1], d2 = s[1] - s[2], d3 = s[2] - s[0];
    *von_mises =
        sqrt(0.5 * (d1 * d1 + d2 * d2 + d3 * d3) + 3.0 * (s[3] * s[3] + s[4] * s[4] + s[5] * s[5]));
}
