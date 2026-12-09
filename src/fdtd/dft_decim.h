/*
 * DFT decimation: the monitors accumulate every N steps instead of every step.
 *
 * A DFT sum sampled every N dt is exact (to rounding) when everything in the summand lies below
 * half the sampling rate. The summand is a field times exp(-j w t): its content reaches
 * f_field + f_monitor. FDTD is linear, so the fields hold only what the excitation holds (plus
 * rounding noise); the highest frequency present is measured from the sampled source and
 * plane-wave waveforms themselves (an FFT, everything within 120 dB of the peak), never assumed
 * from the monitor frequencies. With f_hi the larger of that and the highest monitor
 * frequency, N = floor(1 / (4 f_hi dt)): the summand's band (2 f_hi wide) fits the sampling
 * rate with a factor 2 to spare. Particles make the fields nonlinear and broadband: N = 1.
 *
 * The fields need not have died away when the run ends (a charge left by a current source, a
 * resonator still ringing), and cutting a signal off is broadband. So the decimated sum hands
 * over smoothly to an every-step sum before the end: step n gets the weight
 *   w(n) = s(n) + (n is a decimation step ? N (1 - s(n)) : 0),
 * with s a smooth step (an error function, std sigma = ceil(4.72 N) steps) rising from 0 to 1
 * over the last 10 sigma steps. The decimated part (1 - s) f exp(-j w t) is then smooth and
 * band-limited to within the margin, so it is summed exactly; the rest is summed every step.
 * Runs shorter than 40 sigma steps accumulate every step.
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

/** The automatic N for a built setup (1 without monitors, with particles, when the excitation
 *  spectrum cannot be measured, or for runs too short to gain). */
uint32_t hem_dft_decimation_auto(const struct HemFdtdSetup *s);

/** Std of the hand-over step for N (steps): ceil(4.72 N), so its spectrum is 120 dB down
 *  at a quarter of the decimated sampling rate. */
uint32_t hem_dft_tail_sigma(uint32_t every);

/** The shortest run (steps) that decimates by N: 40 hand-over stds. */
uint32_t hem_dft_min_steps(uint32_t every);

/** Weight of step `step` (0-based) of `total` in the DFT sum; 0: the step is skipped. */
double hem_dft_weight(uint32_t step, uint32_t total, uint32_t every);

#endif
