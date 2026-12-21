/*
 * Charged particles on the GPU: buffers, the per-step dispatches and readback around the
 * pic_* kernels in shaders/fdtd.wgsl (a port of the CPU reference in pic.c).
 *
 * Design:
 * - Particle slots [0, hw) of fixed-capacity arrays (particles.max). A removed particle
 *   frees its slot onto a stack that injection pops first, so there is no compaction pass;
 *   the high-water mark only grows to the most particles alive at once.
 * - The particle dispatches are indirect: a one-thread kernel sizes them from the
 *   high-water mark at the start of every step, so the host never waits for a count.
 * - Beams and particles added through the API are made on the host, with the CPU
 *   reference's random numbers, and uploaded once per batch. Emitters (space-charge-limited)
 *   need the field of the moment, so they release particles on the GPU with a counter-based
 *   random hash (the same distribution as the CPU, not the same samples).
 * - J is summed in 64-bit fixed point with integer atomics (two u32 words per edge), so the
 *   sum does not depend on the order threads arrive in and a run is reproducible bit for bit.
 *   The scale maps the largest single deposit (one particle moving one cell) to 2^24; the
 *   E update (update_e_pic) reads, applies and clears J in the same pass.
 * - Counters of removed, dropped, emitted and absorbed particles come back after every batch
 *   and are added up on the host in double precision (the GPU's 32-bit counters restart).
 */
#include "fdtd/fdtd_gpu.h"
#include "io/run_state.h"
#include "fdtd/pic.h"
#include "fdtd/pic_id.h"
#include "pic/mcc_setup.h"

#include "embed/pic_mcc_wgsl.h"

#include "hem/hem.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct GpuPicParams {
    uint32_t grid[4];
    uint32_t misc[4];
    uint32_t offs[4];
    float lo[4], hi[4], mv[4], static_e[4], static_b[4];
    uint32_t walls[4];
    uint32_t hold[4];
    float sp[HEM_MAX_SPECIES][4];
    uint32_t seed[4]; /* hash seed, J fixed-point scale and inverse, first wall-heat word */
    float wmc2[HEM_MAX_SPECIES]; /* per species: weight * mass * c^2, J */
    float heat[4];               /* wall-heat fixed-point scale (units per J), 3 spare */
} GpuPicParams;

#define STATE_HEAD 8u /* hw, free, removed, dropped, emitted, hold, saturated, next id */
#define PS_NEXT_ID 7u

static uint32_t f32_bits(float f) {
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    return u;
}

static void set_groups(HemFdtdGpu *g, WGPUComputePassEncoder pass, int k) {
    HemPicGpu *pg = g->pic;
    wgpuComputePassEncoderSetPipeline(pass, pg->pipe[k]);
    wgpuComputePassEncoderSetBindGroup(pass, 0, pg->bind0[k], 0, NULL);
    wgpuComputePassEncoderSetBindGroup(pass, 1, pg->bind1[k], 0, NULL);
}

/* A 64-wide particle kernel over `items` threads (folded into x * y past the limit). */
static void dispatch_items(HemFdtdGpu *g, WGPUComputePassEncoder pass, int k, uint64_t items) {
    const uint64_t groups = (items + 63u) / 64u;
    if (groups == 0) {
        return;
    }
    uint64_t x = groups, y = 1;
    if (groups > g->max_groups) {
        y = (groups + g->max_groups - 1u) / g->max_groups;
        x = (groups + y - 1u) / y;
    }
    set_groups(g, pass, k);
    wgpuComputePassEncoderDispatchWorkgroups(pass, (uint32_t)x, (uint32_t)y, 1);
}

static WGPUBindGroup bind_inject(HemFdtdGpu *g, int k) {
    HemPicGpu *pg = g->pic;
    const HemGpuBindSpec b1[] = {
        {0, pg->params}, {1, pg->px}, {2, pg->pu}, {6, pg->state}, {8, pg->inj}};
    const HemGpuBindSpec ids[] = {{6, pg->state}, {8, pg->inj}}; /* the id counter's kernels */
    if (k == HEM_PK_IDS_PRE || k == HEM_PK_IDS_INJECT) {
        return hem_fdtd_gpu_bind(g, pg->pipe[k], 1, ids, 2);
    }
    return hem_fdtd_gpu_bind(g, pg->pipe[k], 1, b1, 5);
}

static int make_inj(HemFdtdGpu *g, uint64_t vec4s) {
    HemPicGpu *pg = g->pic;
    if (hem_fdtd_gpu_check_size(g, "the particle injection batch", vec4s * 16u) != 0) {
        return -1;
    }
    if (pg->inj) {
        wgpuBufferRelease(pg->inj);
    }
    pg->inj = hem_fdtd_gpu_buffer(g->gpu, "pic-inject", vec4s * 16u, WGPUBufferUsage_Storage, NULL);
    pg->inj_cap = vec4s;
    static const int k_inj[4] = {HEM_PK_INJECT_PRE, HEM_PK_INJECT, HEM_PK_IDS_PRE,
                                 HEM_PK_IDS_INJECT};
    for (int i = 0; i < 4; ++i) {
        const int k = k_inj[i];
        if (pg->bind1[k]) {
            wgpuBindGroupRelease(pg->bind1[k]);
            pg->bind1[k] = NULL;
        }
        if (pg->pipe[k]) {
            pg->bind1[k] = bind_inject(g, k);
        }
    }
    return pg->inj ? 0 : -1;
}

/* ------------------------------------------------------------------ collisions with a gas */

/* shaders/pic_mcc.wgsl: kernels, the state words read back and the heat scale */
enum {
    MK_SNAPSHOT = 0,
    MK_COLLIDE,
    MK_SPAWN,
    MK_IDS,
    MK_SORT_ARGS, /* the pairs' radix sort by parent id (shaders/pic_mcc.wgsl) */
    MK_SORT_INIT,
    MK_SORT_COUNT,
    MK_SORT_SCAN,
    MK_SORT_SCATTER,
    MK_COUNT
};
#define SORT_PASSES           8 /* 4-bit digits of the 32-bit parent ids */
#define MS_COUNT_OFF          4u
#define MS_HEAT_OFF           260u
#define MS_WORDS              (MS_HEAT_OFF + 4u * HEM_MAX_SPECIES)
#define MCC_HEAT_UNITS_PER_EV 4294967296.0 /* 2^32: 2.3e-10 eV resolution, 1 MeV per collision */

typedef struct GpuMccParams {
    uint32_t misc[4];
    float gas[4];
    float sp[HEM_MAX_SPECIES][4];
    uint32_t spu[HEM_MAX_SPECIES][4];
} GpuMccParams;

typedef struct HemPicMccGpu {
    WGPUBuffer params, tab, pend, state;
    WGPUBuffer sort, blk, sargs;   /* the pairs' sort: indices, (digit, block) counts, size */
    WGPUBuffer spass[SORT_PASSES]; /* each pass's shift and half */
    WGPUComputePipeline pipe[MK_COUNT];
    WGPUBindGroup bind[MK_COUNT];
    WGPUBindGroup bcount[SORT_PASSES], bscatter[SORT_PASSES];
    int ionises;
    double threshold[HEM_MAX_SPECIES][MCC_MAX_PROCESSES]; /* eV of the inelastic processes */
    HemPicCollisions coll;                                /* totals of the batches read */
} HemPicMccGpu;

static void mcc_gpu_destroy(HemPicGpu *pg) {
    HemPicMccGpu *m = pg->mcc;
    if (!m) {
        return;
    }
    for (int k = 0; k < MK_COUNT; ++k) {
        if (m->bind[k]) {
            wgpuBindGroupRelease(m->bind[k]);
        }
        if (m->pipe[k]) {
            wgpuComputePipelineRelease(m->pipe[k]);
        }
    }
    for (int p = 0; p < SORT_PASSES; ++p) {
        if (m->bcount[p]) {
            wgpuBindGroupRelease(m->bcount[p]);
        }
        if (m->bscatter[p]) {
            wgpuBindGroupRelease(m->bscatter[p]);
        }
        if (m->spass[p]) {
            wgpuBufferRelease(m->spass[p]);
        }
    }
    WGPUBuffer bufs[] = {m->params, m->tab, m->pend, m->state, m->sort, m->blk, m->sargs};
    for (size_t i = 0; i < sizeof bufs / sizeof bufs[0]; ++i) {
        if (bufs[i]) {
            wgpuBufferRelease(bufs[i]);
        }
    }
    free(m);
    pg->mcc = NULL;
}

/* The cross-section tables, the parameters, the pair list and the kernels of the collisions. */
static int mcc_gpu_init(HemFdtdGpu *g) {
    HemPicGpu *pg = g->pic;
    const HemPicSetup *ps = g->s->pic;
    const MccSetup *ms = ps->mcc;
    HemPicMccGpu *m = (HemPicMccGpu *)calloc(1, sizeof *m);
    if (!m) {
        return hem_fdtd_gpu_fail(g, "out of memory (collisions)");
    }
    pg->mcc = m;
    GpuMccParams p;
    memset(&p, 0, sizeof p);
    /* tables: every process's head first, then the data (energies, cross-sections) */
    uint32_t nproc = 0;
    uint64_t data_vec4 = 0;
    for (int s = 0; s < ps->nspecies; ++s) {
        const MccSpecies *sp = ms->sp[s];
        for (int k = 0; sp && k < sp->nproc; ++k) {
            ++nproc;
            data_vec4 += (2u * (uint64_t)sp->proc[k].n + 3u) / 4u;
        }
    }
    const uint64_t vec4s = (uint64_t)nproc + data_vec4 + 1u;
    float *tab = (float *)calloc((size_t)vec4s * 4u, sizeof(float));
    if (!tab) {
        return hem_fdtd_gpu_fail(g, "out of memory (collisions)");
    }
    uint32_t head = 0, data = nproc;
    for (int s = 0; s < ps->nspecies; ++s) {
        const MccSpecies *sp = ms->sp[s];
        if (!sp) {
            continue;
        }
        p.spu[s][0] = head;
        p.spu[s][1] = (uint32_t)sp->nproc;
        p.spu[s][2] = ms->ion_of[s] >= 0 ? (uint32_t)ms->ion_of[s] + 1u : 0u;
        p.spu[s][3] = (uint32_t)(sp->nproc > 0 && (sp->proc[0].kind == MCC_ISOTROPIC ||
                                                   sp->proc[0].kind == MCC_CHARGE_EXCHANGE));
        p.sp[s][0] = (float)ms->prob[s];
        p.sp[s][1] = (float)sp->nu_max;
        p.sp[s][2] = (float)sp->mass;
        for (int k = 0; k < sp->nproc; ++k) {
            const MccProcess *pr = &sp->proc[k];
            const uint32_t words[4] = {(uint32_t)pr->kind, f32_bits((float)pr->threshold),
                                       (uint32_t)pr->n, data};
            memcpy(&tab[4u * head], words, sizeof words);
            for (int i = 0; i < pr->n; ++i) {
                tab[4u * data + (uint32_t)i] = (float)pr->e[i];
                tab[4u * data + (uint32_t)(pr->n + i)] = (float)pr->sigma[i];
            }
            if (pr->kind == MCC_EXCITATION || pr->kind == MCC_IONISATION) {
                m->threshold[s][k] = pr->threshold;
            }
            m->ionises |= pr->kind == MCC_IONISATION;
            data += (2u * (uint32_t)pr->n + 3u) / 4u;
            ++head;
        }
    }
    const uint64_t cap = (uint64_t)ps->max;
    const uint64_t pairs = m->ionises ? (cap + 1u) / 2u : 1u;
    p.misc[0] = (uint32_t)cap;
    p.misc[1] = pg->free_off;
    p.misc[2] = ms->seed;
    p.misc[3] = (uint32_t)pairs;
    p.gas[0] = (float)ms->gas.density;
    p.gas[1] = (float)sqrt(1.380649e-23 * ms->gas.temperature / ms->gas.mass);
    p.gas[2] = (float)ms->gas.mass;
    p.gas[3] = (float)MCC_HEAT_UNITS_PER_EV;
    HemGpu *gpu = g->gpu;
    const WGPUBufferUsage st = WGPUBufferUsage_Storage;
    if (hem_fdtd_gpu_check_size(g, "the collision tables", vec4s * 16u) != 0 ||
        hem_fdtd_gpu_check_size(g, "the ionisation pair list", pairs * 48u) != 0) {
        free(tab);
        return -1;
    }
    m->params = hem_fdtd_gpu_buffer(gpu, "mcc-params", sizeof p, WGPUBufferUsage_Uniform, &p);
    m->tab = hem_fdtd_gpu_buffer(gpu, "mcc-tables", vec4s * 16u, st, tab);
    free(tab);
    m->pend = hem_fdtd_gpu_buffer(gpu, "mcc-pairs", pairs * 48u, st, NULL);
    const uint64_t blocks = (pairs + 255u) / 256u;
    if (hem_fdtd_gpu_check_size(g, "the pairs' sort", pairs * 8u) != 0) {
        return -1;
    }
    m->sort = hem_fdtd_gpu_buffer(gpu, "mcc-sort", pairs * 8u, st, NULL);
    m->blk = hem_fdtd_gpu_buffer(gpu, "mcc-sort-blocks", blocks * 64u, st, NULL);
    m->sargs = hem_fdtd_gpu_buffer(gpu, "mcc-sort-args", 16u, st | WGPUBufferUsage_Indirect, NULL);
    for (int pass = 0; pass < SORT_PASSES; ++pass) {
        const uint32_t sp[4] = {4u * (uint32_t)pass, (uint32_t)pass & 1u, 0u, 0u};
        m->spass[pass] =
            hem_fdtd_gpu_buffer(gpu, "mcc-sort-pass", sizeof sp, WGPUBufferUsage_Uniform, sp);
        if (!m->spass[pass]) {
            return hem_fdtd_gpu_fail(g, "GPU buffer allocation failed (collisions)");
        }
    }
    m->state =
        hem_fdtd_gpu_buffer(gpu, "mcc-state", MS_WORDS * 4u, st | WGPUBufferUsage_CopySrc, NULL);
    if (!m->params || !m->tab || !m->pend || !m->state || !m->sort || !m->blk || !m->sargs) {
        return hem_fdtd_gpu_fail(g, "GPU buffer allocation failed (collisions)");
    }
    WGPUShaderModule mod = hem_gpu_shader_module(gpu, "pic_mcc", hem_embed_pic_mcc_wgsl);
    if (!mod) {
        return hem_fdtd_gpu_fail(g, "the collision shader did not compile");
    }
    static const char *const entry[MK_COUNT] = {
        "mcc_snapshot",  "mcc_collide",    "mcc_spawn",     "mcc_ids",         "mcc_sort_args",
        "mcc_sort_init", "mcc_sort_count", "mcc_sort_scan", "mcc_sort_scatter"};
    const HemGpuBindSpec b[] = {{0, m->params}, {1, pg->px},  {2, pg->pu},   {3, pg->state},
                                {4, m->tab},    {5, m->pend}, {6, m->state}, {7, g->counter}};
    for (int k = 0; k < MK_COUNT; ++k) {
        WGPUComputePipelineDescriptor pd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
        pd.label = hem_sv(entry[k]);
        pd.compute.module = mod;
        pd.compute.entryPoint = hem_sv(entry[k]);
        m->pipe[k] = wgpuDeviceCreateComputePipeline(gpu->device, &pd);
        if (!m->pipe[k]) {
            wgpuShaderModuleRelease(mod);
            return hem_fdtd_gpu_fail(g, "pipeline '%s' failed", entry[k]);
        }
    }
    wgpuShaderModuleRelease(mod);
    /* each kernel's layout holds only the bindings it uses */
    const HemGpuBindSpec bn[] = {{0, m->params}, {3, pg->state}, {6, m->state}};
    const HemGpuBindSpec bp[] = {{0, m->params}, {1, pg->px},   {2, pg->pu}, {3, pg->state},
                                 {5, m->pend},   {6, m->state}, {8, m->sort}};
    const HemGpuBindSpec ba[] = {{0, m->params}, {6, m->state}, {10, m->sargs}};
    const HemGpuBindSpec bi[] = {{0, m->params}, {6, m->state}, {8, m->sort}};
    const HemGpuBindSpec bs[] = {{0, m->params}, {6, m->state}, {9, m->blk}};
    m->bind[MK_SNAPSHOT] = hem_fdtd_gpu_bind(g, m->pipe[MK_SNAPSHOT], 0, bn, 3);
    m->bind[MK_COLLIDE] = hem_fdtd_gpu_bind(g, m->pipe[MK_COLLIDE], 0, b, 8);
    m->bind[MK_SPAWN] = hem_fdtd_gpu_bind(g, m->pipe[MK_SPAWN], 0, bp, 7);
    m->bind[MK_SORT_ARGS] = hem_fdtd_gpu_bind(g, m->pipe[MK_SORT_ARGS], 0, ba, 3);
    m->bind[MK_SORT_INIT] = hem_fdtd_gpu_bind(g, m->pipe[MK_SORT_INIT], 0, bi, 3);
    m->bind[MK_SORT_SCAN] = hem_fdtd_gpu_bind(g, m->pipe[MK_SORT_SCAN], 0, bs, 3);
    for (int pass = 0; pass < SORT_PASSES; ++pass) {
        const HemGpuBindSpec bc[] = {{0, m->params}, {5, m->pend}, {6, m->state},
                                     {8, m->sort},   {9, m->blk},  {11, m->spass[pass]}};
        m->bcount[pass] = hem_fdtd_gpu_bind(g, m->pipe[MK_SORT_COUNT], 0, bc, 6);
        m->bscatter[pass] = hem_fdtd_gpu_bind(g, m->pipe[MK_SORT_SCATTER], 0, bc, 6);
        if (!m->bcount[pass] || !m->bscatter[pass]) {
            return hem_fdtd_gpu_fail(g, "collision sort bind group %d failed", pass);
        }
    }

    m->bind[MK_IDS] = hem_fdtd_gpu_bind(g, m->pipe[MK_IDS], 0, bn, 3);
    for (int k = 0; k < MK_COUNT; ++k) {
        /* the sort's count and scatter bind per pass (bcount, bscatter) */
        if (!m->bind[k] && k != MK_SORT_COUNT && k != MK_SORT_SCATTER) {
            return hem_fdtd_gpu_fail(g, "collision bind group %d failed", k);
        }
    }
    return 0;
}

static void mcc_gpu_encode(HemFdtdGpu *g, WGPUComputePassEncoder pass) {
    HemPicGpu *pg = g->pic;
    HemPicMccGpu *m = pg->mcc;
    wgpuComputePassEncoderSetPipeline(pass, m->pipe[MK_SNAPSHOT]);
    wgpuComputePassEncoderSetBindGroup(pass, 0, m->bind[MK_SNAPSHOT], 0, NULL);
    wgpuComputePassEncoderDispatchWorkgroups(pass, 1, 1, 1);
    wgpuComputePassEncoderSetPipeline(pass, m->pipe[MK_COLLIDE]);
    wgpuComputePassEncoderSetBindGroup(pass, 0, m->bind[MK_COLLIDE], 0, NULL);
    wgpuComputePassEncoderDispatchWorkgroupsIndirect(pass, pg->args, 0);
    if (m->ionises) {
        /* the pairs sorted by parent id: eight stable passes of four bits */
        wgpuComputePassEncoderSetPipeline(pass, m->pipe[MK_SORT_ARGS]);
        wgpuComputePassEncoderSetBindGroup(pass, 0, m->bind[MK_SORT_ARGS], 0, NULL);
        wgpuComputePassEncoderDispatchWorkgroups(pass, 1, 1, 1);
        wgpuComputePassEncoderSetPipeline(pass, m->pipe[MK_SORT_INIT]);
        wgpuComputePassEncoderSetBindGroup(pass, 0, m->bind[MK_SORT_INIT], 0, NULL);
        wgpuComputePassEncoderDispatchWorkgroupsIndirect(pass, m->sargs, 0);
        for (int p = 0; p < SORT_PASSES; ++p) {
            wgpuComputePassEncoderSetPipeline(pass, m->pipe[MK_SORT_COUNT]);
            wgpuComputePassEncoderSetBindGroup(pass, 0, m->bcount[p], 0, NULL);
            wgpuComputePassEncoderDispatchWorkgroupsIndirect(pass, m->sargs, 0);
            wgpuComputePassEncoderSetPipeline(pass, m->pipe[MK_SORT_SCAN]);
            wgpuComputePassEncoderSetBindGroup(pass, 0, m->bind[MK_SORT_SCAN], 0, NULL);
            wgpuComputePassEncoderDispatchWorkgroups(pass, 1, 1, 1);
            wgpuComputePassEncoderSetPipeline(pass, m->pipe[MK_SORT_SCATTER]);
            wgpuComputePassEncoderSetBindGroup(pass, 0, m->bscatter[p], 0, NULL);
            wgpuComputePassEncoderDispatchWorkgroupsIndirect(pass, m->sargs, 0);
        }
        /* at most one pair per particle: the push's dispatch size covers the list */
        wgpuComputePassEncoderSetPipeline(pass, m->pipe[MK_SPAWN]);
        wgpuComputePassEncoderSetBindGroup(pass, 0, m->bind[MK_SPAWN], 0, NULL);
        wgpuComputePassEncoderDispatchWorkgroupsIndirect(pass, pg->args, 0);
        /* the id counter after the pairs' ids */
        wgpuComputePassEncoderSetPipeline(pass, m->pipe[MK_IDS]);
        wgpuComputePassEncoderSetBindGroup(pass, 0, m->bind[MK_IDS], 0, NULL);
        wgpuComputePassEncoderDispatchWorkgroups(pass, 1, 1, 1);
    }
}

/* After a batch: add the batch's counts and heat to the totals and clear them on the GPU. */
static int mcc_gpu_after(HemFdtdGpu *g) {
    HemPicGpu *pg = g->pic;
    HemPicMccGpu *m = pg->mcc;
    const HemPicSetup *ps = g->s->pic;
    const MccSetup *ms = ps->mcc;
    uint32_t w[MS_WORDS];
    if (hem_fdtd_gpu_read(g, m->state, 0, sizeof w, w) != 0) {
        return -1;
    }
    if (w[2] != 0) {
        HEM_WARN("collisions: %u heat values were not finite or out of range", w[2]);
    }
    for (int s = 0; s < ps->nspecies; ++s) {
        const MccSpecies *sp = ms->sp[s];
        if (!sp) {
            continue;
        }
        const double qw = HEM_QE * ms->weight[s];
        for (int k = 0; k < sp->nproc; ++k) {
            const double n = (double)w[MS_COUNT_OFF + 16u * (uint32_t)s + (uint32_t)k];
            m->coll.count[s][k] += n;
            m->coll.inelastic[s] += n * m->threshold[s][k] * qw;
        }
        const uint32_t *h = &w[MS_HEAT_OFF + 4u * (uint32_t)s];
        const double pos = (double)h[0] + 4294967296.0 * (double)h[1];
        const double neg = (double)h[2] + 4294967296.0 * (double)h[3];
        m->coll.heat[s] += (pos - neg) / MCC_HEAT_UNITS_PER_EV * qw;
    }
    memset(w, 0, sizeof w);
    wgpuQueueWriteBuffer(g->gpu->queue, m->state, 0, w, sizeof w);
    return 0;
}

int hem_fdtd_gpu_pic_collisions(const HemFdtdGpu *g, HemPicCollisions *out) {
    memset(out, 0, sizeof *out);
    if (!g->pic) {
        return -1;
    }
    if (g->pic->mcc) {
        *out = g->pic->mcc->coll;
    }
    return 0;
}

int hem_pic_gpu_init(HemFdtdGpu *g, WGPUShaderModule mod) {
    const HemFdtdSetup *s = g->s;
    const HemPicSetup *ps = s->pic;
    const WGPULimits *l = &g->gpu->limits;
    if (l->maxStorageBuffersPerShaderStage < 8 || (l->maxBindGroups && l->maxBindGroups < 2)) {
        return hem_fdtd_gpu_fail(g,
                                 "the GPU allows %u storage buffers per shader stage; particles "
                                 "need 8 (use the CPU backend)",
                                 l->maxStorageBuffersPerShaderStage);
    }
    HemPicGpu *pg = (HemPicGpu *)calloc(1, sizeof *pg);
    if (!pg) {
        return hem_fdtd_gpu_fail(g, "out of memory (particles)");
    }
    g->pic = pg;
    const uint64_t cap = (uint64_t)ps->max;
    const uint32_t nsp = (uint32_t)ps->nspecies, npec = (uint32_t)ps->npec;
    pg->abs_off = STATE_HEAD;
    pg->free_off = STATE_HEAD + (npec + 1u) * nsp;
    pg->head_words = pg->free_off;
    /* after the free stack: the wall heat, a 64-bit fixed-point sum per node (two words) */
    pg->heat_off = (uint64_t)pg->free_off + cap;
    const uint64_t state_words = pg->heat_off + 2u * (uint64_t)s->n;
    pg->state_words = state_words;
    if (cap > 0xFFFFFFF0ull || state_words > 0xFFFFFFFFull || ps->emit_cells > 0xFFFFFFFFull ||
        hem_fdtd_gpu_check_size(g, "the particle store", cap * 16u) != 0 ||
        hem_fdtd_gpu_check_size(g, "the particle state", state_words * 4u) != 0 ||
        hem_fdtd_gpu_check_size(g, "the particle current", 3ull * s->n * 4u) != 0) {
        if (!g->error[0]) {
            hem_fdtd_gpu_fail(g, "too many particles for the GPU");
        }
        return -1;
    }
    pg->host = (HemPic *)calloc(1, sizeof *pg->host);
    pg->collected = (double *)calloc((size_t)(ps->nshapes > 0 ? ps->nshapes : 1), sizeof(double));
    pg->chunk_cnt = (uint32_t *)calloc((size_t)g->batch + 1u, sizeof(uint32_t));
    if (!pg->host || !pg->collected || !pg->chunk_cnt || hem_pic_init(pg->host, ps) != 0) {
        if (pg->host && !pg->host->ps) {
            free(pg->host); /* hem_pic_init failed and cleaned up */
            pg->host = NULL;
        }
        return hem_fdtd_gpu_fail(g, "out of memory (particles)");
    }

    /* uniforms */
    GpuPicParams p;
    memset(&p, 0, sizeof p);
    p.grid[0] = s->nx;
    p.grid[1] = s->ny;
    p.grid[2] = s->nz;
    p.grid[3] = (uint32_t)s->n;
    p.misc[0] = (uint32_t)cap;
    p.misc[1] = s->periodic[0] | (s->periodic[1] << 1) | (s->periodic[2] << 2);
    p.misc[2] = npec;
    p.misc[3] = nsp;
    p.offs[0] = pg->abs_off;
    p.offs[1] = pg->free_off;
    p.offs[2] = g->max_groups;
    p.offs[3] = (uint32_t)ps->nemit;
    for (int a = 0; a < 3; ++a) {
        p.lo[a] = (float)ps->lo[a];
        p.hi[a] = (float)ps->hi[a];
        p.mv[a] = (float)(ps->dt / ps->d[a]);
        p.static_e[a] = (float)ps->static_e[a];
        p.static_b[a] = (float)ps->static_b[a];
        p.walls[0] |= (ps->wall_lo[a] ? 1u : 0u) << a;
        p.walls[0] |= (ps->wall_hi[a] ? 1u : 0u) << (3 + a);
    }
    p.mv[3] = (float)ps->dt;
    if (ps->hold_axis >= 0) {
        p.hold[0] = (uint32_t)ps->hold_axis + 1u;
        for (int a = 0; a < 3; ++a) {
            p.hold[1 + a] = a == ps->hold_axis ? ps->n[a] - 1u : ps->n[a] - ps->periodic[a];
        }
        pg->hold_items = (uint64_t)p.hold[1] * p.hold[2] * p.hold[3];
    }
    for (int sp = 0; sp < ps->nspecies; ++sp) {
        const double qw = ps->q[sp] * ps->w[sp];
        p.sp[sp][0] = (float)(-qw / (ps->d[1] * ps->d[2] * ps->dt));
        p.sp[sp][1] = (float)(-qw / (ps->d[0] * ps->d[2] * ps->dt));
        p.sp[sp][2] = (float)(-qw / (ps->d[0] * ps->d[1] * ps->dt));
        p.sp[sp][3] = (float)(0.5 * ps->q[sp] / ps->m[sp] * ps->dt);
    }
    p.seed[0] = ((uint32_t)ps->seed * 2654435761u) ^ 0x9E3779B9u;
    {
        /* fixed-point scale of J: the largest deposit factor maps to 2^24 */
        double fmax = 0.0;
        for (int sp = 0; sp < ps->nspecies; ++sp) {
            for (int a = 0; a < 3; ++a) {
                const double f = fabs((double)p.sp[sp][a]);
                fmax = f > fmax ? f : fmax;
            }
        }
        const float scale = fmax > 0.0 && isfinite(fmax) ? (float)(16777216.0 / fmax) : 1.0f;
        p.seed[1] = f32_bits(scale);
        p.seed[2] = f32_bits(1.0f / scale);
    }
    p.seed[3] = (uint32_t)pg->heat_off;
    double wmc2_max = 0.0;
    for (int sp = 0; sp < ps->nspecies && sp < HEM_MAX_SPECIES; ++sp) {
        p.wmc2[sp] = (float)(ps->w[sp] * ps->m[sp] * HEM_C0 * HEM_C0);
        wmc2_max = fmax(wmc2_max, (double)p.wmc2[sp]);
    }
    /* wall heat in fixed point: one weighted particle's rest energy (the largest) is 2^32 */
    p.heat[0] = wmc2_max > 0.0 && isfinite(wmc2_max) ? (float)(4294967296.0 / wmc2_max) : 1.0f;
    pg->heat_unit = 1.0 / (double)p.heat[0];

    const WGPUBufferUsage st = WGPUBufferUsage_Storage;
    HemGpu *gpu = g->gpu;
    pg->params = hem_fdtd_gpu_buffer(gpu, "pic-params", sizeof p, WGPUBufferUsage_Uniform, &p);
    pg->px = hem_fdtd_gpu_buffer(gpu, "pic-x", cap * 16u, st | WGPUBufferUsage_CopySrc, NULL);
    pg->pu = hem_fdtd_gpu_buffer(gpu, "pic-u", cap * 16u, st | WGPUBufferUsage_CopySrc, NULL);
    /* every buffer that changes is read back for checkpoints (CopySrc) */
    pg->ph = hem_fdtd_gpu_buffer(gpu, "pic-h", cap * 16u, st | WGPUBufferUsage_CopySrc, NULL);
    if (hem_fdtd_gpu_check_size(g, "the particle current", 6ull * s->n * 4u) != 0) {
        return -1;
    }
    pg->pj =
        hem_fdtd_gpu_buffer(gpu, "pic-j", 6ull * s->n * 4u, st | WGPUBufferUsage_CopySrc, NULL);
    pg->state =
        hem_fdtd_gpu_buffer(gpu, "pic-state", state_words * 4u, st | WGPUBufferUsage_CopySrc, NULL);
    pg->args = hem_fdtd_gpu_buffer(gpu, "pic-args", 16u,
                                   st | WGPUBufferUsage_Indirect | WGPUBufferUsage_CopySrc, NULL);
    pg->ecnt = hem_fdtd_gpu_buffer(gpu, "pic-emit-ids",
                                   (ps->emit_cells > 0 ? ps->emit_cells : 1u) * 8u, st, NULL);
    pg->carry = hem_fdtd_gpu_buffer(gpu, "pic-carry", ps->emit_cells * 4u,
                                    st | WGPUBufferUsage_CopySrc, NULL);
    {
        const uint64_t words = npec ? (s->n + 1u) / 2u : 4u;
        uint32_t *pec = (uint32_t *)calloc((size_t)words, sizeof(uint32_t));
        if (pec && npec) {
            for (uint64_t c = 0; c < s->n; ++c) {
                pec[c >> 1] |= (uint32_t)ps->pec[c] << (16u * (uint32_t)(c & 1u));
            }
        }
        pg->pec = pec ? hem_fdtd_gpu_buffer(gpu, "pic-metal", words * 4u, st, pec) : NULL;
        free(pec);
    }
    {
        const size_t n = (size_t)(ps->nemit > 0 ? ps->nemit : 1) * 12u;
        uint32_t *t = (uint32_t *)calloc(n, sizeof(uint32_t));
        for (int e = 0; t && e < ps->nemit; ++e) {
            const HemPicEmitter *em = &ps->emit[e];
            uint32_t *r = &t[12 * e];
            r[0] = (uint32_t)em->species;
            r[1] = (uint32_t)em->axis;
            r[2] = (uint32_t)(em->dir + 1);
            r[3] = em->plane;
            r[4] = em->lo[0];
            r[5] = em->lo[1];
            r[6] = em->n[0];
            r[7] = em->n[1];
            r[8] = (uint32_t)em->off;
            r[9] = f32_bits((float)em->per_field);
            r[10] = f32_bits((float)em->u0);
        }
        pg->emit = t ? hem_fdtd_gpu_buffer(gpu, "pic-emitters", n * 4u, st, t) : NULL;
        free(t);
    }
    if (!pg->params || !pg->px || !pg->pu || !pg->ph || !pg->pj || !pg->state || !pg->args ||
        !pg->carry || !pg->pec || !pg->emit || !pg->ecnt) {
        return hem_fdtd_gpu_fail(g, "GPU buffer allocation failed (particles)");
    }

    /* the loaded plasma goes up once; the host store then only collects new particles */
    HemPic *h = pg->host;
    const uint64_t n0 = (uint64_t)h->n;
    if (n0 > 0) {
        float *xs = (float *)malloc((size_t)n0 * 16u);
        float *us = (float *)malloc((size_t)n0 * 16u);
        if (!xs || !us) {
            free(xs);
            free(us);
            return hem_fdtd_gpu_fail(g, "out of memory (particles)");
        }
        for (uint64_t i = 0; i < n0; ++i) {
            for (int a = 0; a < 3; ++a) {
                xs[4 * i + a] = (float)h->x[3 * i + a];
                us[4 * i + a] = (float)h->u[3 * i + a];
            }
            xs[4 * i + 3] = (float)h->sp[i];
            us[4 * i + 3] = hem_pic_id_float(h->id[i]);
        }
        wgpuQueueWriteBuffer(gpu->queue, pg->px, 0, xs, (size_t)n0 * 16u);
        wgpuQueueWriteBuffer(gpu->queue, pg->pu, 0, us, (size_t)n0 * 16u);
        free(xs);
        free(us);
    }
    const uint32_t head[4] = {(uint32_t)n0, 0u, 0u, 0u};
    wgpuQueueWriteBuffer(gpu->queue, pg->state, 0, head, sizeof head);
    /* the GPU counts ids on from the loaded plasma (fdtd/pic_id.h) */
    pg->ids = h->next_id;
    const uint32_t next = (uint32_t)pg->ids;
    wgpuQueueWriteBuffer(gpu->queue, pg->state, 4u * PS_NEXT_ID, &next, sizeof next);
    pg->hw = n0;
    free(h->x);
    free(h->u);
    free(h->hold);
    free(h->sp);
    free(h->id);
    h->x = h->u = NULL;
    h->hold = NULL;
    h->sp = NULL;
    h->id = NULL;
    h->n = h->cap = 0;

    static const char *const entry[HEM_PK_COUNT] = {
        "pic_args",    "pic_gather_h",   "pic_push",       "pic_inject_pre",
        "pic_inject",  "pic_emit",       "pic_emit_count", "pic_emit_scan",
        "pic_ids_pre", "pic_ids_inject", "update_e_pic",   "pic_hold_sum"};
    for (int k = 0; k < HEM_PK_COUNT; ++k) {
        WGPUComputePipelineDescriptor pd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
        pd.label = hem_sv(entry[k]);
        pd.compute.module = mod;
        pd.compute.entryPoint = hem_sv(entry[k]);
        pg->pipe[k] = wgpuDeviceCreateComputePipeline(gpu->device, &pd);
        if (!pg->pipe[k]) {
            return hem_fdtd_gpu_fail(g, "pipeline '%s' failed", entry[k]);
        }
    }
    const HemGpuBindSpec eh[] = {{1, g->E}, {2, g->H}};
    const HemGpuBindSpec e1[] = {{1, g->E}};
    const HemGpuBindSpec cn[] = {{10, g->counter}};
    const HemGpuBindSpec ue[] = {{0, g->params}, {1, g->E},     {2, g->H},     {3, g->mat_e},
                                 {5, g->coef},   {11, g->prof}, {12, g->psi_e}};
    const HemGpuBindSpec a1[] = {{0, pg->params}, {6, pg->state}, {7, pg->args}};
    const HemGpuBindSpec g1[] = {{0, pg->params}, {1, pg->px}, {3, pg->ph}, {6, pg->state}};
    const HemGpuBindSpec p1[] = {{0, pg->params}, {1, pg->px},  {2, pg->pu},   {3, pg->ph},
                                 {4, pg->pj},     {5, pg->pec}, {6, pg->state}};
    const HemGpuBindSpec m1[] = {{0, pg->params}, {1, pg->px},   {2, pg->pu},   {4, pg->pj},
                                 {6, pg->state},  {9, pg->emit}, {11, pg->ecnt}};
    const HemGpuBindSpec mc[] = {{0, pg->params}, {9, pg->emit}, {10, pg->carry}, {11, pg->ecnt}};
    const HemGpuBindSpec ms[] = {{0, pg->params}, {6, pg->state}, {9, pg->emit}, {11, pg->ecnt}};
    const HemGpuBindSpec j1[] = {{0, pg->params}, {4, pg->pj}, {6, pg->state}};
    pg->bind0[HEM_PK_ARGS] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_ARGS], 0, NULL, 0);
    pg->bind1[HEM_PK_ARGS] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_ARGS], 1, a1, 3);
    pg->bind0[HEM_PK_GATHER] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_GATHER], 0, eh, 2);
    pg->bind1[HEM_PK_GATHER] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_GATHER], 1, g1, 4);
    pg->bind0[HEM_PK_PUSH] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_PUSH], 0, eh, 2);
    pg->bind1[HEM_PK_PUSH] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_PUSH], 1, p1, 7);
    pg->bind0[HEM_PK_INJECT_PRE] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_INJECT_PRE], 0, NULL, 0);
    pg->bind0[HEM_PK_INJECT] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_INJECT], 0, cn, 1);
    pg->bind0[HEM_PK_EMIT] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_EMIT], 0, cn, 1);
    pg->bind1[HEM_PK_EMIT] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_EMIT], 1, m1, 7);
    pg->bind0[HEM_PK_EMIT_COUNT] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_EMIT_COUNT], 0, e1, 1);
    pg->bind1[HEM_PK_EMIT_COUNT] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_EMIT_COUNT], 1, mc, 4);
    pg->bind0[HEM_PK_EMIT_SCAN] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_EMIT_SCAN], 0, NULL, 0);
    pg->bind1[HEM_PK_EMIT_SCAN] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_EMIT_SCAN], 1, ms, 4);
    pg->bind0[HEM_PK_IDS_PRE] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_IDS_PRE], 0, NULL, 0);
    pg->bind0[HEM_PK_IDS_INJECT] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_IDS_INJECT], 0, cn, 1);
    pg->bind0[HEM_PK_UPDATE_E] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_UPDATE_E], 0, ue, 7);
    pg->bind1[HEM_PK_UPDATE_E] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_UPDATE_E], 1, j1, 3);
    pg->bind0[HEM_PK_HOLD] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_HOLD], 0, NULL, 0);
    pg->bind1[HEM_PK_HOLD] = hem_fdtd_gpu_bind(g, pg->pipe[HEM_PK_HOLD], 1, j1, 3);
    if (make_inj(g, 2u + g->batch + 2048u) != 0) {
        return -1;
    }
    for (int k = 0; k < HEM_PK_COUNT; ++k) {
        if (!pg->bind0[k] || !pg->bind1[k]) {
            return hem_fdtd_gpu_fail(g, "particle bind group %d failed", k);
        }
    }
    if (ps->see && hem_pic_see_gpu_init(g, p.seed[1]) != 0) {
        return -1;
    }
    return ps->mcc ? mcc_gpu_init(g) : 0;
}

void hem_pic_gpu_destroy(HemFdtdGpu *g) {
    HemPicGpu *pg = g->pic;
    if (!pg) {
        return;
    }
    for (int k = 0; k < HEM_PK_COUNT; ++k) {
        if (pg->bind0[k]) {
            wgpuBindGroupRelease(pg->bind0[k]);
        }
        if (pg->bind1[k]) {
            wgpuBindGroupRelease(pg->bind1[k]);
        }
        if (pg->pipe[k]) {
            wgpuComputePipelineRelease(pg->pipe[k]);
        }
    }
    WGPUBuffer *bufs[] = {&pg->params, &pg->px,   &pg->pu,  &pg->ph,   &pg->pj,    &pg->pec,
                          &pg->state,  &pg->args, &pg->inj, &pg->emit, &pg->carry, &pg->ecnt};
    for (size_t i = 0; i < sizeof bufs / sizeof bufs[0]; ++i) {
        if (*bufs[i]) {
            wgpuBufferRelease(*bufs[i]);
        }
    }
    mcc_gpu_destroy(pg);
    hem_pic_see_gpu_destroy(g);
    if (pg->host) {
        hem_pic_free(pg->host);
        free(pg->host);
    }
    free(pg->collected);
    free(pg->chunk_cnt);
    free(pg);
    g->pic = NULL;
}

int hem_pic_gpu_prepare(HemFdtdGpu *g, uint32_t chunk) {
    HemPicGpu *pg = g->pic;
    HemPic *h = pg->host;
    memset(pg->chunk_cnt, 0, ((size_t)g->batch + 1u) * sizeof(uint32_t));
    pg->chunk_cnt[0] = (uint32_t)h->n; /* added through the API since the last batch */
    for (uint32_t i = 0; i < chunk && i < g->batch; ++i) {
        const long before = h->n;
        hem_pic_inject_beams(h, g->step + i);
        pg->chunk_cnt[1u + i] = (uint32_t)(h->n - before);
    }
    const uint64_t total = (uint64_t)h->n;
    if (total == 0) {
        return 0;
    }
    const uint64_t first = 2u + g->batch; /* header + batch + 1 entries */
    const uint64_t need = first + 2u * total;
    if (need > pg->inj_cap) {
        const uint64_t want = need > 2u * pg->inj_cap ? need : 2u * pg->inj_cap;
        if (make_inj(g, want) != 0) {
            h->n = 0;
            return -1;
        }
    }
    float *buf = (float *)calloc((size_t)need * 4u, sizeof(float));
    if (!buf) {
        h->n = 0;
        return hem_fdtd_gpu_fail(g, "out of memory (particles)");
    }
    /* integer header words are copied into the float buffer, not written through a cast
     * pointer (that would break the aliasing rules) */
    const uint32_t head[2] = {g->step, (uint32_t)first};
    memcpy(buf, head, sizeof head);
    uint32_t off = 0;
    for (uint32_t k = 0; k <= g->batch; ++k) {
        const uint32_t entry[2] = {off, pg->chunk_cnt[k]};
        memcpy(&buf[4u * (1u + k)], entry, sizeof entry);
        off += pg->chunk_cnt[k];
    }
    for (uint64_t i = 0; i < total; ++i) {
        float *a = &buf[4u * (first + 2u * i)];
        for (int c = 0; c < 3; ++c) {
            a[c] = (float)h->x[3 * i + (uint64_t)c];
            a[4 + c] = (float)h->u[3 * i + (uint64_t)c];
        }
        a[3] = (float)h->sp[i];
        a[7] = 0.0f; /* the GPU gives the id (pic_inject_entry) */
    }
    wgpuQueueWriteBuffer(g->gpu->queue, pg->inj, 0, buf, (size_t)need * 16u);
    free(buf);
    h->n = 0;
    return 0;
}

/* One thread of a counter kernel. */
static void dispatch_one(HemFdtdGpu *g, WGPUComputePassEncoder pass, int k) {
    set_groups(g, pass, k);
    wgpuComputePassEncoderDispatchWorkgroups(pass, 1, 1, 1);
}

void hem_pic_gpu_encode_pre(HemFdtdGpu *g, WGPUComputePassEncoder pass) {
    if (g->pic->chunk_cnt[0]) {
        dispatch_items(g, pass, HEM_PK_INJECT_PRE, g->pic->chunk_cnt[0]);
        dispatch_one(g, pass, HEM_PK_IDS_PRE); /* the counter after their ids */
    }
}

void hem_pic_gpu_encode_gather(HemFdtdGpu *g, WGPUComputePassEncoder pass) {
    HemPicGpu *pg = g->pic;
    set_groups(g, pass, HEM_PK_ARGS);
    wgpuComputePassEncoderDispatchWorkgroups(pass, 1, 1, 1);
    set_groups(g, pass, HEM_PK_GATHER);
    wgpuComputePassEncoderDispatchWorkgroupsIndirect(pass, pg->args, 0);
}

void hem_pic_gpu_encode_push(HemFdtdGpu *g, WGPUComputePassEncoder pass, uint32_t i) {
    HemPicGpu *pg = g->pic;
    if (pg->see) {
        hem_pic_see_gpu_encode_pre(g, pass); /* the slots' places before the push */
    }
    set_groups(g, pass, HEM_PK_PUSH);
    wgpuComputePassEncoderDispatchWorkgroupsIndirect(pass, pg->args, 0);
    if (pg->see) {
        hem_pic_see_gpu_encode_post(g, pass); /* electrons from the impacts (as pic.c) */
    }
    if (pg->mcc) {
        mcc_gpu_encode(g, pass); /* collisions with the gas, before injection (as pic.c) */
    }
    if (i < g->batch && pg->chunk_cnt[1u + i]) {
        dispatch_items(g, pass, HEM_PK_INJECT, pg->chunk_cnt[1u + i]);
        dispatch_one(g, pass, HEM_PK_IDS_INJECT);
    }
    if (g->s->pic->emit_cells) {
        /* counts, first ids in cell order (one workgroup), then the particles */
        dispatch_items(g, pass, HEM_PK_EMIT_COUNT, g->s->pic->emit_cells);
        dispatch_one(g, pass, HEM_PK_EMIT_SCAN);
        dispatch_items(g, pass, HEM_PK_EMIT, g->s->pic->emit_cells);
    }
    if (pg->hold_items) {
        dispatch_items(g, pass, HEM_PK_HOLD, pg->hold_items);
    }
}

void hem_pic_gpu_encode_update_e(HemFdtdGpu *g, WGPUComputePassEncoder pass, uint32_t gx,
                                 uint32_t gy, uint32_t gz) {
    set_groups(g, pass, HEM_PK_UPDATE_E);
    wgpuComputePassEncoderDispatchWorkgroups(pass, gx, gy, gz);
}

int hem_pic_gpu_after(HemFdtdGpu *g) {
    HemPicGpu *pg = g->pic;
    const HemPicSetup *ps = g->s->pic;
    uint32_t *w = (uint32_t *)malloc((size_t)pg->head_words * sizeof(uint32_t));
    if (!w) {
        return hem_fdtd_gpu_fail(g, "out of memory (particles)");
    }
    if (hem_fdtd_gpu_read(g, pg->state, 0, (uint64_t)pg->head_words * 4u, w) != 0) {
        free(w);
        return -1;
    }
    const uint64_t cap = (uint64_t)ps->max;
    pg->hw = w[0] < cap ? w[0] : cap;
    const int32_t fr = (int32_t)w[1];
    pg->free_n = fr > 0 ? (uint64_t)fr : 0u;
    if (pg->free_n > pg->hw) {
        pg->free_n = pg->hw;
    }
    const uint32_t next_id = w[PS_NEXT_ID];
    pg->ids += (uint64_t)(uint32_t)(next_id - (uint32_t)pg->ids);
    pg->removed += (long)w[2];
    pg->dropped += (long)w[3];
    pg->emitted += (long)w[4];
    if (w[6] && pg->saturated == 0) {
        HEM_WARN("particles: %u current deposits were out of range (non-finite particle "
                 "values?) and were clamped or dropped",
                 w[6]);
    }
    pg->saturated += (long)w[6];
    for (int row = 0; row <= ps->npec; ++row) {
        for (int s = 0; s < ps->nspecies; ++s) {
            const uint32_t n =
                w[pg->abs_off + (uint32_t)row * (uint32_t)ps->nspecies + (uint32_t)s];
            if (n == 0) {
                continue;
            }
            const double q = (double)n * ps->q[s] * ps->w[s];
            if (row == 0) {
                pg->escaped += q;
            } else {
                pg->collected[ps->pec_index[row - 1]] += q;
            }
        }
    }
    free(w);
    if ((pg->mcc && mcc_gpu_after(g) != 0) || (pg->see && hem_pic_see_gpu_after(g) != 0)) {
        return -1;
    }
    /* the counters restart; the slot counts stay */
    /* the id counter: 64 bits here, 32 on the GPU (no batch makes 2^32 particles) */
    if (pg->ids > HEM_PIC_ID_LIMIT) {
        return hem_fdtd_gpu_fail(g,
                                 "particles: the run has made more than %llu particles, the most "
                                 "that can have distinct ids; split it into shorter runs or "
                                 "make fewer macro-particles (a larger weight)",
                                 (unsigned long long)HEM_PIC_ID_LIMIT);
    }
    const size_t zeros = (size_t)(pg->head_words - 2u);
    uint32_t *z = (uint32_t *)calloc(zeros, sizeof(uint32_t));
    if (!z) {
        return hem_fdtd_gpu_fail(g, "out of memory (particles)");
    }
    z[PS_NEXT_ID - 2u] = next_id; /* the id counter stays */
    wgpuQueueWriteBuffer(g->gpu->queue, pg->state, 8u, z, zeros * sizeof(uint32_t));
    free(z);
    return 0;
}

/* Live particles in slots [0, hw): positions (grid units) and momenta. */
static long read_live(HemFdtdGpu *g, float **xs, float **us) {
    HemPicGpu *pg = g->pic;
    *xs = *us = NULL;
    const uint64_t hw = pg->hw;
    if (hw == 0) {
        return 0;
    }
    *xs = (float *)malloc((size_t)hw * 16u);
    *us = (float *)malloc((size_t)hw * 16u);
    if (!*xs || !*us || hem_fdtd_gpu_read(g, pg->px, 0, hw * 16u, *xs) != 0 ||
        hem_fdtd_gpu_read(g, pg->pu, 0, hw * 16u, *us) != 0) {
        free(*xs);
        free(*us);
        *xs = *us = NULL;
        if (!g->error[0]) {
            hem_fdtd_gpu_fail(g, "out of memory (particles)");
        }
        return -1;
    }
    return (long)hw;
}

void hem_fdtd_gpu_pic_counts(const HemFdtdGpu *g, HemPicGpuStats *out) {
    memset(out, 0, sizeof *out);
    const HemPicGpu *pg = g->pic;
    if (!pg) {
        return;
    }
    out->count = (long)(pg->hw - pg->free_n) + pg->host->n;
    out->injected = pg->host->injected + pg->emitted;
    out->removed = pg->removed;
    out->dropped = pg->host->dropped + pg->dropped;
    out->escaped_charge = pg->escaped;
}

int hem_fdtd_gpu_pic_stats(HemFdtdGpu *g, HemPicGpuStats *out) {
    memset(out, 0, sizeof *out);
    if (!g->pic) {
        return -1;
    }
    hem_fdtd_gpu_pic_counts(g, out);
    /* summed on the GPU: one float per 256 particles comes back, not every particle */
    return hem_fdtd_gpu_kinetic_energy(g, &out->kinetic_energy);
}

int hem_fdtd_gpu_pic_collected(const HemFdtdGpu *g, int object, double *charge) {
    if (!g->pic || !charge || object < 0 || object >= g->s->pic->nshapes) {
        return -1;
    }
    *charge = g->pic->collected[object];
    return 0;
}

long hem_fdtd_gpu_pic_read(HemFdtdGpu *g, float *pos, float *mom, int *species, long max) {
    if (!g->pic || max < 0) {
        return -1;
    }
    const HemPicSetup *ps = g->s->pic;
    float *xs, *us;
    const long n = read_live(g, &xs, &us);
    if (n < 0) {
        return -1;
    }
    long k = 0;
    for (long i = 0; i < n && k < max; ++i) {
        if (xs[4 * i + 3] < 0.0f) {
            continue;
        }
        for (int a = 0; a < 3; ++a) {
            if (pos) {
                pos[3 * k + a] = (float)(ps->origin[a] + (double)xs[4 * i + a] * ps->d[a]);
            }
            if (mom) {
                mom[3 * k + a] = us[4 * i + a];
            }
        }
        if (species) {
            species[k] = (int)xs[4 * i + 3];
        }
        ++k;
    }
    free(xs);
    free(us);
    return k;
}

long hem_fdtd_gpu_pic_read_ids(HemFdtdGpu *g, uint32_t *ids, long max) {
    if (!g->pic || max < 0) {
        return -1;
    }
    float *xs, *us;
    const long n = read_live(g, &xs, &us);
    if (n < 0) {
        return -1;
    }
    long k = 0;
    for (long i = 0; i < n && k < max; ++i) {
        if (xs[4 * i + 3] >= 0.0f) {
            ids[k++] = hem_pic_id_of_float(us[4 * i + 3]);
        }
    }
    free(xs);
    free(us);
    return k;
}

int hem_fdtd_gpu_pic_add(HemFdtdGpu *g, int species, const double pos[3], const double u[3]) {
    if (!g->pic) {
        return -1;
    }
    return hem_pic_add(g->pic->host, species, pos, u);
}

int hem_fdtd_gpu_pic_wall_heat(HemFdtdGpu *g, double *out, int reset) {
    HemPicGpu *pg = g->pic;
    const size_t n = (size_t)g->s->n;
    if (!pg) {
        return hem_fdtd_gpu_fail(g, "no particles");
    }
    uint32_t *raw = (uint32_t *)malloc((n ? n : 1) * 2u * sizeof(uint32_t));
    if (!raw) {
        return hem_fdtd_gpu_fail(g, "out of memory (wall heat)");
    }
    int rc = hem_fdtd_gpu_read(g, pg->state, pg->heat_off * 4u, (uint64_t)n * 8u, raw);
    for (size_t i = 0; rc == 0 && out && i < n; ++i) {
        const uint64_t v = (uint64_t)raw[2 * i] | ((uint64_t)raw[2 * i + 1] << 32);
        out[i] = (double)v * pg->heat_unit;
    }
    if (rc == 0 && reset) {
        memset(raw, 0, n * 2u * sizeof(uint32_t));
        wgpuQueueWriteBuffer(g->gpu->queue, pg->state, pg->heat_off * 4u, raw,
                             n * 2u * sizeof(uint32_t));
    }
    free(raw);
    return rc;
}

/* ------------------------------------------------------------------ run state */

/* buffers saved whole: name, buffer, bytes */
typedef struct PicPart {
    const char *name;
    WGPUBuffer b;
    uint64_t bytes;
} PicPart;

static int pic_parts(const HemFdtdGpu *g, uint64_t slots, PicPart *out) {
    const HemPicGpu *pg = g->pic;
    const PicPart parts[] = {
        {"gpu_x", pg->px, slots * 16u},
        {"gpu_u", pg->pu, slots * 16u},
        {"gpu_h", pg->ph, slots * 16u},
        {"gpu_j", pg->pj, 6ull * g->s->n * 4u},
        {"gpu_state", pg->state, pg->state_words * 4u},
        {"gpu_args", pg->args, 16u},
        {"gpu_carry", pg->carry, g->s->pic->emit_cells * 4u},
    };
    memcpy(out, parts, sizeof parts);
    return (int)(sizeof parts / sizeof parts[0]);
}

int hem_pic_gpu_state_get(HemFdtdGpu *g, HemState *st, const char *prefix) {
    HemPicGpu *pg = g->pic;
    const HemPicSetup *ps = g->s->pic;
    const uint64_t counts[6] = {pg->hw,
                                pg->free_n,
                                (uint64_t)pg->removed,
                                (uint64_t)pg->dropped,
                                (uint64_t)pg->emitted,
                                (uint64_t)pg->saturated};
    hem_state_put_u64(st, prefix, "gpu_counts", counts, 6);
    /* pu.w holds the particles' ids (fdtd/pic_id.h): the version and the 64-bit counter */
    const uint64_t ids[2] = {2u, pg->ids};
    hem_state_put_u64(st, prefix, "gpu_ids", ids, 2);
    hem_state_put_f64(st, prefix, "gpu_escaped", &pg->escaped, 1);
    hem_state_put_f64(st, prefix, "gpu_collected", pg->collected,
                      (size_t)(ps->nshapes > 0 ? ps->nshapes : 1));
    if (pg->mcc) {
        hem_state_put_f64(st, prefix, "gpu_collisions", (const double *)&pg->mcc->coll,
                          sizeof pg->mcc->coll / sizeof(double));
    }
    if (pg->see && hem_pic_see_gpu_state_get(g, st, prefix) != 0) {
        return -1;
    }
    PicPart parts[8];
    memset(parts, 0, sizeof parts);
    const int np = pic_parts(g, pg->hw, parts);
    for (int i = 0; i < np && !st->oom; ++i) {
        if (!parts[i].bytes) {
            continue;
        }
        if (hem_state_put(st, prefix, parts[i].name, 0, NULL, parts[i].bytes) != 0 ||
            hem_fdtd_gpu_read(g, parts[i].b, 0, parts[i].bytes, st->part[st->n - 1].data) != 0) {
            return -1;
        }
    }
    /* the host store: beam injection, emission carries, the random-number state */
    char pre[96];
    snprintf(pre, sizeof pre, "%shost/", prefix);
    return st->oom || hem_pic_state_get(pg->host, st, pre) != 0 ? -1 : 0;
}

int hem_pic_gpu_state_set(HemFdtdGpu *g, const HemState *st, const char *prefix, char *err,
                          size_t en) {
    HemPicGpu *pg = g->pic;
    const HemPicSetup *ps = g->s->pic;
    uint64_t counts[6];
    if (hem_state_get_u64(st, prefix, "gpu_counts", counts, 6, err, en) != 0) {
        return -1;
    }
    if (counts[0] > (uint64_t)ps->max || counts[1] > counts[0] || counts[2] > (uint64_t)LONG_MAX ||
        counts[3] > (uint64_t)LONG_MAX || counts[4] > (uint64_t)LONG_MAX ||
        counts[5] > (uint64_t)LONG_MAX) {
        snprintf(err, en, "the saved run's particle counts do not fit this scene");
        return -1;
    }
    const size_t ncol = (size_t)(ps->nshapes > 0 ? ps->nshapes : 1);
    PicPart parts[8];
    memset(parts, 0, sizeof parts);
    const int np = pic_parts(g, counts[0], parts);
    for (int i = 0; i < np; ++i) {
        if (parts[i].bytes &&
            hem_state_check(st, prefix, parts[i].name, 0, (size_t)parts[i].bytes, err, en) != 0) {
            return -1;
        }
    }
    if (hem_state_check(st, prefix, "gpu_escaped", 0, 8, err, en) != 0 ||
        hem_state_check(st, prefix, "gpu_collected", 0, 8 * ncol, err, en) != 0) {
        return -1;
    }
    /* collision totals: absent in a run saved without collisions (they start at zero) */
    const int has_coll = pg->mcc && hem_state_find(st, prefix, "gpu_collisions") != NULL;
    if (has_coll &&
        hem_state_check(st, prefix, "gpu_collisions", 0, sizeof pg->mcc->coll, err, en) != 0) {
        return -1;
    }
    /* positions and momenta of the slots in use must be finite (a NaN would spread through
     * the current); the GPU checks every index against its buffers itself */
    const HemStatePart *px = hem_state_find(st, prefix, "gpu_x");
    const HemStatePart *pu = hem_state_find(st, prefix, "gpu_u");
    const float *xs = px ? (const float *)px->data : NULL;
    const float *us = pu ? (const float *)pu->data : NULL;
    for (uint64_t i = 0; xs && us && i < 4u * counts[0]; ++i) {
        if (!isfinite(xs[i]) || !isfinite(us[i])) {
            snprintf(err, en, "the saved run has a particle that is not finite");
            return -1;
        }
    }
    char pre[96];
    snprintf(pre, sizeof pre, "%shost/", prefix);
    if (hem_pic_state_set(pg->host, st, pre, err, en) != 0 ||
        (pg->see && hem_pic_see_gpu_state_set(g, st, prefix, err, en) != 0)) {
        return -1;
    }
    /* a run saved before particles had ids holds 0 in pu.w: each slot gets its index */
    const int has_ids = hem_state_find(st, prefix, "gpu_ids") != NULL;
    uint64_t ids[2] = {0u, counts[0]};
    if (has_ids && hem_state_get_u64(st, prefix, "gpu_ids", ids, 2, err, en) != 0) {
        return -1;
    }
    for (int i = 0; i < np; ++i) {
        if (!parts[i].bytes) {
            continue;
        }
        const void *data = hem_state_find(st, prefix, parts[i].name)->data;
        float *fixed = NULL;
        if (!has_ids && strcmp(parts[i].name, "gpu_u") == 0) {
            fixed = (float *)malloc((size_t)parts[i].bytes);
            if (!fixed) {
                snprintf(err, en, "out of memory");
                return -1;
            }
            memcpy(fixed, data, (size_t)parts[i].bytes);
            for (uint64_t k = 0; k < counts[0]; ++k) {
                fixed[4u * k + 3u] = hem_pic_id_float((uint32_t)k);
            }
            data = fixed;
        }
        wgpuQueueWriteBuffer(g->gpu->queue, parts[i].b, 0, data, (size_t)parts[i].bytes);
        free(fixed);
    }
    pg->ids = ids[1];
    if (!has_ids) {
        /* a run saved before ids: the slots hold ids 0 .. hw - 1, new ones count on */
        const uint32_t next = (uint32_t)counts[0];
        wgpuQueueWriteBuffer(g->gpu->queue, pg->state, 4u * PS_NEXT_ID, &next, sizeof next);
    }
    pg->hw = counts[0];
    pg->free_n = counts[1];
    pg->removed = (long)counts[2];
    pg->dropped = (long)counts[3];
    pg->emitted = (long)counts[4];
    pg->saturated = (long)counts[5];
    (void)hem_state_get_f64(st, prefix, "gpu_escaped", &pg->escaped, 1, err, en);
    (void)hem_state_get_f64(st, prefix, "gpu_collected", pg->collected, ncol, err, en);
    if (pg->mcc) {
        memset(&pg->mcc->coll, 0, sizeof pg->mcc->coll);
        if (has_coll) {
            (void)hem_state_get_f64(st, prefix, "gpu_collisions", (double *)&pg->mcc->coll,
                                    sizeof pg->mcc->coll / sizeof(double), err, en);
        }
    }
    return 0;
}
