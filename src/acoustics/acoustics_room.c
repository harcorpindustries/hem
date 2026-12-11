/*
 * Room acoustics from impulse responses (ISO 3382-1) and auralisation.
 */
#include "acoustics/acoustics_room.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double k_pi = 3.14159265358979323846;

/* ------------------------------------------------------------------ band filters */

typedef struct Biquad {
    double b0, b1, b2, a1, a2;
} Biquad;

/* Minimal complex arithmetic (MSVC has no C99 complex type). */
typedef struct Cx {
    double re, im;
} Cx;

static Cx cx(double re, double im) {
    const Cx z = {re, im};
    return z;
}
static Cx cx_add(Cx a, Cx b) {
    return cx(a.re + b.re, a.im + b.im);
}
static Cx cx_sub(Cx a, Cx b) {
    return cx(a.re - b.re, a.im - b.im);
}
static Cx cx_mul(Cx a, Cx b) {
    return cx(a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re);
}
static Cx cx_div(Cx a, Cx b) {
    const double d = b.re * b.re + b.im * b.im;
    return cx((a.re * b.re + a.im * b.im) / d, (a.im * b.re - a.re * b.im) / d);
}
static Cx cx_scale(Cx a, double s) {
    return cx(a.re * s, a.im * s);
}
static Cx cx_sqrt(Cx a) {
    const double m = sqrt(hypot(a.re, a.im));
    const double t = 0.5 * atan2(a.im, a.re);
    return cx(m * cos(t), m * sin(t));
}

/* The band-pass design: a Butterworth low-pass prototype of order AC_BAND_ORDER moved to the
 * band (s -> (s^2 + w0^2) / (B s)) and to the digital domain by the bilinear transform with
 * both edges prewarped. It is run forwards and backwards (zero phase), so its magnitude
 * counts twice; the bandwidth B is widened by (sqrt 2 - 1)^(-1/(2N)) so that the two passes
 * together are 3 dB down exactly at the band edges. Order 3 (six poles a pass) meets the class
 * 1 acceptance limits of IEC 61260-1:2014 for octave and one-third-octave bands with margin
 * (tests/unit/test_acoustics_room.c). */
#define AC_BAND_ORDER 3

/* Sections of the band-pass for edges lo < hi at the sampling rate fs into q (AC_BAND_ORDER of
 * them), each (1 - z^-2) / (1 + a1 z^-1 + a2 z^-2), the first scaled to unit gain at the
 * centre. */
static void band_design(double lo, double hi, double fs, Biquad *q) {
    const int N = AC_BAND_ORDER;
    const double w1 = 2.0 * fs * tan(k_pi * lo / fs), w2 = 2.0 * fs * tan(k_pi * hi / fs);
    const double w0 = sqrt(w1 * w2);
    const double B = (w2 - w1) / pow(sqrt(2.0) - 1.0, 1.0 / (2.0 * N));
    int n = 0;
    for (int k = 1; k <= N && n < N; ++k) {
        const double ang = k_pi * (2.0 * k + N - 1) / (2.0 * N);
        const Cx p = cx(cos(ang), sin(ang));
        if (p.im < -1e-12) {
            continue; /* its conjugate gives the same sections */
        }
        /* the band-pass poles of prototype pole p: s^2 - p B s + w0^2 = 0 */
        const Cx pb = cx_scale(p, B);
        const Cx d = cx_sqrt(cx_sub(cx_mul(pb, pb), cx(4.0 * w0 * w0, 0.0)));
        const Cx s1 = cx_scale(cx_add(pb, d), 0.5), s2 = cx_scale(cx_sub(pb, d), 0.5);
        const Cx two = cx(2.0 * fs, 0.0);
        const Cx z1 = cx_div(cx_add(two, s1), cx_sub(two, s1));
        const Cx z2 = cx_div(cx_add(two, s2), cx_sub(two, s2));
        if (fabs(p.im) > 1e-12) { /* two conjugate pairs: two sections */
            const Cx zz[2] = {z1, z2};
            for (int j = 0; j < 2 && n < N; ++j) {
                q[n].a1 = -2.0 * zz[j].re;
                q[n].a2 = zz[j].re * zz[j].re + zz[j].im * zz[j].im;
                ++n;
            }
        } else { /* the real prototype pole: one section with both poles */
            const Cx sum = cx_add(z1, z2), prod = cx_mul(z1, z2);
            q[n].a1 = -sum.re;
            q[n].a2 = prod.re;
            ++n;
        }
    }
    for (int i = 0; i < n; ++i) {
        q[i].b0 = 1.0;
        q[i].b1 = 0.0;
        q[i].b2 = -1.0;
    }
    /* unit gain at the centre (the prewarped geometric centre mapped back) */
    const double th = 2.0 * atan(w0 / (2.0 * fs));
    const Cx e1 = cx(cos(th), -sin(th)), e2 = cx(cos(2.0 * th), -sin(2.0 * th));
    Cx h = cx(1.0, 0.0);
    for (int i = 0; i < n; ++i) {
        const Cx num = cx_add(cx(q[i].b0, 0.0), cx_scale(e2, q[i].b2));
        const Cx den = cx_add(cx_add(cx(1.0, 0.0), cx_scale(e1, q[i].a1)), cx_scale(e2, q[i].a2));
        h = cx_mul(h, cx_div(num, den));
    }
    const double g = hypot(h.re, h.im);
    if (n > 0 && g > 0.0) {
        q[0].b0 /= g;
        q[0].b2 /= g;
    }
}

static void run_biquad(const Biquad *q, double *y, size_t n, int backward) {
    double x1 = 0.0, x2 = 0.0, o1 = 0.0, o2 = 0.0;
    for (size_t k = 0; k < n; ++k) {
        const size_t i = backward ? n - 1 - k : k;
        const double x = y[i];
        const double v = q->b0 * x + q->b1 * x1 + q->b2 * x2 - q->a1 * o1 - q->a2 * o2;
        x2 = x1;
        x1 = x;
        o2 = o1;
        o1 = v;
        y[i] = v;
    }
}

int ac_band_filter(const double *x, size_t n, double dt, double lo, double hi, double *y) {
    const double fs = 1.0 / dt;
    if (!(lo > 0.0) || !(hi > lo) || hi >= 0.5 * fs) {
        return -1;
    }
    memcpy(y, x, n * sizeof(double));
    Biquad q[AC_BAND_ORDER];
    memset(q, 0, sizeof q);
    band_design(lo, hi, fs, q);
    for (int pass = 0; pass < 2; ++pass) { /* forward, then backward: zero phase */
        for (int i = 0; i < AC_BAND_ORDER; ++i) {
            run_biquad(&q[i], y, n, pass);
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ decay and metrics */

void ac_schroeder(const double *x, size_t n, size_t from, double *edc) {
    double sum = 0.0;
    for (size_t i = n; i-- > from;) {
        sum += x[i] * x[i];
        edc[i - from] = sum;
    }
    const double e0 = edc[0] > 0.0 ? edc[0] : 1.0;
    for (size_t i = 0; i + from < n; ++i) {
        edc[i] = edc[i] > 0.0 ? 10.0 * log10(edc[i] / e0) : -400.0;
    }
}

/* Least squares of the decay between levels l1 > l2 (dB): the time to fall 60 dB, NAN when
 * the curve does not reach l2; r gets the correlation coefficient. */
static double decay_time(const double *edc, size_t n, double dt, double l1, double l2, double *r) {
    size_t a = 0, b = 0;
    while (a < n && edc[a] > l1) {
        ++a;
    }
    b = a;
    while (b < n && edc[b] > l2) {
        ++b;
    }
    *r = 0.0;
    if (a >= n || b >= n || b < a + 2) {
        return NAN;
    }
    double st = 0.0, sy = 0.0, stt = 0.0, sty = 0.0, syy = 0.0;
    const double m = (double)(b - a + 1);
    for (size_t i = a; i <= b; ++i) {
        const double t = (double)i * dt, y = edc[i];
        st += t;
        sy += y;
        stt += t * t;
        sty += t * y;
        syy += y * y;
    }
    const double vt = stt - st * st / m, vy = syy - sy * sy / m, cty = sty - st * sy / m;
    if (!(vt > 0.0)) {
        return NAN;
    }
    const double slope = cty / vt; /* dB/s */
    *r = vy > 0.0 ? cty / sqrt(vt * vy) : 0.0;
    return slope < 0.0 ? -60.0 / slope : NAN;
}

double ac_band_midband(double nominal, int fraction) {
    const int b = fraction > 0 ? fraction : 1;
    if (!(nominal > 0.0)) {
        return nominal;
    }
    const double G = pow(10.0, 0.3);
    /* the band index x nearest to the nominal frequency */
    double fm;
    if (b % 2) {
        const double x = floor(b * log(nominal / 1000.0) / log(G) + 0.5);
        fm = 1000.0 * pow(G, x / b);
    } else {
        const double x = floor(0.5 * (2.0 * b * log(nominal / 1000.0) / log(G) - 1.0) + 0.5);
        fm = 1000.0 * pow(G, (2.0 * x + 1.0) / (2.0 * b));
    }
    return fabs(fm / nominal - 1.0) < 0.02 ? fm : nominal;
}

int ac_room_metrics(const double *x, size_t n, double dt, double f_centre, int fraction,
                    AcRoomMetrics *out) {
    memset(out, 0, sizeof *out);
    out->edt = out->t20 = out->t30 = NAN;
    if (!x || n < 4 || !(dt > 0.0)) {
        return -1;
    }
    double *y = (double *)malloc(2 * n * sizeof(double));
    if (!y) {
        return -1;
    }
    double *edc = y + n;
    if (f_centre > 0.0) {
        /* base-ten bands (IEC 61260-1:2014): exact mid-band frequency and edges */
        const int b = fraction > 0 ? fraction : 1;
        const double half = pow(pow(10.0, 0.3), 1.0 / (2.0 * b));
        out->centre = f_centre;
        out->midband = ac_band_midband(f_centre, b);
        out->lo = out->midband / half;
        out->hi = out->midband * half;
        if (ac_band_filter(x, n, dt, out->lo, out->hi, y) != 0) {
            free(y);
            return -1;
        }
    } else {
        memcpy(y, x, n * sizeof(double));
    }
    double peak = 0.0;
    for (size_t i = 0; i < n; ++i) {
        peak = fmax(peak, y[i] * y[i]);
    }
    if (!(peak > 0.0)) {
        free(y);
        return -1;
    }
    size_t on = 0;
    while (on < n && y[on] * y[on] < 0.01 * peak) {
        ++on;
    }
    out->onset = (double)(on + 1) * dt;
    ac_schroeder(y, n, on, edc);
    const size_t m = n - on;
    double lowest = 0.0;
    for (size_t i = 0; i < m; ++i) {
        lowest = edc[i] > -400.0 ? fmin(lowest, edc[i]) : lowest;
    }
    out->range = -lowest;
    out->edt = decay_time(edc, m, dt, 0.0, -10.0, &out->r_edt);
    out->t20 = decay_time(edc, m, dt, -5.0, -25.0, &out->r20);
    out->t30 = decay_time(edc, m, dt, -5.0, -35.0, &out->r30);
    double e50 = 0.0, e80 = 0.0, total = 0.0, moment = 0.0;
    for (size_t i = on; i < n; ++i) {
        const double t = (double)(i - on) * dt, e = y[i] * y[i];
        total += e;
        moment += t * e;
        e50 += t < 0.05 ? e : 0.0;
        e80 += t < 0.08 ? e : 0.0;
    }
    out->c50 = total > e50 ? 10.0 * log10(e50 / (total - e50)) : INFINITY;
    out->c80 = total > e80 ? 10.0 * log10(e80 / (total - e80)) : INFINITY;
    out->d50 = total > 0.0 ? e50 / total : 0.0;
    out->ts = total > 0.0 ? moment / total : 0.0;
    free(y);
    return 0;
}

double ac_sabine(double V, double S, double alpha, double c, double m) {
    return 24.0 * log(10.0) * V / (c * (S * alpha + 8.0 * m * V));
}

double ac_eyring(double V, double S, double alpha, double c, double m) {
    if (!(alpha < 1.0)) {
        return 0.0;
    }
    return 24.0 * log(10.0) * V / (c * (-S * log(1.0 - alpha) + 8.0 * m * V));
}

/* ------------------------------------------------------------------ auralisation */

int ac_fft(double *re, double *im, size_t n, int sign) {
    if (n == 0 || (n & (n - 1)) != 0) {
        return -1;
    }
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            double t = re[i];
            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = sign * 2.0 * k_pi / (double)len;
        for (size_t i = 0; i < n; i += len) {
            for (size_t k = 0; k < len / 2; ++k) {
                const double wr = cos(ang * (double)k), wi = sin(ang * (double)k);
                const size_t a = i + k, b = i + k + len / 2;
                const double xr = re[b] * wr - im[b] * wi, xi = re[b] * wi + im[b] * wr;
                re[b] = re[a] - xr;
                im[b] = im[a] - xi;
                re[a] += xr;
                im[a] += xi;
            }
        }
    }
    return 0;
}

#define SINC_LOBES 16

int ac_resample(const double *x, size_t n, double rate_in, double rate_out, double **out,
                size_t *out_n) {
    *out = NULL;
    *out_n = 0;
    if (!(rate_in > 0.0) || !(rate_out > 0.0) || n == 0) {
        return -1;
    }
    const double dur = (double)n / rate_in;
    const size_t m = (size_t)ceil(dur * rate_out * (1.0 - 1e-12));
    double *y = (double *)calloc(m ? m : 1, sizeof(double));
    if (!y) {
        return -1;
    }
    /* windowed sinc with the cut-off at 0.95 of the lower Nyquist frequency */
    const double fc = 0.475 * fmin(rate_in, rate_out);
    const double half = SINC_LOBES / (2.0 * fc); /* s: the kernel's half width */
    for (size_t j = 0; j < m; ++j) {
        const double t = (double)j / rate_out;
        const double i0 = (t - half) * rate_in, i1 = (t + half) * rate_in;
        const long a = (long)fmax(0.0, ceil(i0)), b = (long)fmin((double)n - 1.0, floor(i1));
        double s = 0.0;
        for (long i = a; i <= b; ++i) {
            const double u = t - (double)i / rate_in;
            const double xx = 2.0 * fc * u;
            const double sinc = fabs(xx) < 1e-12 ? 1.0 : sin(k_pi * xx) / (k_pi * xx);
            const double win = 0.5 * (1.0 + cos(k_pi * u / half)); /* Hann */
            s += x[i] * sinc * win;
        }
        y[j] = s * 2.0 * fc / rate_in;
    }
    *out = y;
    *out_n = m;
    return 0;
}

#define AC_FFT_MAX ((size_t)1 << 24)

int ac_auralise(const double *x, size_t n, double dt, double rate, const float *dry, size_t dry_n,
                double dry_rate, double **out, size_t *out_n, char *err, size_t err_size) {
    *out = NULL;
    *out_n = 0;
    double *ir = NULL;
    size_t nir = 0;
    /* sample i of the response is at (i + 1) dt: a leading zero puts it on the grid of 0, dt */
    double *xs = (double *)malloc((n + 1) * sizeof(double));
    if (!xs) {
        snprintf(err, err_size, "out of memory");
        return -1;
    }
    xs[0] = 0.0;
    memcpy(xs + 1, x, n * sizeof(double));
    const int rc = ac_resample(xs, n + 1, 1.0 / dt, rate, &ir, &nir);
    free(xs);
    if (rc != 0) {
        snprintf(err, err_size, "auralisation: cannot resample the response");
        return -1;
    }
    if (!dry || dry_n == 0) {
        *out = ir;
        *out_n = nir;
        return 0;
    }
    double *dd = (double *)malloc(dry_n * sizeof(double));
    double *ds = NULL;
    size_t nd = 0;
    if (dd) {
        for (size_t i = 0; i < dry_n; ++i) {
            dd[i] = dry[i];
        }
        if (fabs(dry_rate - rate) < 1e-9 * rate) {
            ds = dd;
            nd = dry_n;
            dd = NULL;
        } else if (ac_resample(dd, dry_n, dry_rate, rate, &ds, &nd) != 0) {
            ds = NULL;
        }
    }
    free(dd);
    const size_t len = nir + nd - 1;
    size_t nfft = 1;
    while (nfft < len) {
        nfft <<= 1;
    }
    if (!ds || nfft > AC_FFT_MAX) {
        free(ir);
        free(ds);
        snprintf(err, err_size,
                 ds ? "auralisation: the recording is too long (%zu samples)" : "out of memory",
                 nd);
        return -1;
    }
    double *buf = (double *)calloc(4 * nfft, sizeof(double));
    if (!buf) {
        free(ir);
        free(ds);
        snprintf(err, err_size, "out of memory");
        return -1;
    }
    double *ar = buf, *ai = buf + nfft, *br = ai + nfft, *bi = br + nfft;
    memcpy(ar, ir, nir * sizeof(double));
    memcpy(br, ds, nd * sizeof(double));
    free(ir);
    free(ds);
    ac_fft(ar, ai, nfft, -1);
    ac_fft(br, bi, nfft, -1);
    for (size_t k = 0; k < nfft; ++k) {
        const double r = ar[k] * br[k] - ai[k] * bi[k], i = ar[k] * bi[k] + ai[k] * br[k];
        ar[k] = r;
        ai[k] = i;
    }
    ac_fft(ar, ai, nfft, 1);
    double *y = (double *)malloc(len * sizeof(double));
    if (!y) {
        free(buf);
        snprintf(err, err_size, "out of memory");
        return -1;
    }
    for (size_t k = 0; k < len; ++k) {
        y[k] = ar[k] / (double)nfft;
    }
    free(buf);
    *out = y;
    *out_n = len;
    return 0;
}
