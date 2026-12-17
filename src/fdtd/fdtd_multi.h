/*
 * One grid on several GPUs: the parts of a domain decomposition (decomp.h), one per device,
 * with the halo exchange every `halo` steps through the host. Same results as one GPU.
 */
#ifndef HEM_FDTD_MULTI_H
#define HEM_FDTD_MULTI_H

#include "fdtd/decomp.h"
#include "fdtd/fdtd_gpu.h"
#include "gpu/gpu_context.h"

typedef struct HemFdtdMulti {
    const HemFdtdSetup *s; /* the whole grid */
    HemDecomp d;
    int n;
    HemGpu gpu[HEM_DECOMP_MAX_PARTS];
    HemFdtdGpu g[HEM_DECOMP_MAX_PARTS];
    float *send[HEM_DECOMP_MAX_PARTS], *recv[HEM_DECOMP_MAX_PARTS];
    float *tmp; /* readback scratch */
    size_t tmp_size;
    uint32_t step;      /* steps done */
    uint32_t since;     /* steps since the last exchange */
    double exchange_s;  /* host time spent in exchanges */
    unsigned exchanges; /* how many */
    char error[256];
} HemFdtdMulti;

/** Devices on adapters `adapter[0..n-1]` (hem_gpu_create_device_at; negative: the default
 *  adapter, so the same GPU several times) and the grid `s` cut into n parts with `halo`
 *  ghost layers (0: choose). 0 on success, -1 with m->error set. */
int hem_fdtd_multi_init(HemFdtdMulti *m, const HemFdtdSetup *s, const HemGpuOptions *opt,
                        const int *adapter, int n, uint32_t halo);
/** Advance up to nsteps (clamped to the total) and wait. 0 on success. */
int hem_fdtd_multi_run(HemFdtdMulti *m, uint32_t nsteps);
/* Reads in the whole grid's layout (as hem_fdtd_gpu_read_*). */
int hem_fdtd_multi_read_probes(HemFdtdMulti *m, float *out);
int hem_fdtd_multi_read_ports(HemFdtdMulti *m, float *out);
int hem_fdtd_multi_read_dft(HemFdtdMulti *m, float *out);
int hem_fdtd_multi_read_fields(HemFdtdMulti *m, float *E, float *H);
int hem_fdtd_multi_read_slice(HemFdtdMulti *m, int comp, int axis, uint32_t index, float *out);
void hem_fdtd_multi_destroy(HemFdtdMulti *m);
struct HemState;
/** The run's state on every device (parts "part<i>/..."), for checkpoints. */
int hem_fdtd_multi_state_get(HemFdtdMulti *m, struct HemState *st, const char *prefix);
/** Take it back on the same number of devices. A part refused after others were restored
 *  leaves the run half restored: the caller must start it again. 0, or -1 with a message. */
int hem_fdtd_multi_state_set(HemFdtdMulti *m, const struct HemState *st, const char *prefix,
                             char *err, size_t err_size);

/** Ghost layers for a grid split along an axis with `plane` nodes per layer: balances the
 *  extra work of updating the ghosts (grows with the layers) against the exchanges' fixed
 *  cost (paid once per `halo` steps), from `latency_s` per exchange and `node_s` per node
 *  update. Between 1 and 16. */
uint32_t hem_fdtd_multi_halo_for(double latency_s, double node_s, double plane);

#endif
