#include "numerics/poisson.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

size_t hem_grid3_count(const HemGrid3 *g) {
    return (size_t)g->nx * g->ny * g->nz;
}

HemGrid3 hem_grid3_coarse(const HemGrid3 *g) {
    HemGrid3 c;
    c.nx = (g->nx - 1) / 2;
    c.ny = (g->ny - 1) / 2;
    c.nz = (g->nz - 1) / 2;
    c.hx = 2.0 * g->hx;
    c.hy = 2.0 * g->hy;
    c.hz = 2.0 * g->hz;
    return c;
}

static int coarsenable(uint32_t n) {
    return n >= 3 && (n & 1u) == 1u;
}

int hem_mg_levels(const HemGrid3 *g) {
    int levels = 1;
    HemGrid3 c = *g;
    while (levels < HEM_MG_MAX_LEVELS && coarsenable(c.nx) && coarsenable(c.ny) &&
           coarsenable(c.nz)) {
        c = hem_grid3_coarse(&c);
        ++levels;
    }
    return levels;
}

int hem_mg_coarse_sweeps(const HemGrid3 *c) {
    uint32_t m = c->nx > c->ny ? c->nx : c->ny;
    m = m > c->nz ? m : c->nz;
    const uint32_t s = 4u * m;
    return (int)(s < 8u ? 8u : (s > 400u ? 400u : s));
}

static double at(const HemGrid3 *g, const double *u, long i, long j, long k) {
    if (i < 0 || j < 0 || k < 0 || i >= (long)g->nx || j >= (long)g->ny || k >= (long)g->nz) {
        return 0.0;
    }
    return u[(size_t)i + g->nx * ((size_t)j + (size_t)g->ny * (size_t)k)];
}

static double neighbours(const HemGrid3 *g, const double *u, long i, long j, long k, double ix,
                         double iy, double iz) {
    return ix * (at(g, u, i - 1, j, k) + at(g, u, i + 1, j, k)) +
           iy * (at(g, u, i, j - 1, k) + at(g, u, i, j + 1, k)) +
           iz * (at(g, u, i, j, k - 1) + at(g, u, i, j, k + 1));
}

void hem_poisson_apply(const HemGrid3 *g, const double *u, double *out) {
    const double ix = 1.0 / (g->hx * g->hx), iy = 1.0 / (g->hy * g->hy), iz = 1.0 / (g->hz * g->hz);
    const double diag = 2.0 * (ix + iy + iz);
    size_t n = 0;
    for (long k = 0; k < (long)g->nz; ++k) {
        for (long j = 0; j < (long)g->ny; ++j) {
            for (long i = 0; i < (long)g->nx; ++i, ++n) {
                out[n] = diag * u[n] - neighbours(g, u, i, j, k, ix, iy, iz);
            }
        }
    }
}

void hem_poisson_residual(const HemGrid3 *g, const double *u, const double *f, double *r) {
    hem_poisson_apply(g, u, r);
    const size_t n = hem_grid3_count(g);
    for (size_t q = 0; q < n; ++q) {
        r[q] = f[q] - r[q];
    }
}

double hem_norm2(size_t n, const double *a) {
    double s = 0.0;
    for (size_t q = 0; q < n; ++q) {
        s += a[q] * a[q];
    }
    return sqrt(s);
}

void hem_poisson_rbgs(const HemGrid3 *g, const double *f, double *u) {
    const double ix = 1.0 / (g->hx * g->hx), iy = 1.0 / (g->hy * g->hy), iz = 1.0 / (g->hz * g->hz);
    const double diag = 2.0 * (ix + iy + iz);
    for (long color = 0; color < 2; ++color) {
        for (long k = 0; k < (long)g->nz; ++k) {
            for (long j = 0; j < (long)g->ny; ++j) {
                for (long i = (j + k + color) & 1; i < (long)g->nx; i += 2) {
                    const size_t q = (size_t)i + g->nx * ((size_t)j + (size_t)g->ny * (size_t)k);
                    u[q] = (f[q] + neighbours(g, u, i, j, k, ix, iy, iz)) / diag;
                }
            }
        }
    }
}

/* Full weighting: (1/4, 1/2, 1/4) along each axis around the fine node under the coarse one. */
void hem_mg_restrict(const HemGrid3 *fine, const double *r, double *coarse) {
    static const double w[3] = {0.25, 0.5, 0.25};
    const HemGrid3 c = hem_grid3_coarse(fine);
    size_t n = 0;
    for (long K = 0; K < (long)c.nz; ++K) {
        for (long J = 0; J < (long)c.ny; ++J) {
            for (long I = 0; I < (long)c.nx; ++I, ++n) {
                double s = 0.0;
                for (int dk = -1; dk <= 1; ++dk) {
                    for (int dj = -1; dj <= 1; ++dj) {
                        for (int di = -1; di <= 1; ++di) {
                            s += w[di + 1] * w[dj + 1] * w[dk + 1] *
                                 at(fine, r, 2 * I + 1 + di, 2 * J + 1 + dj, 2 * K + 1 + dk);
                        }
                    }
                }
                coarse[n] = s;
            }
        }
    }
}

/* Along one axis: fine node i sits on coarse node (i - 1) / 2 when odd, else halfway between
 * coarse nodes i / 2 - 1 and i / 2 (a missing one is the zero boundary). */
static int stencil(long i, long out_idx[2], double out_w[2]) {
    if (i & 1) {
        out_idx[0] = (i - 1) / 2;
        out_w[0] = 1.0;
        return 1;
    }
    out_idx[0] = i / 2 - 1;
    out_idx[1] = i / 2;
    out_w[0] = out_w[1] = 0.5;
    return 2;
}

void hem_mg_prolong_add(const HemGrid3 *fine, const double *coarse, double *u) {
    const HemGrid3 c = hem_grid3_coarse(fine);
    size_t n = 0;
    for (long k = 0; k < (long)fine->nz; ++k) {
        long ik[2];
        double wk[2];
        const int nk = stencil(k, ik, wk);
        for (long j = 0; j < (long)fine->ny; ++j) {
            long ij[2];
            double wj[2];
            const int nj = stencil(j, ij, wj);
            for (long i = 0; i < (long)fine->nx; ++i, ++n) {
                long ii[2];
                double wi[2];
                const int ni = stencil(i, ii, wi);
                double s = 0.0;
                for (int a = 0; a < nk; ++a) {
                    for (int b = 0; b < nj; ++b) {
                        for (int d = 0; d < ni; ++d) {
                            s += wk[a] * wj[b] * wi[d] * at(&c, coarse, ii[d], ij[b], ik[a]);
                        }
                    }
                }
                u[n] += s;
            }
        }
    }
}

typedef struct Level {
    HemGrid3 g;
    size_t n;
    double *u, *f, *r;
} Level;

static void vcycle(Level *L, int levels, int l) {
    if (l == levels - 1) {
        const int sweeps = hem_mg_coarse_sweeps(&L[l].g);
        for (int s = 0; s < sweeps; ++s) {
            hem_poisson_rbgs(&L[l].g, L[l].f, L[l].u);
        }
        return;
    }
    for (int s = 0; s < 2; ++s) {
        hem_poisson_rbgs(&L[l].g, L[l].f, L[l].u);
    }
    hem_poisson_residual(&L[l].g, L[l].u, L[l].f, L[l].r);
    hem_mg_restrict(&L[l].g, L[l].r, L[l + 1].f);
    memset(L[l + 1].u, 0, L[l + 1].n * sizeof(double));
    vcycle(L, levels, l + 1);
    hem_mg_prolong_add(&L[l].g, L[l + 1].u, L[l].u);
    for (int s = 0; s < 2; ++s) {
        hem_poisson_rbgs(&L[l].g, L[l].f, L[l].u);
    }
}

static int solve_mg(const HemGrid3 *g, const double *f, double *u, double rel_tol, int max_iter,
                    HemSolveStats *st, double fn) {
    Level L[HEM_MG_MAX_LEVELS];
    memset(L, 0, sizeof L);
    const int levels = hem_mg_levels(g);
    int ok = 1;
    for (int l = 0; l < levels; ++l) {
        L[l].g = l == 0 ? *g : hem_grid3_coarse(&L[l - 1].g);
        L[l].n = hem_grid3_count(&L[l].g);
        L[l].r = (double *)calloc(L[l].n, sizeof(double));
        if (l > 0) {
            L[l].u = (double *)calloc(L[l].n, sizeof(double));
            L[l].f = (double *)calloc(L[l].n, sizeof(double));
            ok = ok && L[l].u && L[l].f;
        }
        ok = ok && L[l].r;
    }
    int rc = -1;
    if (ok) {
        L[0].u = u;
        L[0].f = (double *)f; /* read only on the finest level */
        rc = 1;
        for (int it = 0; it < max_iter; ++it) {
            vcycle(L, levels, 0);
            hem_poisson_residual(g, u, f, L[0].r);
            st->iterations = it + 1;
            st->rel_residual = hem_norm2(L[0].n, L[0].r) / fn;
            if (st->rel_residual <= rel_tol) {
                rc = 0;
                break;
            }
        }
    }
    for (int l = 0; l < levels; ++l) {
        free(L[l].r);
        if (l > 0) {
            free(L[l].u);
            free(L[l].f);
        }
    }
    return rc;
}

static int solve_cg(const HemGrid3 *g, const double *f, double *u, double rel_tol, int max_iter,
                    HemSolveStats *st, double fn) {
    const size_t n = hem_grid3_count(g);
    double *r = (double *)malloc(n * sizeof(double));
    double *p = (double *)malloc(n * sizeof(double));
    double *q = (double *)malloc(n * sizeof(double));
    int rc = -1;
    if (r && p && q) {
        hem_poisson_residual(g, u, f, r);
        memcpy(p, r, n * sizeof(double));
        double rz = 0.0;
        for (size_t i = 0; i < n; ++i) {
            rz += r[i] * r[i];
        }
        rc = 1;
        st->rel_residual = sqrt(rz) / fn;
        if (st->rel_residual <= rel_tol) {
            rc = 0;
        }
        for (int it = 0; rc == 1 && it < max_iter; ++it) {
            hem_poisson_apply(g, p, q);
            double pq = 0.0;
            for (size_t i = 0; i < n; ++i) {
                pq += p[i] * q[i];
            }
            const double alpha = pq != 0.0 ? rz / pq : 0.0;
            double rzn = 0.0;
            for (size_t i = 0; i < n; ++i) {
                u[i] += alpha * p[i];
                r[i] -= alpha * q[i];
                rzn += r[i] * r[i];
            }
            const double beta = rz != 0.0 ? rzn / rz : 0.0;
            for (size_t i = 0; i < n; ++i) {
                p[i] = r[i] + beta * p[i];
            }
            rz = rzn;
            st->iterations = it + 1;
            st->rel_residual = sqrt(rz) / fn;
            if (st->rel_residual <= rel_tol) {
                rc = 0;
            }
        }
    }
    free(r);
    free(p);
    free(q);
    return rc;
}

static int solve_jacobi(const HemGrid3 *g, const double *f, double *u, double rel_tol, int max_iter,
                        HemSolveStats *st, double fn) {
    const size_t n = hem_grid3_count(g);
    double *r = (double *)malloc(n * sizeof(double));
    if (!r) {
        return -1;
    }
    const double diag =
        2.0 * (1.0 / (g->hx * g->hx) + 1.0 / (g->hy * g->hy) + 1.0 / (g->hz * g->hz));
    const double omega = 6.0 / 7.0;
    int rc = 1;
    for (int it = 0; it < max_iter; ++it) {
        hem_poisson_residual(g, u, f, r);
        for (size_t i = 0; i < n; ++i) {
            u[i] += omega * r[i] / diag;
        }
        st->iterations = it + 1;
        if ((it + 1) % 50 == 0 || it + 1 == max_iter) {
            hem_poisson_residual(g, u, f, r);
            st->rel_residual = hem_norm2(n, r) / fn;
            if (st->rel_residual <= rel_tol) {
                rc = 0;
                break;
            }
        }
    }
    free(r);
    return rc;
}

int hem_poisson_solve(const HemGrid3 *g, HemSolveMethod method, const double *f, double *u,
                      double rel_tol, int max_iter, HemSolveStats *stats) {
    HemSolveStats st = {0, 0.0, 0};
    if (!g || !f || !u || g->nx == 0 || g->ny == 0 || g->nz == 0 || !(g->hx > 0.0) ||
        !(g->hy > 0.0) || !(g->hz > 0.0) || max_iter < 0) {
        return -1;
    }
    const double fn = hem_norm2(hem_grid3_count(g), f);
    int rc;
    if (fn == 0.0) {
        memset(u, 0, hem_grid3_count(g) * sizeof(double)); /* A u = 0 has u = 0 */
        rc = 0;
    } else if (method == HEM_SOLVE_MG) {
        rc = solve_mg(g, f, u, rel_tol, max_iter, &st, fn);
    } else if (method == HEM_SOLVE_CG) {
        rc = solve_cg(g, f, u, rel_tol, max_iter, &st, fn);
    } else {
        rc = solve_jacobi(g, f, u, rel_tol, max_iter, &st, fn);
    }
    st.converged = rc == 0;
    if (stats) {
        *stats = st;
    }
    return rc;
}
