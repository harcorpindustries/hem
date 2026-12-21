/*
 * NURBS curves (nurbs.h). Algorithms follow Piegl and Tiller, The NURBS Book, 2nd edition
 * (A2.1 span, A2.2 basis, A2.3 basis derivatives, A4.2 rational derivatives, A5.1 knot
 * insertion, A5.8 knot removal, A7.1 circular arcs); degree elevation decomposes the curve into
 * Bezier pieces, elevates each, and removes the knots the decomposition added. Every operation
 * works on homogeneous points (w P, w), so rational curves are handled exactly as polynomial
 * ones.
 */
#include "cad/nurbs.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXP HEM_NURBS_MAX_DEGREE
#define HD   4 /* homogeneous dimension at most */

static int nerr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

/* ------------------------------------------------------------------ storage */

int hem_nurbs_alloc(HemNurbs *c, int dim, int degree, int n) {
    memset(c, 0, sizeof *c);
    if ((dim != 2 && dim != 3) || degree < 1 || degree > MAXP || n < degree + 1 ||
        n > HEM_NURBS_MAX_POINTS) {
        return -1;
    }
    c->dim = dim;
    c->degree = degree;
    c->n = n;
    c->ctrl = (double *)calloc((size_t)n * (size_t)dim, sizeof(double));
    c->w = (double *)malloc((size_t)n * sizeof(double));
    c->knots = (double *)calloc((size_t)(n + degree + 1), sizeof(double));
    if (!c->ctrl || !c->w || !c->knots) {
        hem_nurbs_free(c);
        return -1;
    }
    for (int i = 0; i < n; ++i) {
        c->w[i] = 1.0;
    }
    return 0;
}

void hem_nurbs_free(HemNurbs *c) {
    free(c->ctrl);
    free(c->w);
    free(c->knots);
    memset(c, 0, sizeof *c);
}

int hem_nurbs_copy(HemNurbs *dst, const HemNurbs *src) {
    if (hem_nurbs_alloc(dst, src->dim, src->degree, src->n) != 0) {
        return -1;
    }
    memcpy(dst->ctrl, src->ctrl, (size_t)src->n * (size_t)src->dim * sizeof(double));
    memcpy(dst->w, src->w, (size_t)src->n * sizeof(double));
    memcpy(dst->knots, src->knots, (size_t)(src->n + src->degree + 1) * sizeof(double));
    return 0;
}

void hem_nurbs_uniform_knots(HemNurbs *c) {
    const int p = c->degree, n = c->n, m = n + p + 1;
    const int inner = n - p - 1;
    for (int i = 0; i < m; ++i) {
        if (i <= p) {
            c->knots[i] = 0.0;
        } else if (i >= n) {
            c->knots[i] = 1.0;
        } else {
            c->knots[i] = (double)(i - p) / (double)(inner + 1);
        }
    }
}

int hem_nurbs_check(const HemNurbs *c, char *err, size_t n) {
    if (!c || (c->dim != 2 && c->dim != 3)) {
        return nerr(err, n, "a curve is 2D or 3D");
    }
    const int p = c->degree;
    if (p < 1 || p > MAXP) {
        return nerr(err, n, "degree %d is outside 1 to %d", p, MAXP);
    }
    if (c->n < p + 1 || c->n > HEM_NURBS_MAX_POINTS) {
        return nerr(err, n, "degree %d needs %d to %d control points, not %d", p, p + 1,
                    HEM_NURBS_MAX_POINTS, c->n);
    }
    for (int i = 0; i < c->n; ++i) {
        for (int k = 0; k < c->dim; ++k) {
            if (!isfinite(c->ctrl[i * c->dim + k])) {
                return nerr(err, n, "control point %d is not finite", i);
            }
        }
        if (!isfinite(c->w[i]) || c->w[i] <= 0.0) {
            return nerr(err, n, "weight %d must be a positive number", i);
        }
    }
    const int m = c->n + p + 1;
    for (int i = 0; i < m; ++i) {
        if (!isfinite(c->knots[i])) {
            return nerr(err, n, "knot %d is not finite", i);
        }
        if (i > 0 && c->knots[i] < c->knots[i - 1]) {
            return nerr(err, n, "knots must not decrease (knot %d)", i);
        }
    }
    for (int i = 1; i <= p; ++i) {
        if (c->knots[i] != c->knots[0] || c->knots[m - 1 - i] != c->knots[m - 1]) {
            return nerr(err, n,
                        "the knot vector must be clamped: its first and last %d knots "
                        "equal",
                        p + 1);
        }
    }
    if (!(c->knots[c->n] > c->knots[p])) {
        return nerr(err, n, "the parameter domain is empty");
    }
    for (int i = p + 1; i < c->n;) {
        int s = 1;
        while (i + s < c->n && c->knots[i + s] == c->knots[i]) {
            ++s;
        }
        if (s > p) {
            return nerr(err, n, "knot %g repeats %d times inside the domain (at most %d)",
                        c->knots[i], s, p);
        }
        i += s;
    }
    return 0;
}

void hem_nurbs_domain(const HemNurbs *c, double *u0, double *u1) {
    *u0 = c->knots[c->degree];
    *u1 = c->knots[c->n];
}

/* ------------------------------------------------------------------ basis functions */

int hem_nurbs_span(const HemNurbs *c, double u) {
    const int p = c->degree, n = c->n;
    const double *U = c->knots;
    if (u >= U[n]) {
        int i = n - 1;
        while (i > p && U[i] == U[i + 1]) {
            --i;
        }
        return i;
    }
    if (u <= U[p]) {
        int i = p;
        while (i < n - 1 && U[i + 1] == U[i]) {
            ++i;
        }
        return i;
    }
    int lo = p, hi = n;
    int mid = (lo + hi) / 2;
    while (u < U[mid] || u >= U[mid + 1]) {
        if (u < U[mid]) {
            hi = mid;
        } else {
            lo = mid;
        }
        mid = (lo + hi) / 2;
    }
    return mid;
}

void hem_nurbs_basis(const double *U, int i, double u, int p, double *N) {
    double left[MAXP + 1], right[MAXP + 1];
    N[0] = 1.0;
    for (int j = 1; j <= p; ++j) {
        left[j] = u - U[i + 1 - j];
        right[j] = U[i + j] - u;
        double saved = 0.0;
        for (int r = 0; r < j; ++r) {
            const double temp = N[r] / (right[r + 1] + left[j - r]);
            N[r] = saved + right[r + 1] * temp;
            saved = left[j - r] * temp;
        }
        N[j] = saved;
    }
}

/* A2.3: ders[k][j] is the k-th derivative of N_{i-p+j,p} at u, k <= nd. */
static void ders_basis(const double *U, int i, double u, int p, int nd, double ders[4][MAXP + 1]) {
    double ndu[MAXP + 1][MAXP + 1], a[2][MAXP + 1], left[MAXP + 1], right[MAXP + 1];
    ndu[0][0] = 1.0;
    for (int j = 1; j <= p; ++j) {
        left[j] = u - U[i + 1 - j];
        right[j] = U[i + j] - u;
        double saved = 0.0;
        for (int r = 0; r < j; ++r) {
            ndu[j][r] = right[r + 1] + left[j - r];
            const double temp = ndu[r][j - 1] / ndu[j][r];
            ndu[r][j] = saved + right[r + 1] * temp;
            saved = left[j - r] * temp;
        }
        ndu[j][j] = saved;
    }
    for (int j = 0; j <= p; ++j) {
        ders[0][j] = ndu[j][p];
    }
    for (int r = 0; r <= p; ++r) {
        int s1 = 0, s2 = 1;
        a[0][0] = 1.0;
        for (int k = 1; k <= nd; ++k) {
            double d = 0.0;
            const int rk = r - k, pk = p - k;
            if (r >= k) {
                a[s2][0] = a[s1][0] / ndu[pk + 1][rk];
                d = a[s2][0] * ndu[rk][pk];
            }
            const int j1 = rk >= -1 ? 1 : -rk;
            const int j2 = (r - 1 <= pk) ? k - 1 : p - r;
            for (int j = j1; j <= j2; ++j) {
                a[s2][j] = (a[s1][j] - a[s1][j - 1]) / ndu[pk + 1][rk + j];
                d += a[s2][j] * ndu[rk + j][pk];
            }
            if (r <= pk) {
                a[s2][k] = -a[s1][k - 1] / ndu[pk + 1][r];
                d += a[s2][k] * ndu[r][pk];
            }
            ders[k][r] = d;
            const int t = s1;
            s1 = s2;
            s2 = t;
        }
    }
    double f = (double)p;
    for (int k = 1; k <= nd; ++k) {
        for (int j = 0; j <= p; ++j) {
            ders[k][j] *= f;
        }
        f *= (double)(p - k);
    }
}

<<<<<<< origin/feat/cad-solver
void hem_nurbs_basis_ders(const double *U, int span, double u, int p, int nd, double *out) {
    double ders[4][MAXP + 1];
    memset(ders, 0, sizeof ders);
    if (nd > 3) {
        nd = 3;
    }
    ders_basis(U, span, u, p, nd < p ? nd : p, ders);
    for (int k = 0; k <= nd; ++k) {
        for (int j = 0; j <= p; ++j) {
            out[k * (p + 1) + j] = ders[k][j];
        }
    }
}

=======
>>>>>>> origin/main
/* ------------------------------------------------------------------ evaluation */

void hem_nurbs_eval(const HemNurbs *c, double u, int nd, double *out) {
    const int p = c->degree, dim = c->dim;
    if (nd > 3) {
        nd = 3;
    }
    double u0, u1;
    hem_nurbs_domain(c, &u0, &u1);
    u = u < u0 ? u0 : (u > u1 ? u1 : u);
    const int span = hem_nurbs_span(c, u);
    double ders[4][MAXP + 1];
    memset(ders, 0, sizeof ders);
    ders_basis(c->knots, span, u, p, nd < p ? nd : p, ders);
    /* homogeneous derivatives: A[k] = sum ders w P, W[k] = sum ders w */
    double A[4][3] = {{0}}, W[4] = {0};
    for (int k = 0; k <= nd; ++k) {
        for (int j = 0; j <= p; ++j) {
            const int idx = span - p + j;
            const double nw = ders[k][j] * c->w[idx];
            W[k] += nw;
            for (int d = 0; d < dim; ++d) {
                A[k][d] += nw * c->ctrl[idx * dim + d];
            }
        }
    }
    /* A4.2: C^(k) = (A^(k) - sum_{i=1..k} binom(k, i) W^(i) C^(k-i)) / W */
    static const double binom[4][4] = {{1, 0, 0, 0}, {1, 1, 0, 0}, {1, 2, 1, 0}, {1, 3, 3, 1}};
    double C[4][3];
    for (int k = 0; k <= nd; ++k) {
        for (int d = 0; d < dim; ++d) {
            double v = A[k][d];
            for (int i = 1; i <= k; ++i) {
                v -= binom[k][i] * W[i] * C[k - i][d];
            }
            C[k][d] = v / W[0];
            out[k * dim + d] = C[k][d];
        }
    }
}

/* ------------------------------------------------------------------ homogeneous helpers */

static void to_h(const HemNurbs *c, int i, double *h) {
    for (int d = 0; d < c->dim; ++d) {
        h[d] = c->ctrl[i * c->dim + d] * c->w[i];
    }
    h[c->dim] = c->w[i];
}

static void from_h(HemNurbs *c, int i, const double *h) {
    const double w = h[c->dim];
    for (int d = 0; d < c->dim; ++d) {
        c->ctrl[i * c->dim + d] = h[d] / w;
    }
    c->w[i] = w;
}

/* Multiplicity of u in the knot vector, and the index of its last copy (-1 when absent). */
static int multiplicity(const HemNurbs *c, double u, int *last) {
    const int m = c->n + c->degree + 1;
    int s = 0;
    *last = -1;
    for (int i = 0; i < m; ++i) {
        if (c->knots[i] == u) {
            ++s;
            *last = i;
        }
    }
    return s;
}

/* ------------------------------------------------------------------ knot insertion (A5.1) */

int hem_nurbs_insert_knot(HemNurbs *c, double u, int r) {
    const int p = c->degree, np = c->n - 1, hd = c->dim + 1;
    double u0, u1;
    hem_nurbs_domain(c, &u0, &u1);
    if (r <= 0) {
        return 0;
    }
    if (!(u > u0 && u < u1)) {
        return -1;
    }
    int last;
    const int s = multiplicity(c, u, &last);
    if (s + r > p) {
        return -1;
    }
    const int k = hem_nurbs_span(c, u);
    const int mp = np + p + 1, nq = np + r;
    double *UQ = (double *)malloc((size_t)(mp + r + 1) * sizeof(double));
    double *Qw = (double *)malloc((size_t)(nq + 1) * (size_t)hd * sizeof(double));
    double Rw[MAXP + 1][HD];
    if (!UQ || !Qw) {
        free(UQ);
        free(Qw);
        return -1;
    }
    for (int i = 0; i <= k; ++i) {
        UQ[i] = c->knots[i];
    }
    for (int i = 1; i <= r; ++i) {
        UQ[k + i] = u;
    }
    for (int i = k + 1; i <= mp; ++i) {
        UQ[i + r] = c->knots[i];
    }
    for (int i = 0; i <= k - p; ++i) {
        to_h(c, i, &Qw[i * hd]);
    }
    for (int i = k - s; i <= np; ++i) {
        to_h(c, i, &Qw[(i + r) * hd]);
    }
    for (int i = 0; i <= p - s; ++i) {
        to_h(c, k - p + i, Rw[i]);
    }
    int L = 0;
    for (int j = 1; j <= r; ++j) {
        L = k - p + j;
        for (int i = 0; i <= p - j - s; ++i) {
            const double alpha = (u - c->knots[L + i]) / (c->knots[i + k + 1] - c->knots[L + i]);
            for (int d = 0; d < hd; ++d) {
                Rw[i][d] = alpha * Rw[i + 1][d] + (1.0 - alpha) * Rw[i][d];
            }
        }
        memcpy(&Qw[L * hd], Rw[0], (size_t)hd * sizeof(double));
        memcpy(&Qw[(k + r - j - s) * hd], Rw[p - j - s], (size_t)hd * sizeof(double));
    }
    for (int i = L + 1; i < k - s; ++i) {
        memcpy(&Qw[i * hd], Rw[i - L], (size_t)hd * sizeof(double));
    }
    HemNurbs q;
    if (hem_nurbs_alloc(&q, c->dim, p, nq + 1) != 0) {
        free(UQ);
        free(Qw);
        return -1;
    }
    memcpy(q.knots, UQ, (size_t)(mp + r + 1) * sizeof(double));
    for (int i = 0; i <= nq; ++i) {
        from_h(&q, i, &Qw[i * hd]);
    }
    free(UQ);
    free(Qw);
    hem_nurbs_free(c);
    *c = q;
    return 0;
}

/* ------------------------------------------------------------------ knot removal (A5.8) */

static double hdist(const double *a, const double *b, int hd) {
    double s = 0.0;
    for (int d = 0; d < hd; ++d) {
        s += (a[d] - b[d]) * (a[d] - b[d]);
    }
    return sqrt(s);
}

int hem_nurbs_remove_knot(HemNurbs *c, double u, int num, double tol) {
    const int p = c->degree, n = c->n - 1, hd = c->dim + 1;
    const int m = n + p + 1, ord = p + 1;
    int r;
    const int s = multiplicity(c, u, &r);
    double u0, u1;
    hem_nurbs_domain(c, &u0, &u1);
    if (s == 0 || num <= 0 || !(u > u0 && u < u1)) {
        return 0;
    }
    if (num > s) {
        num = s;
    }
    /* tolerance in homogeneous space (the book's eq. 5.30) */
    double wmin = c->w[0], pmax = 0.0;
    for (int i = 0; i <= n; ++i) {
        wmin = fmin(wmin, c->w[i]);
        double l = 0.0;
        for (int d = 0; d < c->dim; ++d) {
            l += c->ctrl[i * c->dim + d] * c->ctrl[i * c->dim + d];
        }
        pmax = fmax(pmax, sqrt(l));
    }
    const double TOL = tol * wmin / (1.0 + pmax);
    double *Pw = (double *)malloc((size_t)(n + 1) * (size_t)hd * sizeof(double));
    double *temp = (double *)malloc((size_t)(2 * p + 1) * (size_t)hd * sizeof(double));
    if (!Pw || !temp) {
        free(Pw);
        free(temp);
        return 0;
    }
    for (int i = 0; i <= n; ++i) {
        to_h(c, i, &Pw[i * hd]);
    }
    const int fout = (2 * r - s - p) / 2;
    int last = r - s, first = r - p;
    int t;
    for (t = 0; t < num; ++t) {
        const int off = first - 1;
        memcpy(&temp[0], &Pw[off * hd], (size_t)hd * sizeof(double));
        memcpy(&temp[(last + 1 - off) * hd], &Pw[(last + 1) * hd], (size_t)hd * sizeof(double));
        int i = first, j = last, ii = 1, jj = last - off;
        int remflag = 0;
        while (j - i > t) {
            const double alfi = (u - c->knots[i]) / (c->knots[i + ord + t] - c->knots[i]);
            const double alfj = (u - c->knots[j - t]) / (c->knots[j + ord] - c->knots[j - t]);
            for (int d = 0; d < hd; ++d) {
                temp[ii * hd + d] =
                    (Pw[i * hd + d] - (1.0 - alfi) * temp[(ii - 1) * hd + d]) / alfi;
                temp[jj * hd + d] =
                    (Pw[j * hd + d] - alfj * temp[(jj + 1) * hd + d]) / (1.0 - alfj);
            }
            ++i;
            ++ii;
            --j;
            --jj;
        }
        if (j - i < t) {
            if (hdist(&temp[(ii - 1) * hd], &temp[(jj + 1) * hd], hd) <= TOL) {
                remflag = 1;
            }
        } else {
            const double alfi = (u - c->knots[i]) / (c->knots[i + ord + t] - c->knots[i]);
            double mix[HD];
            for (int d = 0; d < hd; ++d) {
                mix[d] =
                    alfi * temp[(ii + t + 1) * hd + d] + (1.0 - alfi) * temp[(ii - 1) * hd + d];
            }
            if (hdist(&Pw[i * hd], mix, hd) <= TOL) {
                remflag = 1;
            }
        }
        if (!remflag) {
            break;
        }
        i = first;
        j = last;
        while (j - i > t) {
            memcpy(&Pw[i * hd], &temp[(i - off) * hd], (size_t)hd * sizeof(double));
            memcpy(&Pw[j * hd], &temp[(j - off) * hd], (size_t)hd * sizeof(double));
            ++i;
            --j;
        }
        --first;
        ++last;
    }
    if (t == 0) {
        free(Pw);
        free(temp);
        return 0;
    }
    for (int k = r + 1; k <= m; ++k) {
        c->knots[k - t] = c->knots[k];
    }
    int j = fout, i = j;
    for (int k = 1; k < t; ++k) {
        if (k % 2 == 1) {
            ++i;
        } else {
            --j;
        }
    }
    for (int k = i + 1; k <= n; ++k) {
        memcpy(&Pw[j * hd], &Pw[k * hd], (size_t)hd * sizeof(double));
        ++j;
    }
    c->n -= t;
    for (int k = 0; k < c->n; ++k) {
        from_h(c, k, &Pw[k * hd]);
    }
    free(Pw);
    free(temp);
    return t;
}

/* ------------------------------------------------------------------ split, reverse */

int hem_nurbs_split(const HemNurbs *c, double u, HemNurbs *left, HemNurbs *right) {
    memset(left, 0, sizeof *left);
    memset(right, 0, sizeof *right);
    double u0, u1;
    hem_nurbs_domain(c, &u0, &u1);
    if (!(u > u0 && u < u1)) {
        return -1;
    }
    const int p = c->degree;
    HemNurbs t;
    if (hem_nurbs_copy(&t, c) != 0) {
        return -1;
    }
    int last;
    const int s = multiplicity(&t, u, &last);
    if (s < p && hem_nurbs_insert_knot(&t, u, p - s) != 0) {
        hem_nurbs_free(&t);
        return -1;
    }
    int a = 0;
    while (t.knots[a] != u) {
        ++a;
    }
    const int nl = a, nr = t.n - a + 1;
    if (hem_nurbs_alloc(left, t.dim, p, nl) != 0 || hem_nurbs_alloc(right, t.dim, p, nr) != 0) {
        hem_nurbs_free(left);
        hem_nurbs_free(right);
        hem_nurbs_free(&t);
        return -1;
    }
    for (int i = 0; i < nl + p; ++i) {
        left->knots[i] = t.knots[i];
    }
    left->knots[nl + p] = u;
    memcpy(left->ctrl, t.ctrl, (size_t)nl * (size_t)t.dim * sizeof(double));
    memcpy(left->w, t.w, (size_t)nl * sizeof(double));
    for (int i = 0; i <= p; ++i) {
        right->knots[i] = u;
    }
    for (int i = a + p; i < t.n + p + 1; ++i) {
        right->knots[i - (a + p) + p + 1] = t.knots[i];
    }
    memcpy(right->ctrl, &t.ctrl[(a - 1) * t.dim], (size_t)nr * (size_t)t.dim * sizeof(double));
    memcpy(right->w, &t.w[a - 1], (size_t)nr * sizeof(double));
    hem_nurbs_free(&t);
    return 0;
}

void hem_nurbs_reverse(HemNurbs *c) {
    const int n = c->n, dim = c->dim, m = n + c->degree + 1;
    for (int i = 0; i < n / 2; ++i) {
        const int j = n - 1 - i;
        for (int d = 0; d < dim; ++d) {
            const double t = c->ctrl[i * dim + d];
            c->ctrl[i * dim + d] = c->ctrl[j * dim + d];
            c->ctrl[j * dim + d] = t;
        }
        const double t = c->w[i];
        c->w[i] = c->w[j];
        c->w[j] = t;
    }
    const double a = c->knots[0], b = c->knots[m - 1];
    for (int i = 0; i < m / 2; ++i) {
        const double t = c->knots[i];
        c->knots[i] = a + b - c->knots[m - 1 - i];
        c->knots[m - 1 - i] = a + b - t;
    }
    if (m % 2 == 1) {
        c->knots[m / 2] = a + b - c->knots[m / 2];
    }
}

/* ------------------------------------------------------------------ degree elevation */

static double binomial(int n, int k) {
    double r = 1.0;
    for (int i = 1; i <= k; ++i) {
        r = r * (double)(n - k + i) / (double)i;
    }
    return r;
}

int hem_nurbs_elevate(HemNurbs *c, int t) {
    if (t <= 0) {
        return 0;
    }
    const int p = c->degree, ph = p + t, hd = c->dim + 1;
    if (ph > MAXP) {
        return -1;
    }
    /* the distinct interior knots and their multiplicities */
    double u0, u1;
    hem_nurbs_domain(c, &u0, &u1);
    HemNurbs b;
    if (hem_nurbs_copy(&b, c) != 0) {
        return -1;
    }
    double *uk = (double *)malloc((size_t)(c->n + p + 1) * sizeof(double));
    int *mult = (int *)malloc((size_t)(c->n + p + 1) * sizeof(int));
    int nk = 0;
    if (!uk || !mult) {
        free(uk);
        free(mult);
        hem_nurbs_free(&b);
        return -1;
    }
    for (int i = p + 1; i < c->n;) {
        int s = 1;
        while (i + s < c->n && c->knots[i + s] == c->knots[i]) {
            ++s;
        }
        uk[nk] = c->knots[i];
        mult[nk++] = s;
        i += s;
    }
    /* Bezier decomposition */
    for (int k = 0; k < nk; ++k) {
        if (mult[k] < p && hem_nurbs_insert_knot(&b, uk[k], p - mult[k]) != 0) {
            free(uk);
            free(mult);
            hem_nurbs_free(&b);
            return -1;
        }
    }
    const int segs = nk + 1;
    const int nn = segs * ph + 1;
    HemNurbs e;
    if (hem_nurbs_alloc(&e, c->dim, ph, nn) != 0) {
        free(uk);
        free(mult);
        hem_nurbs_free(&b);
        return -1;
    }
    for (int sgi = 0; sgi < segs; ++sgi) {
        double P[MAXP + 1][HD], Q[MAXP + 1][HD];
        for (int j = 0; j <= p; ++j) {
            to_h(&b, sgi * p + j, P[j]);
        }
        for (int i = 0; i <= ph; ++i) {
            for (int d = 0; d < hd; ++d) {
                Q[i][d] = 0.0;
            }
            const int jlo = i - t > 0 ? i - t : 0, jhi = i < p ? i : p;
            for (int j = jlo; j <= jhi; ++j) {
                const double f = binomial(p, j) * binomial(t, i - j) / binomial(ph, i);
                for (int d = 0; d < hd; ++d) {
                    Q[i][d] += f * P[j][d];
                }
            }
        }
        for (int i = 0; i <= ph; ++i) {
            from_h(&e, sgi * ph + i, Q[i]);
        }
    }
    int idx = 0;
    for (int i = 0; i <= ph; ++i) {
        e.knots[idx++] = u0;
    }
    for (int k = 0; k < nk; ++k) {
        for (int i = 0; i < ph; ++i) {
            e.knots[idx++] = uk[k];
        }
    }
    for (int i = 0; i <= ph; ++i) {
        e.knots[idx++] = u1;
    }
    /* remove what the decomposition added: back to multiplicity mult + t */
    double scale = 0.0;
    for (int i = 0; i < e.n * e.dim; ++i) {
        scale = fmax(scale, fabs(e.ctrl[i]));
    }
    const double tol = 1e-12 * (1.0 + scale);
    for (int k = 0; k < nk; ++k) {
        const int extra = ph - (mult[k] + t);
        if (extra > 0) {
            (void)hem_nurbs_remove_knot(&e, uk[k], extra, tol);
        }
    }
    free(uk);
    free(mult);
    hem_nurbs_free(&b);
    hem_nurbs_free(c);
    *c = e;
    return 0;
}

/* ------------------------------------------------------------------ arcs (A7.1) */

int hem_nurbs_arc(HemNurbs *c, int dim, const double *O, const double *X, const double *Y, double r,
                  double a0, double a1) {
    const double pi = 3.14159265358979323846;
    double theta = a1 - a0;
    if (!(theta > 0.0) || theta > 2.0 * pi + 1e-15 || !(r > 0.0) || !isfinite(r)) {
        return -1;
    }
    if (theta > 2.0 * pi) {
        theta = 2.0 * pi;
    }
    const int narcs = theta <= pi / 2 ? 1 : (theta <= pi ? 2 : (theta <= 1.5 * pi ? 3 : 4));
    const double dth = theta / narcs;
    const int n = 2 * narcs + 1;
    if (hem_nurbs_alloc(c, dim, 2, n) != 0) {
        return -1;
    }
    const double w1 = cos(dth / 2.0);
    double ex[3] = {1, 0, 0}, ey[3] = {0, 1, 0};
    if (dim == 3) {
        memcpy(ex, X, sizeof ex);
        memcpy(ey, Y, sizeof ey);
    }
    for (int i = 0; i < n; ++i) {
        const double ang = a0 + dth * 0.5 * (double)i;
        const double rr = (i % 2 == 1) ? r / w1 : r;
        const double ca = cos(ang), sa = sin(ang);
        for (int d = 0; d < dim; ++d) {
            c->ctrl[i * dim + d] = O[d] + rr * (ca * ex[d] + sa * ey[d]);
        }
        c->w[i] = (i % 2 == 1) ? w1 : 1.0;
    }
    /* exact end points (the angle sum can round) */
    for (int d = 0; d < dim; ++d) {
        c->ctrl[(n - 1) * dim + d] = O[d] + r * (cos(a1) * ex[d] + sin(a1) * ey[d]);
    }
    for (int i = 0; i < 3; ++i) {
        c->knots[i] = 0.0;
        c->knots[n + i] = 1.0;
    }
    for (int k = 1; k < narcs; ++k) {
        c->knots[2 * k + 1] = c->knots[2 * k + 2] = (double)k / (double)narcs;
    }
    return 0;
}

void hem_nurbs_hull_box(const HemNurbs *c, double *lo, double *hi) {
    for (int d = 0; d < c->dim; ++d) {
        lo[d] = INFINITY;
        hi[d] = -INFINITY;
    }
    for (int i = 0; i < c->n; ++i) {
        for (int d = 0; d < c->dim; ++d) {
            lo[d] = fmin(lo[d], c->ctrl[i * c->dim + d]);
            hi[d] = fmax(hi[d], c->ctrl[i * c->dim + d]);
        }
    }
}
