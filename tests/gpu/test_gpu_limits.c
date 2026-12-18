/*
 * The device gets the adapter's own buffer and workgroup limits, not the portable defaults:
 * large grids fit in one buffer wherever the GPU allows it (Apple silicon shares the system
 * memory with the GPU), and kernels can use the adapter's largest workgroups.
 */
#include "hem_test.h"

#include "gpu/gpu_context.h"

#include <string.h>

static void test_limits(void) {
    HemGpu gpu;
    memset(&gpu, 0, sizeof gpu);
    HemGpuOptions opt;
    hem_gpu_options_from_env(&opt);
    if (hem_gpu_create_instance(&gpu, &opt) != 0 || hem_gpu_create_device(&gpu, &opt, NULL) != 0) {
        CHECK(0);
        hem_gpu_destroy(&gpu);
        return;
    }
    WGPULimits a = WGPU_LIMITS_INIT, d = WGPU_LIMITS_INIT;
    CHECK(wgpuAdapterGetLimits(gpu.adapter, &a) == WGPUStatus_Success);
    CHECK(wgpuDeviceGetLimits(gpu.device, &d) == WGPUStatus_Success);
    printf("  %s: buffer %llu MiB, storage binding %llu MiB, uniform binding %llu KiB, "
           "workgroup %u x %u x %u\n",
           gpu.adapter_name, (unsigned long long)(d.maxBufferSize >> 20),
           (unsigned long long)(d.maxStorageBufferBindingSize >> 20),
           (unsigned long long)(d.maxUniformBufferBindingSize >> 10), d.maxComputeWorkgroupSizeX,
           d.maxComputeWorkgroupSizeY, d.maxComputeWorkgroupSizeZ);
    CHECK(d.maxBufferSize == a.maxBufferSize);
    CHECK(d.maxStorageBufferBindingSize == a.maxStorageBufferBindingSize);
    CHECK(d.maxUniformBufferBindingSize == a.maxUniformBufferBindingSize);
    CHECK(d.maxComputeWorkgroupSizeX == a.maxComputeWorkgroupSizeX);
    CHECK(d.maxComputeWorkgroupSizeY == a.maxComputeWorkgroupSizeY);
    CHECK(d.maxComputeWorkgroupSizeZ == a.maxComputeWorkgroupSizeZ);
    CHECK(gpu.limits.maxBufferSize == a.maxBufferSize);
    hem_gpu_destroy(&gpu);
}

int main(void) {
    RUN_TEST(test_limits);
    return TEST_EXIT();
}
