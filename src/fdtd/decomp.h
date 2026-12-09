/*
 * Domain decomposition for running one grid on several GPUs.
 *
 * The grid is cut into slabs along one axis (the longest one that is not periodic). Each part
 * owns the nodes [own_lo, own_hi) along that axis and holds `halo` extra layers of its
 * neighbours' nodes on each inner side (the ghost layers): its local grid is [a, b). A part
 * updates its whole local grid every step exactly as the single grid would, but the ghost
 * layers lose one layer of validity per step at their outer edge (that edge has no neighbour
 * locally), so after `halo` steps only the owned nodes are still exact. Then the parts swap
 * the state of `halo` layers on each inner side (E, H, the CPML psi of those cells and the
 * dispersive polarisation), and every local node is exact again. The results are the single
 * grid's, bit for bit.
 *
 * What lives on which part:
 *   - CPML: profiles are sliced; psi slots follow the global position (HemFdtdSetup.goff, gn).
 *   - plane wave: the 1-D incident grid is replicated (each part computes the same values) and
 *     the TF/SF box is shifted into local coordinates;
 *   - sources, dispersive nodes, conformal faces, materials: on every part whose local grid
 *     holds them (ghost layers included), so the ghosts evolve as the single grid's do;
 *   - probes, lumped ports, DFT monitors: only on the part that owns them (a monitor plane
 *     that crosses the cut is split; the host puts the pieces back together);
 *   - charged particles: not supported across parts (a clear error).
 * Lumped ports never straddle a cut: the cuts move to avoid them.
 */
#ifndef HEM_FDTD_DECOMP_H
#define HEM_FDTD_DECOMP_H

#include "fdtd/fdtd.h"

#include <stddef.h>
#include <stdint.h>

#define HEM_DECOMP_MAX_PARTS 16
#define HEM_DECOMP_MAX_HALO  64

/* State arrays a halo entry refers to (HemDecompHalo.kind). */
enum {
    HEM_HALO_E = 0,
    HEM_HALO_H,
    HEM_HALO_PSI_E,
    HEM_HALO_PSI_H,
    HEM_HALO_DISP_P,
    HEM_HALO_KINDS
};

/* Words of state, in a fixed order: entry t of one part's send list towards a neighbour is
 * entry t of that neighbour's receive list from this part. */
typedef struct HemDecompHalo {
    uint32_t count;   /* entries */
    uint32_t n_lower; /* the first n_lower go to / come from the part below, the rest above */
    uint32_t *kind;   /* HEM_HALO_* */
    uint32_t *index;  /* word in that array of this part's local grid */
} HemDecompHalo;

typedef struct HemDecompPart {
    uint32_t own_lo, own_hi; /* owned global nodes along the axis */
    uint32_t a, b;           /* local grid: global nodes [a, b) along the axis */
    HemFdtdSetup setup;      /* the local grid */
    /* outputs kept here, local order -> global index */
    uint32_t *probe_g;
    uint32_t *port_g;
    uint32_t *mon_g;           /* global monitor of each local monitor */
    uint32_t *mon_du, *mon_dv; /* global in-plane cell of the local monitor's cell (0, 0) */
    HemDecompHalo send, recv;
} HemDecompPart;

typedef struct HemDecomp {
    int parts;
    int axis;      /* the cut axis */
    uint32_t halo; /* ghost layers per inner side = steps between exchanges */
    HemDecompPart part[HEM_DECOMP_MAX_PARTS];
} HemDecomp;

/** Cut `g` into `parts` slabs with `halo` ghost layers and build every part's local grid and
 *  halo lists. 0 on success; -1 with a message (particles, all axes periodic, a grid too
 *  thin for that many parts, out of memory). */
int hem_decomp_build(const HemFdtdSetup *g, int parts, uint32_t halo, HemDecomp *d, char *err,
                     size_t err_size);
void hem_decomp_free(HemDecomp *d);

/** Owner of global node `q` along the cut axis. */
int hem_decomp_owner(const HemDecomp *d, uint32_t q);

/** Copy part p's packed send words (send.count floats, in send-list order) into its
 *  neighbours' packed receive buffers: recv[p - 1] gets the lower n_lower words, recv[p + 1]
 *  the rest, each at the place its receive list expects. */
void hem_decomp_route(const HemDecomp *d, float *const *send, float *const *recv);

/** Gather / scatter a part's halo words from / into its state arrays (indexed by HEM_HALO_*;
 *  entries for an absent array are never listed). Used by the CPU (and to check the GPU). */
void hem_decomp_gather(const HemDecompHalo *h, float *const *arrays, float *out);
void hem_decomp_scatter(const HemDecompHalo *h, float *const *arrays, const float *in);

/** Put the parts' outputs back in the global layout: probe rows (steps * nprobe), port rows
 *  (steps * nport), DFT data (dft_count floats) and fields (3 n floats each). `part_*[p]` is
 *  part p's local array. Rows past `steps` are not touched. */
void hem_decomp_merge_probes(const HemDecomp *d, const HemFdtdSetup *g, uint32_t steps,
                             const float *const *part_rows, float *out);
void hem_decomp_merge_ports(const HemDecomp *d, const HemFdtdSetup *g, uint32_t steps,
                            const float *const *part_rows, float *out);
void hem_decomp_merge_dft(const HemDecomp *d, const HemFdtdSetup *g, const float *const *part_dft,
                          float *out);
void hem_decomp_merge_field(const HemDecomp *d, const HemFdtdSetup *g, const float *const *part_f,
                            float *out);

#endif
