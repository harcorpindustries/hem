/*
 * DFT decimation: the monitors accumulate every N steps instead of every step.
 *
 * A DFT sum sampled every N dt is exact (to rounding) when everything in the summand lies below
 * half the sampling rate. The summand is a field times exp(-j w t): its content reaches
 * f_field + f_monitor. FDTD is linear, so the fields hold only what the excitation holds (plus
 * rounding noise); the highest frequency present is measured from the sampled source and
 * plane-wave waveforms themselves (an FFT, everything within 120 dB of the peak), never assumed
 * from the monitor frequencies. With f_hi the larger of that and the highest monitor
 * frequency, N = floor(1 / (4 f_hi dt)): Nyquist for the summand with a factor 2 to spare.
 * Particles make the fields nonlinear and broadband: N = 1 with particles.
 */
#ifndef HEM_FDTD_DFT_DECIM_H
#define HEM_FDTD_DFT_DECIM_H

#include <stddef.h>
#include <stdint.h>

struct HemFdtdSetup;

#define HEM_DFT_DECIM_MAX     64u        /* largest automatic N */
#define HEM_DFT_DECIM_DB      120.0      /* spectrum level counted as present, dB below peak */
#define HEM_DFT_DECIM_FFT_MAX (1u << 20) /* longer runs are not decimated automatically */

/** Highest frequency (Hz) at which the spectrum of n samples x[i * stride] (spacing dt) is
 *  within `db` dB of its peak: 0 for an all-zero signal, a negative value when n is above
 *  HEM_DFT_DECIM_FFT_MAX or memory runs out (unknown). */
double hem_dft_spectrum_top(const float *x, size_t stride, size_t n, double dt, double db);

/** N for the highest frequency present f_hi (Hz): floor(1 / (4 f_hi dt)) within
 *  [1, HEM_DFT_DECIM_MAX]; 1 when f_hi is not positive and finite. */
uint32_t hem_dft_decimation_for(double f_hi, double dt);

/** The automatic N for a built setup (1 without monitors, with particles, or when the
 *  excitation spectrum cannot be measured). */
uint32_t hem_dft_decimation_auto(const struct HemFdtdSetup *s);

/** 1 when step `step` (0-based) is a DFT accumulation step: the last step of the run and
 *  every N-th before it, so the sum ends on the final fields. */
static inline int hem_dft_step(uint32_t step, uint32_t total, uint32_t every) {
    return every <= 1u || (total - 1u - step) % every == 0u;
}

#endif
