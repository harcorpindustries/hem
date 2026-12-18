#include "numerics/fft.h"

#include <math.h>
#include <stdint.h>

#if defined(HEM_HAVE_ACCELERATE)
#include <Accelerate/Accelerate.h>
#endif

int hem_fft_portable(double *re, double *im, size_t n, int sign) {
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
    const double two_pi = 6.283185307179586476925;
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = (sign < 0 ? -two_pi : two_pi) / (double)len;
        for (size_t k = 0; k < len / 2; ++k) {
            /* twiddles from the angle directly (no drift over long stages), once per stage */
            const double wr = cos(ang * (double)k), wi = sin(ang * (double)k);
            for (size_t i = 0; i < n; i += len) {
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

#if defined(HEM_HAVE_ACCELERATE)

#include <pthread.h>

/* vDSP's plans by log2 of the length, made on first use and kept for the life of the process:
 * making one costs about as much as a transform. A plan is only read by the transforms, so
 * threads share them; the lock covers making them. */
#define FFT_MAX_LOG2 30
static FFTSetupD g_setup[FFT_MAX_LOG2 + 1];
static pthread_mutex_t g_setup_lock = PTHREAD_MUTEX_INITIALIZER;

static FFTSetupD setup_for(vDSP_Length log2n) {
    pthread_mutex_lock(&g_setup_lock);
    FFTSetupD s = g_setup[log2n];
    if (!s) {
        s = vDSP_create_fftsetupD(log2n, kFFTRadix2);
        g_setup[log2n] = s;
    }
    pthread_mutex_unlock(&g_setup_lock);
    return s;
}

int hem_fft(double *re, double *im, size_t n, int sign) {
    if (n == 0 || (n & (n - 1)) != 0) {
        return -1;
    }
    vDSP_Length log2n = 0;
    while (((size_t)1 << log2n) < n) {
        ++log2n;
    }
    /* vDSP wants at least 4 points; without a plan (too long, out of memory) the portable
     * transform runs instead */
    FFTSetupD setup = log2n >= 2 && log2n <= FFT_MAX_LOG2 ? setup_for(log2n) : NULL;
    if (!setup) {
        return hem_fft_portable(re, im, n, sign);
    }
    DSPDoubleSplitComplex z = {re, im};
    vDSP_fft_zipD(setup, &z, 1, log2n, sign < 0 ? kFFTDirection_Forward : kFFTDirection_Inverse);
    return 0;
}

const char *hem_fft_backend(void) {
    return "accelerate";
}

#else

int hem_fft(double *re, double *im, size_t n, int sign) {
    return hem_fft_portable(re, im, n, sign);
}

const char *hem_fft_backend(void) {
    return "portable";
}

#endif
