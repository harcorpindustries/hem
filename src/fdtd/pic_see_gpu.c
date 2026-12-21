/*
 * Secondary electron emission on the GPU: buffers, dispatches and readback around the kernels of
 * shaders/pic_see.wgsl (a port of hem_pic_see_impact and hem_pic_see_flush in pic.c).
 *
 * - Before the push: the free-stack height and a copy of every slot's (position, species).
 * - After the push: the free-stack entries the push added are the slots it removed; each one's
 *   impact is tallied, its yield drawn, and its electrons listed; then they are stored with the
 *   free-stack protocol, with the current of their move off the surface.
 * - Tallies are integer counters, added to double totals on the host after every batch.
 */
#include "fdtd/fdtd_gpu.h"
#include "fdtd/pic.h"
#include "io/run_state.h"
#include "pic/see.h"

#include "embed/pic_see_wgsl.h"

#include "hem/hem.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SK_SNAPSHOT = 0, SK_TAG, SK_COLLECT, SK_SPAWN, SK_IDS, SK_COUNT };
#define SS_HEAD 4u /* free-stack height, pending, lost, spare */

typedef struct GpuSeeParams {
    uint32_t grid[4];
    uint32_t misc[4];
    uint32_t offs[4];
    float lo[4], hi[4];
    uint32_t walls[4];
    float jsc[4];
    float sp[HEM_MAX_SPECIES][4];
    float spw[HEM_MAX_SPECIES][4];
    float rule[2 * HEM_MAX_EMISSION_RULES][4];
} GpuSeeParams;

typedef struct HemPicSeeGpu {
    WGPUBuffer params, sbuf, state;
    WGPUComputePipeline pipe[SK_COUNT];
    WGPUBindGroup bind[SK_COUNT];
    uint32_t tally_off; /* first tally word in the state buffer */
    uint32_t words;     /* words in the state buffer */
    HemPicSeeTally tally;
} HemPicSeeGpu;

void hem_pic_see_gpu_destroy(HemFdtdGpu *g) {
    HemPicSeeGpu *m = g->pic ? g->pic->see : NULL;
    if (!m) {
        return;
    }
    for (int k = 0; k < SK_COUNT; ++k) {
        if (m->bind[k]) {
            wgpuBindGroupRelease(m->bind[k]);
        }
        if (m->pipe[k]) {
            wgpuComputePipelineRelease(m->pipe[k]);
        }
    }
    WGPUBuffer bufs[] = {m->params, m->sbuf, m->state};
    for (size_t i = 0; i < sizeof bufs / sizeof bufs[0]; ++i) {
        if (bufs[i]) {
            wgpuBufferRelease(bufs[i]);
        }
    }
    hem_pic_see_tally_free(&m->tally);
    free(m);
    g->pic->see = NULL;
}

int hem_pic_see_gpu_init(HemFdtdGpu *g, uint32_t jscale_bits) {
    HemPicGpu *pg = g->pic;
    const HemPicSetup *ps = g->s->pic;
    const SeeSetup *se = ps->see;
    HemPicSeeGpu *m = (HemPicSeeGpu *)calloc(1, sizeof *m);
    if (!m) {
        return hem_fdtd_gpu_fail(g, "out of memory (secondary emission)");
    }
    pg->see = m;
    if (hem_pic_see_tally_init(&m->tally, ps) != 0) {
        return hem_fdtd_gpu_fail(g, "out of memory (secondary emission)");
    }
    const uint64_t cap = (uint64_t)ps->max;
    /* pending electrons: a quarter of the store per step (more are counted as lost) */
    const uint64_t pcap = cap / 4u > 1024u ? cap / 4u : 1024u;
    const uint64_t table = (uint64_t)se->nspecies * (uint64_t)se->nsurf;
    m->tally_off = SS_HEAD + (uint32_t)table;
    const uint64_t words = (uint64_t)m->tally_off + 2u * table;
    if (words > 0xFFFFFFFFull ||
        hem_fdtd_gpu_check_size(g, "the emission list", (cap + 3u * pcap) * 16u) != 0 ||
        hem_fdtd_gpu_check_size(g, "the emission tallies", words * 4u) != 0) {
        if (!g->error[0]) {
            hem_fdtd_gpu_fail(g, "too many surfaces for the GPU's emission tallies");
        }
        return -1;
    }
    m->words = (uint32_t)words;
    GpuSeeParams p;
    memset(&p, 0, sizeof p);
    p.grid[0] = ps->n[0];
    p.grid[1] = ps->n[1];
    p.grid[2] = ps->n[2];
    p.grid[3] = (uint32_t)ps->nn;
    p.misc[0] = (uint32_t)cap;
    p.misc[1] = ps->periodic[0] | (ps->periodic[1] << 1) | (ps->periodic[2] << 2);
    p.misc[2] = (uint32_t)ps->npec;
    p.misc[3] = (uint32_t)ps->nspecies;
    p.offs[0] = pg->free_off;
    p.offs[1] = (uint32_t)se->nsurf;
    p.offs[2] = (uint32_t)pcap;
    p.offs[3] = se->seed;
    for (int a = 0; a < 3; ++a) {
        p.lo[a] = (float)ps->lo[a];
        p.hi[a] = (float)ps->hi[a];
        p.walls[0] |= (ps->wall_lo[a] ? 1u : 0u) << a;
        p.walls[0] |= (ps->wall_hi[a] ? 1u : 0u) << (3 + a);
    }
    p.walls[1] = m->tally_off;
    memcpy(&p.jsc[0], &jscale_bits, sizeof jscale_bits);
    for (int s = 0; s < ps->nspecies; ++s) {
        const double qw = ps->q[s] * ps->w[s];
        p.sp[s][0] = (float)(-qw / (ps->d[1] * ps->d[2] * ps->dt));
        p.sp[s][1] = (float)(-qw / (ps->d[0] * ps->d[2] * ps->dt));
        p.sp[s][2] = (float)(-qw / (ps->d[0] * ps->d[1] * ps->dt));
        p.sp[s][3] = (float)ps->m[s];
        p.spw[s][0] = (float)ps->w[s];
    }
    for (int r = 0; r < se->nrules; ++r) {
        const SeeRule *q = &se->rule[r];
        p.rule[2 * r][0] = (float)q->model;
        p.rule[2 * r][1] = (float)q->energy;
        p.rule[2 * r][2] = (float)q->gamma;
        p.rule[2 * r][3] = (float)q->yield_max;
        p.rule[2 * r + 1][0] = (float)q->energy_max_ev;
        p.rule[2 * r + 1][1] = (float)q->emit_ev;
        p.rule[2 * r + 1][2] = (float)q->electrons;
    }
    uint32_t *init = (uint32_t *)calloc((size_t)words, sizeof(uint32_t));
    if (!init) {
        return hem_fdtd_gpu_fail(g, "out of memory (secondary emission)");
    }
    for (uint64_t k = 0; k < table; ++k) {
        init[SS_HEAD + k] = (uint32_t)(se->rule_of[k] + 1);
    }
    HemGpu *gpu = g->gpu;
    const WGPUBufferUsage st = WGPUBufferUsage_Storage;
    m->params = hem_fdtd_gpu_buffer(gpu, "see-params", sizeof p, WGPUBufferUsage_Uniform, &p);
    m->sbuf = hem_fdtd_gpu_buffer(gpu, "see-list", (cap + 3u * pcap) * 16u, st, NULL);
    m->state =
        hem_fdtd_gpu_buffer(gpu, "see-state", words * 4u, st | WGPUBufferUsage_CopySrc, init);
    free(init);
    if (!m->params || !m->sbuf || !m->state) {
        return hem_fdtd_gpu_fail(g, "GPU buffer allocation failed (secondary emission)");
    }
    WGPUShaderModule mod = hem_gpu_shader_module(gpu, "pic_see", hem_embed_pic_see_wgsl);
    if (!mod) {
        return hem_fdtd_gpu_fail(g, "the emission shader did not compile");
    }
    static const char *const entry[SK_COUNT] = {"see_snapshot", "see_tag", "see_collect",
                                                "see_spawn", "see_ids"};
    for (int k = 0; k < SK_COUNT; ++k) {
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
    const HemGpuBindSpec bs[] = {{3, pg->state}, {7, m->state}};
    const HemGpuBindSpec bt[] = {{0, m->params}, {1, pg->px}, {3, pg->state}, {6, m->sbuf}};
    const HemGpuBindSpec bc[] = {{0, m->params}, {1, pg->px},  {2, pg->pu},   {3, pg->state},
                                 {5, pg->pec},   {6, m->sbuf}, {7, m->state}, {8, g->counter}};
    const HemGpuBindSpec bp[] = {{0, m->params}, {1, pg->px},  {2, pg->pu},  {3, pg->state},
                                 {4, pg->pj},    {6, m->sbuf}, {7, m->state}};
    m->bind[SK_SNAPSHOT] = hem_fdtd_gpu_bind(g, m->pipe[SK_SNAPSHOT], 0, bs, 2);
    m->bind[SK_TAG] = hem_fdtd_gpu_bind(g, m->pipe[SK_TAG], 0, bt, 4);
    m->bind[SK_COLLECT] = hem_fdtd_gpu_bind(g, m->pipe[SK_COLLECT], 0, bc, 8);
    m->bind[SK_SPAWN] = hem_fdtd_gpu_bind(g, m->pipe[SK_SPAWN], 0, bp, 7);
    const HemGpuBindSpec bi[] = {{0, m->params}, {3, pg->state}, {7, m->state}};
    m->bind[SK_IDS] = hem_fdtd_gpu_bind(g, m->pipe[SK_IDS], 0, bi, 3);
    for (int k = 0; k < SK_COUNT; ++k) {
        if (!m->bind[k]) {
            return hem_fdtd_gpu_fail(g, "emission bind group %d failed", k);
        }
    }
    return 0;
}

static void run(HemFdtdGpu *g, WGPUComputePassEncoder pass, int k, int indirect) {
    HemPicSeeGpu *m = g->pic->see;
    wgpuComputePassEncoderSetPipeline(pass, m->pipe[k]);
    wgpuComputePassEncoderSetBindGroup(pass, 0, m->bind[k], 0, NULL);
    if (indirect) {
        /* sized from the high-water mark at the start of the step (pic_args) */
        wgpuComputePassEncoderDispatchWorkgroupsIndirect(pass, g->pic->args, 0);
    } else {
        wgpuComputePassEncoderDispatchWorkgroups(pass, 1, 1, 1);
    }
}

void hem_pic_see_gpu_encode_pre(HemFdtdGpu *g, WGPUComputePassEncoder pass) {
    run(g, pass, SK_SNAPSHOT, 0);
    run(g, pass, SK_TAG, 1);
}

void hem_pic_see_gpu_encode_post(HemFdtdGpu *g, WGPUComputePassEncoder pass) {
    /* the push removes at most the slots in use, so the same size covers its free-stack
     * entries; the spawn loops over the list with that many threads */
    run(g, pass, SK_COLLECT, 1);
    run(g, pass, SK_SPAWN, 1);
    run(g, pass, SK_IDS, 0); /* the electrons' ids come before the pairs' (fdtd/pic_id.h) */
}

int hem_pic_see_gpu_after(HemFdtdGpu *g) {
    HemPicSeeGpu *m = g->pic->see;
    const SeeSetup *se = g->s->pic->see;
    const uint64_t table = (uint64_t)se->nspecies * (uint64_t)se->nsurf;
    uint32_t *w = (uint32_t *)malloc((size_t)m->words * sizeof(uint32_t));
    if (!w) {
        return hem_fdtd_gpu_fail(g, "out of memory (secondary emission)");
    }
    if (hem_fdtd_gpu_read(g, m->state, 0, (uint64_t)m->words * 4u, w) != 0) {
        free(w);
        return -1;
    }
    m->tally.extra += (double)w[2];
    for (uint64_t k = 0; k < table; ++k) {
        m->tally.imp[k] += (double)w[m->tally_off + k];
        m->tally.emi[k] += (double)w[m->tally_off + table + k];
    }
    /* the counters restart; the rule table stays */
    memset(w, 0, (size_t)m->words * sizeof(uint32_t));
    wgpuQueueWriteBuffer(g->gpu->queue, m->state, 8u, w + 2, 8u);
    wgpuQueueWriteBuffer(g->gpu->queue, m->state, (uint64_t)m->tally_off * 4u, w,
                         (size_t)(2u * table) * sizeof(uint32_t));
    free(w);
    return 0;
}

const HemPicSeeTally *hem_fdtd_gpu_pic_see(const HemFdtdGpu *g) {
    return g->pic && g->pic->see ? &g->pic->see->tally : NULL;
}

int hem_pic_see_gpu_state_get(HemFdtdGpu *g, HemState *st, const char *prefix) {
    const HemPicSeeGpu *m = g->pic->see;
    const SeeSetup *se = g->s->pic->see;
    const size_t k = (size_t)se->nsurf * (size_t)se->nspecies;
    hem_state_put_f64(st, prefix, "gpu_see_imp", m->tally.imp, k);
    hem_state_put_f64(st, prefix, "gpu_see_emi", m->tally.emi, k);
    hem_state_put_f64(st, prefix, "gpu_see_extra", &m->tally.extra, 1);
    return st->oom ? -1 : 0;
}

int hem_pic_see_gpu_state_set(HemFdtdGpu *g, const HemState *st, const char *prefix, char *err,
                              size_t en) {
    HemPicSeeGpu *m = g->pic->see;
    const SeeSetup *se = g->s->pic->see;
    const size_t k = (size_t)se->nsurf * (size_t)se->nspecies;
    memset(m->tally.imp, 0, k * sizeof(double));
    memset(m->tally.emi, 0, k * sizeof(double));
    m->tally.extra = 0.0;
    if (!hem_state_find(st, prefix, "gpu_see_imp")) {
        return 0; /* saved without emission: the tallies start at zero */
    }
    if (hem_state_check(st, prefix, "gpu_see_imp", 0, 8 * k, err, en) != 0 ||
        hem_state_check(st, prefix, "gpu_see_emi", 0, 8 * k, err, en) != 0 ||
        hem_state_check(st, prefix, "gpu_see_extra", 0, 8, err, en) != 0) {
        return -1;
    }
    (void)hem_state_get_f64(st, prefix, "gpu_see_imp", m->tally.imp, k, err, en);
    (void)hem_state_get_f64(st, prefix, "gpu_see_emi", m->tally.emi, k, err, en);
    (void)hem_state_get_f64(st, prefix, "gpu_see_extra", &m->tally.extra, 1, err, en);
    return 0;
}
