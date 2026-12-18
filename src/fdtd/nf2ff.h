/*
 * Frequency-domain near-to-far-field transform (equivalence principle).
 *
 * Six DFT face monitors on a closed box in the scattered-field region record
 * the tangential E (face plane) and tangential H (averaged from the planes half
 * a cell on either side). Equivalent currents J = n x H and M = -n x E are
 * integrated with the far-field phase exp(+jk r.r'), giving the radiation
 * vectors N and L, from which (e^{jwt} convention)
 *   E_theta ~ -(L_phi + eta N_theta),  E_phi ~ (L_theta - eta N_phi),
 *   RCS = k^2 / (4 pi) (|L_phi + eta N_theta|^2 + |L_theta - eta N_phi|^2) / |E_inc|^2.
 */
#ifndef HEM_FDTD_NF2FF_H
#define HEM_FDTD_NF2FF_H

#include "fdtd/fdtd.h"

/** Bistatic RCS (m^2) at frequency index fi of the far-field monitors and direction
 *  (theta, phi) in radians. out[0] total, out[1] theta-polarised, out[2] phi-polarised.
 *  Requires a plane wave (the incident spectrum is taken from its waveform). -1 without one,
 *  -2 when the incident wave has almost no energy at that frequency (RCS undefined). */
int hem_nf2ff_rcs(const HemFdtdSetup *s, const float *dft, uint32_t fi, double theta, double phi,
                  double out[3]);

/** The same for `count` directions (theta[i], phi[i]) at once, into out[i]: the fields are
 *  weighted once and the sums over each face run as complex matrix products (cblas_zgemm from
 *  Apple's Accelerate on macOS, a plain loop elsewhere). Agrees with hem_nf2ff_rcs to rounding
 *  (unit.nf2ff). Same return values; -2 sets every out[i] to 0. */
int hem_nf2ff_rcs_many(const HemFdtdSetup *s, const float *dft, uint32_t fi, size_t count,
                       const double *theta, const double *phi, double (*out)[3]);

#endif
