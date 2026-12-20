/*
 * Exact geometric predicates (src/cad/predicates.c). The reference is independent of the code
 * under test: every coordinate is turned into an integer times a common power of two, and the
 * determinant is computed with big integers.
 *
 *   - two-product is exact (fused multiply-add as the judge), so floating-point contraction is
 *     off where the predicates are compiled;
 *   - the classic near-collinear grid (points a few ulps from a line) where a plain
 *     floating-point determinant gets the sign wrong;
 *   - exactly degenerate inputs (collinear, coplanar, cocircular, cospherical) give 0, and
 *     moving one point by one ulp gives the right sign;
 *   - random and random near-degenerate inputs agree with the big-integer reference, for the
 *     filtered and the always-exact entry points;
 *   - scaling by 2^±300, coordinates near the overflow limit, signs under permutation, and
 *     non-finite inputs.
 */
#include "hem_test.h"

#include "cad/predicates.h"

#include <float.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

/* ------------------------------------------------------------------ big integers */

#define LIMBS 96 /* 3072 bits */

typedef struct Big {
    int neg;
    int n; /* limbs used */
    uint32_t d[LIMBS];
} Big;

static int g_overflow = 0;

static void big_trim(Big *a) {
    while (a->n > 0 && a->d[a->n - 1] == 0) {
        --a->n;
    }
    if (a->n == 0) {
        a->neg = 0;
    }
}

static int mag_cmp(const Big *a, const Big *b) {
    if (a->n != b->n) {
        return a->n < b->n ? -1 : 1;
    }
    for (int i = a->n - 1; i >= 0; --i) {
        if (a->d[i] != b->d[i]) {
            return a->d[i] < b->d[i] ? -1 : 1;
        }
    }
    return 0;
}

static Big mag_add(const Big *a, const Big *b) {
    Big r;
    memset(&r, 0, sizeof r);
    uint64_t carry = 0;
    const int n = a->n > b->n ? a->n : b->n;
    for (int i = 0; i < n || carry; ++i) {
        if (i >= LIMBS) {
            g_overflow = 1;
            break;
        }
        const uint64_t s = (uint64_t)(i < a->n ? a->d[i] : 0) + (i < b->n ? b->d[i] : 0) + carry;
        r.d[i] = (uint32_t)s;
        carry = s >> 32;
        r.n = i + 1;
    }
    big_trim(&r);
    return r;
}

/* |a| - |b| with |a| >= |b| */
static Big mag_sub(const Big *a, const Big *b) {
    Big r;
    memset(&r, 0, sizeof r);
    int64_t borrow = 0;
    for (int i = 0; i < a->n; ++i) {
        int64_t s = (int64_t)a->d[i] - (i < b->n ? b->d[i] : 0) - borrow;
        borrow = s < 0;
        if (s < 0) {
            s += (int64_t)1 << 32;
        }
        r.d[i] = (uint32_t)s;
    }
    r.n = a->n;
    big_trim(&r);
    return r;
}

static Big big_add(const Big *a, const Big *b) {
    Big r;
    if (a->neg == b->neg) {
        r = mag_add(a, b);
        r.neg = a->neg;
    } else if (mag_cmp(a, b) >= 0) {
        r = mag_sub(a, b);
        r.neg = a->neg;
    } else {
        r = mag_sub(b, a);
        r.neg = b->neg;
    }
    big_trim(&r);
    return r;
}

static Big big_sub(const Big *a, const Big *b) {
    Big nb = *b;
    nb.neg = !nb.neg;
    big_trim(&nb);
    return big_add(a, &nb);
}

static Big big_mul(const Big *a, const Big *b) {
    Big r;
    memset(&r, 0, sizeof r);
    if (a->n + b->n > LIMBS) {
        g_overflow = 1;
        return r;
    }
    for (int i = 0; i < a->n; ++i) {
        uint64_t carry = 0;
        for (int j = 0; j < b->n || carry; ++j) {
            const uint64_t cur = r.d[i + j] + carry + (j < b->n ? (uint64_t)a->d[i] * b->d[j] : 0);
            r.d[i + j] = (uint32_t)cur;
            carry = cur >> 32;
        }
    }
    r.n = a->n + b->n;
    r.neg = a->neg != b->neg;
    big_trim(&r);
    return r;
}

static int big_sign(const Big *a) {
    return a->n == 0 ? 0 : (a->neg ? -1 : 1);
}

/* v = m 2^(e - 53) with m an integer; the exponent of its lowest bit. */
static int low_exp(double v) {
    if (v == 0.0) {
        return INT32_MAX;
    }
    int e;
    (void)frexp(v, &e);
    return e - 53;
}

/* v / 2^base as a big integer (v must be a multiple of 2^base). */
static Big big_from(double v, int base) {
    Big r;
    memset(&r, 0, sizeof r);
    if (v == 0.0) {
        return r;
    }
    int e;
    const double m = frexp(fabs(v), &e); /* |v| = m 2^e, m in [0.5, 1) */
    uint64_t mant = (uint64_t)ldexp(m, 53);
    int shift = e - 53 - base;
    while (mant && (mant & 1u) == 0 && shift < 0) {
        mant >>= 1;
        ++shift;
    }
    if (shift < 0) {
        g_overflow = 1; /* not a multiple: cannot happen with base = min low_exp */
        return r;
    }
    r.d[0] = (uint32_t)mant;
    r.d[1] = (uint32_t)(mant >> 32);
    r.n = 2;
    big_trim(&r);
    for (int s = 0; s < shift; ++s) { /* multiply by 2 */
        Big t = r;
        r = mag_add(&r, &t);
    }
    r.neg = v < 0.0;
    big_trim(&r);
    return r;
}

static int base_of(const double *v, int n) {
    int b = INT32_MAX;
    for (int i = 0; i < n; ++i) {
        const int e = low_exp(v[i]);
        b = e < b ? e : b;
    }
    return b == INT32_MAX ? 0 : b;
}

/* det2 of big integers */
static Big bdet2(const Big *a, const Big *b, const Big *c, const Big *d) {
    Big ad = big_mul(a, d), bc = big_mul(b, c);
    return big_sub(&ad, &bc);
}

static int ref_orient2d(const double a[2], const double b[2], const double c[2]) {
    const double v[6] = {a[0], a[1], b[0], b[1], c[0], c[1]};
    const int base = base_of(v, 6);
    Big B[6];
    for (int i = 0; i < 6; ++i) {
        B[i] = big_from(v[i], base);
    }
    Big adx = big_sub(&B[0], &B[4]), ady = big_sub(&B[1], &B[5]);
    Big bdx = big_sub(&B[2], &B[4]), bdy = big_sub(&B[3], &B[5]);
    Big d = bdet2(&adx, &ady, &bdx, &bdy);
    return big_sign(&d);
}

/* det of the 3x3 matrix rows r0, r1, r2 */
static Big bdet3(const Big r[3][3]) {
    Big m0 = bdet2(&r[1][1], &r[1][2], &r[2][1], &r[2][2]);
    Big m1 = bdet2(&r[1][0], &r[1][2], &r[2][0], &r[2][2]);
    Big m2 = bdet2(&r[1][0], &r[1][1], &r[2][0], &r[2][1]);
    Big t0 = big_mul(&r[0][0], &m0), t1 = big_mul(&r[0][1], &m1), t2 = big_mul(&r[0][2], &m2);
    Big s = big_sub(&t0, &t1);
    return big_add(&s, &t2);
}

static int ref_orient3d(const double a[3], const double b[3], const double c[3],
                        const double d[3]) {
    const double v[12] = {a[0], a[1], a[2], b[0], b[1], b[2], c[0], c[1], c[2], d[0], d[1], d[2]};
    const int base = base_of(v, 12);
    Big r[3][3];
    for (int i = 0; i < 3; ++i) {
        for (int k = 0; k < 3; ++k) {
            Big p = big_from(v[3 * i + k], base), q = big_from(v[9 + k], base);
            r[i][k] = big_sub(&p, &q);
        }
    }
    Big det = bdet3(r);
    return big_sign(&det);
}

static int ref_incircle(const double a[2], const double b[2], const double c[2],
                        const double d[2]) {
    const double v[8] = {a[0], a[1], b[0], b[1], c[0], c[1], d[0], d[1]};
    const int base = base_of(v, 8);
    Big r[3][3];
    for (int i = 0; i < 3; ++i) {
        Big x0 = big_from(v[2 * i], base), x1 = big_from(v[6], base);
        Big y0 = big_from(v[2 * i + 1], base), y1 = big_from(v[7], base);
        r[i][0] = big_sub(&x0, &x1);
        r[i][1] = big_sub(&y0, &y1);
        Big xx = big_mul(&r[i][0], &r[i][0]), yy = big_mul(&r[i][1], &r[i][1]);
        r[i][2] = big_add(&xx, &yy);
    }
    Big det = bdet3(r);
    return big_sign(&det);
}

static int ref_insphere(const double a[3], const double b[3], const double c[3], const double d[3],
                        const double e[3]) {
    const double *p[5] = {a, b, c, d, e};
    double v[15];
    for (int i = 0; i < 5; ++i) {
        for (int k = 0; k < 3; ++k) {
            v[3 * i + k] = p[i][k];
        }
    }
    const int base = base_of(v, 15);
    Big m[4][4];
    for (int i = 0; i < 4; ++i) {
        Big l;
        memset(&l, 0, sizeof l);
        for (int k = 0; k < 3; ++k) {
            Big x = big_from(v[3 * i + k], base), o = big_from(v[12 + k], base);
            m[i][k] = big_sub(&x, &o);
            Big sq = big_mul(&m[i][k], &m[i][k]);
            l = big_add(&l, &sq);
        }
        m[i][3] = l;
    }
    /* 4x4 determinant by cofactors along the last column */
    Big det;
    memset(&det, 0, sizeof det);
    for (int i = 0; i < 4; ++i) {
        Big minor[3][3];
        int rr = 0;
        for (int j = 0; j < 4; ++j) {
            if (j == i) {
                continue;
            }
            for (int k = 0; k < 3; ++k) {
                minor[rr][k] = m[j][k];
            }
            ++rr;
        }
        Big md = bdet3(minor);
        Big t = big_mul(&m[i][3], &md);
        /* cofactor sign of (i, 3): (-1)^(i + 3) */
        det = ((i + 3) % 2 == 0) ? big_add(&det, &t) : big_sub(&det, &t);
    }
    /* det[a-e, |a-e|^2; ...] has the sign convention of hem_insphere (checked against the
     * geometric cases of test_degenerate) */
    return big_sign(&det);
}

/* ------------------------------------------------------------------ random numbers */

static uint64_t g_rng = 0x9e3779b97f4a7c15ull;

static uint64_t next_u64(void) {
    uint64_t z = (g_rng += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}

static double uniform(void) { /* [0, 1) */
    return (double)(next_u64() >> 11) * (1.0 / 9007199254740992.0);
}

static int small_int(int range) { /* [-range, range] */
    return (int)(next_u64() % (uint64_t)(2 * range + 1)) - range;
}

/* x moved by k ulps */
static double ulps(double x, int k) {
    while (k > 0) {
        x = nextafter(x, DBL_MAX);
        --k;
    }
    while (k < 0) {
        x = nextafter(x, -DBL_MAX);
        ++k;
    }
    return x;
}

/* ------------------------------------------------------------------ tests */

static void test_two_product(void) {
    int bad = 0;
    for (int i = 0; i < 100000; ++i) {
        const double a = ldexp(uniform() - 0.5, small_int(60));
        const double b = ldexp(uniform() - 0.5, small_int(60));
        double x, y;
        hem_pred_two_product(a, b, &x, &y);
        if (x != a * b || y != fma(a, b, -x)) {
            ++bad;
        }
    }
    CHECK(bad == 0);
}

/* Points a few ulps from the line y = x through (12, 12) and (24, 24): the sign is that of
 * ay - ax exactly. */
static void test_near_collinear_grid(void) {
    const double b[2] = {12.0, 12.0}, c[2] = {24.0, 24.0};
    int wrong = 0, naive_wrong = 0;
    for (int i = 0; i < 256; ++i) {
        for (int j = 0; j < 256; ++j) {
            const double a[2] = {ulps(0.5, i), ulps(0.5, j)};
            const int want = (a[1] > a[0]) - (a[1] < a[0]);
            if (hem_orient2d(a, b, c) != want || hem_orient2d_exact(a, b, c) != want) {
                ++wrong;
            }
            const double naive = (a[0] - c[0]) * (b[1] - c[1]) - (a[1] - c[1]) * (b[0] - c[0]);
            naive_wrong += ((naive > 0) - (naive < 0)) != want;
        }
    }
    CHECK(wrong == 0);
    CHECK(naive_wrong > 0); /* the case is hard: plain floating point fails it */
    printf("  near-collinear grid: plain determinant wrong in %d of 65536\n", naive_wrong);
}

static void test_degenerate(void) {
    /* collinear, including repeated points and points far apart */
    const double p0[2] = {0.1, 0.2}, p1[2] = {0.3, 0.6};
    const double rep[2] = {0.1, 0.2};
    CHECK(hem_orient2d(p0, p0, p1) == 0);
    CHECK(hem_orient2d(p0, rep, rep) == 0);
    const double q0[2] = {-3.0, -7.0}, q1[2] = {1.0, 1.0}, q2[2] = {1e9 + 1.0, 2e9 + 1.0};
    CHECK(hem_orient2d(q0, q1, q2) == 0);
    /* coplanar: four points on the plane x + 2y + 3z = 6 */
    const double a[3] = {6, 0, 0}, b[3] = {0, 3, 0}, c[3] = {0, 0, 2}, d[3] = {2, 2, 0};
    CHECK(hem_orient3d(a, b, c, d) == 0);
    const double d2[3] = {2, 2, 1e-30}; /* a tiny step off the plane */
    CHECK(hem_orient3d(a, b, c, d2) == ref_orient3d(a, b, c, d2));
    CHECK(hem_orient3d(a, b, c, d2) != 0);
    /* cocircular: integer points on x^2 + y^2 = 25 */
    const double ca[2] = {5, 0}, cb[2] = {3, 4}, cc[2] = {-4, 3}, cd[2] = {0, -5};
    CHECK(hem_orient2d(ca, cb, cc) == 1);
    CHECK(hem_incircle(ca, cb, cc, cd) == 0);
    const double out[2] = {0, ulps(-5.0, -1)}, in[2] = {0, ulps(-5.0, 1)};
    CHECK(hem_incircle(ca, cb, cc, out) == -1);
    CHECK(hem_incircle(ca, cb, cc, in) == 1);
    CHECK(hem_incircle(cb, ca, cc, in) == -1); /* clockwise: reversed */
    /* cospherical: integer points on x^2 + y^2 + z^2 = 25 */
    const double sa[3] = {5, 0, 0}, sb[3] = {0, 5, 0}, sc[3] = {0, 0, 5}, sd[3] = {3, 4, 0};
    const double se[3] = {0, -3, -4};
    const int o = hem_orient3d(sa, sb, sc, sd);
    CHECK(o != 0);
    CHECK(hem_insphere(sa, sb, sc, sd, se) == 0);
    const double sin_[3] = {0, -3, ulps(-4.0, 1)}, sout[3] = {0, -3, ulps(-4.0, -1)};
    CHECK(hem_insphere(sa, sb, sc, sd, sin_) == o);
    CHECK(hem_insphere(sa, sb, sc, sd, sout) == -o);
    CHECK(hem_insphere(sa, sb, sc, sd, sin_) == ref_insphere(sa, sb, sc, sd, sin_));
    const double centre[3] = {0, 0, 0}, far[3] = {100, 100, 100};
    CHECK(hem_insphere(sa, sb, sc, sd, centre) == o);
    CHECK(hem_insphere(sa, sb, sc, sd, far) == -o);
}

/* Random inputs on small integer grids (many exact degeneracies) and random near-degenerate
 * inputs, against the big-integer reference. */
static void test_random(void) {
    int bad2 = 0, bad3 = 0, badc = 0, bads = 0, zeros = 0;
    for (int it = 0; it < 20000; ++it) {
        double p[5][3];
        const int grid = it % 2 == 0;
        for (int i = 0; i < 5; ++i) {
            for (int k = 0; k < 3; ++k) {
                p[i][k] = grid ? (double)small_int(3) * 0.25 : ldexp(uniform() - 0.5, 3);
            }
        }
        if (!grid) {
            /* make c nearly collinear with a and b, d nearly on their circle or plane */
            const double t = uniform();
            for (int k = 0; k < 3; ++k) {
                p[2][k] = ulps(p[0][k] + t * (p[1][k] - p[0][k]), small_int(4));
            }
        }
        const int r2 = ref_orient2d(p[0], p[1], p[2]);
        zeros += r2 == 0;
        bad2 += hem_orient2d(p[0], p[1], p[2]) != r2;
        bad2 += hem_orient2d_exact(p[0], p[1], p[2]) != r2;
        const int r3 = ref_orient3d(p[0], p[1], p[2], p[3]);
        bad3 += hem_orient3d(p[0], p[1], p[2], p[3]) != r3;
        bad3 += hem_orient3d_exact(p[0], p[1], p[2], p[3]) != r3;
        const int rc = ref_incircle(p[0], p[1], p[2], p[3]);
        badc += hem_incircle(p[0], p[1], p[2], p[3]) != rc;
        badc += hem_incircle_exact(p[0], p[1], p[2], p[3]) != rc;
        const int rs = ref_insphere(p[0], p[1], p[2], p[3], p[4]);
        bads += hem_insphere(p[0], p[1], p[2], p[3], p[4]) != rs;
        bads += hem_insphere_exact(p[0], p[1], p[2], p[3], p[4]) != rs;
    }
    CHECK(g_overflow == 0);
    CHECK(bad2 == 0);
    CHECK(bad3 == 0);
    CHECK(badc == 0);
    CHECK(bads == 0);
    CHECK(zeros > 1000); /* the grid cases really are degenerate often */
    printf("  random: %d exactly collinear of 20000\n", zeros);
}

/* Points on a circle and sphere of rational radius, nudged by a few ulps. */
static void test_near_cocircular(void) {
    int bad = 0;
    for (int it = 0; it < 4000; ++it) {
        double c2[4][2], s3[5][3];
        for (int i = 0; i < 4; ++i) {
            const double t = 6.283185307179586 * uniform();
            c2[i][0] = ulps(cos(t), small_int(2));
            c2[i][1] = ulps(sin(t), small_int(2));
        }
        bad += hem_incircle(c2[0], c2[1], c2[2], c2[3]) != ref_incircle(c2[0], c2[1], c2[2], c2[3]);
        for (int i = 0; i < 5; ++i) {
            const double t = 6.283185307179586 * uniform(), u = 2.0 * uniform() - 1.0;
            const double r = sqrt(1.0 - u * u);
            s3[i][0] = ulps(r * cos(t), small_int(2));
            s3[i][1] = ulps(r * sin(t), small_int(2));
            s3[i][2] = ulps(u, small_int(2));
        }
        bad += hem_insphere(s3[0], s3[1], s3[2], s3[3], s3[4]) !=
               ref_insphere(s3[0], s3[1], s3[2], s3[3], s3[4]);
    }
    CHECK(g_overflow == 0);
    CHECK(bad == 0);
}

static void test_scale_and_range(void) {
    int bad = 0;
    for (int it = 0; it < 2000; ++it) {
        double p[5][3], big[5][3], tiny[5][3];
        const double t = uniform();
        for (int i = 0; i < 5; ++i) {
            for (int k = 0; k < 3; ++k) {
                p[i][k] = uniform() - 0.5;
            }
        }
        for (int k = 0; k < 3; ++k) {
            p[2][k] = ulps(p[0][k] + t * (p[1][k] - p[0][k]), small_int(1));
        }
        for (int i = 0; i < 5; ++i) {
            for (int k = 0; k < 3; ++k) {
                big[i][k] = ldexp(p[i][k], 300);
                tiny[i][k] = ldexp(p[i][k], -300);
            }
        }
        const int o2 = hem_orient2d(p[0], p[1], p[2]);
        bad += hem_orient2d(big[0], big[1], big[2]) != o2;
        bad += hem_orient2d(tiny[0], tiny[1], tiny[2]) != o2;
        const int o3 = hem_orient3d(p[0], p[1], p[2], p[3]);
        bad += hem_orient3d(big[0], big[1], big[2], big[3]) != o3;
        bad += hem_orient3d(tiny[0], tiny[1], tiny[2], tiny[3]) != o3;
        const int ic = hem_incircle(p[0], p[1], p[2], p[3]);
        bad += hem_incircle(big[0], big[1], big[2], big[3]) != ic;
        bad += hem_incircle(tiny[0], tiny[1], tiny[2], tiny[3]) != ic;
        const int is = hem_insphere(p[0], p[1], p[2], p[3], p[4]);
        bad += hem_insphere(big[0], big[1], big[2], big[3], big[4]) != is;
        bad += hem_insphere(tiny[0], tiny[1], tiny[2], tiny[3], tiny[4]) != is;
    }
    CHECK(bad == 0);
    /* near the overflow limit: the filter overflows, the exact stage does not */
    const double a[2] = {1e308, 1e308}, b[2] = {-1e308, -1e308}, c[2] = {0, 0};
    const double c1[2] = {0, 1e250};
    CHECK(hem_orient2d(a, b, c) == 0);
    CHECK(hem_orient2d(a, b, c1) == -1);
    /* subnormal coordinates */
    const double s0[2] = {0, 0}, s1[2] = {4.9e-324, 0}, s2[2] = {0, 4.9e-324};
    CHECK(hem_orient2d(s0, s1, s2) == 1);
    CHECK(hem_orient2d(s0, s1, s1) == 0);
}

static void test_symmetry_and_bad_input(void) {
    int bad = 0;
    for (int it = 0; it < 5000; ++it) {
        double a[2], b[2], c[2], d[2];
        const double t = uniform();
        for (int k = 0; k < 2; ++k) {
            a[k] = uniform();
            b[k] = uniform();
            c[k] = ulps(a[k] + t * (b[k] - a[k]), small_int(2));
            d[k] = uniform();
        }
        const int o = hem_orient2d(a, b, c);
        bad += hem_orient2d(b, c, a) != o;  /* cyclic */
        bad += hem_orient2d(b, a, c) != -o; /* swap */
        bad += hem_incircle(b, a, c, d) != -hem_incircle(a, b, c, d);
    }
    CHECK(bad == 0);
    const double n[2] = {NAN, 0}, inf[2] = {INFINITY, 1}, z[2] = {0, 0}, one[2] = {1, 0};
    CHECK(hem_orient2d(n, z, one) == 0);
    CHECK(hem_orient2d(inf, z, one) == 0);
    CHECK(hem_incircle(n, z, one, z) == 0);
    const double n3[3] = {NAN, 0, 0}, z3[3] = {0, 0, 0}, x3[3] = {1, 0, 0}, y3[3] = {0, 1, 0};
    CHECK(hem_orient3d(n3, z3, x3, y3) == 0);
    CHECK(hem_insphere(n3, z3, x3, y3, z3) == 0);
}

int main(void) {
    RUN_TEST(test_two_product);
    RUN_TEST(test_near_collinear_grid);
    RUN_TEST(test_degenerate);
    RUN_TEST(test_random);
    RUN_TEST(test_near_cocircular);
    RUN_TEST(test_scale_and_range);
    RUN_TEST(test_symmetry_and_bad_input);
    return TEST_EXIT();
}
