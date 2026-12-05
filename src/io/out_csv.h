#ifndef HEM_IO_OUT_CSV_H
#define HEM_IO_OUT_CSV_H

#include "fdtd/fdtd.h"

/** Write probe time series: step,time_s,<probe>... One row per step. 0 on success. */
int hem_write_probes_csv(const char *path, const HemFdtdSetup *s, const float *probe_out,
                         uint32_t steps);

#endif
