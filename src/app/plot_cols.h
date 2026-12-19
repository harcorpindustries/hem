/*
 * A trace decimated to pixel columns (the Probes panel's plot, src/app/panels.c): each column
 * holds the least and the greatest of the samples that fall in it, and reaches to the last
 * sample of the column before, so consecutive columns always meet and the trace is drawn as
 * one unbroken stroke of vertical bars at any width (min / max decimation that keeps every
 * extreme). Plain data, no UI: tested on its own (tests/unit/test_plot_cols.c).
 */
#ifndef HEM_APP_PLOT_COLS_H
#define HEM_APP_PLOT_COLS_H

#include <stddef.h>
#include <stdint.h>

/** The most columns a plot is drawn in (a plot wider than this many framebuffer pixels takes
 *  wider columns). */
#define HEM_PLOT_COLS_MAX 8192

/** Sample n of the trace in plot units (-1 .. 1 the plot's height), or a value to skip. */
typedef float (*HemPlotSample)(const void *user, uint32_t n);

/** Columns 0..cols-1 over samples 0..total-1, of which the first `have` exist. For each
 *  column with samples, lo[c] <= hi[c] in plot units; columns past the last sample get
 *  lo > hi (nothing to draw). Returns the number of columns with samples. */
int hem_plot_columns(HemPlotSample sample, const void *user, uint32_t have, uint32_t total,
                     int cols, float *lo, float *hi);

#endif
