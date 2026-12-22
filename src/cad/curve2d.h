/*
 * Planar curves of the Sketcher (docs/suite/cad.md, "Curves"): line segments, circular arcs and
 * circles, ellipses and elliptic arcs, and NURBS. Each has a parameter range:
 *
 *   line     t in [0, 1] from p0 to p1
 *   arc      t is the angle in radians from a0 to a1 (counter-clockwise, a1 - a0 in (0, 2 pi];
 *            2 pi is a full circle)
 *   ellipse  t is the eccentric angle from a0 to a1: c + R(rot) (r cos t, r2 sin t)
 *   nurbs    t in the knot domain
 *
 * Every operation works on all four kinds: conics through their exact rational form where a
 * closed form is not used. Lengths are metres, angles radians, binary64 throughout.
 */
#ifndef HEM_CAD_CURVE2D_H
#define HEM_CAD_CURVE2D_H

#include "cad/nurbs.h"

#include <stddef.h>

typedef enum HemCurveKind {
    HEM_CURVE_LINE = 0,
    HEM_CURVE_ARC,
    HEM_CURVE_ELLIPSE,
    HEM_CURVE_NURBS
} HemCurveKind;

typedef struct HemCurve2 {
    HemCurveKind kind;
    double p0[2], p1[2]; /* line */
    double c[2];         /* arc, ellipse: centre */
    double r, r2;        /* arc: radius; ellipse: semi-axes along rot and across it */
    double rot;          /* ellipse: direction of the r axis */
    double a0, a1;       /* arc, ellipse: parameter range */
    HemNurbs nurbs;      /* nurbs (dim 2), owned */
} HemCurve2;

/* Constructors (the curve owns nothing until a NURBS is given). */
HemCurve2 hem_curve2_line(const double p0[2], const double p1[2]);
HemCurve2 hem_curve2_arc(const double c[2], double r, double a0, double a1);
HemCurve2 hem_curve2_circle(const double c[2], double r);
HemCurve2 hem_curve2_ellipse(const double c[2], double r, double r2, double rot, double a0,
                             double a1);
/** Takes ownership of n (dim 2). */
HemCurve2 hem_curve2_nurbs(HemNurbs n);

void hem_curve2_free(HemCurve2 *c);
int hem_curve2_copy(HemCurve2 *dst, const HemCurve2 *src);

/** The definition is usable: finite values, positive radii, a valid range or NURBS. 0, or -1
 *  with a message. */
int hem_curve2_check(const HemCurve2 *c, char *err, size_t err_size);

void hem_curve2_domain(const HemCurve2 *c, double *t0, double *t1);
/** 1 for a closed curve (a full circle or ellipse, or a NURBS whose ends meet). */
int hem_curve2_closed(const HemCurve2 *c);

/** Point and derivatives at t: out[2k], out[2k+1] is the k-th derivative, k = 0 .. nd (<= 2). */
void hem_curve2_eval(const HemCurve2 *c, double t, int nd, double *out);
void hem_curve2_point(const HemCurve2 *c, double t, double p[2]);
/** Signed curvature at t (positive turning left), 1/m. */
double hem_curve2_curvature(const HemCurve2 *c, double t);
/** Unit tangent at t. */
void hem_curve2_tangent(const HemCurve2 *c, double t, double tan[2]);

/** Length of [t0, t1] within relative accuracy rel (closed forms for lines and arcs). */
double hem_curve2_length_range(const HemCurve2 *c, double t0, double t1, double rel);
double hem_curve2_length(const HemCurve2 *c);

/** A box containing the curve: exact for lines, arcs and ellipses, the control hull for NURBS. */
void hem_curve2_box(const HemCurve2 *c, double lo[2], double hi[2]);

/** The parameter of the point of the curve nearest q, and its distance. */
double hem_curve2_closest(const HemCurve2 *c, const double q[2], double *t);

/** The exact rational form (for a line, degree 1). 0 or -1. */
int hem_curve2_to_nurbs(const HemCurve2 *c, HemNurbs *out);

/** Split at t (strictly inside the range) into [t0, t] and [t, t1], of the same kind. A full
 *  circle or ellipse has no ends to split between: use hem_curve2_trim. 0 or -1. */
int hem_curve2_split(const HemCurve2 *c, double t, HemCurve2 *left, HemCurve2 *right);
/** The piece [t0, t1] (t0 < t1 inside the range; for closed curves t1 may pass the end, wrapping
 *  around). 0 or -1. */
int hem_curve2_trim(const HemCurve2 *c, double t0, double t1, HemCurve2 *out);
/** Reverse the direction of a line or NURBS (1). Arcs and ellipses always run
 *  counter-clockwise, so they are left as they are (0). */
int hem_curve2_reverse(HemCurve2 *c);

/** Intersections of a and b: parameters ta[i], tb[i] (at most max). Lines are segments; arcs
 *  and NURBS their ranges. Line-line crossings and touches are decided with the exact
 *  predicates; tangent contacts count once. tol is the linear resolution (m). A count, or -1
 *  when the curves overlap along a stretch (collinear segments, the same circle): then the
 *  overlap's end parameters are returned as the first two entries. */
int hem_curve2_intersect(const HemCurve2 *a, const HemCurve2 *b, double tol, double *ta, double *tb,
                         int max);

/** The curve offset by d to its left (negative: right): exact for lines and arcs (an arc's
 *  radius changes by -d), approximated within tol by a cubic NURBS for ellipses and NURBS
 *  (cusps where |d| exceeds the radius of curvature are not removed). 0 or -1 (an arc whose
 *  radius would vanish, or no fit within tol). */
int hem_curve2_offset(const HemCurve2 *c, double d, double tol, HemCurve2 *out);

/** Points along the curve whose chords stay within chord_tol (m) of it and turn by at most
 *  angle_tol (rad) per segment. *pts gets 2 * count values and *ts count parameters
 *  (malloc'd; caller frees). The count, or -1. A tolerance so small that the curve would need
 *  more than about HEM_CURVE2_TESS_MAX points stops there (the chords may then be further from
 *  the curve than asked), so the time it takes is bounded. */
#define HEM_CURVE2_TESS_MAX 65536
int hem_curve2_tessellate(const HemCurve2 *c, double chord_tol, double angle_tol, double **pts,
                          double **ts);

#endif
