/*
 * Statics on the voxel finite elements of struct_fe.c: the model on the region's grid
 * (materials, supports, loads), the matrix-free operator, the right-hand side (loads, gravity,
 * thermal expansion), the conjugate-gradient solve, stresses, and the strain energy with the
 * work terms of the energy bookkeeping.
 */
#include "struct/struct.h"

#include "numerics/krylov.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void sm_fe_free(SmFe *fe) {
    free(fe->ke);
    free(fe->ge);
    free(fe->ce);
    free(fe->lam);
    free(fe->emat);
    free(fe->fixed);
    free(fe->diag);
    free(fe->mass); /* load lives in the same block */
    memset(fe, 0, sizeof *fe);
}

static size_t node(const SmFe *fe, uint32_t i, uint32_t j, uint32_t k) {
    return (size_t)i + (size_t)fe->s[1] * j + (size_t)fe->s[2] * k;
}

/* The 8 nodes of cell (i, j, k), in the element's order a = di + 2 dj + 4 dk. */
static void cell_nodes(const SmFe *fe, uint32_t i, uint32_t j, uint32_t k, size_t nd[8]) {
    for (int a = 0; a < 8; ++a) {
        nd[a] = node(fe, i + (a & 1), j + ((a >> 1) & 1), k + ((a >> 2) & 1));
    }
}

static void cell_ijk(const SmFe *fe, size_t c, uint32_t *i, uint32_t *j, uint32_t *k) {
    *i = (uint32_t)(c % fe->n[0]);
    *j = (uint32_t)((c / fe->n[0]) % fe->n[1]);
    *k = (uint32_t)(c / ((size_t)fe->n[0] * fe->n[1]));
}

/* Fix component c (or all three, c < 0) of node p. */
static void fix(SmFe *fe, size_t p, int c) {
    for (int q = 0; q < 3; ++q) {
        if (c < 0 || c == q) {
            fe->fixed[(size_t)q * fe->np + p] = 1;
        }
    }
}

static int load_points(SmFe *fe, const SmSetup *s, const SmConfig *cfg, char *err, size_t n);

int sm_fe_init(SmFe *fe, const SmSetup *s, const SmConfig *cfg, char *err, size_t n) {
    memset(fe, 0, sizeof *fe);
    const HemGridSpec *g = &s->grid;
    for (int a = 0; a < 3; ++a) {
        fe->n[a] = g->n[a];
        fe->h[a] = g->cell[a];
    }
    fe->s[0] = 1;
    fe->s[1] = fe->n[0] + 1;
    fe->s[2] = (fe->n[0] + 1) * (fe->n[1] + 1);
    fe->np = (size_t)fe->s[2] * (fe->n[2] + 1);
    fe->ncell = (size_t)fe->n[0] * fe->n[1] * fe->n[2];
    fe->ndof = 3 * fe->np;
    fe->vol = fe->h[0] * fe->h[1] * fe->h[2];
    fe->nmat = s->nmat;
    const size_t nm = (size_t)(s->nmat ? s->nmat : 1);
    fe->ke = (double *)calloc(nm * 576, sizeof(double));
    fe->ge = (double *)calloc(nm * 24, sizeof(double));
    fe->ce = (double *)calloc(nm, sizeof(double));
    fe->lam = (double *)calloc(5 * nm, sizeof(double));
    fe->emat = (int *)malloc((fe->ncell ? fe->ncell : 1) * sizeof(int));
    fe->fixed = (unsigned char *)calloc(fe->ndof, 1);
    fe->diag = (double *)calloc(fe->ndof, sizeof(double));
    fe->mass = (double *)calloc(2 * fe->np + fe->ndof, sizeof(double));
    fe->load = fe->mass ? fe->mass + 2 * fe->np : NULL;
    if (!fe->ke || !fe->ge || !fe->ce || !fe->lam || !fe->emat || !fe->fixed || !fe->diag ||
        !fe->mass) {
        sm_fe_free(fe);
        snprintf(err, n, "out of memory for the finite elements of %zu cells", fe->ncell);
        return -1;
    }
    fe->mu = fe->lam + nm;
    fe->alpha = fe->mu + nm;
    fe->rho = fe->alpha + nm;
    fe->yield = fe->rho + nm;
    for (int m = 0; m < s->nmat; ++m) {
        sm_lame(&s->mat[m], &fe->lam[m], &fe->mu[m]);
        fe->alpha[m] = s->mat[m].alpha;
        fe->rho[m] = s->mat[m].rho;
        fe->yield[m] = s->mat[m].yield;
        if (sm_fe_element(fe->h, fe->lam[m], fe->mu[m], fe->alpha[m], 1, fe->ke + 576 * (size_t)m,
                          fe->ge + 24 * (size_t)m, &fe->ce[m]) != 0) {
            sm_fe_free(fe);
            snprintf(err, n, "material '%s': singular element", s->mat[m].name);
            return -1;
        }
    }
    /* elements, diagonal, lumped masses; nodes no solid touches are fixed */
    unsigned char *touched = (unsigned char *)calloc(fe->np, 1);
    if (!touched) {
        sm_fe_free(fe);
        snprintf(err, n, "out of memory");
        return -1;
    }
    size_t solid = 0;
    for (size_t c = 0; c < fe->ncell; ++c) {
        const int m = s->cell_mat[c];
        fe->emat[c] = m;
        if (m < 0) {
            continue;
        }
        ++solid;
        uint32_t i, j, k;
        cell_ijk(fe, c, &i, &j, &k);
        size_t nd[8];
        cell_nodes(fe, i, j, k, nd);
        const double *ke = fe->ke + 576 * (size_t)m;
        for (int a = 0; a < 8; ++a) {
            touched[nd[a]] = 1;
            fe->mass[nd[a]] += 0.125 * fe->rho[m] * fe->vol;
            for (int q = 0; q < 3; ++q) {
                fe->diag[(size_t)q * fe->np + nd[a]] += ke[(3 * a + q) * 24 + 3 * a + q];
            }
        }
    }
    if (solid == 0) {
        free(touched);
        sm_fe_free(fe);
        snprintf(err, n,
                 "struct: no cell of the region is solid (give objects a material with "
                 "a mechanical group, or a background)");
        return -1;
    }
    for (size_t p = 0; p < fe->np; ++p) {
        if (!touched[p]) {
            fix(fe, p, -1);
        }
    }
    free(touched);
    /* supports: faces of the box (fixed: all components; symmetry: the normal one) */
    for (int f = 0; f < 6; ++f) {
        if (cfg->face[f] != SM_FACE_FIXED && cfg->face[f] != SM_FACE_SYMMETRY) {
            continue;
        }
        const int a = f / 2;
        const uint32_t at = (f & 1) ? fe->n[a] : 0u;
        const int b = (a + 1) % 3, c = (a + 2) % 3;
        for (uint32_t q = 0; q <= fe->n[c]; ++q) {
            for (uint32_t r = 0; r <= fe->n[b]; ++r) {
                uint32_t ijk[3];
                ijk[a] = at;
                ijk[b] = r;
                ijk[c] = q;
                fix(fe, node(fe, ijk[0], ijk[1], ijk[2]), cfg->face[f] == SM_FACE_FIXED ? -1 : a);
            }
        }
    }
    /* supports on objects: every node of the object's cells */
    for (int i = 0; i < cfg->nsupport; ++i) {
        const SmSupportDef *d = &cfg->support[i];
        for (size_t c = 0; c < fe->ncell; ++c) {
            if (s->cell_obj && s->cell_obj[c] == d->obj) {
                uint32_t ci, cj, ck;
                cell_ijk(fe, c, &ci, &cj, &ck);
                size_t nd[8];
                cell_nodes(fe, ci, cj, ck, nd);
                for (int a = 0; a < 8; ++a) {
                    for (int q = 0; q < 3; ++q) {
                        if (d->comp[q]) {
                            fix(fe, nd[a], q);
                        }
                    }
                }
            }
        }
    }
    for (size_t d = 0; d < fe->ndof; ++d) {
        if (fe->fixed[d]) {
            fe->diag[d] = 1.0;
        }
    }
    if (load_points(fe, s, cfg, err, n) != 0) {
        sm_fe_free(fe);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ loads */

/* Spread a force over the 8 nodes of the cell holding point p (trilinear weights). */
static int add_point_force(SmFe *fe, const SmSetup *s, const double p[3], const double F[3]) {
    const HemGridSpec *g = &s->grid;
    uint32_t c[3];
    double f[3];
    for (int a = 0; a < 3; ++a) {
        double x = (p[a] - g->origin[a]) / g->cell[a];
        if (x < 0.0 || x > (double)fe->n[a]) {
            return -1;
        }
        double fl = floor(x);
        if (fl >= (double)fe->n[a]) {
            fl = (double)fe->n[a] - 1.0;
        }
        c[a] = (uint32_t)fl;
        f[a] = x - fl;
    }
    size_t nd[8];
    cell_nodes(fe, c[0], c[1], c[2], nd);
    for (int a = 0; a < 8; ++a) {
        const double w = ((a & 1) ? f[0] : 1.0 - f[0]) * ((a & 2) ? f[1] : 1.0 - f[1]) *
                         ((a & 4) ? f[2] : 1.0 - f[2]);
        for (int q = 0; q < 3; ++q) {
            fe->load[(size_t)q * fe->np + nd[a]] += w * F[q];
        }
    }
    return 0;
}

static int load_points(SmFe *fe, const SmSetup *s, const SmConfig *cfg, char *err, size_t n) {
    for (int i = 0; i < cfg->nload; ++i) {
        const SmLoadDef *d = &cfg->load[i];
        if (d->kind == SM_LOAD_FORCE) {
            const double F[3] = {d->amount * d->dir[0], d->amount * d->dir[1],
                                 d->amount * d->dir[2]};
            if (add_point_force(fe, s, d->pos, F) != 0) {
                snprintf(err, n, "struct: loads[%d] lies outside the region", i);
                return -1;
            }
            continue;
        }
        /* pressure or traction on the solid faces of a face of the box: each cell face takes
         * its area's share on its four nodes */
        const int a = d->face / 2, hi = d->face & 1;
        const int b = (a + 1) % 3, c = (a + 2) % 3;
        const double area = fe->h[b] * fe->h[c];
        double t[3];
        for (int q = 0; q < 3; ++q) {
            /* a pressure pushes into the body: against the outward normal */
            t[q] = d->kind == SM_LOAD_PRESSURE ? (q == a ? (hi ? -d->amount : d->amount) : 0.0)
                                               : d->amount * d->dir[q];
        }
        int any = 0;
        for (uint32_t q = 0; q < fe->n[c]; ++q) {
            for (uint32_t r = 0; r < fe->n[b]; ++r) {
                uint32_t ijk[3];
                ijk[a] = hi ? fe->n[a] - 1 : 0u;
                ijk[b] = r;
                ijk[c] = q;
                const size_t cell =
                    ijk[0] + (size_t)fe->n[0] * (ijk[1] + (size_t)fe->n[1] * ijk[2]);
                if (fe->emat[cell] < 0 || (d->obj >= 0 && s->cell_obj[cell] != d->obj)) {
                    continue;
                }
                any = 1;
                size_t nd[8];
                cell_nodes(fe, ijk[0], ijk[1], ijk[2], nd);
                for (int e = 0; e < 8; ++e) {
                    if (((e >> a) & 1) != hi) {
                        continue;
                    }
                    for (int qq = 0; qq < 3; ++qq) {
                        fe->load[(size_t)qq * fe->np + nd[e]] += 0.25 * area * t[qq];
                    }
                }
            }
        }
        if (!any) {
            snprintf(err, n, "struct: loads[%d] finds no solid on its face", i);
            return -1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ operator */

void sm_fe_apply(const SmFe *fe, const double *x, double *y) {
    memset(y, 0, fe->ndof * sizeof(double));
    const size_t np = fe->np;
    for (size_t c = 0; c < fe->ncell; ++c) {
        const int m = fe->emat[c];
        if (m < 0) {
            continue;
        }
        uint32_t i, j, k;
        cell_ijk(fe, c, &i, &j, &k);
        size_t nd[8];
        cell_nodes(fe, i, j, k, nd);
        double xe[24], ye[24];
        for (int a = 0; a < 8; ++a) {
            for (int q = 0; q < 3; ++q) {
                const size_t d = (size_t)q * np + nd[a];
                xe[3 * a + q] = fe->fixed[d] ? 0.0 : x[d];
            }
        }
        const double *ke = fe->ke + 576 * (size_t)m;
        for (int r = 0; r < 24; ++r) {
            double sum = 0.0;
            for (int col = 0; col < 24; ++col) {
                sum += ke[r * 24 + col] * xe[col];
            }
            ye[r] = sum;
        }
        for (int a = 0; a < 8; ++a) {
            for (int q = 0; q < 3; ++q) {
                y[(size_t)q * np + nd[a]] += ye[3 * a + q];
            }
        }
    }
    for (size_t d = 0; d < fe->ndof; ++d) {
        if (fe->fixed[d]) {
            y[d] = x[d];
        }
    }
}

void sm_fe_rhs(const SmFe *fe, double load_scale, const double *g, const double *dT, double *b) {
    const size_t np = fe->np;
    for (size_t d = 0; d < fe->ndof; ++d) {
        b[d] = load_scale * fe->load[d];
    }
    for (size_t c = 0; c < fe->ncell; ++c) {
        const int m = fe->emat[c];
        const double t = dT ? dT[c] : 0.0;
        if (m < 0 || (t == 0.0 && !g)) {
            continue;
        }
        uint32_t i, j, k;
        cell_ijk(fe, c, &i, &j, &k);
        size_t nd[8];
        cell_nodes(fe, i, j, k, nd);
        const double *ge = fe->ge + 24 * (size_t)m;
        /* self-weight: an eighth of the cell's mass on each node (the consistent load of a
         * uniform body force on a trilinear brick) */
        const double w = 0.125 * fe->rho[m] * fe->vol;
        for (int a = 0; a < 8; ++a) {
            for (int q = 0; q < 3; ++q) {
                double f = t * ge[3 * a + q];
                if (g) {
                    f += w * g[(size_t)q * fe->ncell + c];
                }
                b[(size_t)q * np + nd[a]] += f;
            }
        }
    }
    for (size_t d = 0; d < fe->ndof; ++d) {
        if (fe->fixed[d]) {
            b[d] = 0.0;
        }
    }
}

static void fe_op(void *ctx, const double *x, double *y) {
    sm_fe_apply((const SmFe *)ctx, x, y);
}

static void fe_jacobi(void *ctx, const double *r, double *z) {
    const SmFe *fe = (const SmFe *)ctx;
    for (size_t d = 0; d < fe->ndof; ++d) {
        z[d] = r[d] / fe->diag[d];
    }
}

int sm_fe_solve(const SmFe *fe, const double *b, double *u, double tol, int max_iter,
                HemSolveStats *stats) {
    for (size_t d = 0; d < fe->ndof; ++d) {
        if (fe->fixed[d]) {
            u[d] = 0.0;
        }
    }
    return hem_pcg(fe->ndof, fe_op, fe_jacobi, (void *)fe, b, u, tol, max_iter, stats);
}

/* ------------------------------------------------------------------ results */

static void gather(const SmFe *fe, const double *u, size_t c, double ue[24]) {
    uint32_t i, j, k;
    cell_ijk(fe, c, &i, &j, &k);
    size_t nd[8];
    cell_nodes(fe, i, j, k, nd);
    for (int a = 0; a < 8; ++a) {
        for (int q = 0; q < 3; ++q) {
            ue[3 * a + q] = u[(size_t)q * fe->np + nd[a]];
        }
    }
}

void sm_fe_cell_stress(const SmFe *fe, const double *u, size_t cell, double dT, double s[6]) {
    const int m = fe->emat[cell];
    memset(s, 0, 6 * sizeof(double));
    if (m < 0) {
        return;
    }
    double ue[24], e[6];
    gather(fe, u, cell, ue);
    sm_fe_centre_strain(fe->h, ue, e);
    const double th = e[0] + e[1] + e[2] - 3.0 * fe->alpha[m] * dT;
    for (int q = 0; q < 3; ++q) {
        s[q] = fe->lam[m] * th + 2.0 * fe->mu[m] * (e[q] - fe->alpha[m] * dT);
        s[3 + q] = fe->mu[m] * e[3 + q];
    }
}

double sm_fe_energy(const SmFe *fe, const double *u, const double *dT) {
    double w = 0.0;
    for (size_t c = 0; c < fe->ncell; ++c) {
        const int m = fe->emat[c];
        if (m < 0) {
            continue;
        }
        double ue[24];
        gather(fe, u, c, ue);
        const double *ke = fe->ke + 576 * (size_t)m, *ge = fe->ge + 24 * (size_t)m;
        double quad = 0.0, lin = 0.0;
        for (int r = 0; r < 24; ++r) {
            double sum = 0.0;
            for (int col = 0; col < 24; ++col) {
                sum += ke[r * 24 + col] * ue[col];
            }
            quad += ue[r] * sum;
            lin += ge[r] * ue[r];
        }
        const double t = dT ? dT[c] : 0.0;
        w += 0.5 * quad - t * lin + t * t * fe->ce[m];
    }
    return w;
}

double sm_fe_thermal_work(const SmFe *fe, const double *u0, const double *u1, const double *dT0,
                          const double *dT1) {
    double w = 0.0;
    for (size_t c = 0; c < fe->ncell; ++c) {
        const int m = fe->emat[c];
        const double t0 = dT0 ? dT0[c] : 0.0, t1 = dT1 ? dT1[c] : 0.0;
        if (m < 0 || t1 == t0) {
            continue;
        }
        double ua[24], ub[24];
        gather(fe, u0, c, ua);
        gather(fe, u1, c, ub);
        const double *ge = fe->ge + 24 * (size_t)m;
        double la = 0.0, lb = 0.0;
        for (int r = 0; r < 24; ++r) {
            la += ge[r] * ua[r];
            lb += ge[r] * ub[r];
        }
        /* dW/dT = -g.u + 2 c T, by the trapezoidal rule (exact: linear along the path) */
        w += 0.5 * ((-la + 2.0 * fe->ce[m] * t0) + (-lb + 2.0 * fe->ce[m] * t1)) * (t1 - t0);
    }
    return w;
}
