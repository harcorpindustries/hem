/*
 * The sketch constraint solver (sketch.h; docs/suite/cad.md, "The constraint solver").
 *
 *   1. Unknowns: point coordinates, circle radii, ellipse minor radii, and a parameter for each
 *      point constrained onto a spline. Everything is solved in a scaled frame (lengths divided
 *      by the sketch's size L, about its centre), so the tolerances are relative.
 *   2. Equations: each constraint gives one or two residuals, written once with forward-mode
 *      automatic differentiation (Dual), so the Jacobian is exact. Every arc adds one internal
 *      equation (start and end at the same distance from the centre).
 *   3. Components: unknowns joined by equations are solved together; independent parts of a
 *      sketch are separate systems.
 *   4. Steps: dx = -J^T (J J^T + mu I)^-1 F, the minimum-norm Gauss-Newton step when mu -> 0, so
 *      an under-defined sketch moves as little as possible; mu grows (Levenberg-Marquardt) when
 *      a step does not reduce |F|.
 *   5. Diagnosis: the equations' gradient rows are orthogonalised in order (internal
 *      equations, then constraints as they were made); a row that adds nothing is dependent and
 *      its constraint redundant. DOF = unknowns - rank; the null space gives each entity's own
 *      free directions. When a component cannot be solved, each of its constraints is left out
 *      in turn: those whose removal lets it solve are the conflicting ones.
 */
#include "cad/sketch.h"

#include "cad/curve2d.h"
#include "cad/nurbs.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846
#define NV 40 /* unknowns one constraint may touch */

/* ------------------------------------------------------------------ dual numbers */

/* A value and its derivatives with respect to the unknowns the constraint has touched so far
 * (local slots 0 .. n-1; slots at n and above are zero and not stored). */
typedef struct D {
    double v;
    int n;
    double d[NV];
} D;

static D dc(double v) {
    D r;
    r.v = v;
    r.n = 0;
    return r;
}

/* ka a + kb b in the derivatives, v as the value */
static D lin(double ka, const D *a, double kb, const D *b, double v) {
    D r;
    r.v = v;
    r.n = a->n > b->n ? a->n : b->n;
    for (int i = 0; i < r.n; ++i) {
        r.d[i] = (i < a->n ? ka * a->d[i] : 0.0) + (i < b->n ? kb * b->d[i] : 0.0);
    }
    return r;
}

static D dadd(D a, D b) {
    return lin(1.0, &a, 1.0, &b, a.v + b.v);
}

static D dsub(D a, D b) {
    return lin(1.0, &a, -1.0, &b, a.v - b.v);
}

static D dmul(D a, D b) {
    return lin(b.v, &a, a.v, &b, a.v * b.v);
}

static D dscale(D a, double k) {
    a.v *= k;
    for (int i = 0; i < a.n; ++i) {
        a.d[i] *= k;
    }
    return a;
}

static D ddiv(D a, D b) {
    const double inv = b.v != 0.0 ? 1.0 / b.v : 0.0;
    const double v = a.v * inv;
    return lin(inv, &a, -v * inv, &b, v);
}

static D dsqrt(D a) {
    const double v = sqrt(a.v > 0.0 ? a.v : 0.0);
    D r = dscale(a, v > 0.0 ? 0.5 / v : 0.0);
    r.v = v;
    return r;
}

static D dhypot(D x, D y) {
    const double v = hypot(x.v, y.v);
    return lin(v > 0.0 ? x.v / v : 0.0, &x, v > 0.0 ? y.v / v : 0.0, &y, v);
}

static D datan2(D y, D x) {
    const double q = x.v * x.v + y.v * y.v;
    return lin(q > 0.0 ? x.v / q : 0.0, &y, q > 0.0 ? -y.v / q : 0.0, &x, atan2(y.v, x.v));
}

/* a += k b (derivatives only) */
static void dacc(D *a, double k, const D *b) {
    for (int i = a->n > 0 ? a->n : 0; i < b->n && i < NV; ++i) {
        a->d[i] = 0.0;
    }
    if (b->n > a->n) {
        a->n = b->n;
    }
    for (int i = 0; i < b->n; ++i) {
        a->d[i] += k * b->d[i];
    }
}

static double dd(const D *a, int i) {
    return i < a->n ? a->d[i] : 0.0;
}

typedef struct V2 {
    D x, y;
} V2;

static V2 vsub(V2 a, V2 b) {
    return (V2){dsub(a.x, b.x), dsub(a.y, b.y)};
}

static V2 vadd(V2 a, V2 b) {
    return (V2){dadd(a.x, b.x), dadd(a.y, b.y)};
}

static V2 vscale(V2 a, double k) {
    return (V2){dscale(a.x, k), dscale(a.y, k)};
}

static D vcross(V2 a, V2 b) {
    return dsub(dmul(a.x, b.y), dmul(a.y, b.x));
}

static D vdot(V2 a, V2 b) {
    return dadd(dmul(a.x, b.x), dmul(a.y, b.y));
}

static D vlen(V2 a) {
    return dhypot(a.x, a.y);
}

/* ------------------------------------------------------------------ the system */

typedef struct Sys {
    HemSketch *s;
    int n;        /* unknowns */
    double *x;    /* scaled values */
    int *ent_var; /* entity -> its first unknown (-1: none) */
    int *con_var; /* constraint -> its spline parameter unknown (-1: none) */
    int *var_ent; /* unknown -> owning entity (-1: a constraint's parameter) */
    double L, ox, oy;
    const int *skip; /* constraint index left out (diagnosis), or NULL */
    int *col_of;     /* unknown -> column in the component being worked on (-1 elsewhere) */
} Sys;

/* Evaluation of one constraint: the unknowns it touches get local slots. */
typedef struct Ev {
    const Sys *sys;
    int slot_var[NV];
    int ns;
    int overflow;
} Ev;

static D var(Ev *e, int v) {
    D r = dc(e->sys->x[v]);
    int s = -1;
    for (int i = 0; i < e->ns; ++i) {
        if (e->slot_var[i] == v) {
            s = i;
            break;
        }
    }
    if (s < 0) {
        if (e->ns == NV) {
            e->overflow = 1;
            return r;
        }
        s = e->ns++;
        e->slot_var[s] = v;
    }
    for (int i = 0; i < s; ++i) {
        r.d[i] = 0.0;
    }
    r.d[s] = 1.0;
    r.n = s + 1;
    return r;
}

static V2 P(Ev *e, int ent) {
    const int v = e->sys->ent_var[ent];
    return (V2){var(e, v), var(e, v + 1)};
}

static const HemSkEntity *ENT(Ev *e, int i) {
    return &e->sys->s->ent[i];
}

/* radius of a circle (its unknown) or arc (start to centre) */
static D radius(Ev *e, int ent) {
    const HemSkEntity *x = ENT(e, ent);
    if (x->kind == HEM_SK_CIRCLE) {
        return var(e, e->sys->ent_var[ent]);
    }
    return vlen(vsub(P(e, x->p[1]), P(e, x->p[0])));
}

static V2 centre(Ev *e, int ent) {
    return P(e, ENT(e, ent)->p[0]);
}

/* A spline's point and derivatives (k = 0 .. nd) at parameter u, as duals of the control
 * points and (when u is a dual) of u. */
static void spline_eval(Ev *e, int ent, D u, int nd, V2 *out) {
    const HemSkEntity *x = ENT(e, ent);
    const int p = x->degree;
    HemNurbs t = {2, p, x->n, NULL, x->w, x->knots};
    double u0, u1;
    hem_nurbs_domain(&t, &u0, &u1);
    const double uv = u.v < u0 ? u0 : (u.v > u1 ? u1 : u.v);
    const int span = hem_nurbs_span(&t, uv);
    double ders[4 * (HEM_NURBS_MAX_DEGREE + 1)];
    const int nk = nd + 1 <= 3 ? nd + 1 : 3;
    hem_nurbs_basis_ders(x->knots, span, uv, p, nk, ders);
    V2 A[4];
    double W[4] = {0, 0, 0, 0};
    for (int k = 0; k <= nk; ++k) {
        A[k].x = dc(0.0);
        A[k].y = dc(0.0);
        for (int j = 0; j <= p; ++j) {
            const int i = span - p + j;
            const double nw = ders[k * (p + 1) + j] * x->w[i];
            W[k] += nw;
            const V2 c = P(e, x->ctrl[i]);
            A[k].x = dadd(A[k].x, dscale(c.x, nw));
            A[k].y = dadd(A[k].y, dscale(c.y, nw));
        }
    }
    static const double binom[4][4] = {{1, 0, 0, 0}, {1, 1, 0, 0}, {1, 2, 1, 0}, {1, 3, 3, 1}};
    V2 C[4];
    for (int k = 0; k <= nk; ++k) {
        V2 v = A[k];
        for (int i = 1; i <= k; ++i) {
            v = vsub(v, vscale(C[k - i], binom[k][i] * W[i]));
        }
        C[k] = vscale(v, 1.0 / W[0]);
    }
    /* chain rule through u: d C^(k) / du = C^(k+1) */
    for (int k = 0; k <= nd; ++k) {
        out[k] = C[k];
        if (k + 1 <= nk) {
            dacc(&out[k].x, C[k + 1].x.v, &u);
            dacc(&out[k].y, C[k + 1].y.v, &u);
        }
    }
}

/* Tangent (first derivative direction) and signed curvature of a curve with ends at end
 * 0 (start) or 1 (end), along the curve's own direction. */
static void end_frame(Ev *e, int ent, int end, V2 *tan, D *kappa) {
    const HemSkEntity *x = ENT(e, ent);
    if (x->kind == HEM_SK_LINE) {
        *tan = vsub(P(e, x->p[1]), P(e, x->p[0]));
        *kappa = dc(0.0);
        return;
    }
    if (x->kind == HEM_SK_ARC) {
        const V2 r = vsub(P(e, x->p[1 + end]), P(e, x->p[0]));
        tan->x = dscale(r.y, -1.0);
        tan->y = r.x;
        *kappa = ddiv(dc(1.0), radius(e, ent));
        return;
    }
    double u0, u1;
    HemNurbs t = {2, x->degree, x->n, NULL, x->w, x->knots};
    hem_nurbs_domain(&t, &u0, &u1);
    V2 c[3];
    spline_eval(e, ent, dc(end ? u1 : u0), 2, c);
    *tan = c[1];
    const D sp = vlen(c[1]);
    *kappa = ddiv(vcross(c[1], c[2]), dmul(sp, dmul(sp, sp)));
}

/* sin of the angle between a and b (0 when parallel) */
static D par(V2 a, V2 b) {
    return ddiv(vcross(a, b), dmul(vlen(a), vlen(b)));
}

/* signed distance of q from the line through a, b (left positive) */
static D side(V2 a, V2 b, V2 q) {
    const V2 d = vsub(b, a);
    return ddiv(vcross(d, vsub(q, a)), vlen(d));
}

/* An angle into (-pi, pi]. Not finite: returned as it is. In closed form, so a huge angle
 * (where a - 2 pi == a) cannot make it loop for ever. */
double hem_solver_wrap(double a) {
    if (!isfinite(a)) {
        return a;
    }
    a = remainder(a, 2.0 * PI); /* [-pi, pi] */
    if (a <= -PI) {
        a += 2.0 * PI;
    } else if (a > PI) {
        a -= 2.0 * PI;
    }
    return a;
}

static double wrap(double a) {
    return hem_solver_wrap(a);
}

/* A point entity two curves both end at, or -1. */
static int shared_point(const HemSketch *s, int a, int b) {
    const HemSkEntity *x = &s->ent[a], *y = &s->ent[b];
    int ea[2] = {-1, -1}, eb[2] = {-1, -1};
    if (x->kind == HEM_SK_LINE) {
        ea[0] = x->p[0];
        ea[1] = x->p[1];
    } else if (x->kind == HEM_SK_ARC) {
        ea[0] = x->p[1];
        ea[1] = x->p[2];
    }
    if (y->kind == HEM_SK_LINE) {
        eb[0] = y->p[0];
        eb[1] = y->p[1];
    } else if (y->kind == HEM_SK_ARC) {
        eb[0] = y->p[1];
        eb[1] = y->p[2];
    }
    for (int i = 0; i < 2; ++i) {
        for (int j = 0; j < 2; ++j) {
            if (ea[i] >= 0 && ea[i] == eb[j]) {
                return ea[i];
            }
        }
    }
    return -1;
}

/* Residuals of constraint i (scaled frame). With `measure`, dimensions are evaluated with value
 * 0, so the residual is the measured value. ang[r] marks rows measured in radians or as a
 * sine. The number of rows. */
static int residuals(Ev *e, int i, int measure, D *out, int *ang) {
    const Sys *sys = e->sys;
    const HemSketch *s = sys->s;
    const HemSkConstraint *k = &s->con[i];
    const double L = sys->L;
    const double val = measure ? 0.0 : (k->kind == HEM_SKC_ANGLE ? k->value : k->value / L);
    ang[0] = ang[1] = 0;
    const int a = k->a, b = k->b;
    switch (k->kind) {
    case HEM_SKC_COINCIDENT: {
        const V2 d = vsub(P(e, a), P(e, b));
        out[0] = d.x;
        out[1] = d.y;
        return 2;
    }
    case HEM_SKC_FIX: {
        const V2 p = P(e, a);
        out[0] = dsub(p.x, dc((k->value - sys->ox) / L));
        out[1] = dsub(p.y, dc((k->value2 - sys->oy) / L));
        return 2;
    }
    case HEM_SKC_HORIZONTAL:
    case HEM_SKC_VERTICAL: {
        const int p0 = b < 0 ? s->ent[a].p[0] : a, p1 = b < 0 ? s->ent[a].p[1] : b;
        const V2 d = vsub(P(e, p1), P(e, p0));
        out[0] = k->kind == HEM_SKC_HORIZONTAL ? d.y : d.x;
        return 1;
    }
    case HEM_SKC_PARALLEL:
    case HEM_SKC_PERPENDICULAR: {
        const V2 da = vsub(P(e, s->ent[a].p[1]), P(e, s->ent[a].p[0]));
        const V2 db = vsub(P(e, s->ent[b].p[1]), P(e, s->ent[b].p[0]));
        out[0] = k->kind == HEM_SKC_PARALLEL ? par(da, db)
                                             : ddiv(vdot(da, db), dmul(vlen(da), vlen(db)));
        ang[0] = 1;
        return 1;
    }
    case HEM_SKC_COLLINEAR: {
        const V2 a0 = P(e, s->ent[a].p[0]), a1 = P(e, s->ent[a].p[1]);
        out[0] = side(a0, a1, P(e, s->ent[b].p[0]));
        out[1] = side(a0, a1, P(e, s->ent[b].p[1]));
        return 2;
    }
    case HEM_SKC_POINT_ON: {
        const V2 q = P(e, a);
        const HemSkEntity *c = &s->ent[b];
        switch (c->kind) {
        case HEM_SK_LINE:
            out[0] = side(P(e, c->p[0]), P(e, c->p[1]), q);
            return 1;
        case HEM_SK_CIRCLE:
        case HEM_SK_ARC:
            out[0] = dsub(vlen(vsub(q, centre(e, b))), radius(e, b));
            return 1;
        case HEM_SK_ELLIPSE: {
            const V2 cc = centre(e, b), m = vsub(P(e, c->p[1]), cc);
            const D ra = vlen(m);
            const D rb = var(e, sys->ent_var[b]);
            const V2 w = vsub(q, cc);
            const D lx = ddiv(vdot(w, m), dmul(ra, ra));   /* x / a */
            const D ly = ddiv(ddiv(vcross(m, w), ra), rb); /* y / b */
            out[0] = dmul(dsub(dsqrt(dadd(dmul(lx, lx), dmul(ly, ly))), dc(1.0)), rb);
            return 1;
        }
        case HEM_SK_SPLINE: {
            V2 c0;
            spline_eval(e, b, var(e, sys->con_var[i]), 0, &c0);
            const V2 d = vsub(c0, q);
            out[0] = d.x;
            out[1] = d.y;
            return 2;
        }
        default:
            return 0;
        }
    }
    case HEM_SKC_TANGENT: {
        const HemSkEntity *ea = &s->ent[a], *eb = &s->ent[b];
        const int line_a = ea->kind == HEM_SK_LINE, line_b = eb->kind == HEM_SK_LINE;
        const int round_a = ea->kind == HEM_SK_CIRCLE || ea->kind == HEM_SK_ARC;
        const int round_b = eb->kind == HEM_SK_CIRCLE || eb->kind == HEM_SK_ARC;
        if ((line_a && round_b) || (line_b && round_a)) {
            const int l = line_a ? a : b, r = line_a ? b : a;
            const int shared = shared_point(s, l, r);
            if (shared >= 0) {
                /* meeting at a point: the radius there is perpendicular to the line (well
                 * conditioned, unlike the distance form, whose root is double there) */
                const V2 d = vsub(P(e, s->ent[l].p[1]), P(e, s->ent[l].p[0]));
                out[0] = ddiv(vdot(vsub(P(e, shared), centre(e, r)), d), vlen(d));
                return 1;
            }
            out[0] = dsub(dscale(side(P(e, s->ent[l].p[0]), P(e, s->ent[l].p[1]), centre(e, r)),
                                 (double)k->sense),
                          radius(e, r));
            return 1;
        }
        if (round_a && round_b) {
            const int shared = shared_point(s, a, b);
            if (shared >= 0) {
                /* meeting at a point: both centres on the normal there */
                const V2 q = P(e, shared);
                out[0] = side(centre(e, a), q, centre(e, b));
                return 1;
            }
            const D d = vlen(vsub(centre(e, a), centre(e, b)));
            const D r1 = radius(e, a), r2 = radius(e, b);
            const D want =
                k->sense == 1 ? dadd(r1, r2) : (k->sense == -1 ? dsub(r1, r2) : dsub(r2, r1));
            out[0] = dsub(d, want);
            return 1;
        }
        if ((line_a && eb->kind == HEM_SK_ELLIPSE) || (line_b && ea->kind == HEM_SK_ELLIPSE)) {
            /* in the ellipse's unit-circle frame the line is at distance 1 from the centre */
            const int l = line_a ? a : b, el = line_a ? b : a;
            const V2 cc = centre(e, el), m = vsub(P(e, s->ent[el].p[1]), cc);
            const D ra = vlen(m), rb = var(e, sys->ent_var[el]);
            V2 q[2];
            for (int j = 0; j < 2; ++j) {
                const V2 w = vsub(P(e, s->ent[l].p[j]), cc);
                q[j].x = ddiv(vdot(w, m), dmul(ra, ra));
                q[j].y = ddiv(ddiv(vcross(m, w), ra), rb);
            }
            const V2 o = {dc(0.0), dc(0.0)};
            const D dist = side(q[0], q[1], o);
            out[0] = dmul(dsub(dmul(dist, dc(dist.v < 0.0 ? -1.0 : 1.0)), dc(1.0)), rb);
            return 1;
        }
        /* curves meeting at an end: tangents parallel */
        V2 ta, tb;
        D ka, kb;
        end_frame(e, a, k->end_a < 0 ? 0 : k->end_a, &ta, &ka);
        end_frame(e, b, k->end_b < 0 ? 0 : k->end_b, &tb, &kb);
        out[0] = par(ta, tb);
        ang[0] = 1;
        return 1;
    }
    case HEM_SKC_CURVATURE: {
        V2 ta, tb;
        D ka, kb;
        end_frame(e, a, k->end_a, &ta, &ka);
        end_frame(e, b, k->end_b, &tb, &kb);
        out[0] = par(ta, tb);
        ang[0] = 1;
        /* same traversal direction when one ends where the other starts */
        out[1] = k->end_a != k->end_b ? dsub(ka, kb) : dadd(ka, kb);
        return 2;
    }
    case HEM_SKC_CONCENTRIC: {
        const V2 d = vsub(centre(e, a), centre(e, b));
        out[0] = d.x;
        out[1] = d.y;
        return 2;
    }
    case HEM_SKC_EQUAL:
        if (s->ent[a].kind == HEM_SK_LINE) {
            out[0] = dsub(vlen(vsub(P(e, s->ent[a].p[1]), P(e, s->ent[a].p[0]))),
                          vlen(vsub(P(e, s->ent[b].p[1]), P(e, s->ent[b].p[0]))));
        } else {
            out[0] = dsub(radius(e, a), radius(e, b));
        }
        return 1;
    case HEM_SKC_SYMMETRIC: {
        const V2 pa = P(e, a), pb = P(e, b);
        const V2 l0 = P(e, s->ent[k->c].p[0]), l1 = P(e, s->ent[k->c].p[1]);
        const V2 mid = vscale(vadd(pa, pb), 0.5);
        out[0] = side(l0, l1, mid);
        out[1] = ddiv(vdot(vsub(pb, pa), vsub(l1, l0)), vlen(vsub(l1, l0)));
        return 2;
    }
    case HEM_SKC_MIDPOINT: {
        const V2 mid = vscale(vadd(P(e, s->ent[b].p[0]), P(e, s->ent[b].p[1])), 0.5);
        const V2 d = vsub(P(e, a), mid);
        out[0] = d.x;
        out[1] = d.y;
        return 2;
    }
    case HEM_SKC_DISTANCE:
        if (s->ent[b].kind == HEM_SK_LINE) {
            const int q = s->ent[a].kind == HEM_SK_POINT ? a : s->ent[a].p[0];
            out[0] = dsub(
                dscale(side(P(e, s->ent[b].p[0]), P(e, s->ent[b].p[1]), P(e, q)), (double)k->sense),
                dc(val));
        } else {
            out[0] = dsub(vlen(vsub(P(e, b), P(e, a))), dc(val));
        }
        return 1;
    case HEM_SKC_HDISTANCE:
        out[0] = dsub(dsub(P(e, b).x, P(e, a).x), dc(val));
        return 1;
    case HEM_SKC_VDISTANCE:
        out[0] = dsub(dsub(P(e, b).y, P(e, a).y), dc(val));
        return 1;
    case HEM_SKC_LENGTH:
        out[0] = dsub(vlen(vsub(P(e, s->ent[a].p[1]), P(e, s->ent[a].p[0]))), dc(val));
        return 1;
    case HEM_SKC_RADIUS:
        out[0] = dsub(radius(e, a), dc(val));
        return 1;
    case HEM_SKC_DIAMETER:
        out[0] = dsub(dscale(radius(e, a), 2.0), dc(val));
        return 1;
    case HEM_SKC_ANGLE: {
        const V2 da = vsub(P(e, s->ent[a].p[1]), P(e, s->ent[a].p[0]));
        const V2 db = vsub(P(e, s->ent[b].p[1]), P(e, s->ent[b].p[0]));
        D th = datan2(vcross(da, db), vdot(da, db));
        th.v = wrap(th.v - val) + val; /* the branch nearest the target */
        out[0] = dsub(th, dc(val));
        ang[0] = 1;
        return 1;
    }
    case HEM_SKC_ARC_LENGTH: {
        const HemSkEntity *x = &s->ent[a];
        const V2 c = P(e, x->p[0]);
        const V2 u = vsub(P(e, x->p[1]), c), w = vsub(P(e, x->p[2]), c);
        D sweep = datan2(vcross(u, w), vdot(u, w));
        if (sweep.v <= 0.0) {
            sweep.v += 2.0 * PI;
        }
        out[0] = dsub(dmul(radius(e, a), sweep), dc(val));
        return 1;
    }
    }
    return 0;
}

/* The internal equation of an arc: start and end equally far from the centre. */
static int arc_residual(Ev *e, int ent, D *out) {
    const HemSkEntity *x = ENT(e, ent);
    const V2 c = P(e, x->p[0]);
    out[0] = dsub(vlen(vsub(P(e, x->p[1]), c)), vlen(vsub(P(e, x->p[2]), c)));
    return 1;
}

/* ------------------------------------------------------------------ equations */

typedef struct Row {
    int con; /* constraint, or -1 - entity for an arc's internal equation */
    int k;   /* row within it */
    int ang; /* radians or sine */
} Row;

static int is_dim(HemSkCon k) {
    return k >= HEM_SKC_DISTANCE;
}

static int active(const Sys *sys, int i) {
    const HemSkConstraint *k = &sys->s->con[i];
    if (sys->skip && *sys->skip == i) {
        return 0;
    }
    return !is_dim(k->kind) || k->driving;
}

/* Evaluate one constraint (or arc) into rows: values and (when J) Jacobian rows over the
 * columns col_of (global unknown -> column, -1 outside). */
static int eval_item(const Sys *sys, int con, int arc_ent, double *F, int *jn, int *jc, double *jv,
                     const int *col_of, int *ang, int *touched, int *ntouched) {
    Ev e;
    memset(&e, 0, sizeof e);
    e.sys = sys;
    D out[2];
    int a[2] = {0, 0};
    const int nr = con >= 0 ? residuals(&e, con, 0, out, a) : arc_residual(&e, arc_ent, out);
    for (int r = 0; r < nr; ++r) {
        F[r] = out[r].v;
        if (ang) {
            ang[r] = a[r];
        }
        if (jn) {
            /* the row as (column, value) pairs */
            int k = 0;
            for (int sl = 0; sl < e.ns; ++sl) {
                const int c = col_of[e.slot_var[sl]];
                if (c >= 0) {
                    jc[r * NV + k] = c;
                    jv[r * NV + k] = dd(&out[r], sl);
                    ++k;
                }
            }
            jn[r] = k;
        }
    }
    if (touched) {
        *ntouched = e.ns;
        memcpy(touched, e.slot_var, (size_t)e.ns * sizeof(int));
    }
    return e.overflow ? -1 : nr;
}

/* ------------------------------------------------------------------ linear algebra */

/* The Jacobian is kept by rows, each at most NV (column, value) pairs, so J J^T costs only the
 * overlaps of rows, and the Cholesky factor of J J^T keeps the envelope of the matrix (each
 * row from its first nonzero), which for sketches drawn in order is narrow. */

typedef struct Sparse {
    int m, n;
    int *nnz; /* m */
    int *col; /* m * NV */
    double *val;
    int *first; /* first nonzero column of each row of the Gram matrix */
} Sparse;

/* G = J J^T + mu I over the rows not masked out (mask NULL: all); dense m x m, lower part and
 * the envelope's start of each row. Columns in `drop` (NULL: none) are left out of J. */
static void gram(const Sparse *J, const char *drop, double mu, double *G, int *first, int *colstart,
                 int *colrows, int *colptr) {
    const int m = J->m, n = J->n;
    /* rows of each column */
    memset(colptr, 0, (size_t)(n + 1) * sizeof(int));
    for (int i = 0; i < m; ++i) {
        for (int k = 0; k < J->nnz[i]; ++k) {
            colptr[J->col[i * NV + k] + 1]++;
        }
    }
    for (int c = 0; c < n; ++c) {
        colptr[c + 1] += colptr[c];
    }
    memcpy(colstart, colptr, (size_t)(n + 1) * sizeof(int));
    for (int i = 0; i < m; ++i) {
        for (int k = 0; k < J->nnz[i]; ++k) {
            const int c = J->col[i * NV + k];
            colrows[colstart[c]++] = i * NV + k;
        }
    }
    for (int i = 0; i < m; ++i) {
        first[i] = i;
    }
    for (int c = 0; c < n; ++c) {
        if (drop && drop[c]) {
            continue;
        }
        for (int a = colptr[c]; a < colptr[c + 1]; ++a) {
            const int ia = colrows[a] / NV;
            for (int b = colptr[c]; b < a; ++b) {
                const int ib = colrows[b] / NV;
                const int hi = ia > ib ? ia : ib, lo = ia > ib ? ib : ia;
                if (lo < first[hi]) {
                    first[hi] = lo;
                }
            }
        }
    }
    /* only the envelope is used: clear it */
    for (int i = 0; i < m; ++i) {
        memset(&G[(size_t)i * (size_t)m + first[i]], 0,
               (size_t)(i - first[i] + 1) * sizeof(double));
    }
    for (int c = 0; c < n; ++c) {
        if (drop && drop[c]) {
            continue;
        }
        for (int a = colptr[c]; a < colptr[c + 1]; ++a) {
            const int ia = colrows[a] / NV;
            const double va = J->val[colrows[a]];
            for (int b = colptr[c]; b <= a; ++b) {
                const int ib = colrows[b] / NV;
                const int hi = ia > ib ? ia : ib, lo = ia > ib ? ib : ia;
                G[(size_t)hi * (size_t)m + lo] += va * J->val[colrows[b]];
            }
        }
    }
    for (int i = 0; i < m; ++i) {
        G[(size_t)i * (size_t)m + i] += mu;
    }
}

/* Envelope Cholesky of G (lower, in place). With `dep` (rank mode), a pivot below rel times its
 * diagonal marks the row dependent: it is set aside (its column of L zero) and counted out of
 * the rank. Returns the rank, or -1 when a pivot is not positive (solve mode). */
static int chol(int m, double *G, const int *first, char *dep, double rel) {
    int rank = 0;
    for (int j = 0; j < m; ++j) {
        double *gj = &G[(size_t)j * (size_t)m];
        const double diag = gj[j];
        for (int i = first[j]; i < j; ++i) {
            double *gi = &G[(size_t)i * (size_t)m];
            double v = gj[i];
            const int k0 = first[i] > first[j] ? first[i] : first[j];
            for (int k = k0; k < i; ++k) {
                v -= gj[k] * gi[k];
            }
            gj[i] = gi[i] != 0.0 ? v / gi[i] : 0.0;
        }
        double d = diag;
        for (int k = first[j]; k < j; ++k) {
            d -= gj[k] * gj[k];
        }
        if (dep) {
            if (!(d > rel * diag) || diag == 0.0) {
                dep[j] = 1;
                for (int k = first[j]; k <= j; ++k) {
                    gj[k] = 0.0;
                }
                continue;
            }
        } else if (!(d > 0.0)) {
            return -1;
        }
        gj[j] = sqrt(d);
        ++rank;
    }
    return rank;
}

static void chol_back(int m, const double *L, const int *first, double *b) {
    for (int i = 0; i < m; ++i) {
        const double *li = &L[(size_t)i * (size_t)m];
        double v = b[i];
        for (int k = first[i]; k < i; ++k) {
            v -= li[k] * b[k];
        }
        b[i] = v / li[i];
    }
    for (int i = m - 1; i >= 0; --i) {
        b[i] /= L[(size_t)i * (size_t)m + i];
        const double *li = &L[(size_t)i * (size_t)m];
        for (int k = first[i]; k < i; ++k) {
            b[k] -= li[k] * b[i];
        }
    }
}

/* ------------------------------------------------------------------ one component */

typedef struct Comp {
    int *vars; /* global unknowns */
    int nv;
    int *items; /* constraint index, or -1 - entity for arcs */
    int ni;
} Comp;

typedef struct Work {
    Row *rows;
    int m, n;
    double *F, *Fc, *G, *y, *x0, *xs;
    Sparse J;
    int *col_of, *first, *colstart, *colrows, *colptr;
} Work;

static void free_work_cols(Work *w, const Comp *c) {
    for (int j = 0; w->col_of && j < c->nv; ++j) {
        w->col_of[c->vars[j]] = -1;
    }
}

static void free_work(Work *w) {
    free(w->rows);
    free(w->F);
    free(w->Fc);
    free(w->G);
    free(w->y);
    free(w->x0);
    free(w->xs);
    free(w->J.nnz);
    free(w->J.col);
    free(w->J.val);
    free(w->first);
    free(w->colstart);
    free(w->colrows);
    free(w->colptr);
    memset(w, 0, sizeof *w);
}

/* rows of the component's active items */
static int comp_rows(const Sys *sys, const Comp *c, Row *rows) {
    int m = 0;
    for (int i = 0; i < c->ni; ++i) {
        const int it = c->items[i];
        if (it >= 0 && !active(sys, it)) {
            continue;
        }
        const int nr = it >= 0 ? hem_sketch_equations(sys->s, it) : 1;
        for (int r = 0; r < nr; ++r) {
            if (rows) {
                rows[m].con = it;
                rows[m].k = r;
                rows[m].ang = 0;
            }
            ++m;
        }
    }
    return m;
}

static int work_init(Work *w, const Sys *sys, const Comp *c) {
    memset(w, 0, sizeof *w);
    const int n = c->nv;
    w->n = n;
    w->m = comp_rows(sys, c, NULL);
    const size_t m1 = (size_t)w->m + 1;
    w->rows = (Row *)calloc(m1, sizeof(Row));
    w->F = (double *)calloc(m1, sizeof(double));
    w->Fc = (double *)calloc(m1, sizeof(double));
    w->G = (double *)malloc(m1 * m1 * sizeof(double));
    w->y = (double *)calloc(m1, sizeof(double));
    w->x0 = (double *)calloc((size_t)n + 1, sizeof(double));
    w->xs = (double *)calloc((size_t)n + 1, sizeof(double));
    w->J.m = w->m;
    w->J.n = n;
    w->J.nnz = (int *)calloc(m1, sizeof(int));
    w->J.col = (int *)calloc(m1 * NV, sizeof(int));
    w->J.val = (double *)calloc(m1 * NV, sizeof(double));
    w->col_of = sys->col_of;
    w->first = (int *)malloc(m1 * sizeof(int));
    w->colstart = (int *)malloc(((size_t)n + 2) * sizeof(int));
    w->colptr = (int *)malloc(((size_t)n + 2) * sizeof(int));
    w->colrows = (int *)malloc(m1 * NV * sizeof(int));
    if (!w->rows || !w->F || !w->Fc || !w->G || !w->y || !w->x0 || !w->xs || !w->J.nnz ||
        !w->J.col || !w->J.val || !w->col_of || !w->first || !w->colstart || !w->colptr ||
        !w->colrows) {
        free_work(w);
        return -1;
    }
    comp_rows(sys, c, w->rows);
    for (int j = 0; j < n; ++j) {
        w->col_of[c->vars[j]] = j;
        w->x0[j] = sys->x[c->vars[j]];
    }
    return 0;
}

/* F (and J) of the component at sys->x. */
static int comp_eval(const Sys *sys, const Comp *c, Work *w, int with_j) {
    int r = 0;
    for (int i = 0; i < c->ni; ++i) {
        const int it = c->items[i];
        if (it >= 0 && !active(sys, it)) {
            continue;
        }
        int ang[2] = {0, 0};
        const int nr = eval_item(sys, it, it >= 0 ? -1 : -1 - it, &w->F[r],
                                 with_j ? &w->J.nnz[r] : NULL, with_j ? &w->J.col[r * NV] : NULL,
                                 with_j ? &w->J.val[r * NV] : NULL, w->col_of, ang, NULL, NULL);
        if (nr < 0) {
            return -1;
        }
        for (int k = 0; k < nr; ++k) {
            w->rows[r + k].ang = ang[k];
        }
        r += nr;
    }
    return 0;
}

static double norm2(const double *v, int n) {
    double s = 0.0;
    for (int i = 0; i < n; ++i) {
        s += v[i] * v[i];
    }
    return s;
}

static int converged(const Work *w, double tl, double ta) {
    for (int i = 0; i < w->m; ++i) {
        if (!(fabs(w->F[i]) <= (w->rows[i].ang ? ta : tl))) {
            return 0;
        }
    }
    return 1;
}

/* Solve one component in place. Iterations taken, or -1 when it does not converge (x is then
 * left as it was). */
static int comp_solve(Sys *sys, const Comp *c, int max_it, double tl, double ta) {
    Work w;
    if (work_init(&w, sys, c) != 0) {
        return -1;
    }
    const int n = c->nv, m = w.m;
    int it = 0, ok = 0, polish = 0;
    double lambda = 1e-10;
    if (m == 0) {
        ok = 1;
    } else if (comp_eval(sys, c, &w, 1) == 0) {
        double f2 = norm2(w.F, m);
        while (it < max_it) {
            /* once within the tolerances, a few more steps take the residual to rounding level
             * while they still reduce it */
            if (converged(&w, tl, ta)) {
                ok = 1;
                if (polish++ >= 3 || f2 == 0.0) {
                    break;
                }
            }
            ++it;
            /* the largest diagonal of J J^T scales the damping */
            double dmax = 0.0;
            for (int i = 0; i < m; ++i) {
                double d = 0.0;
                for (int k = 0; k < w.J.nnz[i]; ++k) {
                    d += w.J.val[i * NV + k] * w.J.val[i * NV + k];
                }
                dmax = fmax(dmax, d);
            }
            memcpy(w.Fc, w.F, (size_t)m * sizeof(double)); /* trials overwrite w.F */
            int accepted = 0;
            for (int tries = 0; tries < (ok ? 2 : 40) && !accepted; ++tries) {
                const double mu = lambda * (dmax > 0.0 ? dmax : 1.0) + 1e-300;
                gram(&w.J, NULL, mu, w.G, w.first, w.colstart, w.colrows, w.colptr);
                if (chol(m, w.G, w.first, NULL, 0.0) < 0) {
                    lambda = lambda * 100.0 + 1e-12;
                    continue;
                }
                memcpy(w.y, w.Fc, (size_t)m * sizeof(double));
                chol_back(m, w.G, w.first, w.y);
                for (int k = 0; k < n; ++k) {
                    w.xs[k] = sys->x[c->vars[k]];
                }
                for (int i = 0; i < m; ++i) {
                    for (int k = 0; k < w.J.nnz[i]; ++k) {
                        sys->x[c->vars[w.J.col[i * NV + k]]] -= w.J.val[i * NV + k] * w.y[i];
                    }
                }
                if (comp_eval(sys, c, &w, 0) == 0 && norm2(w.F, m) < f2) {
                    accepted = 1;
                    lambda = fmax(lambda * 0.1, 1e-14);
                } else {
                    for (int k = 0; k < n; ++k) {
                        sys->x[c->vars[k]] = w.xs[k];
                    }
                    lambda *= 10.0;
                }
            }
            if (!accepted) {
                comp_eval(sys, c, &w, 0); /* back at the current point */
                ok = ok || converged(&w, tl, ta);
                break;
            }
            comp_eval(sys, c, &w, 1);
            f2 = norm2(w.F, m);
        }
        if (it >= max_it) {
            ok = converged(&w, tl, ta);
        }
    }
    if (!ok) {
        for (int j = 0; j < n; ++j) {
            sys->x[c->vars[j]] = w.x0[j];
        }
    }
    free_work_cols(&w, c);
    free_work(&w);
    return ok ? it : -1;
}

/* ------------------------------------------------------------------ diagnosis */

/* Relative size (squared) below which a row adds nothing to the rows before it: rows whose
 * independent part is under 1e-6 of their length count as dependent. */
#define DEP_REL 1e-12

/* The rank of the component's equations at sys->x, with the constraints of dependent rows
 * marked in `redundant` (rows taken in order: arcs, then constraints as made). Each entity's
 * own free degrees of freedom are added to entity_dof: for the columns E of an entity,
 * dim(projection of null(J) on E) = |E| - rank(J) + rank(J without E). */
static int comp_rank(Sys *sys, const Comp *c, char *redundant, int *entity_dof) {
    Work w;
    if (work_init(&w, sys, c) != 0) {
        return 0;
    }
    const int m = w.m, n = w.n;
    int rank = 0;
    char *dep = (char *)calloc((size_t)m + 1, 1);
    char *drop = (char *)calloc((size_t)n + 1, 1);
    if (dep && drop && comp_eval(sys, c, &w, 1) == 0) {
        gram(&w.J, NULL, 0.0, w.G, w.first, w.colstart, w.colrows, w.colptr);
        rank = chol(m, w.G, w.first, dep, DEP_REL);
        for (int i = 0; i < m; ++i) {
            if (dep[i] && w.rows[i].con >= 0) {
                redundant[w.rows[i].con] = 1;
            }
        }
        /* a fully defined component leaves no entity anything to move */
        for (int j = 0; rank < n && j < n;) {
            const int ent = sys->var_ent[c->vars[j]];
            int cnt = 1;
            while (j + cnt < n && ent >= 0 && sys->var_ent[c->vars[j + cnt]] == ent) {
                ++cnt;
            }
            if (ent >= 0 && entity_dof) {
                for (int k = 0; k < cnt; ++k) {
                    drop[j + k] = 1;
                }
                memset(dep, 0, (size_t)m);
                gram(&w.J, drop, 0.0, w.G, w.first, w.colstart, w.colrows, w.colptr);
                const int r2 = chol(m, w.G, w.first, dep, DEP_REL);
                const int d = cnt - rank + r2;
                entity_dof[ent] += d > 0 ? d : 0;
                for (int k = 0; k < cnt; ++k) {
                    drop[j + k] = 0;
                }
            }
            j += cnt;
        }
    }
    free(dep);
    free(drop);
    free_work_cols(&w, c);
    free_work(&w);
    return rank;
}

/* ------------------------------------------------------------------ the solve */

void hem_solve_options_init(HemSolveOptions *o) {
    memset(o, 0, sizeof *o);
    o->max_iterations = 100;
    o->resolution = 1e-9;
    o->angular = 1e-12;
    o->drag = -1;
    o->diagnose = 1;
}

void hem_solve_report_free(HemSolveReport *r) {
    if (!r) {
        return;
    }
    free(r->redundant);
    free(r->conflicting);
    free(r->entity_dof);
    memset(r, 0, sizeof *r);
}

static int find(int *parent, int i) {
    while (parent[i] != i) {
        parent[i] = parent[parent[i]];
        i = parent[i];
    }
    return i;
}

static void unite(int *parent, int a, int b) {
    a = find(parent, a);
    b = find(parent, b);
    if (a != b) {
        parent[a] = b;
    }
}

/* the spline parameter of the point nearest q */
static double spline_param(const HemSketch *s, int ent, const double q[2]) {
    const HemSkEntity *x = &s->ent[ent];
    HemNurbs t;
    if (hem_nurbs_alloc(&t, 2, x->degree, x->n) != 0) {
        return 0.0;
    }
    for (int i = 0; i < x->n; ++i) {
        t.ctrl[2 * i] = s->ent[x->ctrl[i]].at[0];
        t.ctrl[2 * i + 1] = s->ent[x->ctrl[i]].at[1];
        t.w[i] = x->w[i];
    }
    memcpy(t.knots, x->knots, (size_t)(x->n + x->degree + 1) * sizeof(double));
    HemCurve2 c = hem_curve2_nurbs(t);
    double u = 0.0;
    (void)hem_curve2_closest(&c, q, &u);
    hem_curve2_free(&c);
    return u;
}

static void store(Sys *sys) {
    HemSketch *s = sys->s;
    for (int i = 0; i < s->n_ent; ++i) {
        const int v = sys->ent_var[i];
        if (v < 0) {
            continue;
        }
        HemSkEntity *e = &s->ent[i];
        if (e->kind == HEM_SK_POINT) {
            e->at[0] = sys->ox + sys->L * sys->x[v];
            e->at[1] = sys->oy + sys->L * sys->x[v + 1];
        } else {
            e->radius = sys->L * sys->x[v];
        }
    }
}

/* Measured values of the driven dimensions. */
static void measure(Sys *sys) {
    HemSketch *s = sys->s;
    for (int i = 0; i < s->n_con; ++i) {
        HemSkConstraint *k = &s->con[i];
        if (!is_dim(k->kind) || k->driving) {
            continue;
        }
        Ev e;
        memset(&e, 0, sizeof e);
        e.sys = sys;
        D out[2];
        int ang[2];
        if (residuals(&e, i, 1, out, ang) == 1) {
            k->value = k->kind == HEM_SKC_ANGLE ? out[0].v : out[0].v * sys->L;
        }
    }
}

int hem_sketch_solve(HemSketch *s, const HemSolveOptions *opt, HemSolveReport *rep) {
    HemSolveOptions o;
    if (opt) {
        o = *opt;
    } else {
        hem_solve_options_init(&o);
    }
    if (o.max_iterations <= 0) {
        o.max_iterations = 100;
    }
    if (!(o.resolution > 0.0)) {
        o.resolution = 1e-9;
    }
    if (!(o.angular > 0.0)) {
        o.angular = 1e-12;
    }
    HemSolveReport local;
    HemSolveReport *r = rep ? rep : &local;
    memset(r, 0, sizeof *r);
    r->status = HEM_SK_FAILED;
    char why[256];
    if (hem_sketch_check(s, why, sizeof why) != 0) {
        return -1;
    }
    Sys sys;
    memset(&sys, 0, sizeof sys);
    sys.s = s;
    /* the scaled frame: about the middle of the points, by their extent */
    double lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY}, rmax = 0.0;
    for (int i = 0; i < s->n_ent; ++i) {
        if (s->ent[i].kind == HEM_SK_POINT) {
            for (int k = 0; k < 2; ++k) {
                lo[k] = fmin(lo[k], s->ent[i].at[k]);
                hi[k] = fmax(hi[k], s->ent[i].at[k]);
            }
        } else if (s->ent[i].kind == HEM_SK_CIRCLE || s->ent[i].kind == HEM_SK_ELLIPSE) {
            rmax = fmax(rmax, s->ent[i].radius);
        }
    }
    if (o.drag >= 0 && o.drag < s->n_ent && s->ent[o.drag].kind == HEM_SK_POINT) {
        for (int k = 0; k < 2; ++k) {
            lo[k] = fmin(lo[k], o.drag_to[k]);
            hi[k] = fmax(hi[k], o.drag_to[k]);
        }
    }
    sys.L = fmax(fmax(hi[0] - lo[0], hi[1] - lo[1]), 2.0 * rmax);
    if (!(sys.L > 0.0) || !isfinite(sys.L)) {
        sys.L = 1.0;
    }
    sys.ox = isfinite(lo[0]) ? 0.5 * (lo[0] + hi[0]) : 0.0;
    sys.oy = isfinite(lo[1]) ? 0.5 * (lo[1] + hi[1]) : 0.0;
    /* unknowns */
    sys.ent_var = (int *)malloc((size_t)(s->n_ent + 1) * sizeof(int));
    sys.con_var = (int *)malloc((size_t)(s->n_con + 1) * sizeof(int));
    int n = 0;
    for (int i = 0; sys.ent_var && i < s->n_ent; ++i) {
        const HemSkKind k = s->ent[i].kind;
        sys.ent_var[i] = (k == HEM_SK_POINT || k == HEM_SK_CIRCLE || k == HEM_SK_ELLIPSE) ? n : -1;
        n += k == HEM_SK_POINT ? 2 : ((k == HEM_SK_CIRCLE || k == HEM_SK_ELLIPSE) ? 1 : 0);
    }
    for (int i = 0; sys.con_var && i < s->n_con; ++i) {
        const HemSkConstraint *k = &s->con[i];
        sys.con_var[i] =
            (k->kind == HEM_SKC_POINT_ON && s->ent[k->b].kind == HEM_SK_SPLINE) ? n++ : -1;
    }
    sys.n = n;
    sys.x = (double *)calloc((size_t)(n + 1), sizeof(double));
    sys.col_of = (int *)malloc((size_t)(n + 1) * sizeof(int));
    for (int i = 0; sys.col_of && i < n; ++i) {
        sys.col_of[i] = -1;
    }
    sys.var_ent = (int *)malloc((size_t)(n + 1) * sizeof(int));
    int *parent = (int *)malloc((size_t)(n + 1) * sizeof(int));
    int *has_eq = (int *)calloc((size_t)(n + 1), sizeof(int));
    char *redundant = (char *)calloc((size_t)(s->n_con + 1), 1);
    char *conflict = (char *)calloc((size_t)(s->n_con + 1), 1);
    int *item_comp = NULL;
    Comp *comps = NULL;
    int ncomp = 0, rc = -1, failed = 0, any_redundant = 0;
    double *x_start = (double *)malloc((size_t)(n + 1) * sizeof(double));
    r->entity_dof = (int *)calloc((size_t)(s->n_ent + 1), sizeof(int));
    if (!sys.ent_var || !sys.con_var || !sys.x || !sys.col_of || !sys.var_ent || !parent ||
        !has_eq || !redundant || !conflict || !x_start || !r->entity_dof) {
        goto done;
    }
    for (int i = 0; i < s->n_ent; ++i) {
        const int v = sys.ent_var[i];
        if (v < 0) {
            continue;
        }
        const HemSkEntity *e = &s->ent[i];
        if (e->kind == HEM_SK_POINT) {
            sys.x[v] = (e->at[0] - sys.ox) / sys.L;
            sys.x[v + 1] = (e->at[1] - sys.oy) / sys.L;
            sys.var_ent[v] = sys.var_ent[v + 1] = i;
        } else {
            sys.x[v] = e->radius / sys.L;
            sys.var_ent[v] = i;
        }
    }
    for (int i = 0; i < s->n_con; ++i) {
        if (sys.con_var[i] >= 0) {
            sys.x[sys.con_var[i]] = spline_param(s, s->con[i].b, s->ent[s->con[i].a].at);
            sys.var_ent[sys.con_var[i]] = -1;
        }
    }
    if (o.drag >= 0 && o.drag < s->n_ent && sys.ent_var[o.drag] >= 0 &&
        s->ent[o.drag].kind == HEM_SK_POINT) {
        sys.x[sys.ent_var[o.drag]] = (o.drag_to[0] - sys.ox) / sys.L;
        sys.x[sys.ent_var[o.drag] + 1] = (o.drag_to[1] - sys.oy) / sys.L;
    }
    memcpy(x_start, sys.x, (size_t)n * sizeof(double));
    /* components: unknowns joined by an equation (or by a driven dimension's references, which
     * then belong nowhere) */
    for (int i = 0; i < n; ++i) {
        parent[i] = i;
    }
    const int nitems = s->n_con + s->n_ent;
    item_comp = (int *)malloc((size_t)(nitems + 1) * sizeof(int));
    if (!item_comp) {
        goto done;
    }
    for (int it = 0; it < nitems; ++it) {
        item_comp[it] = -1;
        const int con = it < s->n_con ? it : -1;
        const int ent = it < s->n_con ? -1 : it - s->n_con;
        if (con >= 0 && !active(&sys, con)) {
            continue;
        }
        if (ent >= 0 && s->ent[ent].kind != HEM_SK_ARC) {
            continue;
        }
        int touched[NV], nt = 0;
        double F[2];
        if (eval_item(&sys, con, ent, F, NULL, NULL, NULL, NULL, NULL, touched, &nt) < 0) {
            goto done; /* touches too many unknowns */
        }
        for (int k = 0; k < nt; ++k) {
            has_eq[touched[k]] = 1;
            if (k > 0) {
                unite(parent, touched[0], touched[k]);
            }
        }
        item_comp[it] = nt > 0 ? touched[0] : -1;
    }
    /* group */
    comps = (Comp *)calloc((size_t)(n + 1), sizeof(Comp));
    int *root_comp = (int *)malloc((size_t)(n + 1) * sizeof(int));
    if (!comps || !root_comp) {
        free(root_comp);
        goto done;
    }
    for (int i = 0; i < n; ++i) {
        root_comp[i] = -1;
    }
    for (int v = 0; v < n; ++v) {
        if (!has_eq[v]) {
            continue;
        }
        const int root = find(parent, v);
        if (root_comp[root] < 0) {
            root_comp[root] = ncomp++;
        }
        Comp *c = &comps[root_comp[root]];
        int *nv = (int *)realloc(c->vars, (size_t)(c->nv + 1) * sizeof(int));
        if (!nv) {
            free(root_comp);
            goto done;
        }
        c->vars = nv;
        c->vars[c->nv++] = v;
    }
    /* items in order: arcs' internal equations first, then constraints as made */
    for (int pass = 0; pass < 2; ++pass) {
        for (int it = 0; it < nitems; ++it) {
            const int is_arc = it >= s->n_con;
            if ((pass == 0) != is_arc || item_comp[it] < 0) {
                continue;
            }
            Comp *c = &comps[root_comp[find(parent, item_comp[it])]];
            int *ni = (int *)realloc(c->items, (size_t)(c->ni + 1) * sizeof(int));
            if (!ni) {
                free(root_comp);
                goto done;
            }
            c->items = ni;
            c->items[c->ni++] = is_arc ? -1 - (it - s->n_con) : it;
        }
    }
    free(root_comp);
    r->components = ncomp;
    r->unknowns = n;
    for (int i = 0; i < s->n_con; ++i) {
        if (active(&sys, i)) {
            r->equations += hem_sketch_equations(s, i);
        }
    }
    for (int i = 0; i < s->n_ent; ++i) {
        r->equations += s->ent[i].kind == HEM_SK_ARC;
    }
    const double tl = o.resolution / sys.L, ta = o.angular;
    int dof = 0;
    for (int v = 0; v < n; ++v) {
        if (!has_eq[v]) {
            ++dof;
            if (sys.var_ent[v] >= 0) {
                r->entity_dof[sys.var_ent[v]]++;
            }
        }
    }
    for (int ci = 0; ci < ncomp; ++ci) {
        Comp *c = &comps[ci];
        int its = -1;
        /* a dragged point is first held where the pointer is */
        if (o.drag >= 0 && sys.ent_var[o.drag] >= 0) {
            const int dv = sys.ent_var[o.drag];
            int in = 0;
            for (int j = 0; j < c->nv; ++j) {
                in |= c->vars[j] == dv;
            }
            if (in) {
                HemSkConstraint hold;
                memset(&hold, 0, sizeof hold);
                hold.kind = HEM_SKC_FIX;
                hold.a = o.drag;
                hold.b = hold.c = -1;
                hold.value = o.drag_to[0];
                hold.value2 = o.drag_to[1];
                const int hi_ = hem_sketch_add_constraint(s, &hold);
                if (hi_ >= 0) {
                    int *ni = (int *)realloc(c->items, (size_t)(c->ni + 1) * sizeof(int));
                    int *cv = (int *)realloc(sys.con_var, (size_t)(s->n_con + 1) * sizeof(int));
                    if (cv) {
                        sys.con_var = cv;
                        sys.con_var[hi_] = -1;
                    }
                    if (ni && cv) {
                        c->items = ni;
                        c->items[c->ni++] = hi_;
                        its = comp_solve(&sys, c, o.max_iterations, tl, ta);
                        --c->ni;
                    }
                    --s->n_con;
                }
            }
        }
        if (its < 0) {
            its = comp_solve(&sys, c, o.max_iterations, tl, ta);
        }
        if (its > r->iterations) {
            r->iterations = its;
        }
        const int rank = comp_rank(&sys, c, redundant, r->entity_dof);
        dof += c->nv - rank;
        if (its < 0) {
            failed = 1;
            if (o.diagnose) {
                int found = 0;
                for (int i = 0; i < c->ni && i < 256; ++i) {
                    const int con = c->items[i];
                    if (con < 0 || !active(&sys, con)) {
                        continue;
                    }
                    sys.skip = &con;
                    double *keep = (double *)malloc((size_t)c->nv * sizeof(double));
                    if (keep) {
                        for (int j = 0; j < c->nv; ++j) {
                            keep[j] = sys.x[c->vars[j]];
                        }
                        if (comp_solve(&sys, c, 50, tl, ta) >= 0) {
                            conflict[con] = 1;
                            found = 1;
                        }
                        for (int j = 0; j < c->nv; ++j) {
                            sys.x[c->vars[j]] = keep[j];
                        }
                        free(keep);
                    }
                    sys.skip = NULL;
                }
                (void)found;
            }
        }
    }
    /* outcome */
    r->dof = dof;
    for (int i = 0; i < s->n_con; ++i) {
        if (redundant[i]) {
            any_redundant = 1;
            int *a = (int *)realloc(r->redundant, (size_t)(r->n_redundant + 1) * sizeof(int));
            if (a) {
                r->redundant = a;
                r->redundant[r->n_redundant++] = i;
            }
        }
        if (conflict[i]) {
            int *a = (int *)realloc(r->conflicting, (size_t)(r->n_conflicting + 1) * sizeof(int));
            if (a) {
                r->conflicting = a;
                r->conflicting[r->n_conflicting++] = i;
            }
        }
    }
    /* the largest residual, in metres */
    double worst = 0.0;
    for (int it = 0; it < s->n_con + s->n_ent; ++it) {
        const int con = it < s->n_con ? it : -1;
        const int ent = it < s->n_con ? -1 : it - s->n_con;
        if ((con >= 0 && !active(&sys, con)) || (ent >= 0 && s->ent[ent].kind != HEM_SK_ARC)) {
            continue;
        }
        double F[2];
        int ang[2] = {0, 0};
        const int nr = eval_item(&sys, con, ent, F, NULL, NULL, NULL, NULL, ang, NULL, NULL);
        for (int k = 0; k < nr; ++k) {
            worst = fmax(worst, fabs(F[k]) * sys.L);
        }
    }
    r->residual = worst;
    if (failed) {
        memcpy(sys.x, x_start, (size_t)n * sizeof(double));
        r->status = r->n_conflicting > 0 ? HEM_SK_OVER_CONFLICTING : HEM_SK_FAILED;
        rc = -1;
        if (o.drag < 0) {
            goto done; /* geometry untouched */
        }
    } else {
        r->status = any_redundant ? HEM_SK_OVER_REDUNDANT : (dof > 0 ? HEM_SK_UNDER : HEM_SK_WELL);
        rc = 0;
    }
    if (rc == 0) {
        store(&sys);
        measure(&sys);
    }
done:
    for (int i = 0; comps && i < ncomp; ++i) {
        free(comps[i].vars);
        free(comps[i].items);
    }
    free(comps);
    free(item_comp);
    free(sys.ent_var);
    free(sys.con_var);
    free(sys.x);
    free(sys.col_of);
    free(sys.var_ent);
    free(parent);
    free(has_eq);
    free(redundant);
    free(conflict);
    free(x_start);
    if (!rep) {
        hem_solve_report_free(&local);
    }
    return rc;
}

int hem_sketch_holds(const HemSketch *s, double resolution, double angular, char *holds) {
    for (int i = 0; i < s->n_con; ++i) {
        holds[i] = 1;
    }
    Sys sys;
    memset(&sys, 0, sizeof sys);
    sys.s = (HemSketch *)s;
    /* the same scaled frame as a solve */
    double lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY}, rmax = 0.0;
    for (int i = 0; i < s->n_ent; ++i) {
        if (s->ent[i].kind == HEM_SK_POINT) {
            for (int k = 0; k < 2; ++k) {
                lo[k] = fmin(lo[k], s->ent[i].at[k]);
                hi[k] = fmax(hi[k], s->ent[i].at[k]);
            }
        } else if (s->ent[i].kind == HEM_SK_CIRCLE || s->ent[i].kind == HEM_SK_ELLIPSE) {
            rmax = fmax(rmax, s->ent[i].radius);
        }
    }
    sys.L = fmax(fmax(hi[0] - lo[0], hi[1] - lo[1]), 2.0 * rmax);
    if (!(sys.L > 0.0) || !isfinite(sys.L)) {
        sys.L = 1.0;
    }
    sys.ox = isfinite(lo[0]) ? 0.5 * (lo[0] + hi[0]) : 0.0;
    sys.oy = isfinite(lo[1]) ? 0.5 * (lo[1] + hi[1]) : 0.0;
    sys.ent_var = (int *)malloc((size_t)(s->n_ent + 1) * sizeof(int));
    sys.con_var = (int *)malloc((size_t)(s->n_con + 1) * sizeof(int));
    int n = 0;
    for (int i = 0; sys.ent_var && i < s->n_ent; ++i) {
        const HemSkKind k = s->ent[i].kind;
        sys.ent_var[i] = (k == HEM_SK_POINT || k == HEM_SK_CIRCLE || k == HEM_SK_ELLIPSE) ? n : -1;
        n += k == HEM_SK_POINT ? 2 : ((k == HEM_SK_CIRCLE || k == HEM_SK_ELLIPSE) ? 1 : 0);
    }
    for (int i = 0; sys.con_var && i < s->n_con; ++i) {
        const HemSkConstraint *k = &s->con[i];
        sys.con_var[i] =
            (k->kind == HEM_SKC_POINT_ON && s->ent[k->b].kind == HEM_SK_SPLINE) ? n++ : -1;
    }
    sys.n = n;
    sys.x = (double *)calloc((size_t)(n + 1), sizeof(double));
    int rc = -1;
    if (!sys.ent_var || !sys.con_var || !sys.x) {
        goto done;
    }
    for (int i = 0; i < s->n_ent; ++i) {
        const int v = sys.ent_var[i];
        if (v < 0) {
            continue;
        }
        const HemSkEntity *e = &s->ent[i];
        if (e->kind == HEM_SK_POINT) {
            sys.x[v] = (e->at[0] - sys.ox) / sys.L;
            sys.x[v + 1] = (e->at[1] - sys.oy) / sys.L;
        } else {
            sys.x[v] = e->radius / sys.L;
        }
    }
    for (int i = 0; i < s->n_con; ++i) {
        if (sys.con_var[i] >= 0) {
            sys.x[sys.con_var[i]] = spline_param(s, s->con[i].b, s->ent[s->con[i].a].at);
        }
    }
    for (int i = 0; i < s->n_con; ++i) {
        if (!active(&sys, i)) {
            continue;
        }
        double F[2] = {0.0, 0.0};
        int ang[2] = {0, 0};
        const int nr = eval_item(&sys, i, -1, F, NULL, NULL, NULL, NULL, ang, NULL, NULL);
        for (int k = 0; k < nr; ++k) {
            const double r = ang[k] ? fabs(F[k]) : fabs(F[k]) * sys.L;
            if (!(r <= (ang[k] ? angular : resolution))) {
                holds[i] = 0;
            }
        }
    }
    rc = 0;
done:
    free(sys.ent_var);
    free(sys.con_var);
    free(sys.x);
    return rc;
}
