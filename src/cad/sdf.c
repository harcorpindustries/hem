/*
 * Signed distance fields (sdf.h). Distances to profiles come from the curves' exact closest
 * points; inside or outside from the even-odd rule on a polygon of the profile tessellated
 * within its tolerance, with the crossing test decided by the exact predicates.
 */
#include "cad/sdf.h"

#include "cad/predicates.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ profiles */

int hem_profile_prepare(HemProfile *pr) {
    hem_profile_release(pr);
    double lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY};
    for (int i = 0; i < pr->n_curves; ++i) {
        double a[2], b[2];
        hem_curve2_box(&pr->curves[i], a, b);
        lo[0] = fmin(lo[0], a[0]);
        lo[1] = fmin(lo[1], a[1]);
        hi[0] = fmax(hi[0], b[0]);
        hi[1] = fmax(hi[1], b[1]);
    }
    const double size = fmax(hi[0] - lo[0], hi[1] - lo[1]);
    const double tol = pr->tol > 0.0 ? pr->tol : 1e-6 * (size > 0.0 ? size : 1.0);
    int cap = 256;
    pr->poly = (double *)malloc((size_t)cap * 2 * sizeof(double));
    pr->poly_start = (int *)malloc((size_t)(pr->n_loops + 1) * sizeof(int));
    if (!pr->poly || !pr->poly_start) {
        hem_profile_release(pr);
        return -1;
    }
    int n = 0;
    for (int l = 0; l < pr->n_loops; ++l) {
        pr->poly_start[l] = n;
        const int c0 = pr->loop_start[l];
        const int c1 = l + 1 < pr->n_loops ? pr->loop_start[l + 1] : pr->n_curves;
        for (int c = c0; c < c1; ++c) {
            double *pts, *ts;
            const int m = hem_curve2_tessellate(&pr->curves[c], tol, 0.5, &pts, &ts);
            if (m < 0) {
                hem_profile_release(pr);
                return -1;
            }
            for (int k = 0; k + 1 < m; ++k) { /* each curve's last point is the next's first */
                if (n == cap) {
                    cap *= 2;
                    double *np = (double *)realloc(pr->poly, (size_t)cap * 2 * sizeof(double));
                    if (!np) {
                        free(pts);
                        free(ts);
                        hem_profile_release(pr);
                        return -1;
                    }
                    pr->poly = np;
                }
                pr->poly[2 * n] = pts[2 * k];
                pr->poly[2 * n + 1] = pts[2 * k + 1];
                ++n;
            }
            free(pts);
            free(ts);
        }
    }
    pr->poly_start[pr->n_loops] = n;
    pr->n_poly = n;
    return 0;
}

void hem_profile_release(HemProfile *pr) {
    free(pr->poly);
    free(pr->poly_start);
    pr->poly = NULL;
    pr->poly_start = NULL;
    pr->n_poly = 0;
}

/* Even-odd inside test; the side of each edge is decided exactly. */
static int inside(const HemProfile *pr, const double p[2]) {
    int in = 0;
    for (int l = 0; l < pr->n_loops; ++l) {
        const int a = pr->poly_start[l], b = pr->poly_start[l + 1];
        for (int i = a; i < b; ++i) {
            const double *u = &pr->poly[2 * i];
            const double *v = &pr->poly[2 * (i + 1 < b ? i + 1 : a)];
            const int up = u[1] <= p[1], vp = v[1] <= p[1];
            if (up && !vp && hem_orient2d(u, v, p) > 0) {
                in = !in;
            } else if (!up && vp && hem_orient2d(u, v, p) < 0) {
                in = !in;
            }
        }
    }
    return in;
}

double hem_profile_distance(const HemProfile *pr, const double p[2]) {
    double d = INFINITY;
    for (int i = 0; i < pr->n_curves; ++i) {
        double t;
        d = fmin(d, hem_curve2_closest(&pr->curves[i], p, &t));
    }
    return pr->poly && inside(pr, p) ? -d : d;
}

/* ------------------------------------------------------------------ fields */

/* distance from a 2D distance and a half height (extrusions, cylinders) */
static double slab(double d2, double z, double hh) {
    const double wx = d2, wy = fabs(z) - hh;
    return fmin(fmax(wx, wy), 0.0) + hypot(fmax(wx, 0.0), fmax(wy, 0.0));
}

static double smin(double a, double b, double k) {
    if (!(k > 0.0)) {
        return fmin(a, b);
    }
    const double h = fmax(k - fabs(a - b), 0.0) / k;
    return fmin(a, b) - h * h * k * 0.25;
}

double hem_sdf_eval(const HemSdf *f, const double p[3]) {
    const double x = p[0] - f->centre[0], y = p[1] - f->centre[1], z = p[2] - f->centre[2];
    switch (f->kind) {
    case HEM_SDF_SPHERE:
        return sqrt(x * x + y * y + z * z) - f->a;
    case HEM_SDF_BOX: {
        const double q[3] = {fabs(x) - f->v[0], fabs(y) - f->v[1], fabs(z) - f->v[2]};
        const double o =
            sqrt(fmax(q[0], 0.0) * fmax(q[0], 0.0) + fmax(q[1], 0.0) * fmax(q[1], 0.0) +
                 fmax(q[2], 0.0) * fmax(q[2], 0.0));
        return o + fmin(fmax(q[0], fmax(q[1], q[2])), 0.0);
    }
    case HEM_SDF_CYLINDER:
        return slab(hypot(x, y) - f->a, z, f->b);
    case HEM_SDF_TORUS:
        return hypot(hypot(x, y) - f->a, z) - f->b;
    case HEM_SDF_EXTRUDE: {
        const double q[2] = {x, y};
        return slab(hem_profile_distance(f->profile, q), z, f->b);
    }
    case HEM_SDF_REVOLVE: {
        const double q[2] = {hypot(x, y), z};
        return hem_profile_distance(f->profile, q);
    }
    case HEM_SDF_OFFSET:
        return f->n_children > 0 ? hem_sdf_eval(f->children[0], p) - f->a : INFINITY;
    case HEM_SDF_SHELL:
        return f->n_children > 0 ? fabs(hem_sdf_eval(f->children[0], p)) - 0.5 * f->a : INFINITY;
    case HEM_SDF_UNION:
    case HEM_SDF_INTERSECT:
    case HEM_SDF_SUBTRACT: {
        if (f->n_children <= 0) {
            return INFINITY;
        }
        double d = hem_sdf_eval(f->children[0], p);
        for (int i = 1; i < f->n_children; ++i) {
            const double e = hem_sdf_eval(f->children[i], p);
            if (f->kind == HEM_SDF_UNION) {
                d = smin(d, e, f->k);
            } else if (f->kind == HEM_SDF_INTERSECT) {
                d = -smin(-d, -e, f->k);
            } else {
                d = -smin(-d, e, f->k);
            }
        }
        return d;
    }
    }
    return INFINITY;
}

int hem_sdf_fill(const HemSdf *f, const double origin[3], double h, int nx, int ny, int nz, int s,
                 float *out) {
    if (!f || !out || !(h > 0.0) || nx <= 0 || ny <= 0 || nz <= 0 || s <= 0 || s > 64) {
        return -1;
    }
    const double half_diag = 0.5 * sqrt(3.0) * h;
    const double inv = 1.0 / ((double)s * s * s);
    for (int k = 0; k < nz; ++k) {
        for (int j = 0; j < ny; ++j) {
            for (int i = 0; i < nx; ++i) {
                const double c[3] = {origin[0] + h * (i + 0.5), origin[1] + h * (j + 0.5),
                                     origin[2] + h * (k + 0.5)};
                const double d = hem_sdf_eval(f, c);
                float frac;
                if (d > half_diag) {
                    frac = 0.0f;
                } else if (d < -half_diag) {
                    frac = 1.0f;
                } else {
                    int n = 0;
                    for (int c2 = 0; c2 < s; ++c2) {
                        for (int b = 0; b < s; ++b) {
                            for (int a = 0; a < s; ++a) {
                                const double q[3] = {origin[0] + h * (i + (a + 0.5) / s),
                                                     origin[1] + h * (j + (b + 0.5) / s),
                                                     origin[2] + h * (k + (c2 + 0.5) / s)};
                                n += hem_sdf_eval(f, q) < 0.0;
                            }
                        }
                    }
                    frac = (float)(n * inv);
                }
                out[((size_t)k * (size_t)ny + (size_t)j) * (size_t)nx + (size_t)i] = frac;
            }
        }
    }
    return 0;
}
