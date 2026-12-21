/*
 * NURBS curves in 2D or 3D (docs/suite/cad.md, "Curves"), after Piegl and Tiller, The NURBS
 * Book (2nd edition, 1997); the algorithm numbers in nurbs.c are the book's.
 *
 * A curve of degree p has n control points P_i with weights w_i > 0 and a clamped,
 * non-decreasing knot vector of n + p + 1 values (the first p + 1 equal, the last p + 1
 * equal). C(u) = sum N_i,p(u) w_i P_i / sum N_i,p(u) w_i on [U_p, U_n]. Coordinates are
 * binary64 metres.
 */
#ifndef HEM_CAD_NURBS_H
#define HEM_CAD_NURBS_H

#include <stddef.h>

#define HEM_NURBS_MAX_DEGREE 15
#define HEM_NURBS_MAX_POINTS 100000

typedef struct HemNurbs {
    int dim;       /* 2 or 3 */
    int degree;    /* p >= 1 */
    int n;         /* control points */
    double *ctrl;  /* n * dim */
    double *w;     /* n weights (all 1: non-rational) */
    double *knots; /* n + degree + 1 */
} HemNurbs;

/** Allocate a curve with room for n points (weights 1, knots zero). 0 or -1. */
int hem_nurbs_alloc(HemNurbs *c, int dim, int degree, int n);
void hem_nurbs_free(HemNurbs *c);
int hem_nurbs_copy(HemNurbs *dst, const HemNurbs *src);
/** Uniform clamped knots on [0, 1] for the current n and degree. */
void hem_nurbs_uniform_knots(HemNurbs *c);

/** Check the definition: dimension, degree, counts, finite values, positive weights, a
 *  clamped non-decreasing knot vector with a non-empty domain and no knot of multiplicity
 *  above the degree inside it. 0, or -1 with a message. */
int hem_nurbs_check(const HemNurbs *c, char *err, size_t err_size);

/** The parameter domain [U_p, U_n]. */
void hem_nurbs_domain(const HemNurbs *c, double *u0, double *u1);

/** Point and derivatives at u (clamped to the domain): out[k * dim ...] holds the k-th
 *  derivative for k = 0 .. nd (nd <= 3). */
void hem_nurbs_eval(const HemNurbs *c, double u, int nd, double *out);

/** The knot span index of u (A2.1). */
int hem_nurbs_span(const HemNurbs *c, double u);
/** The p + 1 nonzero basis functions at u in span i (A2.2). */
void hem_nurbs_basis(const double *knots, int span, double u, int p, double *N);

<<<<<<< origin/feat/cad-solver
/** Basis functions and their derivatives at u in span i: ders[k * (p + 1) + j] is the k-th
 *  derivative of N_{i-p+j,p}, k = 0 .. nd (nd <= 3) (A2.3). */
void hem_nurbs_basis_ders(const double *knots, int span, double u, int p, int nd, double *ders);

=======
>>>>>>> origin/main
/** Insert knot u r times (A5.1, Boehm); the curve is unchanged. 0 or -1 (out of memory, or
 *  the multiplicity would exceed the degree). */
int hem_nurbs_insert_knot(HemNurbs *c, double u, int r);
/** Raise the degree by t (Bezier decomposition, elevation, then removal of the knots that
 *  were added, within tol); the curve is unchanged. 0 or -1. */
int hem_nurbs_elevate(HemNurbs *c, int t);
/** Remove knot u up to r times where the curve stays within tol (A5.8); the number removed. */
int hem_nurbs_remove_knot(HemNurbs *c, double u, int r, double tol);
/** Split at u into two curves on [U_p, u] and [u, U_n] (knot insertion to full multiplicity). */
int hem_nurbs_split(const HemNurbs *c, double u, HemNurbs *left, HemNurbs *right);
/** Reverse the direction; the domain stays the same. */
void hem_nurbs_reverse(HemNurbs *c);

/** Circular arc of radius r about centre (2D, or in the plane of the 3D frame x, y about
 *  centre) from angle a0 to a1 (radians, a1 > a0, at most 2 pi) as an exact rational
 *  quadratic (A7.1). 0 or -1. */
int hem_nurbs_arc(HemNurbs *c, int dim, const double *centre, const double *x, const double *y,
                  double r, double a0, double a1);

/** Bounding box of the control points (contains the curve: convex hull property). */
void hem_nurbs_hull_box(const HemNurbs *c, double *lo, double *hi);

#endif
