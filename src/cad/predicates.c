/*
 * Exact geometric predicates (predicates.h). Two stages per test:
 *
 *   1. Filter: the determinant in binary64 with Shewchuk's forward error bound (the "A" bounds
 *      of the paper, for exactly the evaluation order used here). When |det| exceeds the bound
 *      its sign is right. The bound assumes no product underflows or overflows, so a permanent
 *      outside [2^-900, 2^1000] skips to stage 2.
 *   2. Exact: the inputs are scaled by a common power of two (exact), the coordinate
 *      differences are formed as two-term expansions (exact), and the determinant is expanded
 *      with exact expansion sums and products; the sign of an expansion is the sign of its
 *      largest component.
 *
 * Expansions are kept nonoverlapping, in increasing order of magnitude, without zeros (the
 * "zeroelim" forms of the paper's Grow-Expansion and Scale-Expansion). Sums use repeated
 * Grow-Expansion, which is simple and needs no reads past the end; the exact stage is rare, so
 * its speed matters little (tests/bench/bench_cad.c measures both stages).
 */
#include "cad/predicates.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(_MSC_VER) && !defined(__clang__)
#pragma fp_contract(off)
#elif defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

#define EPS      1.1102230246251565e-16 /* 2^-53, the unit roundoff of binary64 */
#define SPLITTER 134217729.0            /* 2^27 + 1 */

/* The paper's error bounds for the filter stage. */
#define CCW_BOUND ((3.0 + 16.0 * EPS) * EPS)
#define O3D_BOUND ((7.0 + 56.0 * EPS) * EPS)
#define ICC_BOUND ((10.0 + 96.0 * EPS) * EPS)
#define ISP_BOUND ((16.0 + 224.0 * EPS) * EPS)

/* Permanents in this range keep every rounding of the filter normal. */
#define PERM_MIN 1e-270 /* about 2^-897 */
#define PERM_MAX 1e300  /* about 2^997 */

/* ------------------------------------------------------------------ error-free operations */

static void two_sum(double a, double b, double *x, double *y) {
    const double s = a + b;
    const double bv = s - a;
    const double av = s - bv;
    *x = s;
    *y = (a - av) + (b - bv);
}

static void fast_two_sum(double a, double b, double *x, double *y) {
    /* |a| >= |b| */
    const double s = a + b;
    *x = s;
    *y = b - (s - a);
}

static void two_diff(double a, double b, double *x, double *y) {
    const double s = a - b;
    const double bv = a - s;
    const double av = s + bv;
    *x = s;
    *y = (a - av) + (bv - b);
}

static void split(double a, double *hi, double *lo) {
    const double c = SPLITTER * a;
    const double big = c - a;
    *hi = c - big;
    *lo = a - *hi;
}

void hem_pred_two_product(double a, double b, double *x, double *y) {
    const double p = a * b;
    double ahi, alo, bhi, blo;
    split(a, &ahi, &alo);
    split(b, &bhi, &blo);
    const double e1 = p - ahi * bhi;
    const double e2 = e1 - alo * bhi;
    const double e3 = e2 - ahi * blo;
    *x = p;
    *y = alo * blo - e3;
}

/* ------------------------------------------------------------------ expansions */

typedef struct Exp {
    double *v; /* components, increasing magnitude, no zeros (except a lone 0) */
    int n;
} Exp;

typedef struct Ctx {
    int failed; /* out of memory: the result falls back to the filter's sign */
} Ctx;

static Exp exp_alloc(Ctx *c, size_t n) {
    Exp e = {NULL, 0};
    if (!c->failed) {
        e.v = (double *)malloc((n ? n : 1) * sizeof(double));
        if (!e.v) {
            c->failed = 1;
        }
    }
    return e;
}

static void exp_free(Exp *e) {
    free(e->v);
    e->v = NULL;
    e->n = 0;
}

/* The difference a - b of two doubles as an expansion of one or two components. */
static Exp exp_diff(Ctx *c, double a, double b) {
    Exp e = exp_alloc(c, 2);
    if (!e.v) {
        return e;
    }
    double x, y;
    two_diff(a, b, &x, &y);
    if (y != 0.0) {
        e.v[e.n++] = y;
    }
    if (x != 0.0 || e.n == 0) {
        e.v[e.n++] = x;
    }
    return e;
}

/* h = e + b (Grow-Expansion, zeros eliminated); h has room for e.n + 1. */
static int grow(const double *e, int en, double b, double *h) {
    double q = b;
    int hn = 0;
    for (int i = 0; i < en; ++i) {
        double qn, hh;
        two_sum(q, e[i], &qn, &hh);
        q = qn;
        if (hh != 0.0) {
            h[hn++] = hh;
        }
    }
    if (q != 0.0 || hn == 0) {
        h[hn++] = q;
    }
    return hn;
}

/* a + b, or a - b when negate is set. */
static Exp exp_add(Ctx *c, Exp a, Exp b, int negate) {
    const size_t cap = (size_t)a.n + (size_t)b.n + 1;
    Exp out = exp_alloc(c, cap);
    Exp tmp = exp_alloc(c, cap);
    if (!out.v || !tmp.v || !a.v || !b.v) {
        exp_free(&out);
        exp_free(&tmp);
        c->failed = 1;
        return out;
    }
    memcpy(out.v, a.v, (size_t)a.n * sizeof(double));
    out.n = a.n;
    for (int j = 0; j < b.n; ++j) {
        const double bj = negate ? -b.v[j] : b.v[j];
        tmp.n = grow(out.v, out.n, bj, tmp.v);
        Exp t = out;
        out = tmp;
        tmp = t;
    }
    exp_free(&tmp);
    return out;
}

/* e * b (Scale-Expansion, zeros eliminated); h has room for 2 e.n. */
static int scale(const double *e, int en, double b, double *h) {
    double q, hh;
    int hn = 0;
    hem_pred_two_product(e[0], b, &q, &hh);
    if (hh != 0.0) {
        h[hn++] = hh;
    }
    for (int i = 1; i < en; ++i) {
        double p1, p0, sum;
        hem_pred_two_product(e[i], b, &p1, &p0);
        two_sum(q, p0, &sum, &hh);
        if (hh != 0.0) {
            h[hn++] = hh;
        }
        fast_two_sum(p1, sum, &q, &hh);
        if (hh != 0.0) {
            h[hn++] = hh;
        }
    }
    if (q != 0.0 || hn == 0) {
        h[hn++] = q;
    }
    return hn;
}

/* a * b: the sum of b scaled by each component of a. */
static Exp exp_mul(Ctx *c, Exp a, Exp b) {
    Exp acc = {NULL, 0};
    if (!a.v || !b.v) {
        c->failed = 1;
        return acc;
    }
    Exp part = exp_alloc(c, 2 * (size_t)b.n);
    for (int i = 0; part.v && i < a.n; ++i) {
        part.n = scale(b.v, b.n, a.v[i], part.v);
        if (!acc.v) {
            acc = exp_alloc(c, (size_t)part.n);
            if (acc.v) {
                memcpy(acc.v, part.v, (size_t)part.n * sizeof(double));
                acc.n = part.n;
            }
        } else {
            Exp s = exp_add(c, acc, part, 0);
            exp_free(&acc);
            acc = s;
        }
        if (!acc.v) {
            break;
        }
    }
    exp_free(&part);
    if (c->failed) {
        exp_free(&acc);
    }
    return acc;
}

static int exp_sign(Exp e) {
    if (!e.v || e.n == 0) {
        return 0;
    }
    const double top = e.v[e.n - 1];
    return (top > 0.0) - (top < 0.0);
}

/* a*d - b*c of expansions. */
static Exp det2(Ctx *c, Exp a, Exp b, Exp cc, Exp d) {
    Exp ad = exp_mul(c, a, d);
    Exp bc = exp_mul(c, b, cc);
    Exp r = exp_add(c, ad, bc, 1);
    exp_free(&ad);
    exp_free(&bc);
    return r;
}

/* x*x + y*y (+ z*z when z is given) of expansions. */
static Exp lift(Ctx *c, Exp x, Exp y, const Exp *z) {
    Exp xx = exp_mul(c, x, x);
    Exp yy = exp_mul(c, y, y);
    Exp s = exp_add(c, xx, yy, 0);
    exp_free(&xx);
    exp_free(&yy);
    if (z) {
        Exp zz = exp_mul(c, *z, *z);
        Exp t = exp_add(c, s, zz, 0);
        exp_free(&zz);
        exp_free(&s);
        s = t;
    }
    return s;
}

/* x*a + y*b + z*c of expansions (the cofactor sum of a 3x3 determinant). */
static Exp dot3(Ctx *c, Exp x, Exp a, Exp y, Exp b, Exp z, Exp cc) {
    Exp xa = exp_mul(c, x, a);
    Exp yb = exp_mul(c, y, b);
    Exp zc = exp_mul(c, z, cc);
    Exp s = exp_add(c, xa, yb, 0);
    Exp r = exp_add(c, s, zc, 0);
    exp_free(&xa);
    exp_free(&yb);
    exp_free(&zc);
    exp_free(&s);
    return r;
}

/* ------------------------------------------------------------------ scaling */

/* Copy the n coordinates of the points into out, scaled by a common power of two so the
 * largest magnitude is in [0.5, 1). 0 when every coordinate is zero, -1 when one is not
 * finite, else 1. */
static int normalise(const double *const *pts, int npts, int dim, double *out) {
    double m = 0.0;
    for (int p = 0; p < npts; ++p) {
        for (int k = 0; k < dim; ++k) {
            const double v = pts[p][k];
            if (!isfinite(v)) {
                return -1;
            }
            m = fmax(m, fabs(v));
        }
    }
    if (m == 0.0) {
        return 0;
    }
    int e;
    (void)frexp(m, &e);
    for (int p = 0; p < npts; ++p) {
        for (int k = 0; k < dim; ++k) {
            out[p * dim + k] = ldexp(pts[p][k], -e);
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ exact stages */

static int orient2d_exact(const double *p, int fallback) {
    /* p: a, b, c (2 each) */
    Ctx c = {0};
    Exp adx = exp_diff(&c, p[0], p[4]), ady = exp_diff(&c, p[1], p[5]);
    Exp bdx = exp_diff(&c, p[2], p[4]), bdy = exp_diff(&c, p[3], p[5]);
    Exp d = det2(&c, adx, ady, bdx, bdy);
    const int s = c.failed ? fallback : exp_sign(d);
    exp_free(&adx);
    exp_free(&ady);
    exp_free(&bdx);
    exp_free(&bdy);
    exp_free(&d);
    return s;
}

static int orient3d_exact(const double *p, int fallback) {
    /* p: a, b, c, d (3 each) */
    Ctx c = {0};
    Exp ad[3], bd[3], cd[3];
    for (int k = 0; k < 3; ++k) {
        ad[k] = exp_diff(&c, p[k], p[9 + k]);
        bd[k] = exp_diff(&c, p[3 + k], p[9 + k]);
        cd[k] = exp_diff(&c, p[6 + k], p[9 + k]);
    }
    /* adz (bdx cdy - cdx bdy) + bdz (cdx ady - adx cdy) + cdz (adx bdy - bdx ady) */
    Exp m1 = det2(&c, bd[0], cd[0], bd[1], cd[1]);
    Exp m2 = det2(&c, cd[0], ad[0], cd[1], ad[1]);
    Exp m3 = det2(&c, ad[0], bd[0], ad[1], bd[1]);
    Exp det = dot3(&c, ad[2], m1, bd[2], m2, cd[2], m3);
    const int s = c.failed ? fallback : exp_sign(det);
    for (int k = 0; k < 3; ++k) {
        exp_free(&ad[k]);
        exp_free(&bd[k]);
        exp_free(&cd[k]);
    }
    exp_free(&m1);
    exp_free(&m2);
    exp_free(&m3);
    exp_free(&det);
    return s;
}

static int incircle_exact(const double *p, int fallback) {
    /* p: a, b, c, d (2 each) */
    Ctx c = {0};
    Exp adx = exp_diff(&c, p[0], p[6]), ady = exp_diff(&c, p[1], p[7]);
    Exp bdx = exp_diff(&c, p[2], p[6]), bdy = exp_diff(&c, p[3], p[7]);
    Exp cdx = exp_diff(&c, p[4], p[6]), cdy = exp_diff(&c, p[5], p[7]);
    Exp al = lift(&c, adx, ady, NULL), bl = lift(&c, bdx, bdy, NULL), cl = lift(&c, cdx, cdy, NULL);
    Exp m1 = det2(&c, bdx, cdx, bdy, cdy); /* bdx cdy - cdx bdy */
    Exp m2 = det2(&c, cdx, adx, cdy, ady); /* cdx ady - adx cdy */
    Exp m3 = det2(&c, adx, bdx, ady, bdy); /* adx bdy - bdx ady */
    Exp det = dot3(&c, al, m1, bl, m2, cl, m3);
    const int s = c.failed ? fallback : exp_sign(det);
    Exp *all[] = {&adx, &ady, &bdx, &bdy, &cdx, &cdy, &al, &bl, &cl, &m1, &m2, &m3, &det};
    for (size_t i = 0; i < sizeof all / sizeof all[0]; ++i) {
        exp_free(all[i]);
    }
    return s;
}

static void free4(Exp *a, Exp *b, Exp *c, Exp *d) {
    exp_free(a);
    exp_free(b);
    exp_free(c);
    exp_free(d);
}

static int insphere_exact(const double *p, int fallback) {
    /* p: a, b, c, d, e (3 each); differences to e */
    Ctx c = {0};
    Exp q[4][3];
    for (int i = 0; i < 4; ++i) {
        for (int k = 0; k < 3; ++k) {
            q[i][k] = exp_diff(&c, p[3 * i + k], p[12 + k]);
        }
    }
    /* 2x2 minors of the x, y columns: ab = aex bey - bex aey, ... */
    Exp ab = det2(&c, q[0][0], q[1][0], q[0][1], q[1][1]);
    Exp bc = det2(&c, q[1][0], q[2][0], q[1][1], q[2][1]);
    Exp cd = det2(&c, q[2][0], q[3][0], q[2][1], q[3][1]);
    Exp da = det2(&c, q[3][0], q[0][0], q[3][1], q[0][1]);
    Exp ac = det2(&c, q[0][0], q[2][0], q[0][1], q[2][1]);
    Exp bd = det2(&c, q[1][0], q[3][0], q[1][1], q[3][1]);
    /* the 3x3 minors with z: abc = aez bc - bez ac + cez ab, ... */
    Exp t1, t2, t3, s1;
    /* abc */
    t1 = exp_mul(&c, q[0][2], bc);
    t2 = exp_mul(&c, q[1][2], ac);
    t3 = exp_mul(&c, q[2][2], ab);
    s1 = exp_add(&c, t1, t2, 1);
    Exp abc = exp_add(&c, s1, t3, 0);
    free4(&t1, &t2, &t3, &s1);
    /* bcd = bez cd - cez bd + dez bc */
    t1 = exp_mul(&c, q[1][2], cd);
    t2 = exp_mul(&c, q[2][2], bd);
    t3 = exp_mul(&c, q[3][2], bc);
    s1 = exp_add(&c, t1, t2, 1);
    Exp bcd = exp_add(&c, s1, t3, 0);
    free4(&t1, &t2, &t3, &s1);
    /* cda = cez da + dez ac + aez cd */
    t1 = exp_mul(&c, q[2][2], da);
    t2 = exp_mul(&c, q[3][2], ac);
    t3 = exp_mul(&c, q[0][2], cd);
    s1 = exp_add(&c, t1, t2, 0);
    Exp cda = exp_add(&c, s1, t3, 0);
    free4(&t1, &t2, &t3, &s1);
    /* dab = dez ab + aez bd + bez da */
    t1 = exp_mul(&c, q[3][2], ab);
    t2 = exp_mul(&c, q[0][2], bd);
    t3 = exp_mul(&c, q[1][2], da);
    s1 = exp_add(&c, t1, t2, 0);
    Exp dab = exp_add(&c, s1, t3, 0);
    free4(&t1, &t2, &t3, &s1);
    Exp al = lift(&c, q[0][0], q[0][1], &q[0][2]);
    Exp bl = lift(&c, q[1][0], q[1][1], &q[1][2]);
    Exp cl = lift(&c, q[2][0], q[2][1], &q[2][2]);
    Exp dl = lift(&c, q[3][0], q[3][1], &q[3][2]);
    /* det = (dlift abc - clift dab) + (blift cda - alift bcd) */
    Exp u1 = exp_mul(&c, dl, abc), u2 = exp_mul(&c, cl, dab);
    Exp u3 = exp_mul(&c, bl, cda), u4 = exp_mul(&c, al, bcd);
    Exp l = exp_add(&c, u1, u2, 1);
    Exp r = exp_add(&c, u3, u4, 1);
    Exp det = exp_add(&c, l, r, 0);
    const int s = c.failed ? fallback : exp_sign(det);
    for (int i = 0; i < 4; ++i) {
        for (int k = 0; k < 3; ++k) {
            exp_free(&q[i][k]);
        }
    }
    Exp *all[] = {&ab, &bc, &cd, &da, &ac, &bd, &abc, &bcd, &cda, &dab, &al,
                  &bl, &cl, &dl, &u1, &u2, &u3, &u4,  &l,   &r,   &det};
    for (size_t i = 0; i < sizeof all / sizeof all[0]; ++i) {
        exp_free(all[i]);
    }
    return s;
}

static int sgn(double v) {
    return (v > 0.0) - (v < 0.0);
}

/* Scale the points and run an exact stage; `fallback` is used only when memory runs out. */
static int exact(int (*stage)(const double *, int), const double *const *pts, int npts, int dim,
                 int fallback) {
    double buf[15];
    const int r = normalise(pts, npts, dim, buf);
    return r <= 0 ? 0 : stage(buf, fallback);
}

/* ------------------------------------------------------------------ public */

int hem_orient2d(const double a[2], const double b[2], const double c[2]) {
    const double l = (a[0] - c[0]) * (b[1] - c[1]);
    const double r = (a[1] - c[1]) * (b[0] - c[0]);
    const double det = l - r;
    const double perm = fabs(l) + fabs(r);
    if (perm >= PERM_MIN && perm <= PERM_MAX) {
        const double bound = CCW_BOUND * perm;
        if (det >= bound || -det >= bound) {
            return sgn(det);
        }
    }
    const double *pts[3] = {a, b, c};
    return exact(orient2d_exact, pts, 3, 2, isfinite(det) ? sgn(det) : 0);
}

int hem_orient3d(const double a[3], const double b[3], const double c[3], const double d[3]) {
    const double adx = a[0] - d[0], bdx = b[0] - d[0], cdx = c[0] - d[0];
    const double ady = a[1] - d[1], bdy = b[1] - d[1], cdy = c[1] - d[1];
    const double adz = a[2] - d[2], bdz = b[2] - d[2], cdz = c[2] - d[2];
    const double bdxcdy = bdx * cdy, cdxbdy = cdx * bdy;
    const double cdxady = cdx * ady, adxcdy = adx * cdy;
    const double adxbdy = adx * bdy, bdxady = bdx * ady;
    const double det = adz * (bdxcdy - cdxbdy) + bdz * (cdxady - adxcdy) + cdz * (adxbdy - bdxady);
    const double perm = (fabs(bdxcdy) + fabs(cdxbdy)) * fabs(adz) +
                        (fabs(cdxady) + fabs(adxcdy)) * fabs(bdz) +
                        (fabs(adxbdy) + fabs(bdxady)) * fabs(cdz);
    if (perm >= PERM_MIN && perm <= PERM_MAX) {
        const double bound = O3D_BOUND * perm;
        if (det > bound || -det > bound) {
            return sgn(det);
        }
    }
    const double *pts[4] = {a, b, c, d};
    return exact(orient3d_exact, pts, 4, 3, isfinite(det) ? sgn(det) : 0);
}

int hem_incircle(const double a[2], const double b[2], const double c[2], const double d[2]) {
    const double adx = a[0] - d[0], bdx = b[0] - d[0], cdx = c[0] - d[0];
    const double ady = a[1] - d[1], bdy = b[1] - d[1], cdy = c[1] - d[1];
    const double bdxcdy = bdx * cdy, cdxbdy = cdx * bdy;
    const double alift = adx * adx + ady * ady;
    const double cdxady = cdx * ady, adxcdy = adx * cdy;
    const double blift = bdx * bdx + bdy * bdy;
    const double adxbdy = adx * bdy, bdxady = bdx * ady;
    const double clift = cdx * cdx + cdy * cdy;
    const double det =
        alift * (bdxcdy - cdxbdy) + blift * (cdxady - adxcdy) + clift * (adxbdy - bdxady);
    const double perm = (fabs(bdxcdy) + fabs(cdxbdy)) * alift +
                        (fabs(cdxady) + fabs(adxcdy)) * blift +
                        (fabs(adxbdy) + fabs(bdxady)) * clift;
    if (perm >= PERM_MIN && perm <= PERM_MAX) {
        const double bound = ICC_BOUND * perm;
        if (det > bound || -det > bound) {
            return sgn(det);
        }
    }
    const double *pts[4] = {a, b, c, d};
    return exact(incircle_exact, pts, 4, 2, isfinite(det) ? sgn(det) : 0);
}

int hem_insphere(const double a[3], const double b[3], const double c[3], const double d[3],
                 const double e[3]) {
    const double aex = a[0] - e[0], bex = b[0] - e[0], cex = c[0] - e[0], dex = d[0] - e[0];
    const double aey = a[1] - e[1], bey = b[1] - e[1], cey = c[1] - e[1], dey = d[1] - e[1];
    const double aez = a[2] - e[2], bez = b[2] - e[2], cez = c[2] - e[2], dez = d[2] - e[2];
    const double aexbey = aex * bey, bexaey = bex * aey, ab = aexbey - bexaey;
    const double bexcey = bex * cey, cexbey = cex * bey, bc = bexcey - cexbey;
    const double cexdey = cex * dey, dexcey = dex * cey, cd = cexdey - dexcey;
    const double dexaey = dex * aey, aexdey = aex * dey, da = dexaey - aexdey;
    const double aexcey = aex * cey, cexaey = cex * aey, ac = aexcey - cexaey;
    const double bexdey = bex * dey, dexbey = dex * bey, bd = bexdey - dexbey;
    const double abc = aez * bc - bez * ac + cez * ab;
    const double bcd = bez * cd - cez * bd + dez * bc;
    const double cda = cez * da + dez * ac + aez * cd;
    const double dab = dez * ab + aez * bd + bez * da;
    const double alift = aex * aex + aey * aey + aez * aez;
    const double blift = bex * bex + bey * bey + bez * bez;
    const double clift = cex * cex + cey * cey + cez * cez;
    const double dlift = dex * dex + dey * dey + dez * dez;
    const double det = (dlift * abc - clift * dab) + (blift * cda - alift * bcd);
    const double az = fabs(aez), bz = fabs(bez), cz = fabs(cez), dz = fabs(dez);
    const double p_ab = fabs(aexbey) + fabs(bexaey), p_bc = fabs(bexcey) + fabs(cexbey);
    const double p_cd = fabs(cexdey) + fabs(dexcey), p_da = fabs(dexaey) + fabs(aexdey);
    const double p_ac = fabs(aexcey) + fabs(cexaey), p_bd = fabs(bexdey) + fabs(dexbey);
    const double perm =
        (p_cd * bz + p_bd * cz + p_bc * dz) * alift + (p_da * cz + p_ac * dz + p_cd * az) * blift +
        (p_ab * dz + p_bd * az + p_da * bz) * clift + (p_bc * az + p_ac * bz + p_ab * cz) * dlift;
    if (perm >= PERM_MIN && perm <= PERM_MAX) {
        const double bound = ISP_BOUND * perm;
        if (det > bound || -det > bound) {
            return sgn(det);
        }
    }
    const double *pts[5] = {a, b, c, d, e};
    return exact(insphere_exact, pts, 5, 3, isfinite(det) ? sgn(det) : 0);
}

int hem_orient2d_exact(const double a[2], const double b[2], const double c[2]) {
    const double *pts[3] = {a, b, c};
    return exact(orient2d_exact, pts, 3, 2, 0);
}

int hem_orient3d_exact(const double a[3], const double b[3], const double c[3], const double d[3]) {
    const double *pts[4] = {a, b, c, d};
    return exact(orient3d_exact, pts, 4, 3, 0);
}

int hem_incircle_exact(const double a[2], const double b[2], const double c[2], const double d[2]) {
    const double *pts[4] = {a, b, c, d};
    return exact(incircle_exact, pts, 4, 2, 0);
}

int hem_insphere_exact(const double a[3], const double b[3], const double c[3], const double d[3],
                       const double e[3]) {
    const double *pts[5] = {a, b, c, d, e};
    return exact(insphere_exact, pts, 5, 3, 0);
}
