/*
 * GPU FDTD solver: WGSL compute kernels driven through wgpu-native.
 */
#ifndef HEM_FDTD_GPU_H
#define HEM_FDTD_GPU_H

#include "fdtd/fdtd.h"
#include "gpu/gpu_context.h"

enum {
    HEM_K_UPDATE_H = 0,
    HEM_K_UPDATE_E,
    HEM_K_SOURCES,
    HEM_K_RECORD, /* probes and port voltages */
    HEM_K_SYNC_H,
    HEM_K_SYNC_E,
    HEM_K_TFSF_H,
    HEM_K_TFSF_E,
    HEM_K_INC_H,
    HEM_K_INC_E,
    HEM_K_DFT,
    HEM_K_DISP_PRE,
    HEM_K_DISP_POST,
    HEM_K_CONFORMAL,
    HEM_K_PACK_X,
    HEM_K_UPDATE_H_TILED, /* the field updates through workgroup memory (HEM_GPU_TILING) */
    HEM_K_UPDATE_E_TILED,
    HEM_K_HALO_PACK, /* multi-GPU halo exchange (decomp.h); bound by hem_fdtd_gpu_halo_init */
    HEM_K_HALO_UNPACK,
    HEM_K_COUNT
};

/* Built-in workgroup shape of the field updates (update_h, update_e): x is the unit-stride
 * axis, so a wide x reads whole rows at once. Each GPU is tuned once for a faster shape
 * (fdtd_tune.h); HEM_FIELD_WG="x,y,z" overrides it (benchmarks). */
#define HEM_FIELD_WG_X 8u
#define HEM_FIELD_WG_Y 8u
#define HEM_FIELD_WG_Z 4u

/* Particle kernels (the pic_* entry points in fdtd.wgsl). */
enum {
    HEM_PK_ARGS = 0,
    HEM_PK_GATHER,
    HEM_PK_PUSH,
    HEM_PK_INJECT_PRE,
    HEM_PK_INJECT,
    HEM_PK_EMIT,
    HEM_PK_EMIT_COUNT, /* pic_emit_count: the particles each emitter cell releases */
    HEM_PK_EMIT_SCAN,  /* pic_emit_scan: their first ids, in cell order */
    HEM_PK_IDS_PRE,    /* pic_ids_pre, pic_ids_inject: the id counter after an injection */
    HEM_PK_IDS_INJECT,
    HEM_PK_UPDATE_E, /* update_e_pic: the E update with the particle current */
    HEM_PK_HOLD,
    HEM_PK_COUNT
};

struct HemPic;
struct HemPicCollisions;
typedef struct HemGpuReduce HemGpuReduce; /* gpu_reduce.c */

/* Charged particles on the GPU (pic_gpu.c). The particle arrays live on the GPU; beams and
 * particles added through the API are made on the host (with the CPU reference's random
 * numbers) and uploaded once per batch; the counters come back after each batch. */
typedef struct HemPicGpu {
    WGPUBuffer params, px, pu, ph, pj, pec, state, args, inj, emit, carry;
    WGPUBuffer ecnt;  /* emitter cells: particles released this step, then their first id */
    uint64_t ids;     /* particle ids handed out so far (fdtd/pic_id.h); 32 bits on the GPU */
    uint64_t inj_cap; /* vec4 entries the injection buffer holds */
    WGPUComputePipeline pipe[HEM_PK_COUNT];
    WGPUBindGroup bind0[HEM_PK_COUNT], bind1[HEM_PK_COUNT];
    struct HemPic *host;  /* host store: beam injection state, particles waiting to go up */
    uint32_t *chunk_cnt;  /* particles made on the host per batch entry (batch + 1) */
    uint32_t abs_off;     /* first absorbed counter in the state buffer */
    uint32_t free_off;    /* first free-stack entry */
    uint64_t heat_off;    /* first word of the wall heat (two words per node: 64-bit fixed point) */
    double heat_unit;     /* J per unit of the wall heat */
    uint32_t head_words;  /* state words read back after each batch */
    uint64_t hw, free_n;  /* slots in use and free slots, as of the last read */
    uint64_t hold_items;  /* edges in the held-voltage region (0: none) */
    uint64_t state_words; /* words in the state buffer */
    long removed, dropped, emitted;
    long saturated;           /* current deposits clamped to the fixed-point range */
    double escaped;           /* C */
    double *collected;        /* [scene objects] C */
    struct HemPicMccGpu *mcc; /* collisions with a gas (shaders/pic_mcc.wgsl), NULL without */
    struct HemPicSeeGpu *see; /* secondary emission (shaders/pic_see.wgsl), NULL without */
} HemPicGpu;

typedef struct HemFdtdGpu {
    HemGpu *gpu;
    const HemFdtdSetup *s;
    WGPUBuffer params, E, H, mat_e, mat_h, coef, src_idx, src_wave, probe_idx, probe_out, counter;
    WGPUBuffer prof, psi_e, psi_h;
    WGPUBuffer inc_e, inc_h, inc_wave, dft;
    WGPUBuffer disp_idx, disp_mat, pole_tab, disp_p, disp_dp;
    WGPUBuffer port_edge, port_tab, port_v;
    WGPUBuffer conf;
    WGPUBuffer phasor;          /* DFT phasors of the current batch (see fdtd.wgsl) */
    float *phasor_host;         /* its host copy */
    double *phasor_freq;        /* distinct monitor frequencies, Hz */
    uint32_t phasor_nf;         /* how many */
    WGPUBuffer pack, pack_args; /* x-plane slice packing */
    WGPUBuffer staging;         /* readback buffer, kept between reads */
    uint64_t staging_size;
    uint32_t wg[3];     /* field update workgroup shape */
    int tiling;         /* field updates through workgroup memory (8 x 8 x 4) */
    int half;           /* E and H stored as 16-bit floats, H as 256 H (the preview precision) */
    HemMatPack mat;     /* layout of mat_e / mat_h on the GPU (mat_pack.c) */
    WGPUBuffer mon_tab; /* every DFT monitor (one dispatch, z = monitor) */
    /* multi-GPU halo exchange: (kind, word) lists, the packed words (sent, then received)
     * and each pass's (count, first word) */
    WGPUBuffer halo_idx_send, halo_idx_recv, halo_buf, halo_arg_send, halo_arg_recv;
    uint32_t halo_send, halo_recv;
    uint32_t mon_gx, mon_gy;      /* workgroups covering the largest monitor */
    uint32_t dispatches_per_step; /* GPU dispatches of the last step encoded */
    WGPUComputePipeline pipe[HEM_K_COUNT];
    WGPUBindGroup bind[HEM_K_COUNT];
    uint32_t step;
    uint32_t batch;         /* steps encoded per command buffer */
    uint32_t max_groups;    /* workgroups per dispatch dimension */
    unsigned long err_mark; /* device error count when this solver last checked */
    char error[256];        /* why init, run or a readback failed */
    HemPicGpu *pic;         /* charged particles, NULL without */
    HemGpuReduce *red;      /* reductions and samples (gpu_reduce.c), made on first use */
    int e2;                 /* sum E^2 at every node after each step (gpu_reduce.c) */
    uint32_t e2_steps;      /* steps summed since hem_fdtd_gpu_e2_start */
} HemFdtdGpu;

/** IEEE 754 binary16 to binary32 and back (round to nearest even), for the preview
 *  precision's 16-bit field storage. */
float hem_half_to_float(uint16_t h);
uint16_t hem_float_to_half(float f);
/** Why the preview precision is not used for this setup (it runs at full precision), or
 *  NULL when it is: only fields driven by plane waves, where a test shows its accuracy. */
const char *hem_fdtd_preview_refusal(const HemFdtdSetup *s);
/** `wgsl` (fdtd.wgsl or reduce.wgsl) with 16-bit field storage (malloc'd). */
char *hem_fdtd_half_variant(const char *wgsl);
/** `wgsl` (fdtd.wgsl or reduce.wgsl) reading material indices in layout `f` (malloc'd). */
char *hem_fdtd_mat_variant(const char *wgsl, HemMatPack f);

/** -1 on failure with the reason in g->error (kept after the cleanup). */
int hem_fdtd_gpu_init(HemFdtdGpu *g, HemGpu *gpu, const HemFdtdSetup *s);
/** Encode and submit up to `nsteps` steps (clamped to the total). Does not wait. -1 when the
 *  device reported an error or was lost (reason in g->error): the results are not valid. */
int hem_fdtd_gpu_run(HemFdtdGpu *g, uint32_t nsteps);
struct HemState;
/** The run's state for a checkpoint (io/run_state.h; parts named as the CPU solver's): waits
 *  for the GPU and reads every array that changes as it runs, and the particles. -1 with the
 *  reason in g->error. */
int hem_fdtd_gpu_state_get(HemFdtdGpu *g, struct HemState *st, const char *prefix);
/** Upload a saved state; every part is checked against this setup first, so a refused state
 *  changes nothing. 0, or -1 with a message. */
int hem_fdtd_gpu_state_set(HemFdtdGpu *g, const struct HemState *st, const char *prefix, char *err,
                           size_t err_size);
/** Wait for the GPU, then copy probe samples [steps * nprobe] into `out`. */
int hem_fdtd_gpu_read_probes(HemFdtdGpu *g, float *out);
/** Wait for the GPU, then copy E and H (3n floats each) into host arrays. */
int hem_fdtd_gpu_read_fields(HemFdtdGpu *g, float *E, float *H);
/** Wait for the GPU, then copy one plane of field component `comp` (0..5), normal to `axis`
 *  at node `index`, into out[u + w * v] (u, v: the other two axes in x, y, z order). */
int hem_fdtd_gpu_read_slice(HemFdtdGpu *g, int comp, int axis, uint32_t index, float *out);
/** Wait for the GPU, then copy port voltages [steps * nport]. */
int hem_fdtd_gpu_read_ports(HemFdtdGpu *g, float *out);
/** Wait for the GPU, then copy the DFT monitor buffer (setup->dft_count floats). */
int hem_fdtd_gpu_read_dft(HemFdtdGpu *g, float *out);
void hem_fdtd_gpu_destroy(HemFdtdGpu *g);

/* Multi-GPU halo exchange (decomp.h): the state words this part sends and receives, as
 * (kind, word) lists. 0 on success. */
int hem_fdtd_gpu_halo_init(HemFdtdGpu *g, const uint32_t *send_kind, const uint32_t *send_word,
                           uint32_t n_send, const uint32_t *recv_kind, const uint32_t *recv_word,
                           uint32_t n_recv);
/** Encode and submit the gather of the send words (returns at once). */
int hem_fdtd_gpu_halo_pack(HemFdtdGpu *g);
/** Wait for the gather and copy the n_send words to `out`. */
int hem_fdtd_gpu_halo_read(HemFdtdGpu *g, float *out);
/** Upload n_recv words and scatter them into the state arrays (returns at once). */
int hem_fdtd_gpu_halo_unpack(HemFdtdGpu *g, const float *in);

/* Particles on the GPU (pic_gpu.c). */
typedef struct HemPicGpuStats {
    long count, injected, removed, dropped;
    double kinetic_energy, escaped_charge;
} HemPicGpuStats;
/** Totals; the kinetic energy is summed on the GPU (waits for it). -1 on error. */
int hem_fdtd_gpu_pic_stats(HemFdtdGpu *g, HemPicGpuStats *out);
/** The totals the host already holds (no GPU work, no wait); kinetic_energy is left 0. */
void hem_fdtd_gpu_pic_counts(const HemFdtdGpu *g, HemPicGpuStats *out);
/** Kinetic energy (J) particles carried into metal since the start or the last reset, at the
 *  nearest node: out[node] for every node (NULL: only reset). Summed in float on the GPU. Waits
 *  for it. 0 or -1. */
int hem_fdtd_gpu_pic_wall_heat(HemFdtdGpu *g, double *out, int reset);
/** Totals of the collisions with the gas, as of the last batch (no GPU work). -1 without
 *  particles. */
int hem_fdtd_gpu_pic_collisions(const HemFdtdGpu *g, struct HemPicCollisions *out);
/** Charge collected by scene object `object`, C. -1 without particles or no such object. */
int hem_fdtd_gpu_pic_collected(const HemFdtdGpu *g, int object, double *charge);
/** Copy up to `max` live particles: positions in m, momenta gamma v, species. -1 on error. */
long hem_fdtd_gpu_pic_read(HemFdtdGpu *g, float *pos, float *mom, int *species, long max);
/** The ids of up to `max` live particles, in the order of hem_fdtd_gpu_pic_read. -1 on error. */
long hem_fdtd_gpu_pic_read_ids(HemFdtdGpu *g, uint32_t *ids, long max);
/** Queue a particle (position m, momentum gamma v); it enters before the next step. 0 when
 *  queued, -1 when outside the particle region or in metal. */
int hem_fdtd_gpu_pic_add(HemFdtdGpu *g, int species, const double pos[3], const double u[3]);

/* Reductions and samples on the GPU (gpu_reduce.c). The *_submit calls queue the work and
 * return at once, so a caller can read the result back asynchronously (HemReadback) from
 * hem_fdtd_gpu_reduce_buffer() / hem_fdtd_gpu_pic_sample_buffer(); the other calls wait. */
/** Partial sums of the particles' kinetic energy (when `kinetic` and there are particles),
 *  then of the field energy (when `field`): n_kin floats, then n_field floats. 0 or -1. */
int hem_fdtd_gpu_reduce_submit(HemFdtdGpu *g, int kinetic, int field, uint32_t *n_kin,
                               uint32_t *n_field);
WGPUBuffer hem_fdtd_gpu_reduce_buffer(const HemFdtdGpu *g);
/** J from the partial sums (kinetic: plus the particles still queued on the host). */
double hem_fdtd_gpu_reduce_kinetic(const HemFdtdGpu *g, const float *partials, uint32_t n_kin);
double hem_fdtd_gpu_reduce_field(const HemFdtdGpu *g, const float *partials, uint32_t n_field);
/** An even sample of at most `max` particle slots, two vec4 each (position in grid units and
 *  species, momentum); *count slots, free ones included. 0 or -1. */
int hem_fdtd_gpu_pic_sample_submit(HemFdtdGpu *g, uint32_t max, uint32_t *count);
WGPUBuffer hem_fdtd_gpu_pic_sample_buffer(const HemFdtdGpu *g);
/** Live particles of a read-back sample: positions in m, momenta, species. -1 on error. */
long hem_fdtd_gpu_pic_sample_decode(const HemFdtdGpu *g, const float *raw, uint32_t count,
                                    float *pos, float *mom, int *species, long max);
/** Field energy and kinetic energy (J) summed on the GPU; these wait for it. 0 or -1. */
int hem_fdtd_gpu_field_energy(HemFdtdGpu *g, double *out);
int hem_fdtd_gpu_kinetic_energy(HemFdtdGpu *g, double *out);
/** Start summing E^2 at every E node after each step (the sums start from zero); the fields
 *  stay on the GPU. 0 or -1. */
int hem_fdtd_gpu_e2_start(HemFdtdGpu *g);
/** Encode one summing pass (hem_fdtd_gpu_run calls it after each step while g->e2 is set). */
void hem_fdtd_gpu_e2_encode(HemFdtdGpu *g, WGPUComputePassEncoder pass);
/** Wait for the GPU and read the sums: out[comp * n + node], 3n doubles. 0 or -1. */
int hem_fdtd_gpu_e2_read(HemFdtdGpu *g, double *out);
void hem_fdtd_gpu_reduce_destroy(HemFdtdGpu *g);

/* ---- shared by fdtd_gpu.c and pic_gpu.c ---- */
typedef struct HemGpuBindSpec {
    uint32_t binding;
    WGPUBuffer buffer;
} HemGpuBindSpec;
WGPUBuffer hem_fdtd_gpu_buffer(HemGpu *gpu, const char *label, uint64_t size, WGPUBufferUsage usage,
                               const void *data);
int hem_fdtd_gpu_fail(HemFdtdGpu *g, const char *fmt, ...);
int hem_fdtd_gpu_check_size(HemFdtdGpu *g, const char *what, uint64_t bytes);
WGPUBindGroup hem_fdtd_gpu_bind(HemFdtdGpu *g, WGPUComputePipeline pipe, uint32_t group,
                                const HemGpuBindSpec *spec, size_t count);
int hem_fdtd_gpu_read(HemFdtdGpu *g, WGPUBuffer src, uint64_t offset, uint64_t bytes, void *dst);
/* secondary emission hooks called by pic_gpu.c (pic_see_gpu.c); jscale_bits: the f32 bits of
 * the J fixed-point scale */
struct HemPicSeeTally;
int hem_pic_see_gpu_init(HemFdtdGpu *g, uint32_t jscale_bits);
void hem_pic_see_gpu_destroy(HemFdtdGpu *g);
void hem_pic_see_gpu_encode_pre(HemFdtdGpu *g, WGPUComputePassEncoder pass);
void hem_pic_see_gpu_encode_post(HemFdtdGpu *g, WGPUComputePassEncoder pass);
int hem_pic_see_gpu_after(HemFdtdGpu *g);
int hem_pic_see_gpu_state_get(HemFdtdGpu *g, struct HemState *st, const char *prefix);
int hem_pic_see_gpu_state_set(HemFdtdGpu *g, const struct HemState *st, const char *prefix,
                              char *err, size_t err_size);
/** The emission tallies as of the last batch (no GPU work), or NULL without emission. */
const struct HemPicSeeTally *hem_fdtd_gpu_pic_see(const HemFdtdGpu *g);
/* particle hooks called by fdtd_gpu.c */
int hem_pic_gpu_init(HemFdtdGpu *g, WGPUShaderModule mod);
int hem_pic_gpu_state_get(HemFdtdGpu *g, struct HemState *st, const char *prefix);
int hem_pic_gpu_state_set(HemFdtdGpu *g, const struct HemState *st, const char *prefix, char *err,
                          size_t err_size);
void hem_pic_gpu_destroy(HemFdtdGpu *g);
/** Upload the host-made particles of the next `chunk` steps. 0, or -1 (reason in g->error). */
int hem_pic_gpu_prepare(HemFdtdGpu *g, uint32_t chunk);
void hem_pic_gpu_encode_pre(HemFdtdGpu *g, WGPUComputePassEncoder pass);
void hem_pic_gpu_encode_gather(HemFdtdGpu *g, WGPUComputePassEncoder pass);
void hem_pic_gpu_encode_push(HemFdtdGpu *g, WGPUComputePassEncoder pass, uint32_t i);
void hem_pic_gpu_encode_update_e(HemFdtdGpu *g, WGPUComputePassEncoder pass, uint32_t gx,
                                 uint32_t gy, uint32_t gz);
/** Read the counters back after a batch. 0 or -1. */
int hem_pic_gpu_after(HemFdtdGpu *g);

#endif
