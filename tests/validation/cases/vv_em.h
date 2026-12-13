/*
 * V&V report cases, electromagnetics: helpers shared by vv_em.c and vv_em_scatter.c.
 */
#ifndef HEM_VV_EM_H
#define HEM_VV_EM_H

#include "validation/vv.h"

#include "hem/scene.h"

#include "fdtd/fdtd.h"

#include <stddef.h>

#define EM_PI 3.14159265358979323846

/* Builds the solver setup from the scene and frees the scene. 0, or -1 with the error in r. */
int em_build(HemScene *s, HemFdtdSetup *g, VvResult *r);

/* Runs the setup once on the CPU reference solver, or on the GPU when use_gpu (as val_run in
 * val_common.h does). The probe samples [steps * nprobe] and the DFT buffer [dft_count] are
 * returned malloc'd when the pointers are not NULL (NULL when the setup has none). 0 or -1. */
int em_run(const HemFdtdSetup *g, int use_gpu, float **probes, float **dft, VvResult *r);

/* Rectangular-window DFT magnitude of probe chan (samples at (n + 1) dt), times dt, as in the
 * validation ctests: the signals are complete transients. */
double em_amp(const float *x, size_t nchan, size_t chan, size_t count, double dt, double f);
/* The same, complex. */
void em_dft(const float *x, size_t nchan, size_t chan, size_t count, double dt, double f,
            double *re, double *im);

/* Labels a study's cell axis in millimetres. */
void em_study_mm(VvStudy *st);

/* u_num as a standard uncertainty from a study's fine-grid GCI (Celik 2008, factor 1.25). */
double em_u_num(const VvStudy *st);

/* 20 log10 of a positive amplitude ratio (-400 dB for zero or below). */
double em_db20(double v);
/* 10 log10 of a positive power quantity (-400 dB for zero or below). */
double em_db10(double v);

/* the cases in vv_em_scatter.c */
int em_run_mie_rcs(const VvContext *ctx, VvResult *r);
int em_run_pec_sphere(const VvContext *ctx, VvResult *r);
int em_run_thinwire(const VvContext *ctx, VvResult *r);
int em_run_conformal(const VvContext *ctx, VvResult *r);
int em_run_dft_decim(const VvContext *ctx, VvResult *r);

#endif
