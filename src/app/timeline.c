#include "app/timeline.h"

#include "app/slice.h"
#include "hem/hem.h"

#include <string.h>

#include "embed/record_wgsl.h"

typedef struct RecordParams {
    uint32_t nx, ny, nz, n;
    uint32_t axis, index, w, h;
    uint32_t h_off, with_mat, pad0, pad1;
} RecordParams;

#define ALIGN  256u
#define BUDGET (256ull << 20) /* frames: at most 256 MiB of GPU memory */

static uint64_t align_up(uint64_t v) {
    return (v + ALIGN - 1) / ALIGN * ALIGN;
}

int hem_timeline_init(HemTimeline *t, HemGpu *gpu) {
    memset(t, 0, sizeof *t);
    t->gpu = gpu;
    t->axis = -1;
    t->budget = BUDGET;
    t->speed = HEM_TL_SPEED_1X;
    WGPUShaderModule m = hem_gpu_shader_module(gpu, "record", hem_embed_record_wgsl);
    if (!m) {
        return -1;
    }
    WGPUComputePipelineDescriptor cpd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
    cpd.label = hem_sv("timeline-record");
    cpd.compute.module = m;
    cpd.compute.entryPoint = hem_sv("record");
    t->pipe = wgpuDeviceCreateComputePipeline(gpu->device, &cpd);
    wgpuShaderModuleRelease(m);
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv("timeline-params");
    bd.size = sizeof(RecordParams);
    bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    t->params = wgpuDeviceCreateBuffer(gpu->device, &bd);
    return t->pipe && t->params ? 0 : -1;
}

static void release_buffers(HemTimeline *t) {
    if (t->frames) {
        wgpuBufferRelease(t->frames);
        t->frames = NULL;
    }
    if (t->mat) {
        wgpuBufferRelease(t->mat);
        t->mat = NULL;
    }
    t->frames_size = t->mat_size = 0;
}

void hem_timeline_destroy(HemTimeline *t) {
    release_buffers(t);
    if (t->params) {
        wgpuBufferRelease(t->params);
    }
    if (t->pipe) {
        wgpuComputePipelineRelease(t->pipe);
    }
    memset(t, 0, sizeof *t);
}

void hem_timeline_clear(HemTimeline *t) {
    t->count = 0;
    t->next_step = 0;
    t->axis = -1;
    t->reviewing = 0;
    t->playing = 0; /* (the speed chosen stays) */
    t->cursor = 0;
    hem_tl_marks_clear(&t->marks); /* they belong to the recording */
}

/* Size the recording for this plane and run; (re)allocate the frame buffer if needed. */
static int prepare(HemTimeline *t, const HemSim *sim, int axis, int index) {
    const HemFdtdSetup *g = &sim->setup;
    uint32_t w, h;
    hem_slice_dims(g, axis, &w, &h);
    const uint64_t plane = (uint64_t)w * h * sizeof(float);
    t->e_bytes = align_up(3 * plane);
    t->stride = 2 * t->e_bytes;
    t->h_off = (uint32_t)(t->e_bytes / sizeof(float));
    uint64_t budget = t->budget;
    if (budget > t->gpu->limits.maxBufferSize) {
        budget = t->gpu->limits.maxBufferSize;
    }
    int cap = (int)(budget / t->stride);
    cap = cap > HEM_TIMELINE_MAX_FRAMES ? HEM_TIMELINE_MAX_FRAMES : cap;
    if (cap < 2) {
        return -1; /* plane too large to record */
    }
    const uint64_t need = (uint64_t)cap * t->stride;
    if (!t->frames || t->frames_size < need) {
        release_buffers(t);
        WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
        bd.label = hem_sv("timeline-frames");
        bd.size = need;
        bd.usage = WGPUBufferUsage_Storage;
        t->frames = wgpuDeviceCreateBuffer(t->gpu->device, &bd);
        bd.label = hem_sv("timeline-materials");
        bd.size = align_up((uint64_t)w * h * sizeof(uint32_t)) + 4 * ALIGN;
        t->mat = wgpuDeviceCreateBuffer(t->gpu->device, &bd);
        if (!t->frames || !t->mat) {
            release_buffers(t);
            return -1;
        }
        t->frames_size = need;
        t->mat_size = bd.size;
    } else if (t->mat_size < (uint64_t)w * h * sizeof(uint32_t)) {
        release_buffers(t);
        return prepare(t, sim, axis, index);
    }
    t->cap = cap;
    t->w = w;
    t->h = h;
    t->axis = axis;
    t->index = index;
    t->generation = sim->generation;
    /* spread the frames over the whole run */
    t->interval = (g->steps + (uint32_t)cap - 1) / (uint32_t)cap;
    t->interval = t->interval < 1 ? 1 : t->interval;
    t->count = 0;
    t->next_step = 0;
    return 0;
}

void hem_timeline_capture(HemTimeline *t, HemSim *sim, int axis, int index) {
    if (!t->pipe || !sim->has_solver || !sim->has_setup) {
        return;
    }
    const uint32_t step = hem_sim_step_index(sim);
    const int moved = t->axis != axis || t->index != index;
    const int rebuilt = t->generation != sim->generation;
    const int rewound = t->count > 0 && step < t->step[t->count - 1];
    if (moved && !rebuilt && !rewound && t->count > 0 && sim->state != HEM_SIM_RUNNING) {
        /* looking at another plane of a paused or finished run: keep the recording, it is
         * shown again when the view comes back to its plane */
        return;
    }
    if (moved || rebuilt || rewound) {
        hem_timeline_clear(t);
        if (prepare(t, sim, axis, index) != 0) {
            return;
        }
    }
    if (t->count >= t->cap || step < t->next_step ||
        (t->count > 0 && step == t->step[t->count - 1])) {
        return;
    }
    const HemFdtdSetup *g = &sim->setup;
    RecordParams p;
    memset(&p, 0, sizeof p);
    p.nx = g->nx;
    p.ny = g->ny;
    p.nz = g->nz;
    p.n = (uint32_t)g->n;
    p.axis = (uint32_t)axis;
    p.index = (uint32_t)index;
    p.w = t->w;
    p.h = t->h;
    p.h_off = t->h_off;
    p.with_mat = t->count == 0 ? 1u : 0u;
    wgpuQueueWriteBuffer(t->gpu->queue, t->params, 0, &p, sizeof p);

    WGPUBindGroupLayout bl = wgpuComputePipelineGetBindGroupLayout(t->pipe, 0);
    WGPUBindGroupEntry e[6];
    for (int i = 0; i < 6; ++i) {
        WGPUBindGroupEntry z = WGPU_BIND_GROUP_ENTRY_INIT;
        e[i] = z;
        e[i].binding = (uint32_t)i;
    }
    e[0].buffer = t->params;
    e[0].size = sizeof(RecordParams);
    e[1].buffer = sim->solver.E;
    e[1].size = wgpuBufferGetSize(sim->solver.E);
    e[2].buffer = sim->solver.H;
    e[2].size = wgpuBufferGetSize(sim->solver.H);
    e[3].buffer = sim->solver.mat_e;
    e[3].size = wgpuBufferGetSize(sim->solver.mat_e);
    e[4].buffer = t->frames;
    e[4].offset = (uint64_t)t->count * t->stride;
    e[4].size = t->stride;
    e[5].buffer = t->mat;
    e[5].size = t->mat_size;
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    d.layout = bl;
    d.entryCount = 6;
    d.entries = e;
    WGPUBindGroup bind = wgpuDeviceCreateBindGroup(t->gpu->device, &d);
    wgpuBindGroupLayoutRelease(bl);
    if (!bind) {
        return;
    }
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(t->gpu->device, NULL);
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, NULL);
    wgpuComputePassEncoderSetPipeline(pass, t->pipe);
    wgpuComputePassEncoderSetBindGroup(pass, 0, bind, 0, NULL);
    wgpuComputePassEncoderDispatchWorkgroups(pass, (t->w + 15u) / 16u, (t->h + 15u) / 16u, 1);
    wgpuComputePassEncoderEnd(pass);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(t->gpu->queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    wgpuComputePassEncoderRelease(pass);
    wgpuCommandEncoderRelease(enc);
    wgpuBindGroupRelease(bind);

    t->step[t->count++] = step;
    t->next_step = step + t->interval;
}

void hem_timeline_seek(HemTimeline *t, int i) {
    if (t->count == 0) {
        return;
    }
    t->cursor = i < 0 ? 0 : (i >= t->count ? t->count - 1 : i);
    t->reviewing = 1;
}

void hem_timeline_live(HemTimeline *t) {
    t->reviewing = 0;
    t->playing = 0;
}

const char *const hem_timeline_speed_names[HEM_TL_SPEEDS] = {"0.25x", "1x",     "4x",
                                                             "16x",   "30 fps", "60 fps"};

double hem_timeline_fps(int speed) {
    static const double fps[HEM_TL_SPEEDS] = {7.5, 30.0, 120.0, 480.0, 30.0, 60.0};
    return speed >= 0 && speed < HEM_TL_SPEEDS ? fps[speed] : 30.0;
}

int hem_timeline_frame_at_step(const HemTimeline *t, uint32_t step) {
    return hem_tl_frame_at_step(t->step, t->count, step);
}

void hem_timeline_update(HemTimeline *t, double dt, double fps) {
    if (!t->playing || !t->reviewing) {
        return;
    }
    int first, last;
    const int looping = hem_tl_loop_frames(&t->marks, t->step, t->count, &first, &last);
    t->play_acc += dt * fps;
    while (t->play_acc >= 1.0) {
        t->play_acc -= 1.0;
        const int next = hem_tl_play_next(t->cursor, t->count, looping, first, last);
        if (next < 0) {
            t->playing = 0; /* stop on the last frame */
            t->play_acc = 0.0;
            break;
        }
        t->cursor = next;
    }
}

void hem_timeline_play(HemTimeline *t) {
    if (t->count < 1) {
        return;
    }
    int first, last;
    const int looping = hem_tl_loop_frames(&t->marks, t->step, t->count, &first, &last);
    hem_timeline_seek(t, hem_tl_play_from(t->reviewing ? t->cursor : t->count - 1, t->reviewing,
                                          t->count, looping, first, last));
    t->playing = 1;
    t->play_acc = 0.0;
}

int hem_timeline_at(const HemTimeline *t) {
    return t->count < 1 ? -1 : (t->reviewing ? t->cursor : t->count - 1);
}

int hem_timeline_set_in_here(HemTimeline *t) {
    const int at = hem_timeline_at(t);
    if (at < 0) {
        return -1;
    }
    hem_tl_set_in(&t->marks, t->step[at]);
    return 0;
}

int hem_timeline_set_out_here(HemTimeline *t) {
    const int at = hem_timeline_at(t);
    if (at < 0) {
        return -1;
    }
    hem_tl_set_out(&t->marks, t->step[at]);
    return 0;
}

int hem_timeline_marker_here(HemTimeline *t, int add) {
    const int at = hem_timeline_at(t);
    if (at < 0) {
        return -1;
    }
    if (add) {
        return hem_tl_marker_add(&t->marks, t->step[at]) < 0 ? -1 : 0;
    }
    hem_tl_marker_remove(&t->marks, t->step[at]);
    return 0;
}

int hem_timeline_go_marker(HemTimeline *t, int dir) {
    const int at = hem_timeline_at(t);
    uint32_t to;
    if (at < 0 || !hem_tl_marker_near(&t->marks, t->step[at], dir, &to)) {
        return 0;
    }
    t->playing = 0;
    hem_timeline_seek(t, hem_tl_frame_at_step(t->step, t->count, to));
    return 1;
}

uint32_t hem_timeline_snap(const HemTimeline *t, uint32_t step) {
    return t->count < 1 ? step : t->step[hem_tl_frame_at_step(t->step, t->count, step)];
}
