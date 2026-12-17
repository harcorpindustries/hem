/*
 * Complex fast Fourier transform of 2^k points, in place, in split form (real and imaginary
 * parts in two arrays). On macOS with the Accelerate framework (HEM_ACCELERATE, on by default
 * there) the transform is vDSP's; everywhere else, and as the reference in the tests, it is the
 * portable radix-2 transform below. The two agree to rounding (unit.fft checks 1e-12 of the
 * largest value), not bit for bit; docs/numerics.md lists where each is used and the timings.
 */
#ifndef HEM_NUMERICS_FFT_H
#define HEM_NUMERICS_FFT_H

#include <stddef.h>

/** Forward (sign -1: exp(-2 pi i j k / n)) or inverse (sign +1, unscaled) transform of n
 *  points, n a power of two. 0 on success, -1 when n is not a power of two. */
int hem_fft(double *re, double *im, size_t n, int sign);

/** The portable iterative radix-2 transform (decimation in time, twiddles computed from the
 *  angle once per stage): what hem_fft runs without Accelerate. Same contract. */
int hem_fft_portable(double *re, double *im, size_t n, int sign);

/** "accelerate" when hem_fft runs vDSP, else "portable". */
const char *hem_fft_backend(void);

#endif
