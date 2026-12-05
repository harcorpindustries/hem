/* Spectral helpers for validation tests (double precision). */
#ifndef HEM_TEST_SPECTRUM_H
#define HEM_TEST_SPECTRUM_H

#include <math.h>
#include <stddef.h>

#define SPEC_PI 3.14159265358979323846

/* Hann-windowed DFT power of a mean-removed series x[offset + stride*i], i < count. */
static inline double spectrum_power(const float *x, size_t stride, size_t offset, size_t count,
                                    double dt, double f) {
    double mean = 0.0;
    for (size_t i = 0; i < count; ++i) {
        mean += x[offset + stride * i];
    }
    mean /= (double)count;
    double re = 0.0, im = 0.0;
    const double w = 2.0 * SPEC_PI * f * dt;
    for (size_t i = 0; i < count; ++i) {
        double hann = 0.5 - 0.5 * cos(2.0 * SPEC_PI * (double)i / (double)(count - 1));
        double v = ((double)x[offset + stride * i] - mean) * hann;
        re += v * cos(w * (double)i);
        im -= v * sin(w * (double)i);
    }
    return re * re + im * im;
}

/* Sum of the power of `nchan` interleaved channels. */
static inline double spectrum_power_sum(const float *x, size_t nchan, size_t count, double dt,
                                        double f) {
    double p = 0.0;
    for (size_t c = 0; c < nchan; ++c) {
        p += spectrum_power(x, nchan, c, count, dt, f);
    }
    return p;
}

/* Frequency of the strongest peak in [lo, hi]: coarse scan + golden-section refinement. */
static inline double spectrum_peak(const float *x, size_t nchan, size_t count, double dt, double lo,
                                   double hi) {
    const int N = 240;
    double best_f = lo, best_p = -1.0;
    for (int i = 0; i <= N; ++i) {
        double f = lo + (hi - lo) * i / N;
        double p = spectrum_power_sum(x, nchan, count, dt, f);
        if (p > best_p) {
            best_p = p;
            best_f = f;
        }
    }
    double step = (hi - lo) / N;
    double a = best_f - step, b = best_f + step;
    const double g = 0.6180339887498949;
    double c = b - g * (b - a), d = a + g * (b - a);
    double pc = spectrum_power_sum(x, nchan, count, dt, c);
    double pd = spectrum_power_sum(x, nchan, count, dt, d);
    for (int it = 0; it < 40; ++it) {
        if (pc > pd) {
            b = d;
            d = c;
            pd = pc;
            c = b - g * (b - a);
            pc = spectrum_power_sum(x, nchan, count, dt, c);
        } else {
            a = c;
            c = d;
            pc = pd;
            d = a + g * (b - a);
            pd = spectrum_power_sum(x, nchan, count, dt, d);
        }
    }
    return 0.5 * (a + b);
}

#endif
