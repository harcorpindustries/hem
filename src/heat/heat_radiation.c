/*
 * Surface-to-surface radiation in enclosures (docs/physics/heat.md): every boundary face whose
 * boundary condition is `exchange` is a gray, diffuse patch. View factors come from Monte Carlo
 * ray casting through the region's cells (cosine-weighted rays from random points of each
 * patch, marched cell by cell; periodic axes wrap, rays that leave the region or hit a face
 * that does not take part go to the surroundings). Irradiation is what arrives from the
 * others (A_j G_j = sum_i A_i F_ij J_i), so the exchange conserves energy whatever the
 * statistical error of the view factors. The radiosity of the enclosure is solved from the patches'
 * temperatures, and each patch then acts as a radiating face towards its irradiation G: net power
 * in = eps A (G - sigma T^4), with the emission implicit in the step and G held from its start.
 */
#include "heat/heat.h"

#include "numerics/philox.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TWO_PI 6.283185307179586476925286766559

/* Signed distance from p to the surface of a shape (negative inside); NAN for shapes without
 * a usable surface here (meshes, wires, sheets). */
double heat_shape_sdf(const HemShape *sh, const double p[3]) {
    switch (sh->type) {
    case HEM_SHAPE_SPHERE: {
        const double dx = p[0] - sh->center[0], dy = p[1] - sh->center[1],
                     dz = p[2] - sh->center[2];
        return sqrt(dx * dx + dy * dy + dz * dz) - sh->radius;
    }
    case HEM_SHAPE_BOX: {
        double out = 0.0, in = -INFINITY;
        for (int a = 0; a < 3; ++a) {
            const double c = 0.5 * (sh->min[a] + sh->max[a]), hw = 0.5 * (sh->max[a] - sh->min[a]);
            const double d = fabs(p[a] - c) - hw;
            out += d > 0.0 ? d * d : 0.0;
            in = fmax(in, d);
        }
        return out > 0.0 ? sqrt(out) : in;
    }
    case HEM_SHAPE_CYLINDER: {
        const int a = sh->axis, u = (a + 1) % 3, v = (a + 2) % 3;
        const double du = p[u] - sh->center[u], dv = p[v] - sh->center[v];
        const double dr = sqrt(du * du + dv * dv) - sh->radius;
        const double dh = fabs(p[a] - (sh->center[a] + 0.5 * sh->height)) - 0.5 * sh->height;
        const double ox = dr > 0.0 ? dr : 0.0, oy = dh > 0.0 ? dh : 0.0;
        return sqrt(ox * ox + oy * oy) + fmin(fmax(dr, dh), 0.0);
    }
    default:
        return NAN;
    }
}

/* The outward unit normal of a shape's surface nearest to p (central differences of the
 * distance). */
void heat_shape_normal(const HemShape *sh, const double p[3], double step, double n[3]) {
    double len = 0.0;
    for (int a = 0; a < 3; ++a) {
        double hi[3] = {p[0], p[1], p[2]}, lo[3] = {p[0], p[1], p[2]};
        hi[a] += step;
        lo[a] -= step;
        n[a] = heat_shape_sdf(sh, hi) - heat_shape_sdf(sh, lo);
        len += n[a] * n[a];
    }
    len = sqrt(len);
    for (int a = 0; a < 3; ++a) {
        n[a] = len > 0.0 ? n[a] / len : 0.0;
    }
}

/* Does the ray p + t d, in the cell entered at tcur and left at the smallest of tmax, reach
 * the true body behind patch pt? Samples the distance to its surface along the segment. */
static int true_hit(const HeatModel *m, const HeatPatch *pt, const double p[3], const double d[3],
                    double tcur, const double tmax[3]) {
    const double t1 = fmin(tmax[0], fmin(tmax[1], tmax[2]));
    const HemShape *sh = &m->shape[pt->shape];
    for (int k = 0; k <= 8; ++k) {
        const double t = tcur + (t1 - tcur) * (double)k / 8.0;
        double x[3];
        for (int b = 0; b < 3; ++b) {
            double v = p[b] + t * d[b];
            if (m->periodic & (1u << b)) {
                const double len = (double)m->n[b] * m->h[b];
                v -= len * floor(v / len);
            }
            x[b] = m->origin[b] + v;
        }
        if ((double)pt->body_sign * heat_shape_sdf(sh, x) <= 0.0) {
            return 1;
        }
    }
    return 0;
}

static size_t cell_of(const HeatModel *m, const long ijk[3]) {
    return (size_t)ijk[0] + (size_t)m->n[0] * ((size_t)ijk[1] + (size_t)m->n[1] * (size_t)ijk[2]);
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

/* March a ray from point p (region coordinates, in cell `start`) in direction d. It first
 * leaves the conducting cells it starts in (a ray from the true surface may start inside a cell
 * that stands out of it), then lands on the first conducting cell's face. The patch, or -1 for
 * the surroundings. */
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
    int last = -1, out = 0;
    double tcur = 0.0; /* the ray parameter where the current cell was entered */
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
        if (m->cell_mat[q] < 0) {
            out = 1;
        } else if (out) {
            if (last < 0) {
                return -1;
            }
            /* entered through the face of axis `last` that faces the ray's origin */
            const int dir = step[last] > 0 ? 0 : 1; /* 0: the -side face, 1: the +side */
            const long j = m->patch_of[6 * q + 2 * (size_t)last + (size_t)dir];
            if (j < 0 || m->patch[j].shape < 0 || true_hit(m, &m->patch[j], p, d, tcur, tmax)) {
                return j;
            }
            /* the ray only clips a cell standing out of a curved body: it goes on */
        }
        int a = 0;
        if (tmax[1] < tmax[a]) {
            a = 1;
        }
        if (tmax[2] < tmax[a]) {
            a = 2;
        }
        c[a] += step[a];
        tcur = tmax[a];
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
                        /* cut-cell correction: the true surface behind the face. A smooth
                         * surface of normal n is covered by faces whose areas add up to
                         * (|nx| + |ny| + |nz|) times its own, so each face stands for its area
                         * divided by that; rays leave about n, not the face's axis. */
                        double fc[3];
                        for (int b = 0; b < 3; ++b) {
                            fc[b] = m->origin[b] + ((double)ijk[b] + 0.5) * m->h[b];
                        }
                        fc[a] += (d ? 0.5 : -0.5) * m->h[a];
                        const int cand[2] = {m->cell_obj ? m->cell_obj[q] : -1,
                                             !outside && m->cell_obj ? m->cell_obj[cell_of(m, nb)]
                                                                     : -1};
                        int best = -1;
                        double bd = INFINITY;
                        for (int c = 0; c < 2; ++c) {
                            if (cand[c] < 0 || cand[c] >= m->nshape) {
                                continue;
                            }
                            const double sd = fabs(heat_shape_sdf(&m->shape[cand[c]], fc));
                            if (isfinite(sd) && sd < bd) {
                                bd = sd;
                                best = cand[c];
                            }
                        }
                        for (int b = 0; b < 3; ++b) {
                            pt->normal[b] = b == a ? (d ? 1.0 : -1.0) : 0.0;
                            pt->shift[b] = 0.0;
                        }
                        pt->shape = -1;
                        pt->body_sign = 1;
                        if (best >= 0 && bd < 2.0 * (m->h[0] + m->h[1] + m->h[2])) {
                            double nn[3];
                            heat_shape_normal(&m->shape[best], fc, 1e-3 * m->h[a], nn);
                            const double sg = nn[a] * (d ? 1.0 : -1.0) < 0.0 ? -1.0 : 1.0;
                            const double l1 = fabs(nn[0]) + fabs(nn[1]) + fabs(nn[2]);
                            if (l1 > 0.5) {
                                const double sdv = heat_shape_sdf(&m->shape[best], fc);
                                pt->shape = best;
                                pt->body_sign = best == cand[0] ? 1 : -1;
                                for (int b = 0; b < 3; ++b) {
                                    pt->normal[b] = sg * nn[b];
                                    pt->shift[b] = -sdv * nn[b];
                                }
                                pt->area = area[a] / l1;
                            }
                        }
                        pt->face = face;
                        pt->eps = 1.0;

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
    if (!m->vf_row || !m->irr || !m->rc_bc) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    m->rt4_bc = m->rc_bc + nc;
    m->rays = rays;
    m->seed = seed;
    return 0;
}

int heat_exchange_cast_cpu(const HeatModel *m, int32_t *hits) {
    const size_t np = (size_t)m->npatch;
    const int rays = m->rays;
    const uint64_t seed = m->seed;
    for (size_t i = 0; i < np; ++i) {
        const HeatPatch *pt = &m->patch[i];
        const int a = pt->axis, a1 = (a + 1) % 3, a2 = (a + 2) % 3;
        const double sgn = pt->dir ? 1.0 : -1.0;
        long ijk[3];
        ijk[0] = (long)(pt->cell % m->n[0]);
        ijk[1] = (long)((pt->cell / m->n[0]) % m->n[1]);
        ijk[2] = (long)(pt->cell / ((size_t)m->n[0] * m->n[1]));
        /* the frame of the true normal */
        const double *nn = pt->normal;
        double t1[3], t2[3];
        const int k0 = fabs(nn[0]) < 0.9 ? 0 : 1;
        double e[3] = {0.0, 0.0, 0.0};
        e[k0] = 1.0;
        t1[0] = nn[1] * e[2] - nn[2] * e[1];
        t1[1] = nn[2] * e[0] - nn[0] * e[2];
        t1[2] = nn[0] * e[1] - nn[1] * e[0];
        const double tl = sqrt(t1[0] * t1[0] + t1[1] * t1[1] + t1[2] * t1[2]);
        for (int b = 0; b < 3; ++b) {
            t1[b] /= tl;
        }
        t2[0] = nn[1] * t1[2] - nn[2] * t1[1];
        t2[1] = nn[2] * t1[0] - nn[0] * t1[2];
        t2[2] = nn[0] * t1[1] - nn[1] * t1[0];
        for (int r = 0; r < rays; ++r) {
            HemPhilox4 ctr = {{(uint32_t)r, (uint32_t)i, 0x48454154u, 0u}};
            const HemPhilox4 w = hem_philox4x32_10(ctr, (uint32_t)seed, (uint32_t)(seed >> 32));
            const double u = (w.v[0] + 0.5) / 4294967296.0, v = (w.v[1] + 0.5) / 4294967296.0;
            const double r1 = (w.v[2] + 0.5) / 4294967296.0, r2 = (w.v[3] + 0.5) / 4294967296.0;
            double p[3], d[3];
            p[a] = (double)(ijk[a] + pt->dir) * m->h[a];
            p[a1] = ((double)ijk[a1] + u) * m->h[a1];
            p[a2] = ((double)ijk[a2] + v) * m->h[a2];
            /* cosine-weighted about the true normal; a ray that would go back into the cell
             * is mirrored in the face */
            const double st = sqrt(r1), ph = TWO_PI * r2, cn = sqrt(1.0 - r1);
            for (int b = 0; b < 3; ++b) {
                d[b] = st * cos(ph) * t1[b] + st * sin(ph) * t2[b] + cn * nn[b];
            }
            if (d[a] * sgn <= 0.0) {
                d[a] = -d[a];
            }
            /* from the true surface behind the face */
            long start[3];
            if (pt->shape >= 0) {
                /* this point of the face, moved onto the true surface (one Newton step on the
                 * distance), so no ray starts inside its own body */
                const HemShape *sh = &m->shape[pt->shape];
                double x[3], g[3];
                for (int b = 0; b < 3; ++b) {
                    x[b] = m->origin[b] + p[b];
                }
                const double sd = heat_shape_sdf(sh, x);
                heat_shape_normal(sh, x, 1e-3 * m->h[a], g);
                for (int b = 0; b < 3; ++b) {
                    p[b] -= sd * g[b];
                }
            }
            for (int b = 0; b < 3; ++b) {
                start[b] = (long)floor(p[b] / m->h[b]);
            }
            if (pt->shift[0] == 0.0 && pt->shift[1] == 0.0 && pt->shift[2] == 0.0) {
                /* on the face itself: start in the cell beyond it */
                for (int b = 0; b < 3; ++b) {
                    start[b] = ijk[b];
                }
                start[a] += pt->dir ? 1 : -1;
            }
            const long hit = march(m, start, p, d);
            hits[i * (size_t)rays + (size_t)r] = hit < 0 ? (int32_t)np : (int32_t)hit;
        }
    }
    return 0;
}

static int cmp_i32(const void *x, const void *y) {
    const int32_t a = *(const int32_t *)x, b = *(const int32_t *)y;
    return a < b ? -1 : (a > b ? 1 : 0);
}

int heat_exchange_view_factors(HeatModel *m, int32_t *hits, char *err, size_t n) {
    const size_t np = (size_t)m->npatch;
    const int rays = m->rays;
    size_t vcap = np * 8 + 8, nnz = 0;
    free(m->vf_col);
    free(m->vf_val);
    m->vf_col = (long *)malloc(vcap * sizeof(long));
    m->vf_val = (double *)malloc(vcap * sizeof(double));
    if (!m->vf_col || !m->vf_val) {
        snprintf(err, n, "out of memory for the view factors");
        return -1;
    }
    for (size_t i = 0; i < np; ++i) {
        /* count the rays of patch i per target, column np (the surroundings) last */
        int32_t *h = hits + i * (size_t)rays;
        qsort(h, (size_t)rays, sizeof *h, cmp_i32);
        for (int x = 0; x < rays;) {
            int y = x;
            while (y < rays && h[y] == h[x]) {
                ++y;
            }
            if (nnz == vcap) {
                vcap *= 2;
                long *nc2 = (long *)realloc(m->vf_col, vcap * sizeof(long));
                if (nc2) {
                    m->vf_col = nc2;
                }
                double *nv2 = nc2 ? (double *)realloc(m->vf_val, vcap * sizeof(double)) : NULL;
                if (!nc2 || !nv2) {
                    snprintf(err, n, "out of memory for the view factors");
                    return -1;
                }
                m->vf_val = nv2;
            }
            m->vf_col[nnz] = h[x];
            m->vf_val[nnz] = (double)(y - x) / (double)rays;
            ++nnz;
            x = y;
        }
        m->vf_row[i + 1] = (long)nnz;
    }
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
    /* Radiosity J = eps sigma T^4 + (1 - eps) G. The irradiation is what arrives: A_j G_j =
     * sum_i A_i F_ij J_i plus the surroundings, so every watt a patch sends lands somewhere and
     * the exchange conserves energy whatever the statistical error of the view factors. */
    double *J = (double *)malloc(2 * np * sizeof(double));
    if (!J) {
        return;
    }
    double *gp = J + np;
    for (size_t i = 0; i < np; ++i) {
        const double T = m->t0 + theta[m->patch[i].cell];
        J[i] = HEAT_SIGMA * T * T * T * T;
    }
    for (int it = 0; it < iterations; ++it) {
        for (size_t j = 0; j < np; ++j) {
            /* from the surroundings: the fraction of this patch's view that is open */
            double open = 0.0;
            for (long e = m->vf_row[j]; e < m->vf_row[j + 1]; ++e) {
                open += m->vf_col[e] >= (long)np ? m->vf_val[e] : 0.0;
            }
            const double ta = m->bc[m->patch[j].face].rad_temp;
            gp[j] = open * HEAT_SIGMA * ta * ta * ta * ta * m->patch[j].area;
        }
        for (size_t i = 0; i < np; ++i) {
            const double out = m->patch[i].area * J[i];
            for (long e = m->vf_row[i]; e < m->vf_row[i + 1]; ++e) {
                const long j = m->vf_col[e];
                if (j < (long)np) {
                    gp[j] += m->vf_val[e] * out;
                }
            }
        }
        double change = 0.0, size = 0.0;
        for (size_t i = 0; i < np; ++i) {
            const HeatPatch *pt = &m->patch[i];
            const double g = gp[i] / pt->area;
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
