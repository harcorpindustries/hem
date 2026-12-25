#include "gpu/gpu_context.h"

#include "hem/hem.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

/* Upper bound on event-pump iterations while waiting for a callback. */
#define HEM_GPU_MAX_PUMP 1000000

void hem_sv_copy(char *dst, size_t dst_size, WGPUStringView sv) {
    if (dst_size == 0) {
        return;
    }
    size_t n = 0;
    if (sv.data) {
        n = (sv.length == WGPU_STRLEN) ? strlen(sv.data) : sv.length;
    }
    if (n >= dst_size) {
        n = dst_size - 1;
    }
    if (n) {
        memcpy(dst, sv.data, n);
    }
    dst[n] = '\0';
}

static int env_flag(const char *name) {
    const char *v = getenv(name);
    return v && v[0] && strcmp(v, "0") != 0;
}

void hem_gpu_options_from_env(HemGpuOptions *opt) {
    memset(opt, 0, sizeof *opt);
    opt->force_fallback = env_flag("HEM_FORCE_FALLBACK_ADAPTER");
    opt->validation = env_flag("HEM_GPU_VALIDATION");
    opt->tiling = env_flag("HEM_GPU_TILING");
    const char *d = getenv("HEM_GPU_DIRECT_READ");
    opt->no_direct_read = d && strcmp(d, "0") == 0;

    {
        const char *sg = getenv("HEM_GPU_SUBGROUPS");
        opt->no_subgroups = sg && strcmp(sg, "0") == 0;
    }
    {
        const char *c = getenv("HEM_GPU_DX12_COMPILER");
        opt->dx12_fxc = c && (strcmp(c, "fxc") == 0 || strcmp(c, "FXC") == 0);
    }
    const char *b = getenv("HEM_GPU_BACKEND");
    if (b) {
        if (strcmp(b, "vulkan") == 0) {
            opt->backend = HEM_GPU_BACKEND_VULKAN;
        } else if (strcmp(b, "metal") == 0) {
            opt->backend = HEM_GPU_BACKEND_METAL;
        } else if (strcmp(b, "dx12") == 0) {
            opt->backend = HEM_GPU_BACKEND_DX12;
        } else if (strcmp(b, "gl") == 0) {
            opt->backend = HEM_GPU_BACKEND_GL;
        }
    }
}

const char *hem_gpu_backend_name(WGPUBackendType type) {
    switch (type) {
    case WGPUBackendType_Null:
        return "Null";
    case WGPUBackendType_WebGPU:
        return "WebGPU";
    case WGPUBackendType_D3D11:
        return "D3D11";
    case WGPUBackendType_D3D12:
        return "D3D12";
    case WGPUBackendType_Metal:
        return "Metal";
    case WGPUBackendType_Vulkan:
        return "Vulkan";
    case WGPUBackendType_OpenGL:
        return "OpenGL";
    case WGPUBackendType_OpenGLES:
        return "OpenGLES";
    default:
        return "Unknown";
    }
}

const char *hem_gpu_adapter_type_name(WGPUAdapterType type) {
    switch (type) {
    case WGPUAdapterType_DiscreteGPU:
        return "discrete";
    case WGPUAdapterType_IntegratedGPU:
        return "integrated";
    case WGPUAdapterType_CPU:
        return "cpu";
    default:
        return "unknown";
    }
}

static void on_wgpu_log(WGPULogLevel level, WGPUStringView message, void *userdata) {
    (void)userdata;
    char buf[1024];
    hem_sv_copy(buf, sizeof buf, message);
    HemLogLevel l = HEM_LOG_DEBUG;
    if (level == WGPULogLevel_Error) {
        l = HEM_LOG_FAIL;
    } else if (level == WGPULogLevel_Warn) {
        l = HEM_LOG_WARN;
    }
    hem_log(l, "wgpu: %s", buf);
}

/* Direct3D 12 compiles WGSL through HLSL with FXC or DXC. FXC (shader model 5.1) is several
 * times slower per pipeline and has no wave operations; DXC ships as dxcompiler.dll beside
 * the program or the SDK library (cmake/Dxc.cmake). Writes its UTF-8 path to `path` when it is
 * there; 0 when it is not (or off Windows). */
static int dxc_beside_module(char *path, size_t size) {
#ifdef _WIN32
    static const char anchor = 0; /* an address in the module that holds this code */
    HMODULE mod = NULL;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)(const void *)&anchor, &mod)) {
        mod = NULL; /* the program itself */
    }
    wchar_t w[1024];
    const DWORD n = GetModuleFileNameW(mod, w, (DWORD)(sizeof w / sizeof w[0]));
    if (n == 0 || n >= sizeof w / sizeof w[0]) {
        return 0;
    }
    DWORD cut = n;
    while (cut > 0 && w[cut - 1] != L'\\' && w[cut - 1] != L'/') {
        --cut;
    }
    static const wchar_t name[] = L"dxcompiler.dll";
    const size_t nn = sizeof name / sizeof name[0]; /* with the terminator */
    if (cut + nn > sizeof w / sizeof w[0]) {
        return 0;
    }
    memcpy(w + cut, name, nn * sizeof(wchar_t));
    const DWORD attr = GetFileAttributesW(w);
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        return 0;
    }
    return WideCharToMultiByte(CP_UTF8, 0, w, -1, path, (int)size, NULL, NULL) > 0;
#else
    (void)path;
    (void)size;
    return 0;
#endif
}

int hem_gpu_create_instance(HemGpu *gpu, const HemGpuOptions *opt) {
    memset(gpu, 0, sizeof *gpu);

    wgpuSetLogCallback(on_wgpu_log, NULL);
    wgpuSetLogLevel(WGPULogLevel_Warn);

    WGPUInstanceExtras extras;
    memset(&extras, 0, sizeof extras);
    extras.chain.sType = (WGPUSType)WGPUSType_InstanceExtras;
    extras.backends = WGPUInstanceBackend_All;
    switch (opt->backend) {
    case HEM_GPU_BACKEND_VULKAN:
        extras.backends = WGPUInstanceBackend_Vulkan;
        break;
    case HEM_GPU_BACKEND_METAL:
        extras.backends = WGPUInstanceBackend_Metal;
        break;
    case HEM_GPU_BACKEND_DX12:
        extras.backends = WGPUInstanceBackend_DX12;
        break;
    case HEM_GPU_BACKEND_GL:
        extras.backends = WGPUInstanceBackend_GL;
        break;
    default:
        break;
    }
    extras.flags = opt->validation ? WGPUInstanceFlag_Validation : WGPUInstanceFlag_Default;
    extras.dxcPath = hem_sv(NULL);
    char dxc[4096]; /* read by wgpuCreateInstance only */
    gpu->dx12_compiler = "wgpu's choice";
    if (opt->dx12_fxc) {
        extras.dx12ShaderCompiler = WGPUDx12Compiler_Fxc;
        gpu->dx12_compiler = "FXC";
    } else if (dxc_beside_module(dxc, sizeof dxc)) {
        extras.dx12ShaderCompiler = WGPUDx12Compiler_Dxc;
        extras.dxcPath = hem_sv(dxc);
        gpu->dx12_compiler = "DXC";
    }

    WGPUInstanceDescriptor desc = WGPU_INSTANCE_DESCRIPTOR_INIT;
    desc.nextInChain = &extras.chain;
    gpu->instance = wgpuCreateInstance(&desc);
    if (!gpu->instance) {
        HEM_FAIL("gpu: failed to create WebGPU instance");
        return -1;
    }
    return 0;
}

/* ---------------------------------------------------------------- adapter */

typedef struct AdapterWait {
    int done;
    WGPURequestAdapterStatus status;
    WGPUAdapter adapter;
    char message[512];
} AdapterWait;

static void on_adapter(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message,
                       void *userdata1, void *userdata2) {
    (void)userdata2;
    AdapterWait *w = (AdapterWait *)userdata1;
    w->status = status;
    w->adapter = adapter;
    hem_sv_copy(w->message, sizeof w->message, message);
    w->done = 1;
}

static WGPUAdapter request_adapter(HemGpu *gpu, WGPUSurface surface, int force_fallback) {
    WGPURequestAdapterOptions ao = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
    ao.powerPreference = WGPUPowerPreference_HighPerformance;
    ao.forceFallbackAdapter = force_fallback ? 1u : 0u;
    ao.compatibleSurface = surface;

    AdapterWait w;
    memset(&w, 0, sizeof w);
    WGPURequestAdapterCallbackInfo cb = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
    cb.mode = WGPUCallbackMode_AllowProcessEvents;
    cb.callback = on_adapter;
    cb.userdata1 = &w;
    wgpuInstanceRequestAdapter(gpu->instance, &ao, cb);
    for (int i = 0; !w.done && i < HEM_GPU_MAX_PUMP; ++i) {
        wgpuInstanceProcessEvents(gpu->instance);
    }
    if (!w.done || w.status != WGPURequestAdapterStatus_Success || !w.adapter) {
        HEM_WARN("gpu: adapter request failed (fallback=%d): %s", force_fallback,
                 w.message[0] ? w.message : "no adapter");
        return NULL;
    }
    return w.adapter;
}

/* ---------------------------------------------------------------- device */

static int open_device(HemGpu *gpu);

typedef struct DeviceWait {
    int done;
    WGPURequestDeviceStatus status;
    WGPUDevice device;
    char message[512];
} DeviceWait;

static void on_device(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message,
                      void *userdata1, void *userdata2) {
    (void)userdata2;
    DeviceWait *w = (DeviceWait *)userdata1;
    w->status = status;
    w->device = device;
    hem_sv_copy(w->message, sizeof w->message, message);
    w->done = 1;
}

static void on_device_lost(WGPUDevice const *device, WGPUDeviceLostReason reason,
                           WGPUStringView message, void *userdata1, void *userdata2) {
    (void)device;
    (void)userdata2;
    HemGpuStatus *st = (HemGpuStatus *)userdata1;
    char buf[512];
    hem_sv_copy(buf, sizeof buf, message);
    if (reason == WGPUDeviceLostReason_Destroyed ||
        reason == WGPUDeviceLostReason_CallbackCancelled) {
        HEM_DEBUG("gpu: device released (%s)", buf);
    } else {
        HEM_FAIL("gpu: DEVICE LOST (reason %d): %s", (int)reason, buf);
        if (st) {
            st->lost = 1;
            snprintf(st->message, sizeof st->message, "GPU device lost: %.400s",
                     buf[0] ? buf : "no reason given");
        }
    }
}

static void on_uncaptured_error(WGPUDevice const *device, WGPUErrorType type,
                                WGPUStringView message, void *userdata1, void *userdata2) {
    (void)device;
    (void)userdata2;
    HemGpuStatus *st = (HemGpuStatus *)userdata1;
    char buf[2048];
    hem_sv_copy(buf, sizeof buf, message);
    HEM_FAIL("gpu: uncaptured error (type %d): %s", (int)type, buf);
    if (st) {
        st->errors++;
        const char *kind = type == WGPUErrorType_OutOfMemory  ? "GPU out of memory"
                           : type == WGPUErrorType_Validation ? "GPU validation error"
                                                              : "GPU error";
        snprintf(st->message, sizeof st->message, "%s: %.400s", kind, buf);
    }
}

unsigned long hem_gpu_error_mark(const HemGpu *gpu) {
    return gpu && gpu->status ? gpu->status->errors : 0ul;
}

const char *hem_gpu_error_since(const HemGpu *gpu, unsigned long mark) {
    if (!gpu || !gpu->status) {
        return NULL;
    }
    const HemGpuStatus *st = gpu->status;
    if (st->lost || st->errors != mark) {
        return st->message[0] ? st->message : "GPU error";
    }
    return NULL;
}

int hem_gpu_create_device(HemGpu *gpu, const HemGpuOptions *opt, WGPUSurface compatible_surface) {
    gpu->adapter = NULL;
    gpu->tiling = opt->tiling;
    gpu->want_direct = !opt->no_direct_read;

    gpu->subgroups = opt->no_subgroups ? -1 : 0; /* -1: do not ask (open_device) */
    if (opt->force_fallback) {
        gpu->adapter = request_adapter(gpu, compatible_surface, 1);
        if (!gpu->adapter) {
            HEM_WARN("gpu: no fallback adapter, trying default adapter");
        }
    }
    if (!gpu->adapter) {
        gpu->adapter = request_adapter(gpu, compatible_surface, 0);
    }
    if (!gpu->adapter) {
        HEM_FAIL("gpu: no compatible GPU adapter found");
        return -1;
    }
    return open_device(gpu);
}

#define HEM_GPU_MAX_ADAPTERS 64

/* The instance's adapters (caller releases them); their number, -1 when too many. */
static int enumerate(HemGpu *gpu, WGPUAdapter *list) {
    const size_t n = wgpuInstanceEnumerateAdapters(gpu->instance, NULL, NULL);
    if (n > HEM_GPU_MAX_ADAPTERS / 2) {
        return -1;
    }
    /* room for adapters that appear between the two calls */
    const size_t got = wgpuInstanceEnumerateAdapters(gpu->instance, NULL, list);
    return got > HEM_GPU_MAX_ADAPTERS ? -1 : (int)got;
}

int hem_gpu_create_device_at(HemGpu *gpu, const HemGpuOptions *opt, int index) {
    if (index < 0) {
        return hem_gpu_create_device(gpu, opt, NULL);
    }
    gpu->tiling = opt->tiling;
    gpu->want_direct = !opt->no_direct_read;

    gpu->subgroups = opt->no_subgroups ? -1 : 0;
    WGPUAdapter list[HEM_GPU_MAX_ADAPTERS];
    const int n = enumerate(gpu, list);
    if (n < 0) {
        HEM_FAIL("gpu: too many adapters");
        return -1;
    }
    gpu->adapter = NULL;
    for (int i = 0; i < n; ++i) {
        if (i == index) {
            gpu->adapter = list[i];
        } else {
            wgpuAdapterRelease(list[i]);
        }
    }
    if (!gpu->adapter) {
        HEM_FAIL("gpu: no adapter %d (%d found)", index, n);
        return -1;
    }
    return open_device(gpu);
}

int hem_gpu_hardware_adapters(const HemGpuOptions *opt, int *index, int max) {
    HemGpu gpu;
    if (hem_gpu_create_instance(&gpu, opt) != 0) {
        return -1;
    }
    WGPUAdapter list[HEM_GPU_MAX_ADAPTERS];
    const int n = enumerate(&gpu, list);
    int count = 0;
    for (int i = 0; i < n; ++i) {
        WGPUAdapterInfo info = WGPU_ADAPTER_INFO_INIT;
        if (wgpuAdapterGetInfo(list[i], &info) == WGPUStatus_Success) {
            /* one entry per GPU: the default backend's (GL and Vulkan list the same GPU) */
            const int hw = info.adapterType == WGPUAdapterType_DiscreteGPU ||
                           info.adapterType == WGPUAdapterType_IntegratedGPU;
            const int gl = info.backendType == WGPUBackendType_OpenGL ||
                           info.backendType == WGPUBackendType_OpenGLES;
            if (hw && !gl && count < max) {
                index[count++] = i;
            }
            wgpuAdapterInfoFreeMembers(info);
        }
        wgpuAdapterRelease(list[i]);
    }
    hem_gpu_destroy(&gpu);
    return count;
}

/* The device, queue and limits of the chosen adapter. */
static int open_device(HemGpu *gpu) {
    WGPUAdapterInfo info = WGPU_ADAPTER_INFO_INIT;
    if (wgpuAdapterGetInfo(gpu->adapter, &info) == WGPUStatus_Success) {
        hem_sv_copy(gpu->adapter_name, sizeof gpu->adapter_name, info.device);
        hem_sv_copy(gpu->adapter_vendor, sizeof gpu->adapter_vendor, info.vendor);
        hem_sv_copy(gpu->adapter_driver, sizeof gpu->adapter_driver, info.description);
        gpu->backend_type = info.backendType;
        gpu->adapter_type = info.adapterType;
        gpu->subgroup_min = info.subgroupMinSize;
        gpu->subgroup_max = info.subgroupMaxSize;
        wgpuAdapterInfoFreeMembers(info);
    }

    WGPULimits adapter_limits = WGPU_LIMITS_INIT;
    wgpuAdapterGetLimits(gpu->adapter, &adapter_limits);

    /* Ask for the adapter's full buffer capacity (grids are large; on Apple silicon the GPU
     * shares the system memory, far beyond the portable defaults) and its full workgroup
     * sizes (so kernels can be tuned per GPU). */
    WGPULimits req = WGPU_LIMITS_INIT;
    req.maxStorageBufferBindingSize = adapter_limits.maxStorageBufferBindingSize;
    req.maxBufferSize = adapter_limits.maxBufferSize;
    req.maxUniformBufferBindingSize = adapter_limits.maxUniformBufferBindingSize;
    req.maxComputeWorkgroupSizeX = adapter_limits.maxComputeWorkgroupSizeX;
    req.maxComputeWorkgroupSizeY = adapter_limits.maxComputeWorkgroupSizeY;
    req.maxComputeWorkgroupSizeZ = adapter_limits.maxComputeWorkgroupSizeZ;
    req.maxStorageBuffersPerShaderStage = adapter_limits.maxStorageBuffersPerShaderStage;
    req.maxComputeWorkgroupStorageSize = adapter_limits.maxComputeWorkgroupStorageSize;
    req.maxComputeInvocationsPerWorkgroup = adapter_limits.maxComputeInvocationsPerWorkgroup;
    req.maxComputeWorkgroupsPerDimension = adapter_limits.maxComputeWorkgroupsPerDimension;

    gpu->status = (HemGpuStatus *)calloc(1, sizeof *gpu->status);
    if (!gpu->status) {
        HEM_FAIL("gpu: out of memory");
        return -1;
    }

    /* Unified memory: storage buffers that are also mappable let the CPU read results in place
     * instead of through a staging copy. Only where CPU and GPU share memory (an integrated GPU
     * such as Apple Silicon's, or a software adapter); a discrete GPU would read its own memory
     * over the bus (wgpu.h warns against it there). */
    const WGPUFeatureName direct = (WGPUFeatureName)WGPUNativeFeature_MappablePrimaryBuffers;
    const int uma = gpu->adapter_type == WGPUAdapterType_IntegratedGPU ||
                    gpu->adapter_type == WGPUAdapterType_CPU;
    gpu->direct_read = gpu->want_direct && uma && wgpuAdapterHasFeature(gpu->adapter, direct);

    /* Subgroup operations for the reductions, where the adapter has them (Metal SIMD groups,
     * Vulkan subgroups). The kernels read the subgroup's id and the number of subgroups, so
     * they work with any subgroup size. Not on Direct3D 12: HLSL has no semantic for those two
     * built-ins, and wgpu 29 passes them as entry-point parameters without one, which DXC
     * rejects (FXC has no wave operations at all), so D3D12 keeps the workgroup-memory trees. */
    WGPUFeatureName feats[3]; /* subgroups, 16-bit floats, mappable storage buffers */
    size_t nfeat = 0;
    const int want_sg = gpu->subgroups >= 0 && gpu->backend_type != WGPUBackendType_D3D12;
    gpu->subgroups = 0;
    /* wgpu-native offers subgroups as its own feature (the standard one may follow) */
    const WGPUFeatureName sg_std = WGPUFeatureName_Subgroups;
    const WGPUFeatureName sg_native = (WGPUFeatureName)WGPUNativeFeature_Subgroup;
    if (want_sg && wgpuAdapterHasFeature(gpu->adapter, sg_std)) {
        feats[nfeat++] = sg_std;
    } else if (want_sg && wgpuAdapterHasFeature(gpu->adapter, sg_native)) {
        feats[nfeat++] = sg_native;
    }
    /* 16-bit floats in shaders and storage: the FDTD solver's preview precision. Not on
     * Direct3D 12's software adapter (WARP): with DXC it offers them, but its 16-bit
     * arithmetic is less accurate than GPUs' (gpu.f16_preview's sphere: probes 3.1e-2 and DFT
     * 2.1e-2 from the full precision, against 2.7e-3 and 1.6e-4 alike on an RTX 4090 under
     * D3D12 with DXC and Vulkan and on Apple M3 Pro), and 16-bit fields gain nothing on a CPU. */
    const int warp = gpu->backend_type == WGPUBackendType_D3D12 &&
                     gpu->adapter_type == WGPUAdapterType_CPU;
    if (wgpuAdapterHasFeature(gpu->adapter, WGPUFeatureName_ShaderF16)) {
        if (warp) {
            HEM_INFO("gpu: 16-bit floats not used on the Direct3D 12 software adapter (they "
                     "lose accuracy there)");
        } else {
            feats[nfeat++] = WGPUFeatureName_ShaderF16;
        }
    }

    WGPUDeviceDescriptor dd = WGPU_DEVICE_DESCRIPTOR_INIT;
    dd.label = hem_sv("hem-device");
    dd.requiredLimits = &req;
    if (gpu->direct_read) {
        feats[nfeat++] = direct;
    }

    dd.requiredFeatureCount = nfeat;
    dd.requiredFeatures = nfeat ? feats : NULL;
    dd.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowProcessEvents;
    dd.deviceLostCallbackInfo.callback = on_device_lost;
    dd.deviceLostCallbackInfo.userdata1 = gpu->status;
    dd.uncapturedErrorCallbackInfo.callback = on_uncaptured_error;
    dd.uncapturedErrorCallbackInfo.userdata1 = gpu->status;

    DeviceWait w;
    memset(&w, 0, sizeof w);
    WGPURequestDeviceCallbackInfo cb = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
    cb.mode = WGPUCallbackMode_AllowProcessEvents;
    cb.callback = on_device;
    cb.userdata1 = &w;
    wgpuAdapterRequestDevice(gpu->adapter, &dd, cb);
    for (int i = 0; !w.done && i < HEM_GPU_MAX_PUMP; ++i) {
        wgpuInstanceProcessEvents(gpu->instance);
    }
    if (!w.done || w.status != WGPURequestDeviceStatus_Success || !w.device) {
        HEM_FAIL("gpu: device request failed: %s", w.message[0] ? w.message : "timeout");
        return -1;
    }
    gpu->device = w.device;
    gpu->queue = wgpuDeviceGetQueue(gpu->device);
    /* 2: the WebGPU feature (shaders say "enable subgroups;"); 1: wgpu-native's (no
     * directive: its shader compiler takes the subgroup built-ins as they are) */
    gpu->subgroups =
        wgpuDeviceHasFeature(gpu->device, WGPUFeatureName_Subgroups)                     ? 2
        : wgpuDeviceHasFeature(gpu->device, (WGPUFeatureName)WGPUNativeFeature_Subgroup) ? 1
                                                                                         : 0;
    gpu->shader_f16 = wgpuDeviceHasFeature(gpu->device, WGPUFeatureName_ShaderF16) ? 1 : 0;

    WGPULimits dl = WGPU_LIMITS_INIT;
    wgpuDeviceGetLimits(gpu->device, &dl);
    gpu->limits = dl;

    HEM_INFO("gpu: %s [%s, %s] vendor='%s'", gpu->adapter_name,
             hem_gpu_backend_name(gpu->backend_type), hem_gpu_adapter_type_name(gpu->adapter_type),
             gpu->adapter_vendor);
    if (gpu->backend_type == WGPUBackendType_D3D12 && gpu->dx12_compiler) {
        HEM_INFO("gpu: shaders compiled with %s", gpu->dx12_compiler);
    }
    if (gpu->subgroups) {
        HEM_INFO("gpu: subgroup operations (reductions use them)");
    }
    HEM_INFO("gpu: maxStorageBufferBindingSize=%llu MiB maxBufferSize=%llu MiB",
             (unsigned long long)(gpu->limits.maxStorageBufferBindingSize >> 20),
             (unsigned long long)(gpu->limits.maxBufferSize >> 20));
    HEM_INFO("gpu: readbacks %s",
             gpu->direct_read ? "in place (unified memory)" : "through a staging copy");
    return 0;
}

void hem_gpu_destroy(HemGpu *gpu) {
    if (gpu->queue) {
        wgpuQueueRelease(gpu->queue);
    }
    if (gpu->device) {
        wgpuDeviceRelease(gpu->device);
    }
    if (gpu->adapter) {
        wgpuAdapterRelease(gpu->adapter);
    }
    if (gpu->instance) {
        wgpuInstanceRelease(gpu->instance);
    }
    free(gpu->status);
    memset(gpu, 0, sizeof *gpu);
}

void hem_gpu_wait_idle(HemGpu *gpu) {
    wgpuDevicePoll(gpu->device, 1u, NULL);
}

WGPUShaderModule hem_gpu_shader_module(HemGpu *gpu, const char *label, const char *wgsl) {
    /* reductions through subgroup operations where the device has them */
    char *variant = NULL;
    if (gpu->subgroups && strstr(wgsl, "// @reduce-subgroup-begin")) {
        variant = hem_gpu_reduce_variant(gpu, wgsl);
        if (variant) {
            wgsl = variant;
        }
    }
    WGPUShaderSourceWGSL src = WGPU_SHADER_SOURCE_WGSL_INIT;
    src.code = hem_sv(wgsl);
    WGPUShaderModuleDescriptor desc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    desc.nextInChain = &src.chain;
    desc.label = hem_sv(label);
    WGPUShaderModule m = wgpuDeviceCreateShaderModule(gpu->device, &desc);
    free(variant);
    if (!m) {
        HEM_FAIL("gpu: shader module '%s' failed to compile", label);
    }
    return m;
}

/* ---------------------------------------------------------------- readback */

/* On the heap: when the wait times out, the callback may still fire later, and then it frees
 * the waiter instead of writing to a stack frame that is gone. */
typedef struct MapWait {
    int done;
    int abandoned;
    WGPUMapAsyncStatus status;
    char message[256];
} MapWait;

static void on_map(WGPUMapAsyncStatus status, WGPUStringView message, void *userdata1,
                   void *userdata2) {
    (void)userdata2;
    MapWait *w = (MapWait *)userdata1;
    if (w->abandoned) {
        free(w);
        return;
    }
    w->status = status;
    hem_sv_copy(w->message, sizeof w->message, message);
    w->done = 1;
}

const void *hem_gpu_map_begin(HemGpu *gpu, WGPUBuffer buffer, size_t offset, size_t size) {
    if (gpu->status && gpu->status->lost) {
        HEM_FAIL("gpu: %s", gpu->status->message);
        return NULL;
    }
    MapWait *w = (MapWait *)calloc(1, sizeof *w);
    if (!w) {
        return NULL;
    }
    WGPUBufferMapCallbackInfo cb = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
    cb.mode = WGPUCallbackMode_AllowProcessEvents;
    cb.callback = on_map;
    cb.userdata1 = w;
    /* queue writes wait for the next submit: an empty one sends them, so a buffer mapped in
     * place (unified memory) shows what was written to it, as a copy submitted after them would */
    wgpuQueueSubmit(gpu->queue, 0, NULL);
    wgpuBufferMapAsync(buffer, WGPUMapMode_Read, offset, size, cb);
    for (int i = 0; !w->done && i < HEM_GPU_MAX_PUMP; ++i) {
        wgpuDevicePoll(gpu->device, 1u, NULL);
        wgpuInstanceProcessEvents(gpu->instance);
        if (gpu->status && gpu->status->lost) {
            break;
        }
    }
    if (!w->done) {
        HEM_FAIL("gpu: buffer map failed: timeout");
        w->abandoned = 1; /* the callback frees it if it ever fires */
        return NULL;
    }
    const int ok = w->status == WGPUMapAsyncStatus_Success;
    if (!ok) {
        HEM_FAIL("gpu: buffer map failed: %s", w->message[0] ? w->message : "unknown");
    }
    free(w);
    if (!ok) {
        return NULL;
    }
    const void *src = wgpuBufferGetConstMappedRange(buffer, offset, size);
    if (!src) {
        wgpuBufferUnmap(buffer);
        HEM_FAIL("gpu: mapped range is NULL");
        return NULL;
    }
    return src;
}

void hem_gpu_map_end(WGPUBuffer buffer) {
    wgpuBufferUnmap(buffer);
}

int hem_gpu_map_read(HemGpu *gpu, WGPUBuffer buffer, size_t offset, size_t size, void *dst) {
    const void *src = hem_gpu_map_begin(gpu, buffer, offset, size);
    if (!src) {
        return -1;
    }
    memcpy(dst, src, size);
    wgpuBufferUnmap(buffer);
    return 0;
}

WGPUBufferUsage hem_gpu_readable_usage(const HemGpu *gpu) {
    return gpu->direct_read ? WGPUBufferUsage_MapRead : WGPUBufferUsage_None;
}

int hem_gpu_can_read_direct(const HemGpu *gpu, WGPUBuffer buffer, uint64_t offset, uint64_t bytes) {
    return gpu->direct_read && buffer && bytes > 0 && (offset & 7u) == 0 && (bytes & 3u) == 0 &&
           (wgpuBufferGetUsage(buffer) & WGPUBufferUsage_MapRead) != 0 &&
           offset + bytes <= wgpuBufferGetSize(buffer);
}

/* ---------------------------------------------------------------- reduction variants */

/* The text between a line holding `begin` and a line holding `end` (both lines excluded):
 * *from and *to; 0, or -1 when there is no such pair. */
static int marked(const char *s, const char *begin, const char *end, const char **from,
                  const char **to) {
    const char *b = strstr(s, begin);
    if (!b) {
        return -1;
    }
    const char *nl = strchr(b, '\n');
    if (!nl) {
        return -1;
    }
    const char *e = strstr(nl, end);
    if (!e) {
        return -1;
    }
    while (e > nl && e[-1] != '\n') {
        --e;
    }
    *from = nl + 1;
    *to = e;
    return 0;
}

char *hem_gpu_reduce_variant(const HemGpu *gpu, const char *wgsl) {
    const size_t len = strlen(wgsl);
    const char *wb = NULL, *we = NULL, *sb = NULL, *se = NULL;
    const int ok =
        gpu && gpu->subgroups &&
        marked(wgsl, "// @reduce-workgroup-begin", "// @reduce-workgroup-end", &wb, &we) == 0 &&
        marked(wgsl, "// @reduce-subgroup-begin", "// @reduce-subgroup-end", &sb, &se) == 0;
    static const char enable_std[] = "enable subgroups;\n";
    const char *enable = gpu && gpu->subgroups == 2 ? enable_std : "";
    const size_t enable_len = strlen(enable);
    char *out = (char *)malloc(len + enable_len + (ok ? (size_t)(se - sb) : 0u) + 1);
    if (!out) {
        return NULL;
    }
    if (!ok) {
        memcpy(out, wgsl, len + 1);
        return out;
    }
    char *o = out;
    memcpy(o, enable, enable_len);
    o += enable_len;
    memcpy(o, wgsl, (size_t)(wb - wgsl));
    o += wb - wgsl;
    /* the subgroup text without its comment prefix ("//| " or "//|" on an empty line) */
    for (const char *p = sb; p < se;) {
        const char *eol = memchr(p, '\n', (size_t)(se - p));
        const char *line_end = eol ? eol + 1 : se;
        if (strncmp(p, "//| ", 4) == 0) {
            p += 4;
        } else if (strncmp(p, "//|", 3) == 0) {
            p += 3;
        }
        memcpy(o, p, (size_t)(line_end - p));
        o += line_end - p;
        p = line_end;
    }
    const size_t rest = len - (size_t)(we - wgsl);
    memcpy(o, we, rest + 1);
    return out;
}

char *hem_gpu_wgsl_edit(const char *wgsl, const char *prefix, const char *const *pairs,
                        int npairs) {
    size_t len = strlen(wgsl) + (prefix ? strlen(prefix) : 0u) + 1u;
    for (int i = 0; i < npairs; ++i) {
        const size_t from = strlen(pairs[2 * i]), to = strlen(pairs[2 * i + 1]);
        size_t hits = 0;
        for (const char *p = strstr(wgsl, pairs[2 * i]); p; p = strstr(p + from, pairs[2 * i])) {
            ++hits;
        }
        len += hits * (to > from ? to - from : 0u);
    }
    char *out = (char *)malloc(len);
    if (!out) {
        return NULL;
    }
    snprintf(out, len, "%s%s", prefix ? prefix : "", wgsl);
    for (int i = 0; i < npairs; ++i) {
        const char *from = pairs[2 * i], *to = pairs[2 * i + 1];
        const size_t fl = strlen(from), tl = strlen(to);
        for (char *p = strstr(out, from); p; p = strstr(p + tl, from)) {
            memmove(p + tl, p + fl, strlen(p + fl) + 1u);
            memcpy(p, to, tl);
        }
    }
    return out;
}
