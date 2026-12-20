/*
 * Exact geometric predicates (docs/suite/cad.md, "Exact predicates"). Each test returns the
 * sign of a determinant of binary64 coordinates exactly: +1, -1, or 0 only when the points are
 * truly degenerate (collinear, coplanar, cocircular, cospherical). A floating-point evaluation
 * with an error bound decides almost every call; when it cannot, the determinant is computed
 * exactly with floating-point expansions (Shewchuk 1997, "Adaptive precision floating-point
 * arithmetic and fast robust geometric predicates").
 *
 * Inputs must be finite (a NaN or an infinity gives 0). The result is exact whenever, after the
 * common power-of-two scaling the exact stage applies, no coordinate underflows: that is,
 * whenever the largest nonzero |coordinate| is at most 2^200 times the smallest (every
 * geometry HEM models, from nanometres to light years in metres, is far inside this).
 *
 * The file is compiled without floating-point contraction (no fused multiply-add), which the
 * error bounds and the exact products assume; unit.cad_predicates checks that.
 */
#ifndef HEM_CAD_PREDICATES_H
#define HEM_CAD_PREDICATES_H

/** +1 when a, b, c turn counter-clockwise, -1 clockwise, 0 when collinear
 *  (the sign of (a - c) x (b - c)). */
int hem_orient2d(const double a[2], const double b[2], const double c[2]);

/** The sign of det[a - d; b - d; c - d]: +1 when d lies below the plane through a, b, c, where
 *  "below" means a, b, c appear counter-clockwise seen from above; -1 above; 0 coplanar. */
int hem_orient3d(const double a[3], const double b[3], const double c[3], const double d[3]);

/** +1 when d lies inside the circle through a, b, c (taken counter-clockwise), -1 outside,
 *  0 on it. With a, b, c clockwise the sign is reversed. */
int hem_incircle(const double a[2], const double b[2], const double c[2], const double d[2]);

/** +1 when e lies inside the sphere through a, b, c, d with hem_orient3d(a, b, c, d) > 0, -1
 *  outside, 0 on it. With hem_orient3d(a, b, c, d) < 0 the sign is reversed. */
int hem_insphere(const double a[3], const double b[3], const double c[3], const double d[3],
                 const double e[3]);

/* The same tests always through the exact stage (for tests and benchmarks). */
int hem_orient2d_exact(const double a[2], const double b[2], const double c[2]);
int hem_orient3d_exact(const double a[3], const double b[3], const double c[3], const double d[3]);
int hem_incircle_exact(const double a[2], const double b[2], const double c[2], const double d[2]);
int hem_insphere_exact(const double a[3], const double b[3], const double c[3], const double d[3],
                       const double e[3]);

/** a * b as x + y exactly (x the rounded product), by Dekker's splitting. Exposed so a test can
 *  check that the compiler did not contract it into a fused multiply-add. */
void hem_pred_two_product(double a, double b, double *x, double *y);

#endif
