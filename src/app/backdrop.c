#include "app/backdrop.h"

#include "app/theme.h"
#include "app/welcome_bg.h"
#include "hem/hem.h"

#include <string.h>

#include "embed/backdrop_wgsl.h"

typedef struct BackdropUniforms {
    float resolution[2];
    float time;
    float effects;
    float origin[2];
    float pad[2];
    float welcome[4]; /* 1 the welcome background, the display scale, its time */
    float ring[4];    /* the ripples: radius, spacing, width */
    float pal[HEM_WELCOME_PALETTE][4];
} BackdropUniforms;

int hem_backdrop_init(HemBackdrop *b, HemGpu *gpu, WGPUTextureFormat format) {
    memset(b, 0, sizeof *b);
    WGPUShaderModule mod = hem_gpu_shader_module(gpu, "backdrop", hem_embed_backdrop_wgsl);
    if (!mod) {
        return -1;
    }

    WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
    target.format = format;
    target.writeMask = WGPUColorWriteMask_All;

    WGPUFragmentState fs = WGPU_FRAGMENT_STATE_INIT;
    fs.module = mod;
    fs.entryPoint = hem_sv("fs_main");
    fs.targetCount = 1;
    fs.targets = &target;

    WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    pd.label = hem_sv("backdrop-pipeline");
    pd.vertex.module = mod;
    pd.vertex.entryPoint = hem_sv("vs_main");
    pd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    pd.multisample.count = 1;
    pd.multisample.mask = 0xFFFFFFFFu;
    pd.fragment = &fs;
    b->pipeline = wgpuDeviceCreateRenderPipeline(gpu->device, &pd);
    wgpuShaderModuleRelease(mod);
    if (!b->pipeline) {
        HEM_FAIL("backdrop: pipeline creation failed");
        return -1;
    }

    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv("backdrop-uniforms");
    bd.size = sizeof(BackdropUniforms);
    bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    b->uniforms = wgpuDeviceCreateBuffer(gpu->device, &bd);

    b->layout = wgpuRenderPipelineGetBindGroupLayout(b->pipeline, 0);
    WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
    e.binding = 0;
    e.buffer = b->uniforms;
    e.size = sizeof(BackdropUniforms);
    WGPUBindGroupDescriptor bgd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bgd.layout = b->layout;
    bgd.entryCount = 1;
    bgd.entries = &e;
    b->bind_group = wgpuDeviceCreateBindGroup(gpu->device, &bgd);
    return 0;
}

void hem_backdrop_update(HemBackdrop *b, HemGpu *gpu, float width, float height, float time,
                         int effects) {
    hem_backdrop_update_rect(b, gpu, 0.0f, 0.0f, width, height, time, effects);
}

void hem_backdrop_update_rect(HemBackdrop *b, HemGpu *gpu, float x, float y, float width,
                              float height, float time, int effects) {
    BackdropUniforms u;
    u.origin[0] = x;
    u.origin[1] = y;
    u.pad[0] = b->radius;
    u.pad[1] = b->plain ? 1.0f : 0.0f;
    u.resolution[0] = width;
    u.resolution[1] = height;
    u.time = time;
    u.effects = effects ? 1.0f : 0.0f;
    u.welcome[0] = b->welcome ? 1.0f : 0.0f;
    u.welcome[1] = b->welcome_scale;
    u.welcome[2] = (float)b->welcome_t;
    u.welcome[3] = 0.0f;
    u.ring[0] = HEM_UI_WELCOME_RING_R;
    u.ring[1] = HEM_UI_WELCOME_RING_GAP;
    u.ring[2] = HEM_UI_WELCOME_RING_W;
    u.ring[3] = 0.0f;
    hem_welcome_palette(u.pal);
    wgpuQueueWriteBuffer(gpu->queue, b->uniforms, 0, &u, sizeof u);
}

void hem_backdrop_draw(HemBackdrop *b, WGPURenderPassEncoder pass) {
    wgpuRenderPassEncoderSetPipeline(pass, b->pipeline);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, b->bind_group, 0, NULL);
    wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
}

void hem_backdrop_destroy(HemBackdrop *b) {
    if (b->bind_group) {
        wgpuBindGroupRelease(b->bind_group);
    }
    if (b->layout) {
        wgpuBindGroupLayoutRelease(b->layout);
    }
    if (b->uniforms) {
        wgpuBufferRelease(b->uniforms);
    }
    if (b->pipeline) {
        wgpuRenderPipelineRelease(b->pipeline);
    }
    memset(b, 0, sizeof *b);
}
