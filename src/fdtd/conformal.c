/*
 * Conformal PEC (Dey-Mittra contour-path FDTD).
 *
 * Staircased metal shifts resonances and scattering by a fraction of a cell. Here each H face
 * cut by a PEC surface is updated from Faraday's law on the part of the face that lies outside
 * the metal:
 *
 *   H^{n+1/2} = Da H^{n-1/2} - Db / (A d_b d_c) * sum_edges (+/-) l_e d_e E_e
 *
 * with A the open area fraction of the face and l_e the open length fraction of each bounding
 * E edge. E edges that are only partly inside the metal are reopened (updated as the
 * surrounding medium); edges fully inside stay PEC. The solver runs the standard update
 * first and then adds a sparse correction
 *
 *   H += sum_e Db s_e / d_e (1 - l_e / A) E_e
 *
 * so the main kernels stay unchanged. Faces with a tiny open area would force a much smaller
 * time step; their area is raised to 0.5 S^2 max(l_e) (S = Courant factor), which keeps the
 * scheme stable at the scene's time step (0.25 S^2 max(l_e) is not stable at S = 0.7, see
 * validation.conformal). Accuracy is best for S <= 0.5, where few faces need the floor.
 *
 * The surface is found from the scene geometry itself: node states come from the painter's
 * order material lookup and edge crossings are located by bisection, so spheres, cylinders,
 * boxes and STL meshes are all handled the same way.
 */
#include "fdtd/fdtd.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define L_EPS      1e-3 /* edge fractions closer than this to 0 or 1 snap */
#define BISECT_ITS 30
#define CLAMP_K    0.5 /* open area floor: CLAMP_K * S^2 * max(l_e), measured stable */

typedef struct EdgeFrac {
    uint32_t e; /* E index (component block included) */
    float l;    /* open (outside metal) length fraction */
} EdgeFrac;

typedef struct Ctx {
    const HemScene *scene;
    HemFdtdSetup *o;
    uint8_t *metal; /* per node: 1 inside PEC */
    EdgeFrac *mixed;
    size_t nmixed, cap;
} Ctx;

static int is_pec_material(const HemScene *scene, uint32_t m) {
    return (int)m < scene->n_materials && scene->materials[m].pec;
}

static int metal_at(const HemScene *scene, const double p[3]) {
    return is_pec_material(scene, hem_fdtd_material_at(scene, p));
}

static void node_pos(const HemFdtdSetup *o, uint32_t i, uint32_t j, uint32_t k, double p[3]) {
    p[0] = o->origin[0] + (double)i * o->dx;
    p[1] = o->origin[1] + (double)j * o->dy;
    p[2] = o->origin[2] + (double)k * o->dz;
}

/* Open fraction of an edge from p0 (state m0) along axis a, length d, whose far end has the
 * other state. Assumes a single crossing. */
static double edge_open(const HemScene *scene, const double p0[3], int a, double d, int m0) {
    double lo = 0.0, hi = 1.0; /* state at lo == m0, at hi != m0 */
    double p[3] = {p0[0], p0[1], p0[2]};
    for (int it = 0; it < BISECT_ITS; ++it) {
        double mid = 0.5 * (lo + hi);
        p[a] = p0[a] + mid * d;
        if (metal_at(scene, p) == m0) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    double t = 0.5 * (lo + hi); /* crossing measured from p0 */
    double l = m0 ? 1.0 - t : t;
    if (l < L_EPS) {
        l = 0.0;
    } else if (l > 1.0 - L_EPS) {
        l = 1.0;
    }
    return l;
}

static int push_mixed(Ctx *c, uint32_t e, double l) {
    if (c->nmixed == c->cap) {
        size_t cap = c->cap ? 2 * c->cap : 4096;
        EdgeFrac *m = (EdgeFrac *)realloc(c->mixed, cap * sizeof *m);
        if (!m) {
            return -1;
        }
        c->mixed = m;
        c->cap = cap;
    }
    c->mixed[c->nmixed].e = e;
    c->mixed[c->nmixed].l = (float)l;
    c->nmixed++;
    return 0;
}

/* Open fraction of E edge `e`: bisected value for edges whose ends differ, else from the
 * voxelised material (thin features keep their staircase representation). */
static double edge_frac(const Ctx *c, uint32_t e) {
    size_t lo = 0, hi = c->nmixed;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (c->mixed[mid].e < e) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo < c->nmixed && c->mixed[lo].e == e) {
        return c->mixed[lo].l;
    }
    const HemFdtdSetup *o = c->o;
    uint32_t comp = (uint32_t)(e / o->n);
    uint64_t node = e % o->n;
    uint32_t m = (o->mat_e[node] >> (8 * comp)) & 0xFFu;
    return is_pec_material(c->scene, m) ? 0.0 : 1.0;
}

static int any_pec_shape(const HemScene *scene) {
    for (int i = 0; i < scene->n_shapes; ++i) {
        if (is_pec_material(scene, (uint32_t)scene->shapes[i].material)) {
            return 1;
        }
    }
    return 0;
}

/* Pass 1: node states, crossings on every edge whose ends differ, reopened edges. */
static int classify_edges(Ctx *c) {
    HemFdtdSetup *o = c->o;
    const uint32_t n[3] = {o->nx, o->ny, o->nz};
    const uint64_t stride[3] = {1, o->nx, (uint64_t)o->nx * o->ny};
    const double d[3] = {o->dx, o->dy, o->dz};
    double p[3];
    for (uint32_t k = 0; k < n[2]; ++k) {
        for (uint32_t j = 0; j < n[1]; ++j) {
            for (uint32_t i = 0; i < n[0]; ++i) {
                node_pos(o, i, j, k, p);
                c->metal[i + stride[1] * j + stride[2] * k] = (uint8_t)metal_at(c->scene, p);
            }
        }
    }
    for (int a = 0; a < 3; ++a) { /* component-major, node order: list stays sorted */
        for (uint32_t k = 0; k < n[2]; ++k) {
            for (uint32_t j = 0; j < n[1]; ++j) {
                for (uint32_t i = 0; i < n[0]; ++i) {
                    const uint32_t q[3] = {i, j, k};
                    if (q[a] + 1 >= n[a]) {
                        continue;
                    }
                    const uint64_t node = i + stride[1] * j + stride[2] * k;
                    const int m0 = c->metal[node], m1 = c->metal[node + stride[a]];
                    if (m0 == m1) {
                        continue;
                    }
                    node_pos(o, i, j, k, p);
                    double l = edge_open(c->scene, p, a, d[a], m0);
                    const uint32_t e = (uint32_t)((uint64_t)a * o->n + node);
                    if (push_mixed(c, e, l) != 0) {
                        return -1;
                    }
                    uint32_t mat = (o->mat_e[node] >> (8 * a)) & 0xFFu;
                    if (l > 0.0 && is_pec_material(c->scene, mat)) {
                        /* reopen: take the medium from the middle of the open part */
                        double q0[3] = {p[0], p[1], p[2]};
                        double t = m0 ? 1.0 - 0.5 * l : 0.5 * l;
                        q0[a] += t * d[a];
                        uint32_t out = hem_fdtd_material_at(c->scene, q0);
                        if (is_pec_material(c->scene, out)) {
                            out = HEM_MATERIAL_VACUUM;
                        }
                        o->mat_e[node] = (o->mat_e[node] & ~(0xFFu << (8 * a))) | (out << (8 * a));
                        o->conf_edges++;
                    }
                }
            }
        }
    }
    return 0;
}

/* Pass 2: correction coefficients for every H face whose corners are not all on one side. */
static int build_faces(Ctx *c, double courant) {
    HemFdtdSetup *o = c->o;
    const uint32_t n[3] = {o->nx, o->ny, o->nz};
    const uint64_t stride[3] = {1, o->nx, (uint64_t)o->nx * o->ny};
    const double d[3] = {o->dx, o->dy, o->dz};
    const double s2 = CLAMP_K * courant * courant;
    size_t cap = 0;
    for (int a = 0; a < 3; ++a) {
        const int b = (a + 1) % 3, cc = (a + 2) % 3;
        for (uint32_t k = 0; k < n[2]; ++k) {
            for (uint32_t j = 0; j < n[1]; ++j) {
                for (uint32_t i = 0; i < n[0]; ++i) {
                    const uint32_t q[3] = {i, j, k};
                    if (q[b] + 1 >= n[b] || q[cc] + 1 >= n[cc]) {
                        continue;
                    }
                    const uint64_t node = i + stride[1] * j + stride[2] * k;
                    /* corners counter-clockwise in the (b, c) plane */
                    const int st[4] = {c->metal[node], c->metal[node + stride[b]],
                                       c->metal[node + stride[b] + stride[cc]],
                                       c->metal[node + stride[cc]]};
                    if (st[0] == st[1] && st[1] == st[2] && st[2] == st[3]) {
                        continue;
                    }
                    if (hem_pml_slot(q[b], n[b], o->np[b]) >= 0 ||
                        hem_pml_slot(q[cc], n[cc], o->np[cc]) >= 0) {
                        continue; /* the CPML stretches the curl there */
                    }
                    /* polygon edges: bottom (b at node), right (c at +b), top (b at +c),
                     * left (c at node); traversal direction vs. the edge's own axis */
                    const uint32_t e[4] = {
                        (uint32_t)((uint64_t)b * o->n + node),
                        (uint32_t)((uint64_t)cc * o->n + node + stride[b]),
                        (uint32_t)((uint64_t)b * o->n + node + stride[cc]),
                        (uint32_t)((uint64_t)cc * o->n + node),
                    };
                    double l[4];
                    for (int t = 0; t < 4; ++t) {
                        l[t] = edge_frac(c, e[t]);
                    }
                    static const double cx[4] = {0, 1, 1, 0}, cy[4] = {0, 0, 1, 1};
                    double px[8], py[8];
                    int np = 0;
                    for (int t = 0; t < 4; ++t) {
                        const int u = (t + 1) % 4;
                        if (!st[t]) {
                            px[np] = cx[t];
                            py[np] = cy[t];
                            np++;
                        }
                        if (st[t] != st[u]) {
                            /* the open part touches the outside end, whichever way the
                             * polygon walks the edge */
                            const double f = !st[t] ? l[t] : 1.0 - l[t];
                            px[np] = cx[t] + f * (cx[u] - cx[t]);
                            py[np] = cy[t] + f * (cy[u] - cy[t]);
                            np++;
                        }
                    }
                    double area = 0.0;
                    for (int t = 0; t < np; ++t) {
                        const int u = (t + 1) % np;
                        area += px[t] * py[u] - px[u] * py[t];
                    }
                    area = fabs(0.5 * area);
                    double lmax = 0.0;
                    for (int t = 0; t < 4; ++t) {
                        lmax = l[t] > lmax ? l[t] : lmax;
                    }
                    if (lmax <= 0.0) {
                        continue; /* closed face: all edges are PEC */
                    }
                    double amin = s2 * lmax;
                    if (area < amin) {
                        area = amin;
                        o->conf_clamped++;
                    }
                    const uint32_t mh = (o->mat_h[node] >> (8 * a)) & 0xFFu;
                    const double db = o->coef[mh * 4 + 3];
                    /* curl sign and spacing per edge: bottom +1/dc, right +1/db,
                     * top -1/dc, left -1/db */
                    const double sg[4] = {1.0 / d[cc], 1.0 / d[b], -1.0 / d[cc], -1.0 / d[b]};
                    float cf[4];
                    int any = 0;
                    for (int t = 0; t < 4; ++t) {
                        cf[t] = (float)(db * sg[t] * (1.0 - l[t] / area));
                        any |= cf[t] != 0.0f;
                    }
                    if (!any) {
                        continue;
                    }
                    if (o->nconf == cap) {
                        cap = cap ? 2 * cap : 4096;
                        uint32_t *g = (uint32_t *)realloc(o->conf, cap * HEM_CONF_STRIDE * 4u);
                        if (!g) {
                            return -1;
                        }
                        o->conf = g;
                    }
                    uint32_t *f = &o->conf[(size_t)o->nconf * HEM_CONF_STRIDE];
                    f[0] = (uint32_t)((uint64_t)a * o->n + node);
                    for (int t = 0; t < 4; ++t) {
                        f[1 + t] = e[t];
                        memcpy(&f[5 + t], &cf[t], sizeof(float));
                    }
                    o->nconf++;
                }
            }
        }
    }
    return 0;
}

int hem_fdtd_build_conformal(const HemScene *scene, HemFdtdSetup *o, char *err, size_t err_size) {
    if (!scene->conformal || !any_pec_shape(scene)) {
        return 0;
    }
    Ctx c;
    memset(&c, 0, sizeof c);
    c.scene = scene;
    c.o = o;
    c.metal = (uint8_t *)calloc((size_t)o->n, 1);
    int rc = c.metal ? classify_edges(&c) : -1;
    if (rc == 0) {
        rc = build_faces(&c, scene->courant);
    }
    free(c.metal);
    free(c.mixed);
    if (rc != 0 && err && err_size) {
        snprintf(err, err_size, "out of memory (conformal PEC)");
    }
    return rc;
}
