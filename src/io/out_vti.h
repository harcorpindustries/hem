/*
 * VTK ImageData (.vti) writers with raw appended binary data (ParaView/VisIt).
 * Node values are written at their grid nodes; Yee staggering (half a cell) is
 * not interpolated.
 */
#ifndef HEM_IO_OUT_VTI_H
#define HEM_IO_OUT_VTI_H

#include "fdtd/fdtd.h"

/** Full-grid snapshot: point vectors "E" and "H". 0 on success. */
int hem_write_vti_fields(const char *path, const HemFdtdSetup *s, const float *E, const float *H);

/** One DFT plane monitor: per frequency, vectors E_<i>_re / E_<i>_im and scalar |E|_<i>
 *  (complex amplitudes scaled by dt, i.e. approximating the continuous Fourier transform). */
int hem_write_vti_monitor(const char *path, const HemFdtdSetup *s, uint32_t monitor,
                          const float *dft);

#endif
