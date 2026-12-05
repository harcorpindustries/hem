#include "gpu/gpu_selftest.h"

#include "hem/hem.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "embed/selftest_wgsl.h"

int hem_gpu_selftest(HemGpu *gpu, uint32_t count) {
    int rc = -1;
    const size_t bytes = (size_t)count * sizeof(float);
    float *host = (float *)malloc(bytes);
    float *back = (float *)malloc(bytes);
    if (!host || !back) {
        free(host);
        free(back);
        return -1;
    }
    for (uint32_t i = 0; i < count; ++i) {
        host[i] = (float)i * 0.5f;
    }

    WGPUShaderModule mod = hem_gpu_shader_module(gpu, "selftest", hem_embed_selftest_wgsl);
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv("selftest-data");
    bd.size = bytes;
    bd.usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst;
    WGPUBuffer data = wgpuDeviceCreateBuffer(gpu->device, &bd);
    bd.label = hem_sv("selftest-staging");
    bd.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
    WGPUBuffer staging = wgpuDeviceCreateBuffer(gpu->device, &bd);

    WGPUComputePipelineDescriptor pd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
    pd.label = hem_sv("selftest-pipeline");
    pd.compute.module = mod;
    pd.compute.entryPoint = hem_sv("main");
    WGPUComputePipeline pipe = wgpuDeviceCreateComputePipeline(gpu->device, &pd);

    WGPUBindGroupLayout bgl = wgpuComputePipelineGetBindGroupLayout(pipe, 0);
    WGPUBindGroupEntry be = WGPU_BIND_GROUP_ENTRY_INIT;
    be.binding = 0;
    be.buffer = data;
    be.offset = 0;
    be.size = bytes;
    WGPUBindGroupDescriptor bgd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bgd.layout = bgl;
    bgd.entryCount = 1;
    bgd.entries = &be;
    WGPUBindGroup bg = wgpuDeviceCreateBindGroup(gpu->device, &bgd);

    wgpuQueueWriteBuffer(gpu->queue, data, 0, host, bytes);

    WGPUCommandEncoderDescriptor ed = WGPU_COMMAND_ENCODER_DESCRIPTOR_INIT;
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu->device, &ed);
    WGPUComputePassDescriptor cpd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, &cpd);
    wgpuComputePassEncoderSetPipeline(pass, pipe);
    wgpuComputePassEncoderSetBindGroup(pass, 0, bg, 0, NULL);
    wgpuComputePassEncoderDispatchWorkgroups(pass, (count + 63u) / 64u, 1, 1);
    wgpuComputePassEncoderEnd(pass);
    wgpuCommandEncoderCopyBufferToBuffer(enc, data, 0, staging, 0, bytes);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(gpu->queue, 1, &cmd);

    if (hem_gpu_map_read(gpu, staging, 0, bytes, back) == 0) {
        uint32_t bad = 0;
        for (uint32_t i = 0; i < count; ++i) {
            float expect = host[i] * 2.0f + 1.0f;
            if (fabsf(back[i] - expect) > 1e-5f * fabsf(expect) + 1e-6f) {
                if (bad < 5) {
                    HEM_FAIL("selftest: [%u] got %g expected %g", i, (double)back[i],
                             (double)expect);
                }
                ++bad;
            }
        }
        if (bad == 0) {
            HEM_INFO("selftest: compute kernel OK (%u elements)", count);
            rc = 0;
        } else {
            HEM_FAIL("selftest: %u / %u mismatches", bad, count);
        }
    }

    wgpuCommandBufferRelease(cmd);
    wgpuComputePassEncoderRelease(pass);
    wgpuCommandEncoderRelease(enc);
    wgpuBindGroupRelease(bg);
    wgpuBindGroupLayoutRelease(bgl);
    wgpuComputePipelineRelease(pipe);
    wgpuBufferRelease(staging);
    wgpuBufferRelease(data);
    if (mod) {
        wgpuShaderModuleRelease(mod);
    }
    free(host);
    free(back);
    return rc;
}
