/*
 * Photon detectors: the flux through a detector plane at one frequency, and detection events
 * sampled from it.
 *
 * The detector records tangential E on its plane and tangential H half a cell on either side
 * (NF2FF face layout). At each cell centre of the plane, E and H are averaged onto the centre
 * and the flux density along the normal is formed:
 *   S_n = 2 Re(E_u H_v* - E_v H_u*) (sign flipped for a y normal, where u x v = -n),
 * in J/(m^2 Hz): with the DFT convention E(f) = sum E(t) exp(-j 2 pi f t) dt, the energy that
 * crosses a unit area per unit bandwidth around f (Parseval). Photons are then drawn with
 * probability proportional to |S_n| dA (light detected on either side of the plane), each at
 * a uniform position inside its cell. This is the Born-rule picture of light as particles on
 * top of the classical field; it does not model quantum states of light.
 */
#ifndef HEM_FDTD_PHOTONS_H
#define HEM_FDTD_PHOTONS_H

#include <stddef.h>
#include <stdint.h>

#include "fdtd/fdtd.h"

/** Flux map of detector monitor `mi` (photon == 1): out[iu + (w - 1) * iv] for the
 *  (w - 1) x (h - 1) cell centres, in J/(m^2 Hz). `dft` is the raw DFT buffer (sums without
 *  the dt factor). */
void hem_photon_flux(const HemFdtdSetup *s, const float *dft, uint32_t mi, double *out);

/** Draw `n` detection events from a flux map of nu x nv cells (weights |flux|). out[2 i] and
 *  out[2 i + 1] are positions in cell units (0..nu, 0..nv). The same seed gives the same
 *  events, on any number of threads: event i always uses draws 3 i + 1 to 3 i + 3 of one
 *  splitmix64 sequence (cell, then u, then v), and the cell is the first whose running sum of
 *  weights exceeds the first draw times the total. Returns -1 when the map carries no flux
 *  or memory runs out. */
int hem_photon_sample(const double *flux, int nu, int nv, long n, uint32_t seed, double *out);

/** hem_photon_sample, then each position mapped to place[0] + u place[1] and place[2] +
 *  v place[3] (origin and cell size along u and v, so metres), in the same pass. */
int hem_photon_sample_at(const double *flux, int nu, int nv, long n, uint32_t seed,
                         const double place[4], double *out);

/** Expected events per bin along u for `n` events: `bins` equal bins over the nu cells, from
 *  the column sums of |flux|. */
void hem_photon_expected(const double *flux, int nu, int nv, int bins, long n, double *out);

/** Events per bin along u; hits in cell units as hem_photon_sample returns them. Large counts
 *  are counted on several threads (the same counts). */
void hem_photon_histogram(const double *hits, long n, int nu, int bins, double *out);

/** `x` as printf's "%.9g" writes it (C locale), into out (at least 32 bytes, NUL-terminated);
 *  returns the length. Fast for the usual values; the C library formats the rest. */
int hem_photon_format_g9(double x, char *out);

/** Write events (positions in m along the in-plane axes of a plane with normal `axis`) as
 *  CSV with a comment header: "%ld,%.9g,%.9g" per event, byte for byte. Large counts are
 *  formatted on several threads and written in order. 0 on success. */
int hem_photon_write_csv(const char *path, const char *name, int axis, double frequency,
                         double energy_per_hz, const double *hits_m, long n);

#endif
