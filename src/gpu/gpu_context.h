/*
 * GPU context: instance / adapter / device lifetime on top of wgpu-native,
 * plus small synchronous helpers used by the solver, CLI and app.
 */
#ifndef HEM_GPU_CONTEXT_H
#define HEM_GPU_CONTEXT_H

#include <stddef.h>
#include <stdint.h>

#include <webgpu/webgpu.h>
#include <webgpu/wgpu.h>

typedef enum HemGpuBackend {
    HEM_GPU_BACKEND_ANY = 0,
    HEM_GPU_BACKEND_VULKAN,
    HEM_GPU_BACKEND_METAL,
    HEM_GPU_BACKEND_DX12,
    HEM_GPU_BACKEND_GL
} HemGpuBackend;

typedef struct HemGpuOptions {
    int force_fallback;    /* prefer a software / fallback adapter (CI) */
    HemGpuBackend backend; /* restrict instance backends */
    int validation;        /* enable backend validation layers */
    int tiling;            /* FDTD field updates through workgroup memory (HEM_GPU_TILING=1) */
    int no_direct_read;    /* HEM_GPU_DIRECT_READ=0: always read back through a staging copy */
    int no_subgroups;      /* never ask for subgroup operations (HEM_GPU_SUBGROUPS=0) */
    int dx12_fxc;          /* Direct3D 12: compile shaders with FXC even where DXC ships
                            * (HEM_GPU_DX12_COMPILER=fxc; a comparison, not a setting) */
} HemGpuOptions;

/* Errors the device reported through its callbacks (shared by every user of the device). */
typedef struct HemGpuStatus {
    unsigned long errors; /* validation / out-of-memory / internal errors so far */
    int lost;             /* the device was lost: nothing more will run on it */
    char message[512];    /* the latest error */
} HemGpuStatus;

typedef struct HemGpu {
    WGPUInstance instance;
    WGPUAdapter adapter;
    WGPUDevice device;
    WGPUQueue queue;
    WGPULimits limits;
    WGPUBackendType backend_type;
    WGPUAdapterType adapter_type;
    char adapter_name[256];
    char adapter_vendor[128];
    char adapter_driver[256];
    HemGpuStatus *status; /* heap: the device callbacks hold this pointer */
    int tiling;           /* from HemGpuOptions.tiling: the FDTD solver's tiled kernels */
    /* Unified memory (an integrated or software adapter whose device allows mappable storage
     * buffers): buffers the CPU reads are made mappable and read in place, with no staging
     * copy. 0 elsewhere: the portable path copies into a staging buffer first. */
    int direct_read;
    int want_direct; /* from HemGpuOptions: ask for it when the adapter can */

    uint32_t field_wg[3]; /* FDTD field update shape to use (tests, the tuner); 0: tuned or
                           * built-in (fdtd_tune.c) */
    int tuning;           /* the tuner is timing on this device: no nested tuning */
    int no_auto_tune;     /* never tune while a solver starts (the app tunes on a worker) */

    int subgroups; /* subgroup operations for the reductions: 0 none, 1 wgpu-native's feature,
                    * 2 the WebGPU feature */
    uint32_t subgroup_min, subgroup_max; /* the adapter's subgroup sizes (0: unknown) */
    int shader_f16; /* the device has 16-bit floats in shaders (the FDTD preview precision) */
    /* Direct3D 12's shader compiler as the instance asked for it: "DXC", "FXC", or "wgpu's
     * choice" (no dxcompiler.dll beside the program: DXC on the search path, else FXC) */
    const char *dx12_compiler;
} HemGpu;

/** Defaults overridden by env: HEM_FORCE_FALLBACK_ADAPTER=1,
 *  HEM_GPU_BACKEND=vulkan|metal|dx12|gl, HEM_GPU_VALIDATION=1, HEM_GPU_TILING=1,
 *  HEM_GPU_SUBGROUPS=0 (reductions through workgroup memory only),
 *  HEM_GPU_DX12_COMPILER=fxc (Direct3D 12 without the DXC that ships beside the program) */
void hem_gpu_options_from_env(HemGpuOptions *opt);

int hem_gpu_create_instance(HemGpu *gpu, const HemGpuOptions *opt);
/** Requests adapter + device. `compatible_surface` may be NULL (headless). */
int hem_gpu_create_device(HemGpu *gpu, const HemGpuOptions *opt, WGPUSurface compatible_surface);
void hem_gpu_destroy(HemGpu *gpu);
/** Device on adapter `index` of the instance's adapter list (wgpuInstanceEnumerateAdapters
 *  order); a negative index picks the adapter as hem_gpu_create_device does. Several HemGpu
 *  may open the same adapter (several devices on one GPU). */
int hem_gpu_create_device_at(HemGpu *gpu, const HemGpuOptions *opt, int index);
/** Indices (as above) of the hardware GPUs, one per GPU; their number, -1 on failure. */
int hem_gpu_hardware_adapters(const HemGpuOptions *opt, int *index, int max);

/** Number of errors the device has reported so far (a mark for hem_gpu_error_since). */
unsigned long hem_gpu_error_mark(const HemGpu *gpu);
/** The latest error message if the device reported an error after `mark` or was lost;
 *  NULL when all is well. */
const char *hem_gpu_error_since(const HemGpu *gpu, unsigned long mark);

/** Block until all submitted GPU work has completed. */
void hem_gpu_wait_idle(HemGpu *gpu);

/** Compile `wgsl` (reductions written with the markers below get their subgroup variant on a
 *  device with subgroups). */
WGPUShaderModule hem_gpu_shader_module(HemGpu *gpu, const char *label, const char *wgsl);

/** `wgsl` made for this device (malloc'd; NULL when out of memory): with subgroups, the text
 *  between the lines "// @reduce-workgroup-begin" and "// @reduce-workgroup-end" is replaced
 *  by the text between "// @reduce-subgroup-begin" and "// @reduce-subgroup-end" (written
 *  in comment lines that start with "//| "), and with the WebGPU feature (subgroups == 2)
 *  "enable subgroups;" is put first. Without
 *  subgroups the text is returned as it is. */
char *hem_gpu_reduce_variant(const HemGpu *gpu, const char *wgsl);

/** A copy of `wgsl` (malloc'd; NULL when out of memory) with `prefix` (may be NULL) put first
 *  and every occurrence of pairs[2 i] replaced by pairs[2 i + 1], for i < npairs. */
char *hem_gpu_wgsl_edit(const char *wgsl, const char *prefix, const char *const *pairs, int npairs);

/** Map `buffer` (MapRead usage) and copy `size` bytes from `offset` into `dst`. 0 on success. */
int hem_gpu_map_read(HemGpu *gpu, WGPUBuffer buffer, size_t offset, size_t size, void *dst);
/** Map `size` bytes of `buffer` from `offset` for reading, waiting for the GPU work that writes
 *  it; the mapped bytes or NULL. hem_gpu_map_end unmaps. */
const void *hem_gpu_map_begin(HemGpu *gpu, WGPUBuffer buffer, size_t offset, size_t size);
void hem_gpu_map_end(WGPUBuffer buffer);

/** Extra usage for a storage buffer the CPU reads back: MapRead on unified memory (direct_read),
 *  none elsewhere. */
WGPUBufferUsage hem_gpu_readable_usage(const HemGpu *gpu);
/** 1 when `bytes` at `offset` of `buffer` can be read in place (direct_read, a mappable buffer,
 *  an offset of a multiple of 8 and a size of a multiple of 4), else 0. */
int hem_gpu_can_read_direct(const HemGpu *gpu, WGPUBuffer buffer, uint64_t offset, uint64_t bytes);

const char *hem_gpu_backend_name(WGPUBackendType type);
const char *hem_gpu_adapter_type_name(WGPUAdapterType type);

static inline WGPUStringView hem_sv(const char *s) {
    WGPUStringView v;
    v.data = s;
    v.length = WGPU_STRLEN;
    return v;
}

/** Copy a WGPUStringView into a NUL-terminated buffer. */
void hem_sv_copy(char *dst, size_t dst_size, WGPUStringView sv);

#endif
