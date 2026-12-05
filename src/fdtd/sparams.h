/*
 * S-parameters from lumped ports. Each port is driven in turn (one simulation per
 * port); with Thevenin source voltage Vs_j and internal resistance R_j,
 *   a_j = Vs_j / (2 sqrt(R_j)),   b_i = (2 V_i - delta_ij Vs_j) / (2 sqrt(R_i)),
 *   S_ij = b_i / a_j = (2 V_i - delta_ij Vs_j) / Vs_j * sqrt(R_j / R_i),
 * where V_i(f) is the DFT of the port voltage (samples at (n+1) dt) and Vs_j(f) the
 * DFT of the source waveform at its sample times (n + 1/2) dt.
 */
#ifndef HEM_FDTD_SPARAMS_H
#define HEM_FDTD_SPARAMS_H

#include <stddef.h>

#include "hem/scene.h"

typedef struct HemSParams {
    int nports, nfreq;
    double *freq;
    double (*s)[HEM_MAX_PORTS][HEM_MAX_PORTS][2]; /* [freq][i][j][re, im] */
    double z0[HEM_MAX_PORTS];
    char name[HEM_MAX_PORTS][HEM_NAME_MAX];
} HemSParams;

/** Run one simulation per port of `scene` (GPU when use_gpu) and fill `out`. */
int hem_sparams_compute(const HemScene *scene, int use_gpu, HemSParams *out, char *err,
                        size_t err_size);
void hem_sparams_free(HemSParams *sp);
/** Touchstone 1.1 (.sNp, RI format). All ports must share one reference impedance. */
int hem_sparams_write_touchstone(const char *path, const HemSParams *sp);
/** CSV: freq, then |S|, dB and phase for every (i, j). */
int hem_sparams_write_csv(const char *path, const HemSParams *sp);

#endif
