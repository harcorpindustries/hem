#include "fdtd/dft_decim.h"

#include "fdtd/fdtd.h"

#include <math.h>
#include <stdlib.h>

/* In-place iterative radix-2 FFT of n (a power of 2) complex values (re, im interleaved). */
static void fft(double *a, size_t n) {
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            double t = a[2 * i];
            a[2 * i] = a[2 * j];
            a[2 * j] = t;
            t = a[2 * i + 1];
            a[2 * i + 1] = a[2 * j + 1];
            a[2 * j + 1] = t;
        }
    }
    const double two_pi = 6.283185307179586476925;
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = -two_pi / (double)len;
        for (size_t k = 0; k < len / 2; ++k) {
            /* twiddles from the angle directly (no drift over long stages), once per stage */
            const double wr = cos(ang * (double)k), wi = sin(ang * (double)k);
            for (size_t i = 0; i < n; i += len) {
                double *u = &a[2 * (i + k)], *v = &a[2 * (i + k + len / 2)];
                const double vr = v[0] * wr - v[1] * wi, vi = v[0] * wi + v[1] * wr;
                v[0] = u[0] - vr;
                v[1] = u[1] - vi;
                u[0] += vr;
                u[1] += vi;
            }
        }
    }
}

double hem_dft_spectrum_top(const float *x, size_t stride, size_t n, double dt, double db) {
    if (n == 0 || !(dt > 0.0)) {
        return 0.0;
    }
    if (n > HEM_DFT_DECIM_FFT_MAX) {
        return -1.0;
    }
    size_t len = 2;
    while (len < 2 * n) {
        len <<= 1; /* zero-padded to at least twice the length: finer frequency bins */
    }
    double *a = (double *)calloc(2 * len, sizeof(double));
    if (!a) {
        return -1.0;
    }
    int any = 0;
    for (size_t i = 0; i < n; ++i) {
        a[2 * i] = (double)x[i * stride];
        any |= x[i * stride] != 0.0f;
    }
    if (!any) {
        free(a);
        return 0.0;
    }
    fft(a, len);
    double peak = 0.0;
    for (size_t k = 0; k <= len / 2; ++k) {
        const double m = hypot(a[2 * k], a[2 * k + 1]);
        peak = m > peak ? m : peak;
    }
    const double floor_mag = peak * pow(10.0, -db / 20.0);
    size_t top = 0;
    for (size_t k = 0; k <= len / 2; ++k) {
        if (hypot(a[2 * k], a[2 * k + 1]) >= floor_mag) {
            top = k;
        }
    }
    free(a);
    /* the next bin up, to be safe about where between bins the level is crossed */
    const size_t bin = top + 1 < len / 2 ? top + 1 : len / 2;
    return (double)bin / ((double)len * dt);
}

uint32_t hem_dft_decimation_for(double f_hi, double dt) {
    if (!(f_hi > 0.0) || !isfinite(f_hi) || !(dt > 0.0)) {
        return 1u;
    }
    const double n = floor(1.0 / (4.0 * f_hi * dt));
    if (!(n >= 1.0)) {
        return 1u;
    }
    return n >= (double)HEM_DFT_DECIM_MAX ? HEM_DFT_DECIM_MAX : (uint32_t)n;
}

uint32_t hem_dft_decimation_auto(const HemFdtdSetup *s) {
    if (s->nmon == 0 || s->pic || s->steps < 2u) {
        return 1u;
    }
    double f_hi = 0.0;
    for (uint32_t m = 0; m < s->nmon; ++m) {
        for (uint32_t f = 0; f < s->mon[m].nfreq; ++f) {
            f_hi = fmax(f_hi, fabs(s->mon[m].freq[f]));
        }
    }
    int excited = 0;
    for (uint32_t q = 0; q < s->nsrc; ++q) {
        const double top =
            hem_dft_spectrum_top(s->src_wave + q, s->nsrc, s->steps, s->dt, HEM_DFT_DECIM_DB);
        if (top < 0.0) {
            return 1u;
        }
        excited |= top > 0.0;
        f_hi = fmax(f_hi, top);
    }
    if (s->tfsf && s->inc_wave) {
        const double top = hem_dft_spectrum_top(s->inc_wave, 1, s->steps, s->dt, HEM_DFT_DECIM_DB);
        if (top < 0.0) {
            return 1u;
        }
        excited |= top > 0.0;
        f_hi = fmax(f_hi, top);
    }
    if (!excited) {
        return 1u;
    }
    const uint32_t n = hem_dft_decimation_for(f_hi, s->dt);
    return s->steps >= hem_dft_min_steps(n) ? n : 1u;
}

uint32_t hem_dft_tail_sigma(uint32_t every) {
    return (uint32_t)ceil(4.72 * (double)(every ? every : 1u));
}

uint32_t hem_dft_min_steps(uint32_t every) {
    return every <= 1u ? 0u : 40u * hem_dft_tail_sigma(every);
}

double hem_dft_weight(uint32_t step, uint32_t total, uint32_t every) {
    if (every <= 1u) {
        return 1.0;
    }
    const double sigma = (double)hem_dft_tail_sigma(every);
    const double start = (double)total - 1.0 - 10.0 * sigma; /* the hand-over zone */
    double sm = 0.0;
    if ((double)step >= start) {
        /* 0.5 (1 + erf(x / (sigma sqrt 2))), centred in the zone */
        const double x = (double)step - (start + 5.0 * sigma);
        sm = 0.5 * erfc(-x / (sigma * 1.4142135623730950488));
    }
    const int dec = (total - 1u - step) % every == 0u;
    return sm + (dec ? (double)every * (1.0 - sm) : 0.0);
}
