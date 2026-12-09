/*
 * Surface-to-surface radiation in enclosures (docs/physics/heat.md): every boundary face whose
 * boundary condition is `exchange` is a gray, diffuse patch. View factors come from Monte Carlo
 * ray casting through the region's cells (cosine-weighted rays from random points of each
 * patch, marched cell by cell; periodic axes wrap, rays that leave the region or hit a face
 * that does not take part go to the surroundings). Reciprocity is enforced on the result. The
 * radiosity of the enclosure is solved from the patches' temperatures, and each patch then
 * acts as a radiating face towards its irradiation G: net power in = eps A (G - sigma T^4),
 * with the emission implicit in the step and G held from its start.
 */
#include "heat/heat.h"

#include "numerics/philox.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TWO_PI 6.283185307179586476925286766559

static size_t cell_of(const HeatModel *m, const long ijk[3]) {
    return (size_t)ijk[0] + (size_t)m->n[0] * ((size_t)ijk[1] + (size_t)m->n[1] * (size_t)ijk[2]);
}

static int cmp_long(const void *a, const void *b) {
    const long x = *(const long *)a, y = *(const long *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

void heat_exchange_free(HeatModel *m) {
    free(m->patch);
    free(m->patch_of);
    free(m->vf_row);
    free(m->vf_col);
    free(m->vf_val);
    free(m->irr);
    free(m->rc_bc);
    m->patch = NULL;
    m->patch_of = NULL;
    m->vf_row = m->vf_col = NULL;
    m->vf_val = NULL;
    m->irr = NULL;
    m->rc_bc = m->rt4_bc = NULL;
    m->npatch = 0;
}

/* March a ray from point p (region coordinates, on the boundary of `start` cell) in direction
 * d. The patch it lands on, or -1 for the surroundings. */
static long march(const HeatModel *m, const long start[3], const double p[3], const double d[3]) {
    long c[3] = {start[0], start[1], start[2]};
    double tmax[3], tdelta[3];
    int step[3];
    for (int a = 0; a < 3; ++a) {
        step[a] = d[a] > 0.0 ? 1 : (d[a] < 0.0 ? -1 : 0);
        if (step[a] == 0) {
            tmax[a] = tdelta[a] = INFINITY;
            continue;
        }
        const double next = (double)(c[a] + (step[a] > 0 ? 1 : 0)) * m->h[a];
        tmax[a] = (next - p[a]) / d[a];
        if (tmax[a] < 0.0) {
            tmax[a] = 0.0;
        }
        tdelta[a] = m->h[a] / fabs(d[a]);
    }
    int last = -1;
    const long limit = 64L * ((long)m->n[0] + (long)m->n[1] + (long)m->n[2]);
    for (long it = 0; it < limit; ++it) {
        for (int a = 0; a < 3; ++a) {
            if (c[a] < 0 || c[a] >= (long)m->n[a]) {
                if (!(m->periodic & (1u << a))) {
                    return -1; /* left the region */
                }
                c[a] = (c[a] + (long)m->n[a]) % (long)m->n[a];
            }
        }
        const size_t q = cell_of(m, c);
        if (m->cell_mat[q] >= 0) {
            if (last < 0) {
                return -1;
            }
            /* entered through the face of axis `last` that faces the ray's origin */
            const int dir = step[last] > 0 ? 0 : 1; /* 0: the -side face, 1: the +side */
            return m->patch_of[6 * q + 2 * (size_t)last + (size_t)dir];
        }
        int a = 0;
        if (tmax[1] < tmax[a]) {
            a = 1;
        }
        if (tmax[2] < tmax[a]) {
            a = 2;
        }
        c[a] += step[a];
        tmax[a] += tdelta[a];
        last = a;
    }
    return -1;
}

int heat_exchange_init(HeatModel *m, int rays, uint64_t seed, char *err, size_t n) {
    /* the patches: exchange faces of active cells */
    const size_t nc = m->ncell;
    m->patch_of = (long *)malloc(6 * (nc ? nc : 1) * sizeof(long));
    if (!m->patch_of) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    for (size_t i = 0; i < 6 * nc; ++i) {
        m->patch_of[i] = -1;
    }
    size_t cap = 0;
    size_t q = 0;
    const double area[3] = {m->h[1] * m->h[2], m->h[0] * m->h[2], m->h[0] * m->h[1]};
    for (uint32_t k = 0; k < m->n[2]; ++k) {
        for (uint32_t j = 0; j < m->n[1]; ++j) {
            for (uint32_t i = 0; i < m->n[0]; ++i, ++q) {
                if (m->cell_mat[q] < 0) {
                    continue;
                }
                const uint32_t ijk[3] = {i, j, k};
                for (int a = 0; a < 3; ++a) {
                    for (int d = 0; d < 2; ++d) {
                        long nb[3] = {(long)i, (long)j, (long)k};
                        nb[a] += d ? 1 : -1;
                        int outside = nb[a] < 0 || nb[a] >= (long)m->n[a];
                        if (outside && (m->periodic & (1u << a)) && m->n[a] > 1) {
                            nb[a] = (nb[a] + (long)m->n[a]) % (long)m->n[a];
                            outside = 0;
                        }
                        if (!outside && m->cell_mat[cell_of(m, nb)] >= 0) {
                            continue; /* an interior face */
                        }
                        const int face = outside ? 2 * a + d : HEAT_SURFACE;
                        if (m->bc[face].type != HEAT_BC_EXCHANGE) {
                            continue;
                        }
                        if ((size_t)m->npatch == cap) {
                            cap = cap ? 2 * cap : 256;
                            HeatPatch *np = (HeatPatch *)realloc(m->patch, cap * sizeof *np);
                            if (!np) {
                                snprintf(err, n, "out of memory");
                                return -1;
                            }
                            m->patch = np;
                        }
                        HeatPatch *pt = &m->patch[m->npatch];
                        pt->cell = q;
                        pt->axis = a;
                        pt->dir = d;
                        pt->area = area[a];
                        pt->face = face;
                        pt->eps = 1.0;
                        (void)ijk;
                        m->patch_of[6 * q + 2 * (size_t)a + (size_t)d] = m->npatch;
                        ++m->npatch;
                    }
                }
            }
        }
    }
    if (m->npatch == 0) {
        return 0;
    }
    const size_t np = (size_t)m->npatch;
    m->vf_row = (long *)calloc(np + 1, sizeof(long));
    m->irr = (double *)calloc(np, sizeof(double));
    m->rc_bc = (double *)calloc(2 * nc, sizeof(double));
    long *hits = (long *)malloc((size_t)rays * sizeof(long));
    if (!m->vf_row || !m->irr || !m->rc_bc || !hits) {
        free(hits);
        snprintf(err, n, "out of memory");
        return -1;
    }
    m->rt4_bc = m->rc_bc + nc;
    /* rays: CSR rows of (patch hit, count); column np is the surroundings */
    size_t vcap = np * 8, nnz = 0;
    m->vf_col = (long *)malloc(vcap * sizeof(long));
    m->vf_val = (double *)malloc(vcap * sizeof(double));
    for (size_t i = 0; i < np && m->vf_col && m->vf_val; ++i) {
        const HeatPatch *pt = &m->patch[i];
        const int a = pt->axis, a1 = (a + 1) % 3, a2 = (a + 2) % 3;
        const double sgn = pt->dir ? 1.0 : -1.0;
        long ijk[3];
        ijk[0] = (long)(pt->cell % m->n[0]);
        ijk[1] = (long)((pt->cell / m->n[0]) % m->n[1]);
        ijk[2] = (long)(pt->cell / ((size_t)m->n[0] * m->n[1]));
        for (int r = 0; r < rays; ++r) {
            HemPhilox4 ctr = {{(uint32_t)r, (uint32_t)i, 0x48454154u, 0u}};
            const HemPhilox4 w = hem_philox4x32_10(ctr, (uint32_t)seed, (uint32_t)(seed >> 32));
            const double u = (w.v[0] + 0.5) / 4294967296.0, v = (w.v[1] + 0.5) / 4294967296.0;
            const double r1 = (w.v[2] + 0.5) / 4294967296.0, r2 = (w.v[3] + 0.5) / 4294967296.0;
            double p[3], d[3];
            p[a] = (double)(ijk[a] + pt->dir) * m->h[a];
            p[a1] = ((double)ijk[a1] + u) * m->h[a1];
            p[a2] = ((double)ijk[a2] + v) * m->h[a2];
            const double st = sqrt(r1), ph = TWO_PI * r2;
            d[a] = sgn * sqrt(1.0 - r1);
            d[a1] = st * cos(ph);
            d[a2] = st * sin(ph);
            long start[3] = {ijk[0], ijk[1], ijk[2]};
            start[a] += pt->dir ? 1 : -1;
            const long hit = march(m, start, p, d);
            hits[r] = hit < 0 ? (long)np : hit; /* the surroundings last */
        }
        /* count hits per target */
        qsort(hits, (size_t)rays, sizeof *hits, cmp_long);
        for (int x = 0; x < rays;) {
            int y = x;
            while (y < rays && hits[y] == hits[x]) {
                ++y;
            }
            if (nnz == vcap) {
                vcap *= 2;
                long *nc2 = (long *)realloc(m->vf_col, vcap * sizeof(long));
                double *nv2 = nc2 ? (double *)realloc(m->vf_val, vcap * sizeof(double)) : NULL;
                if (!nc2 || !nv2) {
                    if (nc2) {
                        m->vf_col = nc2;
                    }
                    free(hits);
                    snprintf(err, n, "out of memory for the view factors");
                    return -1;
                }
                m->vf_col = nc2;
                m->vf_val = nv2;
            }
            m->vf_col[nnz] = hits[x];
            m->vf_val[nnz] = (double)(y - x) / (double)rays;
            ++nnz;
            x = y;
        }
        m->vf_row[i + 1] = (long)nnz;
    }
    free(hits);
    if (!m->vf_col || !m->vf_val) {
        snprintf(err, n, "out of memory for the view factors");
        return -1;
    }
    /* reciprocity: A_i F_ij = A_j F_ji, by averaging the two estimates (equal areas within a
     * region of one cell size per axis pair; the surroundings keep the remainder) */
    for (size_t i = 0; i < np; ++i) {
        for (long e = m->vf_row[i]; e < m->vf_row[i + 1]; ++e) {
            const long j = m->vf_col[e];
            if (j >= (long)np || (size_t)j <= i) {
                continue;
            }
            /* rows are sorted by column: find i in row j */
            double back = 0.0;
            long eb = -1, lo = m->vf_row[j], hi = m->vf_row[j + 1];
            while (lo < hi) {
                const long mid = lo + (hi - lo) / 2;
                if (m->vf_col[mid] < (long)i) {
                    lo = mid + 1;
                } else {
                    hi = mid;
                }
            }
            if (lo < m->vf_row[j + 1] && m->vf_col[lo] == (long)i) {
                back = m->vf_val[lo];
                eb = lo;
            }
            const double ai = m->patch[i].area, aj = m->patch[j].area;
            const double af = 0.5 * (ai * m->vf_val[e] + aj * back);
            if (eb >= 0) {
                m->vf_val[e] = af / ai;
                m->vf_val[eb] = af / aj;
            }
        }
    }
    m->rays = rays;
    return 0;
}

void heat_exchange_emissivities(HeatModel *m, const double *eps_cell) {
    for (int i = 0; i < m->npatch; ++i) {
        HeatPatch *pt = &m->patch[i];
        const double e = m->bc[pt->face].emissivity;
        pt->eps = e >= 0.0 ? e : eps_cell[pt->cell];
    }
}

void heat_exchange_update(HeatModel *m, const double *theta, int iterations) {
    const size_t np = (size_t)m->npatch;
    if (np == 0) {
        return;
    }
    /* radiosity J = eps sigma T^4 + (1 - eps) G, G_i = sum_j F_ij J_j (+ surroundings);
     * Gauss-Seidel on J, which converges as (1 - eps) F < 1 */
    double *J = (double *)malloc(np * sizeof(double));
    if (!J) {
        return;
    }
    for (size_t i = 0; i < np; ++i) {
        const double T = m->t0 + theta[m->patch[i].cell];
        J[i] = HEAT_SIGMA * T * T * T * T;
    }
    for (int it = 0; it < iterations; ++it) {
        double change = 0.0, size = 0.0;
        for (size_t i = 0; i < np; ++i) {
            const HeatPatch *pt = &m->patch[i];
            double g = 0.0;
            for (long e = m->vf_row[i]; e < m->vf_row[i + 1]; ++e) {
                const long j = m->vf_col[e];
                if (j >= (long)np) {
                    /* the surroundings this patch sees, at its boundary's sink temperature */
                    const double ta = m->bc[pt->face].rad_temp;
                    g += m->vf_val[e] * HEAT_SIGMA * ta * ta * ta * ta;
                } else {
                    g += m->vf_val[e] * J[j];
                }
            }
            const double T = m->t0 + theta[pt->cell];
            const double jn = pt->eps * HEAT_SIGMA * T * T * T * T + (1.0 - pt->eps) * g;
            change = fmax(change, fabs(jn - J[i]));
            size = fmax(size, fabs(jn));
            J[i] = jn;
            m->irr[i] = g;
        }
        if (change <= 1e-12 * size) {
            break;
        }
    }
    free(J);
    heat_exchange_apply(m);
}

void heat_exchange_apply(HeatModel *m) {
    if (m->npatch == 0 || !m->rc_bc) {
        return;
    }
    const size_t nc = m->ncell;
    double *rt4 = (double *)malloc((nc ? nc : 1) * sizeof(double));
    if (!rt4) {
        return;
    }
    for (size_t q = 0; q < nc; ++q) {
        m->rc[q] = m->rc_bc[q];
        rt4[q] = m->rt4_bc[q];
    }
    for (int i = 0; i < m->npatch; ++i) {
        const HeatPatch *pt = &m->patch[i];
        const double r = pt->eps * HEAT_SIGMA * pt->area;
        m->rc[pt->cell] += r;
        rt4[pt->cell] += r * m->irr[i] / HEAT_SIGMA; /* sigma T_sink^4 = G */
    }
    for (size_t q = 0; q < nc; ++q) {
        m->tr[q] = m->rc[q] > 0.0 ? sqrt(sqrt(rt4[q] / m->rc[q])) : 0.0;
    }
    free(rt4);
}
