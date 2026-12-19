/*
 * FDTD solver core: Yee grid setup shared by the CPU reference and GPU solvers.
 *
 * Grid layout: nodes (i, j, k) with i in [0, nx), linear index c = i + nx*(j + ny*k).
 * Field component locations (in cell units):
 *   Ex (i+1/2, j, k)   Ey (i, j+1/2, k)   Ez (i, j, k+1/2)
 *   Hx (i, j+1/2, k+1/2)   Hy (i+1/2, j, k+1/2)   Hz (i+1/2, j+1/2, k)
 * Field storage: E = [Ex | Ey | Ez], H = [Hx | Hy | Hz], each block n = nx*ny*nz floats.
 *
 * CPML (CFS, Roden & Gedney 2000): the grid is extended by `pml_lo/pml_hi` cells on CPML
 * faces. Each axis a has 1-D profiles (b, a, 1/kappa, 0) for integer (E-derivative) and
 * half-integer (H-derivative) positions, stored as vec4 in `pml_prof`:
 *   [Ex-axis nx | Ey-axis ny | Ez-axis nz | Hx-axis nx | Hy-axis ny | Hz-axis nz]
 * Auxiliary psi fields live in slabs of width W_a = 2*np_a + 1 along axis a covering both
 * sides (slot(i) = i for i < np, np + i + np + 1 - n for i >= n-1-np). Slab sizes
 *   Sx = Wx*ny*nz, Sy = nx*Wy*nz, Sz = nx*ny*Wz  (0 when np_a == 0)
 * psiE = [Ey_x | Ez_x | Ex_y | Ez_y | Ex_z | Ey_z],  psiH = [Hy_x | Hz_x | Hx_y | Hz_y | Hx_z |
 * Hy_z] where X_a is the psi for the a-derivative in the X update.
 */
#ifndef HEM_FDTD_H
#define HEM_FDTD_H

#include <stddef.h>
#include <stdint.h>

#include "hem/scene.h"

struct HemPicSetup;
struct HemPic;

/* A DFT monitor on a rectangle of a grid plane. Data layout:
 *   [freq][slot 0..ncomp-1][re, im][cell],  cell = u + w * v,
 * with (u, v) in-plane node indices relative to (u0, v0) (slice convention: normal x -> (y, z),
 * y -> (x, z), z -> (x, y)). Each slot records one field component, optionally on the plane
 * one node below (code bit 3), which the NF2FF transform uses to centre H on the face. */
#define HEM_MON_MAX_COMP  6
#define HEM_MON_CODE_PREV 8u /* slot reads plane index - 1 */
typedef struct HemFdtdMonitor {
    char name[HEM_NAME_MAX];
    uint32_t axis, index, w, h, nfreq;
    uint32_t u0, v0;
    uint32_t ncomp;
    uint32_t code[HEM_MON_MAX_COMP]; /* bits 0..2: component 0..5 (Ex..Hz), bit 3: previous plane */
    int internal;                    /* created for NF2FF; not written as a user monitor */
    int photon;                      /* photon detector (slots as NF2FF faces): not a DFT plane */
    double photons;                  /* photon detector: events to sample */
    uint32_t seed;                   /* photon detector: sampling seed */
    uint64_t offset;                 /* first float in the DFT buffer */
    double freq[HEM_MAX_DFT_FREQS];
} HemFdtdMonitor;

/* probe index flag: field lives in the H array */
#define HEM_PROBE_H_FLAG 0x80000000u

typedef struct HemFdtdSetup {
    uint32_t nx, ny, nz;
    uint64_t n; /* nodes per component */
    double dx, dy, dz, dt;
    double origin[3];
    uint32_t steps;

    /* CPML */
    uint32_t pml_lo[3], pml_hi[3]; /* PML cells on the low / high face of each axis */
    uint32_t np[3];                /* slab half-width per axis (max of lo, hi), 0 = none */
    uint64_t slab[3];              /* Sx, Sy, Sz */
    uint64_t psi_count;            /* floats per psi buffer = 2 (Sx + Sy + Sz) */
    float *pml_prof;               /* 2 (nx + ny + nz) vec4 */

    /* periodic axes: node n-1 mirrors node 0 */
    uint32_t periodic[3];

    /* A part of a larger grid (decomp.h): node i of this grid is node i + goff[a] of a grid
     * with gn[a] nodes along axis a, which decides the CPML slots. gn 0: this whole grid. */
    uint32_t goff[3], gn[3];

    /* TFSF plane wave (axis-aligned). Field points are addressed with doubled coordinates
     * X2 = 2 * node + stagger; the total-field region is tf_lo2 <= X2 <= tf_hi2 per axis. */
    int tfsf;
    int32_t tf_lo2[3], tf_hi2[3];
    int32_t tf_face_lo[3], tf_face_hi[3]; /* node index of each face, -1 if absent */
    uint32_t tf_rlo[3], tf_rhi[3];        /* node range covered by the correction kernels */
    uint32_t pw_axis, pw_e, pw_h;
    int32_t pw_dir;
    float pw_hsign;
    uint32_t inc_len, inc_off, inc_src; /* 1-D incident grid */
    float inc_ce, inc_ch;               /* dt / (eps0 ds), dt / (mu0 ds) */
    float *inc_wave;                    /* [steps] hard-source value at (n+1) dt */

    /* Dispersive media (ADE): one entry per E node in a dispersive material.
     * P^{n+1} = C1 P^n + C2 P^{n-1} + C3 E^n per pole; E^{n+1} -= Cb (sum dP) / dt. */
    uint32_t ndisp;
    uint32_t *disp_idx; /* index into E (component block included) */
    uint32_t *disp_mat; /* material index */
    float *pole_tab;    /* [material][pole 0..3] (C1, C2, C3, 0) */

    /* NF2FF: indices of the six face monitors (x-, x+, y-, y+, z-, z+) and box nodes */
    int nf2ff;
    uint32_t ff_mon[6];
    int32_t ff_lo[3], ff_hi[3];

    /* Lumped ports: each port has its own conductive material entry (coef index
     * port_mat[p]); excited ports add source terms to src_*; the port voltage is
     * port_scale[p] * sum of E over its edges (edges listed in port_edge). */
    uint32_t nport;
    uint32_t *port_edge;
    uint32_t nport_edge;
    uint32_t port_off[HEM_MAX_PORTS], port_cnt[HEM_MAX_PORTS], port_mat[HEM_MAX_PORTS];
    float port_scale[HEM_MAX_PORTS];
    double port_z[HEM_MAX_PORTS];
    int port_excited[HEM_MAX_PORTS];
    char port_name[HEM_MAX_PORTS][HEM_NAME_MAX];

    /* DFT plane monitors */
    uint32_t nmon;
    HemFdtdMonitor *mon;
    uint64_t dft_count; /* floats */
    uint32_t dft_every; /* accumulate every N steps, ending on the last (dft_decim.h); >= 1 */
    int preview;        /* the scene asks for 16-bit field storage (HEM_PRECISION_PREVIEW) */

    /* packed material indices per node: byte 0/1/2 = x/y/z component */
    uint32_t *mat_e;
    uint32_t *mat_h;
    /* per material: (Ca, Cb, Da, Db) */
    float *coef;
    uint32_t n_coef;
    /* bits per index in the GPU copy of mat_e / mat_h (mat_pack.c): 0 chooses the fewest that
     * hold n_coef entries (the default); 1, 2, 5 or 8 forces that width where it fits */
    uint32_t mat_bits;

    uint32_t nsrc;
    uint32_t *src_idx; /* index into E (component block offset included) */
    float *src_wave;   /* [step * nsrc + s], pre-scaled E increment */

    uint32_t nprobe;
    uint32_t *probe_idx; /* index into E, or into H with HEM_PROBE_H_FLAG */
    HemComponent *probe_comp;
    char (*probe_name)[HEM_NAME_MAX];

    /* Conformal PEC (Dey-Mittra): H faces cut by a curved PEC surface. After the standard H
     * update each listed face gets H += sum_t coef_t * E[edge_t], which replaces the plain
     * curl with the contour integral over the open part of the face divided by its open area.
     * Layout per face (HEM_CONF_STRIDE words): H index (component block included), four E
     * indices, four f32 coefficients stored as bits. */
    uint32_t nconf;
    uint32_t *conf;
    uint32_t conf_edges;   /* PEC edges reopened because part of them lies outside the metal */
    uint32_t conf_clamped; /* faces whose open area was raised for stability */
    uint32_t nwire;        /* thin wires (their faces are part of the table above) */
    double courant;        /* Courant factor in use (lowered for thin wires) */

    /* charged particles (pic.h), NULL without particles */
    struct HemPicSetup *pic;
} HemFdtdSetup;

#define HEM_CONF_STRIDE 9u

/** Painter's-order material index at a point (vacuum when no shape contains it). */
uint32_t hem_fdtd_material_at(const HemScene *scene, const double p[3]);
/** Update coefficients (Ca, Cb, Da, Db) of a material for time step dt. */
void hem_fdtd_material_coefficients(const HemMaterial *m, double dt, float out[4]);
/** Thin wires and sheets: edge materials and wire face corrections, merged into the face
 *  table. Runs after the conformal pass. 0 on success. */
int hem_fdtd_build_thin(const HemScene *scene, HemFdtdSetup *o, char *err, size_t err_size);
/** Largest stable Courant factor for the scene's thin wires (1 when there are none). */
double hem_fdtd_thin_courant_limit(const HemScene *scene);
/** Build the conformal PEC face table (no-op unless scene->conformal). 0 on success. */
int hem_fdtd_build_conformal(const HemScene *scene, HemFdtdSetup *o, char *err, size_t err_size);

/** Discretise a validated scene. 0 on success. */
int hem_fdtd_setup_build(const HemScene *scene, HemFdtdSetup *out, char *err, size_t err_size);
void hem_fdtd_setup_free(HemFdtdSetup *s);

/** Nearest node indices for a field component at a physical position. */
void hem_fdtd_node_for(const HemFdtdSetup *s, HemComponent comp, const double pos[3],
                       uint32_t ijk[3]);
/** Physical position of a component node. */
void hem_fdtd_node_pos(const HemFdtdSetup *s, HemComponent comp, uint32_t i, uint32_t j, uint32_t k,
                       double pos[3]);

/** Bytes of GPU memory the solver needs (fields + materials + tables). */
uint64_t hem_fdtd_setup_gpu_bytes(const HemFdtdSetup *s);

/** GPU layout of mat_e / mat_h (mat_pack.c): `bits` per component index (1, 2, 5 or 8), three
 *  per node, 2^log2 nodes per 32-bit word. bits 8, log2 0 is the setup's own layout. */
typedef struct HemMatPack {
    uint32_t bits, log2;
} HemMatPack;
/** The narrowest layout that holds `n_coef` entries, or `force_bits` (1, 2, 5, 8) where it
 *  holds them; 0 = choose. */
HemMatPack hem_mat_pack_for(uint32_t n_coef, uint32_t force_bits);
/** The layout of this setup's GPU copy. */
static inline HemMatPack hem_fdtd_mat_pack(const HemFdtdSetup *s) {
    return hem_mat_pack_for(s->n_coef, s->mat_bits);
}
/** 32-bit words holding `n` nodes in layout `f`. */
uint64_t hem_mat_pack_words(HemMatPack f, uint64_t n);
/** Pack `n` setup words (`ids`) into hem_mat_pack_words(f, n) words of `out`. -1 when an index
 *  does not fit in f.bits (out is then not valid). */
int hem_mat_pack(HemMatPack f, const uint32_t *ids, uint64_t n, uint32_t *out);
/** Node `c`'s setup word (byte 0/1/2 = x/y/z index) from packed `words`. */
uint32_t hem_mat_unpack(HemMatPack f, const uint32_t *words, uint64_t c);

/* ------------------------------------------------------------ CPU reference */

/** Slab slot along an axis with n nodes and half-width np; -1 outside the PML slabs. */
static inline long hem_pml_slot(uint32_t i, uint32_t n, uint32_t np) {
    if (np == 0) {
        return -1;
    }
    if (i < np) {
        return (long)i;
    }
    if (i + np + 1 >= n) {
        return (long)(np + i + np + 1 - n);
    }
    return -1;
}

/** CPML slab slot of local node i along axis a (global position when the setup is a part of
 *  a larger grid, see goff / gn); -1 outside the PML. */
static inline long hem_pml_slot_at(const HemFdtdSetup *s, int a, uint32_t i) {
    const uint32_t n[3] = {s->nx, s->ny, s->nz};
    return s->gn[a] ? hem_pml_slot(i + s->goff[a], s->gn[a], s->np[a])
                    : hem_pml_slot(i, n[a], s->np[a]);
}

/** Total-field test for a doubled coordinate (used by the TFSF corrections). */
static inline int hem_tfsf_inside(const HemFdtdSetup *s, const int32_t x2[3]) {
    return x2[0] >= s->tf_lo2[0] && x2[0] <= s->tf_hi2[0] && x2[1] >= s->tf_lo2[1] &&
           x2[1] <= s->tf_hi2[1] && x2[2] >= s->tf_lo2[2] && x2[2] <= s->tf_hi2[2];
}

typedef struct HemFdtdCpu {
    const HemFdtdSetup *s;
    float *E, *H;
    float *psiE, *psiH;
    float *inc_e, *inc_h; /* 1-D incident grid */
    float *disp_p;        /* [entry][pole][P^n, P^{n-1}] */
    float *disp_dp;       /* [entry] sum over poles of P^{n+1} - P^n */
    float *port_v;        /* [step][port] port voltages */
    float *dft;
    float *probe_out; /* [step * nprobe + p] */
    uint32_t step;
    struct HemPic *pic;   /* charged particles, NULL without */
    float *J;             /* particle current density on the E edges (3 n), A/m^2 */
    struct HemPool *pool; /* threads for the field and particle loops, NULL: serial */
} HemFdtdCpu;

int hem_fdtd_cpu_init(HemFdtdCpu *cpu, const HemFdtdSetup *s);
struct HemState;
/** The run's state for a checkpoint (io/run_state.h): the step, every array that changes as
 *  it runs, and the particles; parts named `prefix` + ... */
int hem_fdtd_cpu_state_get(const HemFdtdCpu *cpu, struct HemState *st, const char *prefix);
/** Take a saved state back; every part is checked against this setup first, so a refused
 *  state changes nothing. 0, or -1 with a message. */
int hem_fdtd_cpu_state_set(HemFdtdCpu *cpu, const struct HemState *st, const char *prefix,
                           char *err, size_t err_size);
/** Advance up to `nsteps` steps (clamped to the configured total). */
void hem_fdtd_cpu_run(HemFdtdCpu *cpu, uint32_t nsteps);
void hem_fdtd_cpu_free(HemFdtdCpu *cpu);

#endif
