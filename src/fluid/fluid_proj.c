/*
 * Incompressible flow by projection on a staggered (MAC) grid, the fluid module's second
 * solver (solver: projection; docs/physics/fluids.md, "The projection solver").
 *
 * Unknowns: the normal velocity on every cell face and the pressure at cell centres
 * (Harlow and Welch 1965). One step, in lattice units (cell 1, step 1, density 1):
 *   1. u* = u + 3/2 R(u) - 1/2 R(u_old) (second-order Adams-Bashforth), with R the conservative
 *      central advection, the viscous term and the body force;
 *   2. A p = -div u* with A = -Laplacian on the fluid cells only: faces next to a wall or a body
 *      carry no flux (homogeneous Neumann), pressure faces hold p (Dirichlet half a cell away);
 *   3. u = u* - grad p, so the discrete divergence is zero to the solver's tolerance.
 * The Poisson problem is solved by conjugate gradients preconditioned with one multigrid
 * V-cycle (MGPCG). The coarse levels are the Galerkin products P^T A P with piecewise-constant
 * aggregation of 2 x 2 x 2 cells (P^T is the restriction, P the prolongation), so the operator
 * of every level is symmetric and masked exactly like the fine one, whatever the shape of the
 * bodies; the smoother is damped Jacobi, the same before and after the coarse correction, so the
 * V-cycle is a symmetric preconditioner.
 *
 * Walls sit on cell faces (bodies are staircases of cells); tangential velocities see a wall
 * through a ghost value 2 u_wall - u. Velocity inlets fix the normal velocity of their faces,
 * pressure and outflow faces take the normal velocity of the face behind them before the
 * projection and the pressure of the face (0 gauge for outflow) as a Dirichlet value.
 *
 * Heat and passive scalars are cell-centred and finite volume: on every face a flux, the
 * advection by the face's normal velocity (central, or van Leer's limited upwind-biased value)
 * less the diffusion D (phi_hi - phi_lo), so what leaves a cell enters its neighbour and the
 * amount is conserved to round-off. Walls take the condition of their surface or box face: no
 * flux, a value half a cell away, a flux, or the coupled solid's temperature. The temperature's
 * Boussinesq buoyancy -beta theta g enters the momentum of each face from its two cells. Both
 * advance with the same Adams-Bashforth step as the momentum.
 */
#include "fluid/fluid.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MG_MAX_LEVELS 14
#define MG_PRE        2
#define MG_POST       2
#define MG_OMEGA      0.8
#define MG_COARSE_IT  60

static const double k_pi = 3.14159265358979323846;

typedef struct MgLevel {
    uint32_t n[3];
    size_t nc;
    int per[3];
    double *w[3]; /* weight of the +a face of each cell (to its +a neighbour), 0: none */
    double *dw;   /* Dirichlet weight of each cell */
    double *diag;
    uint8_t *on; /* the cell is an unknown */
    double *x, *b, *r, *t;
} MgLevel;

struct FlProj {
    const FlModel *m;
    uint32_t n[3];
    size_t nc;
    int per[3];
    uint32_t nf[3]; /* faces along a for component a: n (periodic) or n + 1 */
    size_t fcount[3];
    double *u[3], *us[3], *ra[3], *ro[3];
    uint8_t *fix[3]; /* the face's normal velocity is set by a condition, not by momentum */
    double *p, *div, *uc, *nu;
    int have_old;
    double tol;
    int max_iter, last_iter;
    double last_res;
    double t; /* steps taken */
    MgLevel lev[MG_MAX_LEVELS];
    int nlev;
    double *pz, *pp, *pq; /* PCG vectors on the fine level */
    /* heat and scalars (the model's advection-diffusion fields, temperature first) */
    int nd;
    int scheme;                                    /* FlAdvection */
    double *phi[FL_MAX_FIELDS];                    /* per cell (theta for the temperature) */
    double *sr[FL_MAX_FIELDS], *so[FL_MAX_FIELDS]; /* right sides now and the step before */
    double *dif[FL_MAX_FIELDS];                    /* diffusivity per cell, lattice units */
    double *flux[3];                               /* scratch: the flux of a field per face */
    int *wall_of;                                  /* per cell: its index in the wall list or -1 */
    double *wheat;                                 /* per wall cell: J since the last take */
};

/* ------------------------------------------------------------------ indexing */

static size_t cidx(const FlProj *P, long i, long j, long k) {
    return (size_t)i + (size_t)P->n[0] * ((size_t)j + (size_t)P->n[1] * (size_t)k);
}

/* Face (component a) at coordinates x (x[a] a face index, the others cell indices). */
static size_t fidx(const FlProj *P, int a, const long x[3]) {
    const size_t d0 = a == 0 ? P->nf[0] : P->n[0];
    const size_t d1 = a == 1 ? P->nf[1] : P->n[1];
    return (size_t)x[0] + d0 * ((size_t)x[1] + d1 * (size_t)x[2]);
}

static int solid(const FlProj *P, size_t q) {
    return (P->m->info[q] & 3u) != FL_KIND_FLUID;
}

static double ramp_of(double t, double ramp) {
    return ramp > 0.0 && t < ramp ? 0.5 * (1.0 - cos(k_pi * t / ramp)) : 1.0;
}

/* The inlet profile at the face cell x of box face f (1 uniform). */
static double profile_of(const FlProj *P, int f, const long x[3]) {
    if (P->m->face[f].profile != FL_PROFILE_PARABOLIC) {
        return 1.0;
    }
    double p = 1.0;
    for (int b = 0; b < 3; ++b) {
        if (b != f / 2 && P->n[b] > 1 && !P->per[b]) {
            const double s = ((double)x[b] + 0.5) / (double)P->n[b];
            p *= 4.0 * s * (1.0 - s);
        }
    }
    return p;
}

/* The velocity a box face f imposes (component c) at face cell x. */
static double face_velocity(const FlProj *P, int f, int c, const long x[3]) {
    const FlFaceType t = P->m->face[f].type;
    if (t == FL_FACE_WALL) {
        return ramp_of(P->t, P->m->face[f].ramp) * P->m->face[f].v[c];
    }
    if (t == FL_FACE_VELOCITY) {
        return ramp_of(P->t, P->m->face[f].ramp) * profile_of(P, f, x) * P->m->face[f].v[c];
    }
    return 0.0;
}

static int open_face(FlFaceType t) {
    return t == FL_FACE_PRESSURE || t == FL_FACE_OUTFLOW;
}

/* Gauge pressure (lattice, density 1) a box face holds. */
static double face_pressure(const FlProj *P, int f) {
    return P->m->face[f].type == FL_FACE_PRESSURE ? (P->m->face[f].rho - 1.0) * FL_CS2 : 0.0;
}

/* ------------------------------------------------------------------ velocity access */

/* u_a at the face x (x[a] in [0, nf), others cells), seen from a face whose value is `self`:
 * across a box face or into a body, the ghost of the condition there. `b` is the axis along
 * which x left the reference face (-1: none). */
static double vel(const FlProj *P, int a, long x[3], int b, int side, double self) {
    long y[3] = {x[0], x[1], x[2]};
    if (b >= 0 && b != a) {
        if (y[b] < 0 || y[b] >= (long)P->n[b]) {
            if (P->per[b]) {
                y[b] = (y[b] + (long)P->n[b]) % (long)P->n[b];
            } else {
                const int f = 2 * b + (side > 0 ? 1 : 0);
                const FlFaceType t = P->m->face[f].type;
                long xc[3] = {x[0], x[1], x[2]};
                xc[b] = side > 0 ? (long)P->n[b] - 1 : 0;
                if (t == FL_FACE_WALL || t == FL_FACE_VELOCITY) {
                    return 2.0 * face_velocity(P, f, a, xc) - self;
                }
                return self; /* symmetry (free slip), pressure and outflow (zero gradient) */
            }
        }
    }
    if (P->per[a]) {
        y[a] = (y[a] % (long)P->n[a] + (long)P->n[a]) % (long)P->n[a];
    }
    const size_t fi = fidx(P, a, y);
    if (b >= 0 && b != a && P->fix[a][fi] == 2) {
        return -self; /* a face inside or along a body: the body's wall, at rest */
    }
    return P->u[a][fi];
}

/* ------------------------------------------------------------------ setup */

static void free_level(MgLevel *L) {
    for (int a = 0; a < 3; ++a) {
        free(L->w[a]);
    }
    free(L->dw);
    free(L->diag);
    free(L->on);
    free(L->x);
    free(L->b);
    free(L->r);
    free(L->t);
    memset(L, 0, sizeof *L);
}

void fl_proj_destroy(FlProj *P) {
    if (!P) {
        return;
    }
    for (int a = 0; a < 3; ++a) {
        free(P->u[a]);
        free(P->us[a]);
        free(P->ra[a]);
        free(P->ro[a]);
        free(P->fix[a]);
    }
    free(P->p);
    free(P->div);
    free(P->uc);
    free(P->nu);
    free(P->pz);
    free(P->pp);
    free(P->pq);
    for (int k = 0; k < FL_MAX_FIELDS; ++k) {
        free(P->phi[k]);
        free(P->sr[k]);
        free(P->so[k]);
        free(P->dif[k]);
    }
    for (int a = 0; a < 3; ++a) {
        free(P->flux[a]);
    }
    free(P->wall_of);
    free(P->wheat);
    for (int l = 0; l < P->nlev; ++l) {
        free_level(&P->lev[l]);
    }
    free(P);
}

static int alloc_level(MgLevel *L) {
    const size_t n = L->nc ? L->nc : 1;
    for (int a = 0; a < 3; ++a) {
        L->w[a] = (double *)calloc(n, sizeof(double));
    }
    L->dw = (double *)calloc(n, sizeof(double));
    L->diag = (double *)calloc(n, sizeof(double));
    L->on = (uint8_t *)calloc(n, 1);
    L->x = (double *)calloc(n, sizeof(double));
    L->b = (double *)calloc(n, sizeof(double));
    L->r = (double *)calloc(n, sizeof(double));
    L->t = (double *)calloc(n, sizeof(double));
    return L->w[0] && L->w[1] && L->w[2] && L->dw && L->diag && L->on && L->x && L->b && L->r &&
                   L->t
               ? 0
               : -1;
}

static size_t lidx(const MgLevel *L, long i, long j, long k) {
    return (size_t)i + (size_t)L->n[0] * ((size_t)j + (size_t)L->n[1] * (size_t)k);
}

static void level_diag(MgLevel *L) {
    for (size_t q = 0; q < L->nc; ++q) {
        L->diag[q] = L->dw[q];
    }
    for (long k = 0; k < (long)L->n[2]; ++k) {
        for (long j = 0; j < (long)L->n[1]; ++j) {
            for (long i = 0; i < (long)L->n[0]; ++i) {
                const long x[3] = {i, j, k};
                const size_t q = lidx(L, i, j, k);
                for (int a = 0; a < 3; ++a) {
                    if (L->w[a][q] == 0.0) {
                        continue;
                    }
                    long y[3] = {x[0], x[1], x[2]};
                    y[a] = (y[a] + 1) % (long)L->n[a];
                    L->diag[q] += L->w[a][q];
                    L->diag[lidx(L, y[0], y[1], y[2])] += L->w[a][q];
                }
            }
        }
    }
}

/* The fine level from the model: unit weights between fluid cells across faces that momentum
 * updates, Dirichlet weight 2 on pressure and outflow faces. */
static int build_fine(FlProj *P) {
    MgLevel *L = &P->lev[0];
    memcpy(L->n, P->n, sizeof L->n);
    memcpy(L->per, P->per, sizeof L->per);
    L->nc = P->nc;
    if (alloc_level(L) != 0) {
        return -1;
    }
    for (long k = 0; k < (long)P->n[2]; ++k) {
        for (long j = 0; j < (long)P->n[1]; ++j) {
            for (long i = 0; i < (long)P->n[0]; ++i) {
                const long x[3] = {i, j, k};
                const size_t q = cidx(P, i, j, k);
                if (solid(P, q)) {
                    continue;
                }
                L->on[q] = 1;
                for (int a = 0; a < 3; ++a) {
                    if (P->n[a] == 1) {
                        continue; /* a single cell across: the pressure cannot vary along it */
                    }
                    /* the +a face */
                    long f[3] = {x[0], x[1], x[2]};
                    f[a] = x[a] + 1;
                    if (x[a] + 1 >= (long)P->n[a]) {
                        if (P->per[a]) {
                            f[a] = 0;
                        } else {
                            if (open_face(P->m->face[2 * a + 1].type)) {
                                L->dw[q] += 2.0;
                            }
                            f[a] = -1;
                        }
                    }
                    if (f[a] >= 0 && P->n[a] > 1 && P->fix[a][fidx(P, a, f)] == 0) {
                        L->w[a][q] = 1.0;
                    }
                    /* the -a box face */
                    if (x[a] == 0 && !P->per[a] && open_face(P->m->face[2 * a].type)) {
                        L->dw[q] += 2.0;
                    }
                }
            }
        }
    }
    level_diag(L);
    return 0;
}

/* Coarse level l + 1 = P^T A_l P with cells aggregated two by two along every axis. */
static int build_coarse(FlProj *P, int l) {
    const MgLevel *F = &P->lev[l];
    MgLevel *C = &P->lev[l + 1];
    for (int a = 0; a < 3; ++a) {
        C->n[a] = (F->n[a] + 1) / 2;
        C->per[a] = F->per[a];
    }
    C->nc = (size_t)C->n[0] * C->n[1] * C->n[2];
    if (alloc_level(C) != 0) {
        return -1;
    }
    for (long k = 0; k < (long)F->n[2]; ++k) {
        for (long j = 0; j < (long)F->n[1]; ++j) {
            for (long i = 0; i < (long)F->n[0]; ++i) {
                const size_t q = lidx(F, i, j, k);
                const long X[3] = {i / 2, j / 2, k / 2};
                const size_t Q = lidx(C, X[0], X[1], X[2]);
                C->on[Q] |= F->on[q];
                C->dw[Q] += F->dw[q];
                const long x[3] = {i, j, k};
                for (int a = 0; a < 3; ++a) {
                    if (F->w[a][q] == 0.0) {
                        continue;
                    }
                    const long nb = (x[a] + 1) % (long)F->n[a];
                    if (nb / 2 != X[a]) { /* the face crosses to the next aggregate */
                        C->w[a][Q] += F->w[a][q];
                    }
                }
            }
        }
    }
    level_diag(C);
    return 0;
}

/* The fields' arrays: values, right sides, diffusivities (lattice units, from the model's
 * relaxation rates of the D3Q7 lattice, D = (1 / omega - 1/2) / 4), the wall cells. */
static int fields_init(FlProj *P) {
    const FlModel *m = P->m;
    const size_t nc = P->nc ? P->nc : 1;
    P->nd = m->nd;
    for (int a = 0; a < 3 && P->nd > 0; ++a) {
        P->flux[a] = (double *)calloc(P->fcount[a] ? P->fcount[a] : 1, sizeof(double));
        if (!P->flux[a]) {
            return -1;
        }
    }
    for (int k = 0; k < P->nd; ++k) {
        P->phi[k] = (double *)calloc(nc, sizeof(double));
        P->sr[k] = (double *)calloc(nc, sizeof(double));
        P->so[k] = (double *)calloc(nc, sizeof(double));
        P->dif[k] = (double *)calloc(nc, sizeof(double));
        if (!P->phi[k] || !P->sr[k] || !P->so[k] || !P->dif[k]) {
            return -1;
        }
        for (size_t q = 0; q < P->nc; ++q) {
            const int mat = (int)((m->info[q] >> 8) & 0xFFu);
            P->dif[k][q] = solid(P, q) ? 0.0 : 0.25 * (1.0 / m->omega_g[k][mat] - 0.5);
        }
    }
    P->wall_of = (int *)malloc(nc * sizeof(int));
    P->wheat = (double *)calloc(m->nwall > 0 ? (size_t)m->nwall : 1u, sizeof(double));
    if (!P->wall_of || !P->wheat) {
        return -1;
    }
    for (size_t q = 0; q < P->nc; ++q) {
        P->wall_of[q] = -1;
    }
    for (int w = 0; w < m->nwall; ++w) {
        P->wall_of[m->wall_cell[w]] = w;
    }
    return 0;
}

FlProj *fl_proj_create(const FlModel *m, double tol, int max_iter, int scheme, char *err,
                       size_t n) {
    FlProj *P = (FlProj *)calloc(1, sizeof *P);
    if (!P) {
        snprintf(err, n, "out of memory");
        return NULL;
    }
    P->m = m;
    memcpy(P->n, m->n, sizeof P->n);
    P->nc = m->ncell;
    P->tol = tol > 0.0 ? tol : 1e-9;
    P->max_iter = max_iter > 0 ? max_iter : 500;
    P->scheme = scheme;
    for (int a = 0; a < 3; ++a) {
        P->per[a] = (m->periodic >> a) & 1u;
        P->nf[a] = P->per[a] ? P->n[a] : P->n[a] + 1;
    }
    int bad = 0;
    for (int a = 0; a < 3; ++a) {
        P->fcount[a] = (size_t)P->nf[a] * P->n[(a + 1) % 3] * P->n[(a + 2) % 3];
        const size_t c = P->fcount[a] ? P->fcount[a] : 1;
        P->u[a] = (double *)calloc(c, sizeof(double));
        P->us[a] = (double *)calloc(c, sizeof(double));
        P->ra[a] = (double *)calloc(c, sizeof(double));
        P->ro[a] = (double *)calloc(c, sizeof(double));
        P->fix[a] = (uint8_t *)calloc(c, 1);
        bad |= !P->u[a] || !P->us[a] || !P->ra[a] || !P->ro[a] || !P->fix[a];
    }
    const size_t nc = P->nc ? P->nc : 1;
    P->p = (double *)calloc(nc, sizeof(double));
    P->div = (double *)calloc(nc, sizeof(double));
    P->uc = (double *)calloc(3 * nc, sizeof(double));
    P->nu = (double *)calloc(nc, sizeof(double));
    P->pz = (double *)calloc(nc, sizeof(double));
    P->pp = (double *)calloc(nc, sizeof(double));
    P->pq = (double *)calloc(nc, sizeof(double));
    bad |= !P->p || !P->div || !P->uc || !P->nu || !P->pz || !P->pp || !P->pq;
    bad |= fields_init(P) != 0;
    if (bad) {
        fl_proj_destroy(P);
        snprintf(err, n, "out of memory for the projection solver");
        return NULL;
    }
    for (size_t q = 0; q < P->nc; ++q) {
        const int mat = (int)((m->info[q] >> 8) & 0xFFu);
        P->nu[q] = solid(P, q) ? 0.0 : (1.0 / m->omega[mat] - 0.5) * FL_CS2;
    }
    /* which faces momentum updates: 0 free, 1 set by a box condition, 2 next to a body */
    for (int a = 0; a < 3; ++a) {
        const long d[3] = {a == 0 ? (long)P->nf[0] : (long)P->n[0],
                           a == 1 ? (long)P->nf[1] : (long)P->n[1],
                           a == 2 ? (long)P->nf[2] : (long)P->n[2]};
        for (long k = 0; k < d[2]; ++k) {
            for (long j = 0; j < d[1]; ++j) {
                for (long i = 0; i < d[0]; ++i) {
                    const long x[3] = {i, j, k};
                    const size_t fi = fidx(P, a, x);
                    long lo[3] = {i, j, k}, hi[3] = {i, j, k};
                    lo[a] = x[a] - 1;
                    hi[a] = x[a];
                    int lo_in = 1, hi_in = 1;
                    if (P->per[a]) {
                        lo[a] = (lo[a] + (long)P->n[a]) % (long)P->n[a];
                    } else {
                        lo_in = lo[a] >= 0;
                        hi_in = hi[a] < (long)P->n[a];
                    }
                    const int ls = lo_in && solid(P, cidx(P, lo[0], lo[1], lo[2]));
                    const int hs = hi_in && solid(P, cidx(P, hi[0], hi[1], hi[2]));
                    if (ls || hs) {
                        P->fix[a][fi] = 2;
                    } else if (!lo_in || !hi_in) {
                        P->fix[a][fi] = 1;
                    }
                }
            }
        }
    }
    P->nlev = 1;
    if (build_fine(P) != 0) {
        fl_proj_destroy(P);
        snprintf(err, n, "out of memory for the projection solver");
        return NULL;
    }
    while (P->nlev < MG_MAX_LEVELS) {
        const MgLevel *L = &P->lev[P->nlev - 1];
        if (L->nc <= 8 || (L->n[0] <= 1 && L->n[1] <= 1 && L->n[2] <= 1)) {
            break;
        }
        if (build_coarse(P, P->nlev - 1) != 0) {
            fl_proj_destroy(P);
            snprintf(err, n, "out of memory for the projection solver");
            return NULL;
        }
        ++P->nlev;
    }
    return P;
}

/* ------------------------------------------------------------------ boundary faces */

/* Normal velocities the conditions set (on u, or on u* before the projection). */
static void apply_bc(FlProj *P, double *const *u) {
    for (int a = 0; a < 3; ++a) {
        const long d[3] = {a == 0 ? (long)P->nf[0] : (long)P->n[0],
                           a == 1 ? (long)P->nf[1] : (long)P->n[1],
                           a == 2 ? (long)P->nf[2] : (long)P->n[2]};
        for (long k = 0; k < d[2]; ++k) {
            for (long j = 0; j < d[1]; ++j) {
                for (long i = 0; i < d[0]; ++i) {
                    const long x[3] = {i, j, k};
                    const size_t fi = fidx(P, a, x);
                    const uint8_t fx = P->fix[a][fi];
                    if (fx == 0) {
                        continue;
                    }
                    if (fx == 2) {
                        u[a][fi] = 0.0;
                        continue;
                    }
                    const int hi = x[a] == (long)P->n[a];
                    const int f = 2 * a + hi;
                    long xc[3] = {x[0], x[1], x[2]};
                    xc[a] = hi ? x[a] - 1 : 0;
                    const FlFaceType t = P->m->face[f].type;
                    if (open_face(t)) {
                        /* zero gradient: the face behind */
                        long y[3] = {x[0], x[1], x[2]};
                        y[a] = hi ? x[a] - 1 : 1;
                        if (y[a] >= 0 && y[a] < (long)P->nf[a]) {
                            u[a][fi] = u[a][fidx(P, a, y)];
                        }
                    } else {
                        u[a][fi] = face_velocity(P, f, a, xc);
                    }
                }
            }
        }
    }
}

/* ------------------------------------------------------------------ momentum */

static double nu_face(const FlProj *P, int a, const long x[3]) {
    long lo[3] = {x[0], x[1], x[2]};
    long hi[3] = {x[0], x[1], x[2]};
    lo[a] = x[a] - 1;
    if (P->per[a]) {
        lo[a] = (lo[a] + (long)P->n[a]) % (long)P->n[a];
        hi[a] = hi[a] % (long)P->n[a];
    }
    return 0.5 * (P->nu[cidx(P, lo[0], lo[1], lo[2])] + P->nu[cidx(P, hi[0], hi[1], hi[2])]);
}

/* The Boussinesq buoyancy -beta theta g on the free face x of component a: the mean of its two
 * cells' (lattice units). */
static double buoyancy(const FlProj *P, int a, const long x[3]) {
    const FlModel *m = P->m;
    if (!m->grav || m->field0 == 0) {
        return 0.0;
    }
    long lo[3] = {x[0], x[1], x[2]}, hi[3] = {x[0], x[1], x[2]};
    lo[a] = (x[a] - 1 + (long)P->n[a]) % (long)P->n[a];
    hi[a] = x[a] % (long)P->n[a];
    const size_t ql = cidx(P, lo[0], lo[1], lo[2]), qh = cidx(P, hi[0], hi[1], hi[2]);
    const double bl =
        m->beta[(m->info[ql] >> 8) & 0xFFu] * P->phi[0][ql] * m->grav[(size_t)a * P->nc + ql];
    const double bh =
        m->beta[(m->info[qh] >> 8) & 0xFFu] * P->phi[0][qh] * m->grav[(size_t)a * P->nc + qh];
    return -0.5 * (bl + bh);
}

/* u_c at the face of component c with a-coordinate (cell) xa, b-coordinate (face) xb, the
 * third coordinate the face's: for the edge averages of the cross terms. */
static double vel_edge(const FlProj *P, int c, long y[3]) {
    long z[3] = {y[0], y[1], y[2]};
    for (int e = 0; e < 3; ++e) {
        if (e != c && P->per[e]) {
            z[e] = (z[e] % (long)P->n[e] + (long)P->n[e]) % (long)P->n[e];
        }
    }
    if (P->per[c]) {
        z[c] = (z[c] % (long)P->n[c] + (long)P->n[c]) % (long)P->n[c];
    }
    for (int e = 0; e < 3; ++e) {
        const long lim = e == c ? (long)P->nf[e] : (long)P->n[e];
        if (z[e] < 0 || z[e] >= lim) {
            return 0.0; /* outside the box: a wall or face of the box carries no flux there */
        }
    }
    return P->u[c][fidx(P, c, z)];
}

/* R(u) at the free faces of component a: minus the advection, the viscous term, the body
 * force. */
static void momentum(FlProj *P, int a) {
    const long d[3] = {a == 0 ? (long)P->nf[0] : (long)P->n[0],
                       a == 1 ? (long)P->nf[1] : (long)P->n[1],
                       a == 2 ? (long)P->nf[2] : (long)P->n[2]};
    const double g = P->m->force[a];
    for (long k = 0; k < d[2]; ++k) {
        for (long j = 0; j < d[1]; ++j) {
            for (long i = 0; i < d[0]; ++i) {
                long x[3] = {i, j, k};
                const size_t fi = fidx(P, a, x);
                if (P->fix[a][fi]) {
                    P->ra[a][fi] = 0.0;
                    continue;
                }
                const double self = P->u[a][fi];
                double adv = 0.0, lap = 0.0;
                for (int b = 0; b < 3; ++b) {
                    if (P->n[b] == 1) {
                        continue; /* a flat axis: nothing varies along it */
                    }
                    long xp[3] = {x[0], x[1], x[2]};
                    long xm[3] = {x[0], x[1], x[2]};
                    xp[b] += 1;
                    xm[b] -= 1;
                    if (b == a) {
                        const double up = vel(P, a, xp, -1, 0, self);
                        const double um = vel(P, a, xm, -1, 0, self);
                        const double cp = 0.5 * (self + up), cm = 0.5 * (self + um);
                        adv += cp * cp - cm * cm;
                        lap += up - 2.0 * self + um;
                    } else {
                        const double up = vel(P, a, xp, b, +1, self);
                        const double um = vel(P, a, xm, b, -1, self);
                        /* u_b on the two edges: the b-faces at b-index x[b] + 1 and x[b], at
                         * a-cells x[a] - 1 and x[a] */
                        long e1[3] = {x[0], x[1], x[2]}, e2[3] = {x[0], x[1], x[2]};
                        e1[a] = x[a] - 1;
                        e1[b] = x[b] + 1;
                        e2[b] = x[b] + 1;
                        const double vbp = 0.5 * (vel_edge(P, b, e1) + vel_edge(P, b, e2));
                        e1[b] = x[b];
                        e2[b] = x[b];
                        const double vbm = 0.5 * (vel_edge(P, b, e1) + vel_edge(P, b, e2));
                        adv += 0.5 * (self + up) * vbp - 0.5 * (self + um) * vbm;
                        lap += up - 2.0 * self + um;
                    }
                }
                P->ra[a][fi] = -adv + nu_face(P, a, x) * lap + g + buoyancy(P, a, x);
            }
        }
    }
}

/* ------------------------------------------------------------------ heat and scalars */

/* The cell s steps along axis a from cell x (across periodic faces), or -1 outside the box. */
static long cell_step(const FlProj *P, const long x[3], int a, long s) {
    long y[3] = {x[0], x[1], x[2]};
    y[a] += s;
    if (y[a] < 0 || y[a] >= (long)P->n[a]) {
        if (!P->per[a]) {
            return -1;
        }
        y[a] = (y[a] % (long)P->n[a] + (long)P->n[a]) % (long)P->n[a];
    }
    return (long)cidx(P, y[0], y[1], y[2]);
}

/* Van Leer's limiter psi(r) = (r + |r|) / (1 + |r|). */
static double van_leer(double r) {
    return (r + fabs(r)) / (1.0 + fabs(r));
}

/* The advected value on the face between up-wind cell cu and down-wind cell cd, with uu the cell
 * up-wind of cu (-1: none, a wall or the box's face). */
static double face_value(const FlProj *P, const double *f, size_t cu, size_t cd, long uu) {
    if (P->scheme == FL_ADVECTION_CENTRAL) {
        return 0.5 * (f[cu] + f[cd]);
    }
    const double dd = f[cd] - f[cu];
    if (uu < 0 || solid(P, (size_t)uu) || dd == 0.0) {
        return f[cu]; /* no second cell up-wind: first-order upwind (bounded) */
    }
    const double r = (f[cu] - f[uu]) / dd;
    return f[cu] + 0.5 * van_leer(r) * dd;
}

/* What a wall gives field k of fluid cell q into the fluid per step (lattice units) for a
 * condition of type t and value v (theta, a value, or a flux per face and step). */
static double wall_flux(const FlProj *P, int k, size_t q, FlTBc t, double v) {
    switch (t) {
    case FL_TBC_VALUE:
    case FL_TBC_COUPLED:
        return 2.0 * P->dif[k][q] * (v - P->phi[k][q]); /* the wall half a cell away */
    case FL_TBC_FLUX:
        return v;
    default:
        return 0.0; /* no flux, zero gradient */
    }
}

/* The flux into fluid cell q (position x) of field k through the wall of the body on its side s
 * (+1 / -1) of axis a: the condition of the link's surface. */
static double body_flux(const FlProj *P, int k, size_t q, const long x[3], int a, int s) {
    const FlModel *m = P->m;
    const int dir = 1 + 2 * a + (s > 0 ? 1 : 0); /* c = -s e_a: its upstream cell is the wall */
    FlTBc t = FL_TBC_ZERO_FLUX;
    double v = 0.0;
    if ((m->mask[q] >> dir) & 1u) {
        uint32_t below = m->mask[q] & ((1u << dir) - 1u);
        int cnt = 0;
        while (below) {
            below &= below - 1u;
            ++cnt;
        }
        const int sl = m->lslot[m->lbase[q] + (uint32_t)cnt];
        t = m->tslot[sl].type[k];
        v = m->tslot[sl].value[k];
    }
    if (t == FL_TBC_COUPLED) {
        const long w = cell_step(P, x, a, s);
        v = m->wall_theta && w >= 0 ? m->wall_theta[w] : 0.0;
    }
    return wall_flux(P, k, q, t, v);
}

/* The flux of field k through every face (along +a, lattice units per step) into P->flux, and
 * the heat into the wall cells (field 0 when it is the temperature). */
static void scalar_fluxes(FlProj *P, int k) {
    const FlModel *m = P->m;
    const double *f = P->phi[k];
    const double dv = m->units.dx * m->units.dx * m->units.dx;
    const int heat = k == 0 && m->field0;
    for (int a = 0; a < 3; ++a) {
        const long d[3] = {a == 0 ? (long)P->nf[0] : (long)P->n[0],
                           a == 1 ? (long)P->nf[1] : (long)P->n[1],
                           a == 2 ? (long)P->nf[2] : (long)P->n[2]};
        for (long kk = 0; kk < d[2]; ++kk) {
            for (long j = 0; j < d[1]; ++j) {
                for (long i = 0; i < d[0]; ++i) {
                    const long x[3] = {i, j, kk};
                    const size_t fi = fidx(P, a, x);
                    double F = 0.0;
                    if (P->n[a] == 1) {
                        P->flux[a][fi] = 0.0;
                        continue;
                    }
                    long lx[3] = {x[0], x[1], x[2]};
                    lx[a] = x[a] - 1;
                    if (lx[a] < 0 && P->per[a]) {
                        lx[a] += (long)P->n[a];
                    }
                    const long lo = lx[a] >= 0 ? (long)cidx(P, lx[0], lx[1], lx[2]) : -1;
                    const long hi = x[a] < (long)P->n[a] ? (long)cidx(P, x[0], x[1], x[2]) : -1;
                    const int lf = lo >= 0 && !solid(P, (size_t)lo);
                    const int hf = hi >= 0 && !solid(P, (size_t)hi);
                    if (lf && hf) {
                        const double u = P->u[a][fi];
                        const size_t ql = (size_t)lo, qh = (size_t)hi;
                        const double fv = u >= 0.0
                                              ? face_value(P, f, ql, qh, cell_step(P, lx, a, -1))
                                              : face_value(P, f, qh, ql, cell_step(P, x, a, 1));
                        const double dl = P->dif[k][ql], dh = P->dif[k][qh];
                        const double D = dl + dh > 0.0 ? 2.0 * dl * dh / (dl + dh) : 0.0;
                        F = u * fv - D * (f[qh] - f[ql]);
                    } else if (lf != hf && lo >= 0 && hi >= 0) {
                        /* a body's wall: what it gives the fluid cell on one side */
                        const size_t qf = lf ? (size_t)lo : (size_t)hi;
                        const size_t qs = lf ? (size_t)hi : (size_t)lo;
                        const double in = body_flux(P, k, qf, lf ? lx : x, a, lf ? +1 : -1);
                        F = lf ? -in : in;
                        if (heat && P->wall_of[qs] >= 0) {
                            P->wheat[P->wall_of[qs]] -=
                                in * m->rhocp[(m->info[qf] >> 8) & 0xFFu] * dv;
                        }
                    } else if (lf != hf) {
                        /* a face of the box */
                        const size_t qf = lf ? (size_t)lo : (size_t)hi;
                        const int face = 2 * a + (lf ? 1 : 0);
                        const FlFaceType ft = m->face[face].type;
                        const FlTBc t = m->tface[face].type[k];
                        const double v = m->tface[face].value[k];
                        const double in = wall_flux(P, k, qf, t, v);
                        double adv = 0.0;
                        if (ft == FL_FACE_VELOCITY || open_face(ft)) {
                            const double u = P->u[a][fi];
                            const int inflow = lf ? u < 0.0 : u > 0.0;
                            adv = u * (inflow && t == FL_TBC_VALUE ? v : f[qf]);
                        }
                        F = adv + (lf ? -in : in);
                    }
                    P->flux[a][fi] = F;
                }
            }
        }
    }
}

/* The right side of field k at every fluid cell: minus the divergence of the face fluxes. */
static void scalar_rhs(FlProj *P, int k) {
    scalar_fluxes(P, k);
    double *r = P->sr[k];
    for (long kk = 0; kk < (long)P->n[2]; ++kk) {
        for (long j = 0; j < (long)P->n[1]; ++j) {
            for (long i = 0; i < (long)P->n[0]; ++i) {
                const long x[3] = {i, j, kk};
                const size_t q = cidx(P, i, j, kk);
                if (solid(P, q)) {
                    r[q] = 0.0;
                    continue;
                }
                double s = 0.0;
                for (int a = 0; a < 3; ++a) {
                    if (P->n[a] == 1) {
                        continue;
                    }
                    long hi[3] = {x[0], x[1], x[2]};
                    hi[a] = x[a] + 1;
                    if (P->per[a]) {
                        hi[a] %= (long)P->n[a];
                    }
                    s += P->flux[a][fidx(P, a, hi)] - P->flux[a][fidx(P, a, x)];
                }
                r[q] = -s;
            }
        }
    }
}

/* Advance the fields one step (Adams-Bashforth, as the momentum), with the sources. */
static void scalars_step(FlProj *P) {
    const FlModel *m = P->m;
    for (int k = 0; k < P->nd; ++k) {
        scalar_rhs(P, k);
    }
    for (int k = 0; k < P->nd; ++k) {
        const double *src = m->gsrc ? m->gsrc + (size_t)k * P->nc : NULL;
        for (size_t q = 0; q < P->nc; ++q) {
            if (solid(P, q)) {
                continue;
            }
            const double r = P->have_old ? 1.5 * P->sr[k][q] - 0.5 * P->so[k][q] : P->sr[k][q];
            P->phi[k][q] += r + (src ? src[q] : 0.0);
            P->so[k][q] = P->sr[k][q];
        }
    }
}

/* ------------------------------------------------------------------ multigrid */

static void level_apply(const MgLevel *L, const double *x, double *y) {
    for (size_t q = 0; q < L->nc; ++q) {
        y[q] = L->on[q] ? L->diag[q] * x[q] : 0.0;
    }
    for (long k = 0; k < (long)L->n[2]; ++k) {
        for (long j = 0; j < (long)L->n[1]; ++j) {
            for (long i = 0; i < (long)L->n[0]; ++i) {
                const long X[3] = {i, j, k};
                const size_t q = lidx(L, i, j, k);
                for (int a = 0; a < 3; ++a) {
                    const double w = L->w[a][q];
                    if (w == 0.0) {
                        continue;
                    }
                    long Y[3] = {X[0], X[1], X[2]};
                    Y[a] = (Y[a] + 1) % (long)L->n[a];
                    const size_t r = lidx(L, Y[0], Y[1], Y[2]);
                    y[q] -= w * x[r];
                    y[r] -= w * x[q];
                }
            }
        }
    }
}

static void jacobi(MgLevel *L, int sweeps) {
    for (int s = 0; s < sweeps; ++s) {
        level_apply(L, L->x, L->t);
        for (size_t q = 0; q < L->nc; ++q) {
            if (L->on[q] && L->diag[q] > 0.0) {
                L->x[q] += MG_OMEGA * (L->b[q] - L->t[q]) / L->diag[q];
            }
        }
    }
}

/* Remove the mean over the unknowns when the level has no Dirichlet face (the operator's null
 * space is the constants). */
static void level_mean_free(const MgLevel *L, double *v, int singular) {
    if (!singular) {
        return;
    }
    double s = 0.0;
    size_t c = 0;
    for (size_t q = 0; q < L->nc; ++q) {
        if (L->on[q]) {
            s += v[q];
            ++c;
        }
    }
    const double mean = c ? s / (double)c : 0.0;
    for (size_t q = 0; q < L->nc; ++q) {
        v[q] = L->on[q] ? v[q] - mean : 0.0;
    }
}

static void vcycle(FlProj *P, int l, int singular) {
    MgLevel *L = &P->lev[l];
    if (l == P->nlev - 1) {
        jacobi(L, MG_COARSE_IT);
        return;
    }
    jacobi(L, MG_PRE);
    level_apply(L, L->x, L->t);
    for (size_t q = 0; q < L->nc; ++q) {
        L->r[q] = L->on[q] ? L->b[q] - L->t[q] : 0.0;
    }
    MgLevel *C = &P->lev[l + 1];
    memset(C->b, 0, C->nc * sizeof(double));
    memset(C->x, 0, C->nc * sizeof(double));
    for (long k = 0; k < (long)L->n[2]; ++k) {
        for (long j = 0; j < (long)L->n[1]; ++j) {
            for (long i = 0; i < (long)L->n[0]; ++i) {
                C->b[lidx(C, i / 2, j / 2, k / 2)] += L->r[lidx(L, i, j, k)];
            }
        }
    }
    level_mean_free(C, C->b, singular);
    vcycle(P, l + 1, singular);
    for (long k = 0; k < (long)L->n[2]; ++k) {
        for (long j = 0; j < (long)L->n[1]; ++j) {
            for (long i = 0; i < (long)L->n[0]; ++i) {
                const size_t q = lidx(L, i, j, k);
                if (L->on[q]) {
                    L->x[q] += C->x[lidx(C, i / 2, j / 2, k / 2)];
                }
            }
        }
    }
    jacobi(L, MG_POST);
}

/* z = M r: one V-cycle from zero. */
static void precondition(FlProj *P, const double *r, double *z, int singular) {
    MgLevel *L = &P->lev[0];
    memcpy(L->b, r, L->nc * sizeof(double));
    memset(L->x, 0, L->nc * sizeof(double));
    vcycle(P, 0, singular);
    memcpy(z, L->x, L->nc * sizeof(double));
    level_mean_free(L, z, singular);
}

static double dot_on(const MgLevel *L, const double *a, const double *b) {
    double s = 0.0;
    for (size_t q = 0; q < L->nc; ++q) {
        if (L->on[q]) {
            s += a[q] * b[q];
        }
    }
    return s;
}

int fl_proj_poisson(FlProj *P, const double *rhs, double *x) {
    MgLevel *L = &P->lev[0];
    int singular = 1;
    for (size_t q = 0; q < L->nc && singular; ++q) {
        singular = !(L->on[q] && L->dw[q] > 0.0);
    }
    double *r = L->r, *z = P->pz, *p = P->pp, *Ap = P->pq;
    /* the right side, compatible when singular */
    double *b = L->t; /* scratch until the first V-cycle */
    double bn = 0.0;
    for (size_t q = 0; q < L->nc; ++q) {
        b[q] = L->on[q] ? rhs[q] : 0.0;
    }
    level_mean_free(L, b, singular);
    bn = sqrt(dot_on(L, b, b));
    level_apply(L, x, Ap);
    for (size_t q = 0; q < L->nc; ++q) {
        r[q] = L->on[q] ? b[q] - Ap[q] : 0.0;
    }
    level_mean_free(L, r, singular);
    double rn = sqrt(dot_on(L, r, r));
    P->last_iter = 0;
    P->last_res = bn > 0.0 ? rn / bn : 0.0;
    if (bn == 0.0 || rn <= P->tol * bn) {
        level_mean_free(L, x, singular);
        return 0;
    }
    /* the V-cycle uses L->r and L->t: keep r apart */
    double *rr = (double *)malloc(L->nc * sizeof(double));
    if (!rr) {
        return -1;
    }
    memcpy(rr, r, L->nc * sizeof(double));
    precondition(P, rr, z, singular);
    memcpy(p, z, L->nc * sizeof(double));
    double rz = dot_on(L, rr, z);
    int it = 0;
    for (; it < P->max_iter; ++it) {
        level_apply(L, p, Ap);
        const double pAp = dot_on(L, p, Ap);
        if (!(pAp > 0.0)) {
            break;
        }
        const double alpha = rz / pAp;
        for (size_t q = 0; q < L->nc; ++q) {
            if (L->on[q]) {
                x[q] += alpha * p[q];
                rr[q] -= alpha * Ap[q];
            }
        }
        level_mean_free(L, rr, singular);
        rn = sqrt(dot_on(L, rr, rr));
        if (rn <= P->tol * bn) {
            ++it;
            break;
        }
        precondition(P, rr, z, singular);
        const double rz2 = dot_on(L, rr, z);
        const double beta = rz2 / rz;
        rz = rz2;
        for (size_t q = 0; q < L->nc; ++q) {
            p[q] = L->on[q] ? z[q] + beta * p[q] : 0.0;
        }
    }
    free(rr);
    level_mean_free(L, x, singular);
    P->last_iter = it;
    P->last_res = rn / bn;
    return rn <= P->tol * bn ? 0 : 1;
}

/* ------------------------------------------------------------------ steps */

/* Cell-centred velocities into P->uc (3 n). */
static void centre_velocities(FlProj *P) {
    const size_t n = P->nc;
    for (long k = 0; k < (long)P->n[2]; ++k) {
        for (long j = 0; j < (long)P->n[1]; ++j) {
            for (long i = 0; i < (long)P->n[0]; ++i) {
                const long x[3] = {i, j, k};
                const size_t q = cidx(P, i, j, k);
                for (int a = 0; a < 3; ++a) {
                    long lo[3] = {x[0], x[1], x[2]}, hi[3] = {x[0], x[1], x[2]};
                    hi[a] = x[a] + 1;
                    if (P->per[a]) {
                        hi[a] %= (long)P->n[a];
                    }
                    P->uc[(size_t)a * n + q] =
                        solid(P, q) ? 0.0
                                    : 0.5 * (P->u[a][fidx(P, a, lo)] + P->u[a][fidx(P, a, hi)]);
                }
            }
        }
    }
}

void fl_proj_init(FlProj *P, const double *mac) {
    /* faces from the cell-centred velocities of mac (lattice): the mean of their two cells */
    const size_t n = P->nc;
    for (int a = 0; a < 3; ++a) {
        const long d[3] = {a == 0 ? (long)P->nf[0] : (long)P->n[0],
                           a == 1 ? (long)P->nf[1] : (long)P->n[1],
                           a == 2 ? (long)P->nf[2] : (long)P->n[2]};
        for (long k = 0; k < d[2]; ++k) {
            for (long j = 0; j < d[1]; ++j) {
                for (long i = 0; i < d[0]; ++i) {
                    const long x[3] = {i, j, k};
                    const size_t fi = fidx(P, a, x);
                    if (P->fix[a][fi]) {
                        continue;
                    }
                    long lo[3] = {x[0], x[1], x[2]};
                    long hi[3] = {x[0], x[1], x[2]};
                    lo[a] = (x[a] - 1 + (long)P->n[a]) % (long)P->n[a];
                    hi[a] = x[a] % (long)P->n[a];
                    P->u[a][fi] = 0.5 * (mac[(size_t)(1 + a) * n + cidx(P, lo[0], lo[1], lo[2])] +
                                         mac[(size_t)(1 + a) * n + cidx(P, hi[0], hi[1], hi[2])]);
                }
            }
        }
    }
    for (int k = 0; k < P->nd; ++k) {
        for (size_t q = 0; q < n; ++q) {
            P->phi[k][q] = solid(P, q) ? 0.0 : mac[(size_t)(FL_MAC + k) * n + q];
            P->so[k][q] = 0.0;
        }
    }
    P->t = 0.0;
    apply_bc(P, P->u);
    P->have_old = 0;
}

/* The macroscopic values the module reads: rho - 1 (the pressure over c_s^2), the centre
 * velocities and the viscous dissipation 2 nu S:S, lattice units. */
static void write_mac(FlProj *P, double *mac) {
    const size_t n = P->nc;
    centre_velocities(P);
    for (size_t q = 0; q < n; ++q) {
        mac[q] = solid(P, q) ? 0.0 : P->p[q] / FL_CS2;
        for (int a = 0; a < 3; ++a) {
            mac[(size_t)(1 + a) * n + q] = P->uc[(size_t)a * n + q];
        }
    }
    for (long k = 0; k < (long)P->n[2]; ++k) {
        for (long j = 0; j < (long)P->n[1]; ++j) {
            for (long i = 0; i < (long)P->n[0]; ++i) {
                const long x[3] = {i, j, k};
                const size_t q = cidx(P, i, j, k);
                if (solid(P, q)) {
                    mac[4 * n + q] = 0.0;
                    continue;
                }
                double g[3][3];
                for (int b = 0; b < 3; ++b) {
                    long xp[3] = {x[0], x[1], x[2]}, xm[3] = {x[0], x[1], x[2]};
                    xp[b] += 1;
                    xm[b] -= 1;
                    double hp = 1.0, hm = 1.0;
                    for (int c = 0; c < 3; ++c) {
                        g[c][b] = 0.0;
                    }
                    if (P->n[b] == 1) {
                        continue;
                    }
                    if (P->per[b]) {
                        xp[b] %= (long)P->n[b];
                        xm[b] = (xm[b] + (long)P->n[b]) % (long)P->n[b];
                    }
                    const int has_p =
                        xp[b] < (long)P->n[b] && !solid(P, cidx(P, xp[0], xp[1], xp[2]));
                    const int has_m = xm[b] >= 0 && !solid(P, cidx(P, xm[0], xm[1], xm[2]));
                    for (int c = 0; c < 3; ++c) {
                        /* a wall half a cell away at rest */
                        const double up =
                            has_p ? P->uc[(size_t)c * n + cidx(P, xp[0], xp[1], xp[2])] : 0.0;
                        const double um =
                            has_m ? P->uc[(size_t)c * n + cidx(P, xm[0], xm[1], xm[2])] : 0.0;
                        hp = has_p ? 1.0 : 0.5;
                        hm = has_m ? 1.0 : 0.5;
                        g[c][b] = (up - um) / (hp + hm);
                    }
                }
                double ss = 0.0;
                for (int c = 0; c < 3; ++c) {
                    for (int b = 0; b < 3; ++b) {
                        const double s = 0.5 * (g[c][b] + g[b][c]);
                        ss += s * s;
                    }
                }
                mac[4 * n + q] = 2.0 * P->nu[q] * ss;
            }
        }
    }
    for (int k = 0; k < P->nd; ++k) {
        for (size_t q = 0; q < n; ++q) {
            mac[(size_t)(FL_MAC + k) * n + q] = solid(P, q) ? 0.0 : P->phi[k][q];
        }
    }
}

int fl_proj_step(FlProj *P, double *mac) {
    for (int a = 0; a < 3; ++a) {
        momentum(P, a);
    }
    scalars_step(P); /* by u^n, before the momentum's Adams-Bashforth flag turns on */
    for (int a = 0; a < 3; ++a) {
        for (size_t f = 0; f < P->fcount[a]; ++f) {
            const double r = P->have_old ? 1.5 * P->ra[a][f] - 0.5 * P->ro[a][f] : P->ra[a][f];
            P->us[a][f] = P->u[a][f] + r;
            P->ro[a][f] = P->ra[a][f];
        }
    }
    P->have_old = 1;
    P->t += 1.0;
    apply_bc(P, P->us);
    /* divergence of u* and the pressure: A p = -div u* (+ the Dirichlet faces' pressure) */
    for (long k = 0; k < (long)P->n[2]; ++k) {
        for (long j = 0; j < (long)P->n[1]; ++j) {
            for (long i = 0; i < (long)P->n[0]; ++i) {
                const long x[3] = {i, j, k};
                const size_t q = cidx(P, i, j, k);
                if (solid(P, q)) {
                    P->div[q] = 0.0;
                    continue;
                }
                double dv = 0.0, extra = 0.0;
                for (int a = 0; a < 3; ++a) {
                    if (P->n[a] == 1) {
                        continue;
                    }
                    long lo[3] = {x[0], x[1], x[2]}, hi[3] = {x[0], x[1], x[2]};
                    hi[a] = x[a] + 1;
                    if (P->per[a]) {
                        hi[a] %= (long)P->n[a];
                    }
                    dv += P->us[a][fidx(P, a, hi)] - P->us[a][fidx(P, a, lo)];
                    if (!P->per[a]) {
                        if (x[a] == 0 && open_face(P->m->face[2 * a].type)) {
                            extra += 2.0 * face_pressure(P, 2 * a);
                        }
                        if (x[a] == (long)P->n[a] - 1 && open_face(P->m->face[2 * a + 1].type)) {
                            extra += 2.0 * face_pressure(P, 2 * a + 1);
                        }
                    }
                }
                P->div[q] = -dv + extra;
            }
        }
    }
    const int rc = fl_proj_poisson(P, P->div, P->p);
    if (rc < 0) {
        return -1;
    }
    /* u = u* - grad p on the free faces and the open box faces */
    for (int a = 0; a < 3; ++a) {
        const long d[3] = {a == 0 ? (long)P->nf[0] : (long)P->n[0],
                           a == 1 ? (long)P->nf[1] : (long)P->n[1],
                           a == 2 ? (long)P->nf[2] : (long)P->n[2]};
        for (long k = 0; k < d[2]; ++k) {
            for (long j = 0; j < d[1]; ++j) {
                for (long i = 0; i < d[0]; ++i) {
                    const long x[3] = {i, j, k};
                    const size_t fi = fidx(P, a, x);
                    double v = P->us[a][fi];
                    const uint8_t fx = P->fix[a][fi];
                    if (fx == 0) {
                        long lo[3] = {x[0], x[1], x[2]};
                        long hi[3] = {x[0], x[1], x[2]};
                        lo[a] = (x[a] - 1 + (long)P->n[a]) % (long)P->n[a];
                        hi[a] = x[a] % (long)P->n[a];
                        v -=
                            P->p[cidx(P, hi[0], hi[1], hi[2])] - P->p[cidx(P, lo[0], lo[1], lo[2])];
                    } else if (fx == 1) {
                        const int hi = x[a] == (long)P->n[a];
                        const int f = 2 * a + hi;
                        if (open_face(P->m->face[f].type)) {
                            long c[3] = {x[0], x[1], x[2]};
                            c[a] = hi ? x[a] - 1 : 0;
                            const double pc = P->p[cidx(P, c[0], c[1], c[2])];
                            const double pf = face_pressure(P, f);
                            v -= hi ? 2.0 * (pf - pc) : 2.0 * (pc - pf);
                        }
                    }
                    P->u[a][fi] = v;
                }
            }
        }
    }
    write_mac(P, mac);
    return rc;
}

int fl_proj_iterations(const FlProj *P, double *residual) {
    if (residual) {
        *residual = P->last_res;
    }
    return P->last_iter;
}

/* Largest |div u| over the fluid cells (lattice units: per step). */
double fl_proj_divergence(const FlProj *P) {
    double mx = 0.0;
    for (long k = 0; k < (long)P->n[2]; ++k) {
        for (long j = 0; j < (long)P->n[1]; ++j) {
            for (long i = 0; i < (long)P->n[0]; ++i) {
                const long x[3] = {i, j, k};
                const size_t q = cidx(P, i, j, k);
                if (solid(P, q)) {
                    continue;
                }
                double dv = 0.0;
                for (int a = 0; a < 3; ++a) {
                    if (P->n[a] == 1) {
                        continue;
                    }
                    long lo[3] = {x[0], x[1], x[2]}, hi[3] = {x[0], x[1], x[2]};
                    hi[a] = x[a] + 1;
                    if (P->per[a]) {
                        hi[a] %= (long)P->n[a];
                    }
                    dv += P->u[a][fidx(P, a, hi)] - P->u[a][fidx(P, a, lo)];
                }
                mx = fmax(mx, fabs(dv));
            }
        }
    }
    return mx;
}

/* Force on the walls of force definition k (lattice units): the pressure and the viscous shear
 * on the faces between its walls and the fluid, from the axis links of the model's lists. */
void fl_proj_force(FlProj *P, int k, double out[3]) {
    const FlModel *m = P->m;
    const size_t n = P->nc;
    out[0] = out[1] = out[2] = 0.0;
    if (k < 0 || k >= m->nforce) {
        return;
    }
    centre_velocities(P);
    for (int e = 0; e < m->force_count[k]; ++e) {
        const int l = m->force_link[m->force_first[k] + e];
        const int d = m->ldir[l];
        const int *c = m->lat.c[d];
        int axis = -1, nz = 0;
        for (int a = 0; a < 3; ++a) {
            if (c[a] != 0) {
                axis = a;
                ++nz;
            }
        }
        if (nz != 1) {
            continue; /* the diagonal links: the faces are counted by the axis ones */
        }
        const size_t q = m->lcell[l];
        /* the wall is at x - c: its outward normal (from the fluid into the body) is -c */
        const double s = -(double)c[axis];
        out[axis] += P->p[q] * s;
        for (int b = 0; b < 3; ++b) {
            if (b != axis) {
                out[b] += P->nu[q] * P->uc[(size_t)b * n + q] / 0.5;
            }
        }
    }
}

/* Pack and unpack the solver's state (faces, the previous right sides, the pressure, the
 * Adams-Bashforth flag, the step count) for checkpoints. Size in doubles. */
size_t fl_proj_state_size(const FlProj *P) {
    return 2u * (P->fcount[0] + P->fcount[1] + P->fcount[2]) + P->nc + 2u;
}

void fl_proj_pack(const FlProj *P, double *dst) {
    for (int a = 0; a < 3; ++a) {
        memcpy(dst, P->u[a], P->fcount[a] * sizeof(double));
        dst += P->fcount[a];
        memcpy(dst, P->ro[a], P->fcount[a] * sizeof(double));
        dst += P->fcount[a];
    }
    memcpy(dst, P->p, P->nc * sizeof(double));
    dst += P->nc;
    dst[0] = (double)P->have_old;
    dst[1] = P->t;
}

size_t fl_proj_fields_size(const FlProj *P) {
    return 2u * (size_t)P->nd * P->nc;
}

void fl_proj_pack_fields(const FlProj *P, double *dst) {
    for (int k = 0; k < P->nd; ++k) {
        memcpy(dst, P->phi[k], P->nc * sizeof(double));
        dst += P->nc;
        memcpy(dst, P->so[k], P->nc * sizeof(double));
        dst += P->nc;
    }
}

void fl_proj_unpack_fields(FlProj *P, const double *src) {
    for (int k = 0; k < P->nd; ++k) {
        memcpy(P->phi[k], src, P->nc * sizeof(double));
        src += P->nc;
        memcpy(P->so[k], src, P->nc * sizeof(double));
        src += P->nc;
    }
}

void fl_proj_take_wall_heat(FlProj *P, double *acc) {
    for (int w = 0; w < P->m->nwall; ++w) {
        acc[w] += P->wheat[w];
        P->wheat[w] = 0.0;
    }
}

void fl_proj_unpack(FlProj *P, const double *src, double *mac) {
    for (int a = 0; a < 3; ++a) {
        memcpy(P->u[a], src, P->fcount[a] * sizeof(double));
        src += P->fcount[a];
        memcpy(P->ro[a], src, P->fcount[a] * sizeof(double));
        src += P->fcount[a];
    }
    memcpy(P->p, src, P->nc * sizeof(double));
    src += P->nc;
    P->have_old = src[0] != 0.0;
    P->t = src[1];
    if (mac) {
        write_mac(P, mac);
    }
}
