/*
 * Metal Shading Language versus WGSL: the FDTD field updates (update_h, update_e) on Apple GPUs.
 *
 * The WGSL side is the solver itself (HemFdtdGpu, shaders/fdtd.wgsl through wgpu-native's
 * Metal backend). The MSL side is a hand translation of the same two kernels, compiled by the
 * Metal framework on the MTLDevice that wgpu-native opened (wgpuDeviceGetNativeMetalDevice),
 * with buffers of its own: wgpu-native v29 exposes the device, the queue and textures, but
 * not the MTLBuffer behind a WGPUBuffer (docs/metal-kernels.md). A third variant runs the
 * WGSL kernels compiled without wgpu's shader bounds checks (wgpuDeviceCreateShaderModuleTrusted),
 * to tell how much of any difference is the checks rather than the language.
 *
 * All three start from the same random fields on a CPML box with a lossy dielectric sphere
 * and run the same steps; the fields at the end are compared bit for bit.
 *
 * usage: bench_metal [cells per side ...]   (default 48 96 160 224)
 * Prints "METAL <cells> <variant> <Mnode-steps/s>" lines and "MATCH <cells> <variant> <words
 * different> <largest |difference|>" lines. macOS only (tests/CMakeLists.txt).
 */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include "embed/fdtd_wgsl.h"
#include "fdtd/fdtd.h"
#include "fdtd/fdtd_gpu.h"
#include "gpu/gpu_context.h"
#include "hem/hem.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The solver's uniform block (fdtd.wgsl Params, fdtd_gpu.c GpuParams). */
typedef struct BenchParams {
    uint32_t nx, ny, nz, n;
    float inv_dx, inv_dy, inv_dz;
    uint32_t nsrc, nprobe, total_steps;
    uint32_t npx, npy, npz;
    uint32_t sx, sy, sz;
    uint32_t periodic, tfsf, pw_axis;
    int32_t pw_dir;
    uint32_t pw_e, pw_h;
    float pw_hsign;
    uint32_t inc_off, inc_len, inc_src;
    float inc_ce, inc_ch;
    int32_t tf_lo2[4], tf_hi2[4], face_lo[4], face_hi[4];
    uint32_t tf_rlo[4];
    uint32_t ndisp;
    float inv_dt;
    uint32_t nport, nconf;
    uint32_t tf_rhi[4];
    uint32_t goff[4], gn[4];
} BenchParams;

/* update_h and update_e of fdtd.wgsl, line for line (the PIC current j3 is zero here). */
// clang-format off
static NSString *const kMsl = @"#include <metal_stdlib>\n"
"using namespace metal;\n"
"struct Params {\n"
"  uint nx, ny, nz, n; float inv_dx, inv_dy, inv_dz; uint nsrc, nprobe, total_steps;\n"
"  uint npx, npy, npz, sx, sy, sz, periodic, tfsf, pw_axis; int pw_dir; uint pw_e, pw_h;\n"
"  float pw_hsign; uint inc_off, inc_len, inc_src; float inc_ce, inc_ch;\n"
"  int4 tf_lo2, tf_hi2, face_lo, face_hi; uint4 tf_rlo; uint ndisp; float inv_dt;\n"
"  uint nport, nconf; uint4 tf_rhi, goff, gn;\n"
"};\n"
"static inline int slot(uint i, uint n, uint np) {\n"
"  if (np == 0u) return -1;\n"
"  if (i < np) return int(i);\n"
"  if (i + np + 1u >= n) return int(np + i + np + 1u - n);\n"
"  return -1;\n"
"}\n"
"static inline int pml_slot(constant Params &P, uint i, uint a) {\n"
"  uint np = a == 0u ? P.npx : (a == 1u ? P.npy : P.npz);\n"
"  return slot(i + P.goff[a], P.gn[a], np);\n"
"}\n"
"static inline uint width(uint np) { return np > 0u ? 2u * np + 1u : 0u; }\n"
"static inline bool is_periodic(constant Params &P, uint a) { return ((P.periodic >> a) & 1u) != 0u; }\n"
"static inline float cpml(float d, float4 pr, int s, uint idx, device float *psi) {\n"
"  float t = d * pr.z;\n"
"  if (s >= 0) { float v = pr.x * psi[idx] + pr.y * d; psi[idx] = v; t = t + v; }\n"
"  return t;\n"
"}\n"
"kernel void update_h(constant Params &P [[buffer(0)]], device const float *E [[buffer(1)]],\n"
"    device float *H [[buffer(2)]], device const uint *mat_h [[buffer(3)]],\n"
"    device const float4 *coef [[buffer(4)]], device const float4 *prof [[buffer(5)]],\n"
"    device float *psi_h [[buffer(6)]], device uint *counter [[buffer(7)]],\n"
"    uint3 g [[thread_position_in_grid]]) {\n"
"  if (g.x == 0u && g.y == 0u && g.z == 0u) counter[0] = counter[0] + 1u;\n"
"  uint i = g.x, j = g.y, k = g.z;\n"
"  if (i >= P.nx || j >= P.ny || k >= P.nz) return;\n"
"  uint n = P.n, nx = P.nx, ny = P.ny, sxy = P.nx * P.ny;\n"
"  uint c = i + nx * (j + ny * k);\n"
"  uint m = mat_h[c];\n"
"  int si = pml_slot(P, i, 0u), sj = pml_slot(P, j, 1u), sk = pml_slot(P, k, 2u);\n"
"  uint hbase = nx + ny + P.nz;\n"
"  float4 px = prof[hbase + i], py = prof[hbase + nx + j], pz = prof[hbase + nx + ny + k];\n"
"  uint ix = uint(si) + width(P.npx) * (j + ny * k);\n"
"  uint iy = i + nx * (uint(sj) + width(P.npy) * k);\n"
"  uint iz = i + nx * (j + ny * uint(sk));\n"
"  uint o0 = 0u, o1 = P.sx, o2 = 2u * P.sx, o3 = 2u * P.sx + P.sy, o4 = 2u * P.sx + 2u * P.sy,\n"
"       o5 = 2u * P.sx + 2u * P.sy + P.sz;\n"
"  if (j + 1u < ny && k + 1u < P.nz) {\n"
"    float4 cf = coef[m & 0xFFu];\n"
"    float ty = cpml((E[2u * n + c + nx] - E[2u * n + c]) * P.inv_dy, py, sj, o2 + iy, psi_h);\n"
"    float tz = cpml((E[n + c + sxy] - E[n + c]) * P.inv_dz, pz, sk, o4 + iz, psi_h);\n"
"    H[c] = cf.z * H[c] - cf.w * (ty - tz);\n"
"  }\n"
"  if (i + 1u < nx && k + 1u < P.nz) {\n"
"    float4 cf = coef[(m >> 8u) & 0xFFu];\n"
"    float tz = cpml((E[c + sxy] - E[c]) * P.inv_dz, pz, sk, o5 + iz, psi_h);\n"
"    float tx = cpml((E[2u * n + c + 1u] - E[2u * n + c]) * P.inv_dx, px, si, o0 + ix, psi_h);\n"
"    H[n + c] = cf.z * H[n + c] - cf.w * (tz - tx);\n"
"  }\n"
"  if (i + 1u < nx && j + 1u < ny) {\n"
"    float4 cf = coef[(m >> 16u) & 0xFFu];\n"
"    float tx = cpml((E[n + c + 1u] - E[n + c]) * P.inv_dx, px, si, o1 + ix, psi_h);\n"
"    float ty = cpml((E[c + nx] - E[c]) * P.inv_dy, py, sj, o3 + iy, psi_h);\n"
"    H[2u * n + c] = cf.z * H[2u * n + c] - cf.w * (tx - ty);\n"
"  }\n"
"}\n"
"kernel void update_e(constant Params &P [[buffer(0)]], device float *E [[buffer(1)]],\n"
"    device const float *H [[buffer(2)]], device const uint *mat_e [[buffer(3)]],\n"
"    device const float4 *coef [[buffer(4)]], device const float4 *prof [[buffer(5)]],\n"
"    device float *psi_e [[buffer(6)]], uint3 g [[thread_position_in_grid]]) {\n"
"  uint i = g.x, j = g.y, k = g.z;\n"
"  if (i >= P.nx || j >= P.ny || k >= P.nz) return;\n"
"  uint n = P.n, nx = P.nx, ny = P.ny, sxy = P.nx * P.ny;\n"
"  uint c = i + nx * (j + ny * k);\n"
"  uint m = mat_e[c];\n"
"  bool ii = (i > 0u || is_periodic(P, 0u)) && i + 1u < nx;\n"
"  bool ij = (j > 0u || is_periodic(P, 1u)) && j + 1u < ny;\n"
"  bool ik = (k > 0u || is_periodic(P, 2u)) && k + 1u < P.nz;\n"
"  uint cim = i == 0u ? c + nx - 2u : c - 1u;\n"
"  uint cjm = j == 0u ? c + nx * (ny - 2u) : c - nx;\n"
"  uint ckm = k == 0u ? c + sxy * (P.nz - 2u) : c - sxy;\n"
"  int si = pml_slot(P, i, 0u), sj = pml_slot(P, j, 1u), sk = pml_slot(P, k, 2u);\n"
"  float4 px = prof[i], py = prof[nx + j], pz = prof[nx + ny + k];\n"
"  uint ix = uint(si) + width(P.npx) * (j + ny * k);\n"
"  uint iy = i + nx * (uint(sj) + width(P.npy) * k);\n"
"  uint iz = i + nx * (j + ny * uint(sk));\n"
"  uint o0 = 0u, o1 = P.sx, o2 = 2u * P.sx, o3 = 2u * P.sx + P.sy, o4 = 2u * P.sx + 2u * P.sy,\n"
"       o5 = 2u * P.sx + 2u * P.sy + P.sz;\n"
"  if (i + 1u < nx && ij && ik) {\n"
"    float4 cf = coef[m & 0xFFu];\n"
"    float ty = cpml((H[2u * n + c] - H[2u * n + cjm]) * P.inv_dy, py, sj, o2 + iy, psi_e);\n"
"    float tz = cpml((H[n + c] - H[n + ckm]) * P.inv_dz, pz, sk, o4 + iz, psi_e);\n"
"    E[c] = cf.x * E[c] + cf.y * (ty - tz - 0.0f);\n"
"  }\n"
"  if (j + 1u < ny && ii && ik) {\n"
"    float4 cf = coef[(m >> 8u) & 0xFFu];\n"
"    float tz = cpml((H[c] - H[ckm]) * P.inv_dz, pz, sk, o5 + iz, psi_e);\n"
"    float tx = cpml((H[2u * n + c] - H[2u * n + cim]) * P.inv_dx, px, si, o0 + ix, psi_e);\n"
"    E[n + c] = cf.x * E[n + c] + cf.y * (tz - tx - 0.0f);\n"
"  }\n"
"  if (k + 1u < P.nz && ii && ij) {\n"
"    float4 cf = coef[(m >> 16u) & 0xFFu];\n"
"    float tx = cpml((H[n + c] - H[n + cim]) * P.inv_dx, px, si, o1 + ix, psi_e);\n"
"    float ty = cpml((H[c] - H[cjm]) * P.inv_dy, py, sj, o3 + iy, psi_e);\n"
"    E[2u * n + c] = cf.x * E[2u * n + c] + cf.y * (tx - ty - 0.0f);\n"
"  }\n"
"}\n";
// clang-format on

static double now_s(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
}

static void fill_random(float *x, size_t n, uint32_t seed) {
    uint32_t s = seed;
    for (size_t i = 0; i < n; ++i) {
        s = s * 1664525u + 1013904223u;
        x[i] = (float)((double)(s >> 8) / 16777216.0 * 2.0 - 1.0);
    }
}

static void params_from(const HemFdtdSetup *s, BenchParams *p) {
    memset(p, 0, sizeof *p);
    p->nx = s->nx;
    p->ny = s->ny;
    p->nz = s->nz;
    p->n = (uint32_t)s->n;
    p->inv_dx = (float)(1.0 / s->dx);
    p->inv_dy = (float)(1.0 / s->dy);
    p->inv_dz = (float)(1.0 / s->dz);
    p->total_steps = s->steps;
    p->npx = s->np[0];
    p->npy = s->np[1];
    p->npz = s->np[2];
    p->sx = (uint32_t)s->slab[0];
    p->sy = (uint32_t)s->slab[1];
    p->sz = (uint32_t)s->slab[2];
    p->inv_dt = (float)(1.0 / s->dt);
    p->periodic = s->periodic[0] | (s->periodic[1] << 1) | (s->periodic[2] << 2);
    const uint32_t dims[3] = {s->nx, s->ny, s->nz};
    for (int a = 0; a < 3; ++a) {
        p->goff[a] = s->gn[a] ? s->goff[a] : 0u;
        p->gn[a] = s->gn[a] ? s->gn[a] : dims[a];
    }
}

/* Words that differ between a and b, and the largest |a - b|. */
static size_t compare(const float *a, const float *b, size_t n, double *worst) {
    size_t diff = 0;
    *worst = 0.0;
    for (size_t i = 0; i < n; ++i) {
        if (memcmp(&a[i], &b[i], sizeof(float)) != 0) {
            ++diff;
            const double d = fabs((double)a[i] - (double)b[i]);
            *worst = d > *worst ? d : *worst;
        }
    }
    return diff;
}

/* The solver's update_h / update_e swapped for the same WGSL compiled without bounds checks. */
static int use_trusted(HemFdtdGpu *g) {
    /* the material indices in the solver's layout (mat_pack.c) */
    char *mat = g->mat.bits != 8u ? hem_fdtd_mat_variant(hem_embed_fdtd_wgsl, g->mat) : NULL;
    WGPUShaderSourceWGSL wgsl = WGPU_SHADER_SOURCE_WGSL_INIT;
    wgsl.code = hem_sv(mat ? mat : hem_embed_fdtd_wgsl);
    WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    md.nextInChain = &wgsl.chain;
    md.label = hem_sv("fdtd-trusted");
    WGPUShaderModule mod =
        wgpuDeviceCreateShaderModuleTrusted(g->gpu->device, &md, WGPUShaderRuntimeChecks_None);
    free(mat);
    if (!mod) {
        return -1;
    }
    static const char *const entry[2] = {"update_h", "update_e"};
    for (int k = 0; k < 2; ++k) {
        WGPUComputePipelineDescriptor pd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
        pd.compute.module = mod;
        pd.compute.entryPoint = hem_sv(entry[k]);
        WGPUComputePipeline p = wgpuDeviceCreateComputePipeline(g->gpu->device, &pd);
        if (!p) {
            wgpuShaderModuleRelease(mod);
            return -1;
        }
        wgpuComputePipelineRelease(g->pipe[k]);
        wgpuBindGroupRelease(g->bind[k]);
        g->pipe[k] = p;
    }
    wgpuShaderModuleRelease(mod);
    const HemGpuBindSpec bh[] = {{0, g->params}, {1, g->E},     {2, g->H},      {4, g->mat_h},
                                 {5, g->coef},   {11, g->prof}, {13, g->psi_h}, {10, g->counter}};
    const HemGpuBindSpec be[] = {{0, g->params}, {1, g->E},     {2, g->H},     {3, g->mat_e},
                                 {5, g->coef},   {11, g->prof}, {12, g->psi_e}};
    g->bind[HEM_K_UPDATE_H] = hem_fdtd_gpu_bind(g, g->pipe[HEM_K_UPDATE_H], 0, bh, 8);
    g->bind[HEM_K_UPDATE_E] = hem_fdtd_gpu_bind(g, g->pipe[HEM_K_UPDATE_E], 0, be, 7);
    return g->bind[0] && g->bind[1] ? 0 : -1;
}

/* Run the WGSL solver from E0/H0; best rate over `reps` timed runs, fields of the last. */
static double run_wgsl(HemGpu *gpu, const HemFdtdSetup *s, int trusted, const float *E0,
                       const float *H0, uint32_t steps, int reps, float *E, float *H) {
    double best = 0.0;
    for (int r = 0; r < reps; ++r) {
        HemFdtdGpu g;
        if (hem_fdtd_gpu_init(&g, gpu, s) != 0) {
            return -1.0;
        }
        if (trusted && use_trusted(&g) != 0) {
            hem_fdtd_gpu_destroy(&g);
            return -1.0;
        }
        const size_t bytes = 3u * (size_t)s->n * sizeof(float);
        wgpuQueueWriteBuffer(gpu->queue, g.E, 0, E0, bytes);
        wgpuQueueWriteBuffer(gpu->queue, g.H, 0, H0, bytes);
        hem_gpu_wait_idle(gpu);
        const double t0 = now_s();
        int rc = hem_fdtd_gpu_run(&g, steps);
        hem_gpu_wait_idle(gpu);
        const double t1 = now_s();
        rc |= hem_fdtd_gpu_read_fields(&g, E, H);
        hem_fdtd_gpu_destroy(&g);
        if (rc != 0) {
            return -1.0;
        }
        const double rate = (double)steps * (double)s->n / (t1 - t0) * 1e-6;
        best = rate > best ? rate : best;
    }
    return best;
}

/* HEM_BENCH_METAL_PRIVATE=1: the MSL runs use GPU-only (private) buffers, as wgpu-native does
 * for storage buffers that are not mapped, instead of shared ones. */
static int use_private(void) {
    const char *e = getenv("HEM_BENCH_METAL_PRIVATE");
    return e && e[0] == '1';
}

static id<MTLBuffer> mbuf(id<MTLDevice> dev, id<MTLCommandQueue> q, const void *data,
                          size_t bytes) {
    if (bytes == 0) {
        bytes = 16;
        data = NULL;
    }
    id<MTLBuffer> b;
    if (data) {
        b = [dev newBufferWithBytes:data length:bytes options:MTLResourceStorageModeShared];
    } else {
        b = [dev newBufferWithLength:bytes options:MTLResourceStorageModeShared];
        memset(b.contents, 0, bytes);
    }
    if (!use_private()) {
        return b;
    }
    id<MTLBuffer> p = [dev newBufferWithLength:bytes options:MTLResourceStorageModePrivate];
    id<MTLCommandBuffer> cb = [q commandBuffer];
    id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
    [bl copyFromBuffer:b sourceOffset:0 toBuffer:p destinationOffset:0 size:bytes];
    [bl endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    return p;
}

/* The contents of buffer b (private or shared) into dst. */
static void mread(id<MTLDevice> dev, id<MTLCommandQueue> q, id<MTLBuffer> b, void *dst,
                  size_t bytes) {
    if (b.storageMode == MTLStorageModeShared) {
        memcpy(dst, b.contents, bytes);
        return;
    }
    id<MTLBuffer> s = [dev newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    id<MTLCommandBuffer> cb = [q commandBuffer];
    id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
    [bl copyFromBuffer:b sourceOffset:0 toBuffer:s destinationOffset:0 size:bytes];
    [bl endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    memcpy(dst, s.contents, bytes);
}

/* Run the MSL kernels from E0/H0 on dev; best rate over `reps` timed runs. The steps go in
 * command buffers of 64 steps (the solver's batch), each step two dispatches in one serial
 * compute encoder. */
static double run_msl(id<MTLDevice> dev, id<MTLComputePipelineState> ph,
                      id<MTLComputePipelineState> pe, const HemFdtdSetup *s, const float *E0,
                      const float *H0, uint32_t steps, int reps, const uint32_t wg[3], float *E,
                      float *H) {
    BenchParams p;
    params_from(s, &p);
    const size_t fb = 3u * (size_t)s->n * sizeof(float);
    id<MTLCommandQueue> q = [dev newCommandQueue];
    double best = 0.0;
    for (int r = 0; r < reps; ++r) {
        @autoreleasepool {
            id<MTLBuffer> bp = mbuf(dev, q, &p, sizeof p);
            id<MTLBuffer> bE = mbuf(dev, q, E0, fb), bH = mbuf(dev, q, H0, fb);
            id<MTLBuffer> bme = mbuf(dev, q, s->mat_e, s->n * 4u),
                          bmh = mbuf(dev, q, s->mat_h, s->n * 4u);
            id<MTLBuffer> bc = mbuf(dev, q, s->coef, (size_t)s->n_coef * 16u);
            id<MTLBuffer> bpr =
                mbuf(dev, q, s->pml_prof, 2u * ((size_t)s->nx + s->ny + s->nz) * 16u);
            id<MTLBuffer> bpe = mbuf(dev, q, NULL, s->psi_count * 4u);
            id<MTLBuffer> bph = mbuf(dev, q, NULL, s->psi_count * 4u);
            id<MTLBuffer> bcnt = mbuf(dev, q, NULL, 16u);
            const MTLSize tg = MTLSizeMake(wg[0], wg[1], wg[2]);
            const MTLSize grid =
                MTLSizeMake((s->nx + wg[0] - 1) / wg[0], (s->ny + wg[1] - 1) / wg[1],
                            (s->nz + wg[2] - 1) / wg[2]);
            const double t0 = now_s();
            id<MTLCommandBuffer> last = nil;
            for (uint32_t done = 0; done < steps;) {
                const uint32_t chunk = steps - done < 64u ? steps - done : 64u;
                id<MTLCommandBuffer> cb = [q commandBuffer];
                id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                for (uint32_t t = 0; t < chunk; ++t) {
                    [enc setComputePipelineState:ph];
                    [enc setBuffer:bp offset:0 atIndex:0];
                    [enc setBuffer:bE offset:0 atIndex:1];
                    [enc setBuffer:bH offset:0 atIndex:2];
                    [enc setBuffer:bmh offset:0 atIndex:3];
                    [enc setBuffer:bc offset:0 atIndex:4];
                    [enc setBuffer:bpr offset:0 atIndex:5];
                    [enc setBuffer:bph offset:0 atIndex:6];
                    [enc setBuffer:bcnt offset:0 atIndex:7];
                    [enc dispatchThreadgroups:grid threadsPerThreadgroup:tg];
                    [enc setComputePipelineState:pe];
                    [enc setBuffer:bme offset:0 atIndex:3];
                    [enc setBuffer:bpe offset:0 atIndex:6];
                    [enc dispatchThreadgroups:grid threadsPerThreadgroup:tg];
                }
                [enc endEncoding];
                [cb commit];
                last = cb;
                done += chunk;
            }
            [last waitUntilCompleted];
            const double t1 = now_s();
            if (last.error) {
                fprintf(stderr, "metal: %s\n", last.error.localizedDescription.UTF8String);
                return -1.0;
            }
            mread(dev, q, bE, E, fb);
            mread(dev, q, bH, H, fb);
            const double rate = (double)steps * (double)s->n / (t1 - t0) * 1e-6;
            best = rate > best ? rate : best;
        }
    }
    return best;
}

static int bench_size(HemGpu *gpu, id<MTLDevice> dev,
                      __strong id<MTLComputePipelineState> pipes[2][2], int cells, uint32_t steps,
                      int reps) {
    char txt[1024];
    const double half = 0.0005 * cells;
    snprintf(txt, sizeof txt,
             "{\"schema_version\":1,\"domain\":{\"min\":%.6f,\"max\":%.6f,\"cell\":0.001},"
             "\"time\":{\"steps\":%u},\"boundaries\":\"cpml\",\"pml\":{\"cells\":10},"
             "\"materials\":[{\"name\":\"lossy\",\"eps_r\":4.0,\"sigma\":0.05}],"
             "\"objects\":[{\"name\":\"ball\",\"type\":\"sphere\",\"material\":\"lossy\","
             "\"center\":[0,0,0],\"radius\":%.6f}]}",
             -half, half, steps, 0.5 * half);
    HemScene scene;
    char err[512] = "";
    if (hem_scene_parse_json(txt, &scene, err, sizeof err) != 0) {
        fprintf(stderr, "scene: %s\n", err);
        return 1;
    }
    HemFdtdSetup s;
    if (hem_fdtd_setup_build(&scene, &s, err, sizeof err) != 0) {
        fprintf(stderr, "setup: %s\n", err);
        hem_scene_free(&scene);
        return 1;
    }
    const size_t nf = 3u * (size_t)s.n;
    float *E0 = malloc(nf * 4), *H0 = malloc(nf * 4);
    float *Ew = malloc(nf * 4), *Hw = malloc(nf * 4), *Ex = malloc(nf * 4), *Hx = malloc(nf * 4);
    int fails = 0;
    if (!E0 || !H0 || !Ew || !Hw || !Ex || !Hx) {
        fails = 1;
        goto out;
    }
    fill_random(E0, nf, 1u);
    fill_random(H0, nf, 2u);
    const double nodes = (double)s.n * 1e-6;
    printf("grid %d cells per side: %.2f M nodes, %u steps per run, %d runs per variant\n", cells,
           nodes, steps, reps);
    /* the variants take turns, run by run, so a change in the machine's load hits all alike */
    enum { NV = 7 };
    static const char *const label[NV] = {"wgsl-8x8x4",     "wgsl-32x4x2", "wgsl-unchecked-8x8x4",
                                          "msl-8x8x4",      "msl-32x4x2",  "msl-fast-8x8x4",
                                          "msl-fast-32x4x2"};
    static const uint32_t shape[2][3] = {{HEM_FIELD_WG_X, HEM_FIELD_WG_Y, HEM_FIELD_WG_Z},
                                         {32u, 4u, 2u}};
    double rate[NV][16];
    size_t worst_words[NV] = {0};
    double worst_diff[NV] = {0};
    for (int r = 0; r < reps && r < 16; ++r) {
        for (int v = 0; v < NV; ++v) {
            float *E = v == 0 ? Ew : Ex, *H = v == 0 ? Hw : Hx;
            double m;
            if (v < 3) {
                /* the WGSL shape comes from HEM_FIELD_WG, read when the solver is made */
                const char *was = getenv("HEM_FIELD_WG");
                char *keep = was ? strdup(was) : NULL;
                setenv("HEM_FIELD_WG", v == 1 ? "32,4,2" : "8,8,4", 1);
                m = run_wgsl(gpu, &s, v == 2, E0, H0, steps, 1, E, H);
                if (keep) {
                    setenv("HEM_FIELD_WG", keep, 1);
                    free(keep);
                } else {
                    unsetenv("HEM_FIELD_WG");
                }
            } else {
                const int fast = v >= 5, sh = (v - 3) % 2;
                m = run_msl(dev, pipes[fast][0], pipes[fast][1], &s, E0, H0, steps, 1, shape[sh], E,
                            H);
            }
            rate[v][r] = m;
            fails += m <= 0.0;
            if (v > 0) {
                double d1, d2;
                const size_t n1 = compare(Ew, Ex, nf, &d1), n2 = compare(Hw, Hx, nf, &d2);
                if (n1 + n2 > worst_words[v]) {
                    worst_words[v] = n1 + n2;
                }
                worst_diff[v] = fmax(worst_diff[v], fmax(d1, d2));
            }
        }
    }
    const int nr = reps < 16 ? reps : 16;
    double med[NV];
    for (int v = 0; v < NV; ++v) {
        double x[16];
        memcpy(x, rate[v], sizeof(double) * (size_t)nr);
        for (int i = 1; i < nr; ++i) { /* insertion sort */
            for (int j = i; j > 0 && x[j - 1] > x[j]; --j) {
                const double t = x[j];
                x[j] = x[j - 1];
                x[j - 1] = t;
            }
        }
        med[v] = nr % 2 ? x[nr / 2] : 0.5 * (x[nr / 2 - 1] + x[nr / 2]);
        printf("METAL %4d %-22s median %8.1f  best %8.1f  worst %8.1f Mnode-steps/s  "
               "(median %+.1f%% against wgsl-8x8x4)\n",
               cells, label[v], med[v], x[nr - 1], x[0], 100.0 * (med[v] / med[0] - 1.0));
        if (v > 0) {
            printf("MATCH %4d %-22s %zu words differ, largest |difference| %.3g\n", cells, label[v],
                   worst_words[v], worst_diff[v]);
        }
    }
    printf("METAL %4d msl-32x4x2 against wgsl-32x4x2: %+.1f%%; msl-8x8x4 against wgsl-8x8x4: "
           "%+.1f%%\n",
           cells, 100.0 * (med[4] / med[1] - 1.0), 100.0 * (med[3] / med[0] - 1.0));
out:
    free(E0);
    free(H0);
    free(Ew);
    free(Hw);
    free(Ex);
    free(Hx);
    hem_fdtd_setup_free(&s);
    hem_scene_free(&scene);
    return fails;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        HemGpu gpu;
        HemGpuOptions opt;
        hem_gpu_options_from_env(&opt);
        opt.backend = HEM_GPU_BACKEND_METAL;
        memset(&gpu, 0, sizeof gpu);
        if (hem_gpu_create_instance(&gpu, &opt) != 0 ||
            hem_gpu_create_device(&gpu, &opt, NULL) != 0) {
            fprintf(stderr, "no Metal device through wgpu-native\n");
            return 1;
        }
        id<MTLDevice> dev = (__bridge id<MTLDevice>)wgpuDeviceGetNativeMetalDevice(gpu.device);
        if (!dev) {
            fprintf(stderr, "wgpu-native gave no MTLDevice\n");
            hem_gpu_destroy(&gpu);
            return 1;
        }
        printf("device %s (wgpu-native %s, adapter %s), MSL buffers %s\n", dev.name.UTF8String,
               hem_gpu_backend_name(gpu.backend_type), gpu.adapter_name,
               use_private() ? "private" : "shared");
        id<MTLComputePipelineState> pipes[2][2];
        for (int v = 0; v < 2; ++v) {
            MTLCompileOptions *co = [MTLCompileOptions new];
            if (@available(macOS 15.0, *)) {
                co.mathMode = v ? MTLMathModeFast : MTLMathModeSafe;
            } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
                co.fastMathEnabled = v ? YES : NO;
#pragma clang diagnostic pop
            }
            NSError *e = nil;
            id<MTLLibrary> lib = [dev newLibraryWithSource:kMsl options:co error:&e];
            if (!lib) {
                fprintf(stderr, "MSL: %s\n", e.localizedDescription.UTF8String);
                return 1;
            }
            for (int k = 0; k < 2; ++k) {
                id<MTLFunction> fn = [lib newFunctionWithName:k ? @"update_e" : @"update_h"];
                pipes[v][k] = [dev newComputePipelineStateWithFunction:fn error:&e];
                if (!pipes[v][k]) {
                    fprintf(stderr, "MSL pipeline: %s\n", e.localizedDescription.UTF8String);
                    return 1;
                }
            }
        }
        const char *env = getenv("HEM_BENCH_STEPS");
        const long scale = env && atol(env) > 0 ? atol(env) : 1;
        int fails = 0;
        static const int sizes[] = {48, 96, 160, 224};
        const int count = argc > 1 ? argc - 1 : 4;
        for (int i = 0; i < count; ++i) {
            const int cells = argc > 1 ? atoi(argv[i + 1]) : sizes[i];
            if (cells < 24 || cells > 400) {
                fprintf(stderr, "cells per side must be 24..400\n");
                return 2;
            }
            /* about 2 G node-steps per timed run (half a second to a few seconds), at least 64 */
            const double n = pow(cells + 1.0, 3.0);
            uint32_t steps = (uint32_t)fmax(64.0, 2e9 / n) * (uint32_t)scale;
            steps = (steps + 63u) / 64u * 64u;
            fails += bench_size(&gpu, dev, pipes, cells, steps, 5);
        }
        hem_gpu_destroy(&gpu);
        return fails ? 1 : 0;
    }
}
