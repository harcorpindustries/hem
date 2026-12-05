/*
 * FDTD solver core: Yee grid setup shared by the CPU reference and GPU solvers.
 *
 * Grid layout: nodes (i, j, k) with i in [0, nx), linear index c = i + nx*(j + ny*k).
 * Field component locations (in cell units):
 *   Ex (i+1/2, j, k)   Ey (i, j+1/2, k)   Ez (i, j, k+1/2)
 *   Hx (i, j+1/2, k+1/2)   Hy (i+1/2, j, k+1/2)   Hz (i+1/2, j+1/2, k)
 * Field storage: E = [Ex | Ey | Ez], H = [Hx | Hy | Hz], each block n = nx*ny*nz floats.
 */
#ifndef HEM_FDTD_H
#define HEM_FDTD_H

#include <stddef.h>
#include <stdint.h>

#include "hem/scene.h"

/* probe index flag: field lives in the H array */
#define HEM_PROBE_H_FLAG 0x80000000u

typedef struct HemFdtdSetup {
    uint32_t nx, ny, nz;
    uint64_t n; /* nodes per component */
    double dx, dy, dz, dt;
    double origin[3];
    uint32_t steps;

    /* packed material indices per node: byte 0/1/2 = x/y/z component */
    uint32_t *mat_e;
    uint32_t *mat_h;
    /* per material: (Ca, Cb, Da, Db) */
    float *coef;
    uint32_t n_coef;

    uint32_t nsrc;
    uint32_t *src_idx; /* index into E (component block offset included) */
    float *src_wave;   /* [step * nsrc + s], pre-scaled E increment */

    uint32_t nprobe;
    uint32_t *probe_idx; /* index into E, or into H with HEM_PROBE_H_FLAG */
    HemComponent *probe_comp;
    char (*probe_name)[HEM_NAME_MAX];
} HemFdtdSetup;

/** Discretise a validated scene. 0 on success. */
int hem_fdtd_setup_build(const HemScene *scene, HemFdtdSetup *out, char *err, size_t err_size);
void hem_fdtd_setup_free(HemFdtdSetup *s);

/** Nearest node indices for a field component at a physical position. */
void hem_fdtd_node_for(const HemFdtdSetup *s, HemComponent comp, const double pos[3],
                       uint32_t ijk[3]);
/** Physical position of a component node. */
void hem_fdtd_node_pos(const HemFdtdSetup *s, HemComponent comp, uint32_t i, uint32_t j,
                       uint32_t k, double pos[3]);

/** Bytes of GPU memory the solver needs (fields + materials + tables). */
uint64_t hem_fdtd_setup_gpu_bytes(const HemFdtdSetup *s);

/* ------------------------------------------------------------ CPU reference */

typedef struct HemFdtdCpu {
    const HemFdtdSetup *s;
    float *E, *H;
    float *probe_out; /* [step * nprobe + p] */
    uint32_t step;
} HemFdtdCpu;

int hem_fdtd_cpu_init(HemFdtdCpu *cpu, const HemFdtdSetup *s);
/** Advance up to `nsteps` steps (clamped to the configured total). */
void hem_fdtd_cpu_run(HemFdtdCpu *cpu, uint32_t nsteps);
void hem_fdtd_cpu_free(HemFdtdCpu *cpu);

#endif
