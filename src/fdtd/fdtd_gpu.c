#include "fdtd/fdtd_gpu.h"

#include "fdtd/dft_decim.h"
#include "fdtd/fdtd_tune.h"
#include "hem/hem.h"
#include "io/run_state.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "embed/fdtd_wgsl.h"

typedef struct GpuParams {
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
    uint32_t goff[4], gn[4]; /* part of a larger grid (decomp.h); gn = this grid otherwise */
} GpuParams;

typedef struct GpuMonitor {
    uint32_t axis, index, w, h, nfreq, offset, u0, v0;
    uint32_t ncomp, pad0, pad1, pad2;
    uint32_t code[8];
    uint32_t fslot[8]; /* column of each frequency in the phasor table */
} GpuMonitor;

/* The solver shader with the field updates' workgroup shape filled in (malloc'd). */
/* Floats a packed plane holds: the largest of the three plane sizes. */
static uint64_t pack_floats(const HemFdtdSetup *s) {
    const uint64_t a = (uint64_t)s->ny * s->nz, b = (uint64_t)s->nx * s->nz,
                   c = (uint64_t)s->nx * s->ny;
    const uint64_t m = a > b ? a : b;
    return m > c ? m : c;
}

/* IEEE 754 binary16 to binary32 (exact) and back (round to nearest, ties to even; overflow
 * to infinity). */
float hem_half_to_float(uint16_t h) {
    const uint32_t sign = (uint32_t)(h & 0x8000u) << 16;
    uint32_t e = (h >> 10) & 0x1Fu, m = h & 0x3FFu, bits;
    if (e == 0x1Fu) {
        bits = sign | 0x7F800000u | (m << 13);
    } else if (e != 0u) {
        bits = sign | ((e + 112u) << 23) | (m << 13);
    } else if (m == 0u) {
        bits = sign;
    } else { /* subnormal: normalise */
        e = 113u;
        while (!(m & 0x400u)) {
            m <<= 1;
            --e;
        }
        bits = sign | (e << 23) | ((m & 0x3FFu) << 13);
    }
    float f;
    memcpy(&f, &bits, sizeof f);
    return f;
}

uint16_t hem_float_to_half(float f) {
    uint32_t x;
    memcpy(&x, &f, sizeof x);
    const uint16_t sign = (uint16_t)((x >> 16) & 0x8000u);
    const uint32_t ax = x & 0x7FFFFFFFu;
    if (ax >= 0x7F800000u) { /* inf or NaN */
        return (uint16_t)(sign | 0x7C00u | (ax > 0x7F800000u ? 0x200u : 0u));
    }
    if (ax >= 0x477FF000u) { /* rounds to more than 65504 */
        return (uint16_t)(sign | 0x7C00u);
    }
    if (ax < 0x38800000u) { /* below the smallest normal half: subnormal or zero */
        if (ax < 0x33000000u) {
            return sign;
        }
        const uint32_t e = ax >> 23, m = (ax & 0x7FFFFFu) | 0x800000u;
        const uint32_t shift = 126u - e; /* 14 to 24 */
        uint32_t r = m >> shift;
        const uint32_t rem = m & ((1u << shift) - 1u), half = 1u << (shift - 1u);
        if (rem > half || (rem == half && (r & 1u))) {
            ++r;
        }
        return (uint16_t)(sign | r);
    }
    uint32_t r = (ax - 0x38000000u) >> 13;
    const uint32_t rem = ax & 0x1FFFu;
    if (rem > 0x1000u || (rem == 0x1000u && (r & 1u))) {
        ++r;
    }
    return (uint16_t)(sign | r);
}

/* The preview precision's edits of fdtd.wgsl and reduce.wgsl: fields stored as f16, H kept as
 * 256 H (a power of two, so the scaling is exact). */
static const char *const k_half_edits[4] = {
    "alias FT = f32; // @field-type", "alias FT = f16; // @field-type",
    "const H_STORE: f32 = 1.0; // @field-h-store", "const H_STORE: f32 = 256.0; // @field-h-store"};

const char *hem_fdtd_preview_refusal(const HemFdtdSetup *s) {
    /* 16-bit fields hold their accuracy for waves (gpu.f16_preview: a plane wave on a
     * dielectric sphere), not for the near field of a current source, whose slowly varying
     * part is lost in the rounding (the same test's dipole); ports and particles were not
     * shown to hold it either */
    if (s->nsrc > 0) {
        return "the scene has current sources";
    }
    if (s->nport > 0) {
        return "the scene has lumped ports";
    }
    if (s->pic) {
        return "the scene has charged particles";
    }
    return NULL;
}

char *hem_fdtd_half_variant(const char *wgsl) {
    return hem_gpu_wgsl_edit(wgsl, "enable f16;\n", k_half_edits, 2);
}

char *hem_fdtd_mat_variant(const char *wgsl, HemMatPack f) {
    char bits[64], shift[64];
    snprintf(bits, sizeof bits, "const MAT_BITS: u32 = %uu; // @mat-bits", f.bits);
    snprintf(shift, sizeof shift, "const MAT_LOG2: u32 = %uu; // @mat-log2", f.log2);
    const char *edits[4];
    edits[0] = "const MAT_BITS: u32 = 8u; // @mat-bits";
    edits[1] = bits;
    edits[2] = "const MAT_LOG2: u32 = 0u; // @mat-log2";
    edits[3] = shift;
    return hem_gpu_wgsl_edit(wgsl, NULL, edits, 2);
}

static char *field_shader_plain(const uint32_t wg[3]);

static char *field_shader(const uint32_t wg[3], int half, HemMatPack mat) {
    char *plain = field_shader_plain(wg);
    if (plain && mat.bits != 8u) {
        char *m = hem_fdtd_mat_variant(plain, mat);
        free(plain);
        plain = m;
    }
    if (!plain || !half) {
        return plain;
    }
    char *h = hem_fdtd_half_variant(plain);
    free(plain);
    return h;
}

static char *field_shader_plain(const uint32_t wg[3]) {
    static const char token[] = "@workgroup_size(8, 8, 4) // field";
    char repl[64];
    snprintf(repl, sizeof repl, "@workgroup_size(%u, %u, %u) // field", wg[0], wg[1], wg[2]);
    const char *src = hem_embed_fdtd_wgsl;
    size_t count = 0;
    for (const char *p = strstr(src, token); p; p = strstr(p + 1, token)) {
        ++count;
    }
    const size_t tl = sizeof token - 1, rl = strlen(repl);
    char *out = (char *)malloc(strlen(src) + count * (rl > tl ? rl - tl : 0) + 1);
    if (!out) {
        return NULL;
    }
    char *o = out;
    for (const char *p = src;;) {
        const char *hit = strstr(p, token);
        if (!hit) {
            memcpy(o, p, strlen(p) + 1);
            break;
        }
        memcpy(o, p, (size_t)(hit - p));
        o += hit - p;
        memcpy(o, repl, rl);
        o += rl;
        p = hit + tl;
    }
    return out;
}

/* The distinct monitor frequencies (each monitor frequency's column among them). */
static int phasor_table(HemFdtdGpu *g) {
    const HemFdtdSetup *s = g->s;
    uint32_t total = 0;
    for (uint32_t i = 0; i < s->nmon; ++i) {
        total += s->mon[i].nfreq;
    }
    g->phasor_freq = (double *)calloc(total ? total : 1u, sizeof(double));
    if (!g->phasor_freq) {
        return -1;
    }
    for (uint32_t i = 0; i < s->nmon; ++i) {
        for (uint32_t f = 0; f < s->mon[i].nfreq; ++f) {
            uint32_t k = 0;
            while (k < g->phasor_nf && g->phasor_freq[k] != s->mon[i].freq[f]) {
                ++k;
            }
            if (k == g->phasor_nf) {
                g->phasor_freq[g->phasor_nf++] = s->mon[i].freq[f];
            }
        }
    }
    const size_t floats = 4u * (1u + (size_t)g->batch * (g->phasor_nf ? g->phasor_nf : 1u));
    g->phasor_host = (float *)calloc(floats, sizeof(float));
    return g->phasor_host ? 0 : -1;
}

static uint32_t phasor_slot(const HemFdtdGpu *g, double f) {
    uint32_t k = 0;
    while (k + 1u < g->phasor_nf && g->phasor_freq[k] != f) {
        ++k;
    }
    return k;
}

/* Phasors of steps [first, first + count): the phase is reduced to whole cycles in double, so
 * it stays exact however long the run (sin and cos then see [0, 2 pi)). */
static void write_phasors(HemFdtdGpu *g, uint32_t first, uint32_t count) {
    const HemFdtdSetup *s = g->s;
    float *h = g->phasor_host;
    const uint32_t nf = g->phasor_nf;
    const uint32_t head[4] = {first, nf, 0u, 0u};
    memcpy(h, head, sizeof head);
    const double two_pi = 6.283185307179586476925;
    for (uint32_t t = 0; t < count; ++t) {
        const double n = (double)(first + t);
        /* decimated: the step's weight in the sum (dft_decim.h) */
        const double w = hem_dft_weight(first + t, s->steps, s->dft_every);
        for (uint32_t f = 0; f < nf; ++f) {
            const double fdt = g->phasor_freq[f] * s->dt;
            const double ce = fmod(fdt * (n + 1.0), 1.0), ch = fmod(fdt * (n + 0.5), 1.0);
            float *o = &h[4u * (1u + (size_t)t * nf + f)];
            o[0] = (float)(w * cos(two_pi * ce));
            o[1] = (float)(w * sin(two_pi * ce));
            o[2] = (float)(w * cos(two_pi * ch));
            o[3] = (float)(w * sin(two_pi * ch));
        }
    }
    wgpuQueueWriteBuffer(g->gpu->queue, g->phasor, 0, h,
                         4u * sizeof(float) * (1u + (size_t)count * nf));
}

static WGPUBuffer make_buffer(HemGpu *gpu, const char *label, uint64_t size, WGPUBufferUsage usage,
                              const void *data) {
    if (size < 16) {
        size = 16; /* bindings must be non-empty */
    }
    size = (size + 3u) & ~(uint64_t)3u;
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv(label);
    bd.size = size;
    bd.usage = usage | WGPUBufferUsage_CopyDst;
    if ((usage & WGPUBufferUsage_Storage) && (usage & WGPUBufferUsage_CopySrc)) {
        bd.usage |= hem_gpu_readable_usage(gpu); /* read back: in place on unified memory */
    }
    WGPUBuffer b = wgpuDeviceCreateBuffer(gpu->device, &bd);
    if (b && data) {
        wgpuQueueWriteBuffer(gpu->queue, b, 0, data, (size_t)size);
    }
    return b;
}

/* Upload `bytes` from `data` into a buffer padded to at least 16 bytes. */
static WGPUBuffer make_buffer_from(HemGpu *gpu, const char *label, const void *data, uint64_t bytes,
                                   WGPUBufferUsage usage) {
    uint64_t padded = bytes < 16 ? 16 : (bytes + 3u) & ~(uint64_t)3u;
    if (!data || bytes == padded) {
        return make_buffer(gpu, label, padded, usage, data);
    }
    void *tmp = calloc(1, (size_t)padded);
    if (!tmp) {
        return NULL;
    }
    memcpy(tmp, data, (size_t)bytes);
    WGPUBuffer b = make_buffer(gpu, label, padded, usage, tmp);
    free(tmp);
    return b;
}

static int gpu_fail(HemFdtdGpu *g, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g->error, sizeof g->error, fmt, ap);
    va_end(ap);
    HEM_FAIL("fdtd: %s", g->error);
    return -1;
}

/* -1 (with the reason) when the device reported an error since the last check. */
static int check_device(HemFdtdGpu *g) {
    const char *msg = hem_gpu_error_since(g->gpu, g->err_mark);
    g->err_mark = hem_gpu_error_mark(g->gpu);
    if (msg) {
        snprintf(g->error, sizeof g->error, "%s", msg);
        return -1;
    }
    return 0;
}

/* Start of a group of GPU calls: errors other users of a shared device (the app's renderer)
 * reported earlier are theirs, so only a lost device stops us here. */
static int begin_ops(HemFdtdGpu *g) {
    g->err_mark = hem_gpu_error_mark(g->gpu);
    return check_device(g);
}

/* Every storage buffer must fit the device's buffer and binding limits. */
static int check_size(HemFdtdGpu *g, const char *what, uint64_t bytes) {
    const WGPULimits *l = &g->gpu->limits;
    const uint64_t cap = l->maxStorageBufferBindingSize < l->maxBufferSize
                             ? l->maxStorageBufferBindingSize
                             : l->maxBufferSize;
    if (bytes > cap) {
        return gpu_fail(g, "%s needs %.1f MiB, more than the GPU allows in one buffer (%.1f MiB)",
                        what, (double)bytes / 1048576.0, (double)cap / 1048576.0);
    }
    return 0;
}

/* Workgroup counts of 3-D dispatches must fit the per-dimension limit. */
static int check_groups(HemFdtdGpu *g, const char *what, uint64_t x, uint64_t y, uint64_t z) {
    if (x > g->max_groups || y > g->max_groups || z > g->max_groups) {
        return gpu_fail(
            g, "%s needs %llu x %llu x %llu workgroups, the GPU allows %u per dimension", what,
            (unsigned long long)x, (unsigned long long)y, (unsigned long long)z, g->max_groups);
    }
    return 0;
}

typedef HemGpuBindSpec BindSpec;

WGPUBindGroup hem_fdtd_gpu_bind(HemFdtdGpu *g, WGPUComputePipeline pipe, uint32_t group,
                                const HemGpuBindSpec *spec, size_t count) {
    WGPUBindGroupEntry entries[12];
    if (count > 12) {
        return NULL;
    }
    for (size_t i = 0; i < count; ++i) {
        WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
        e.binding = spec[i].binding;
        e.buffer = spec[i].buffer;
        e.offset = 0;
        e.size = wgpuBufferGetSize(spec[i].buffer);
        entries[i] = e;
    }
    WGPUBindGroupLayout layout = wgpuComputePipelineGetBindGroupLayout(pipe, group);
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    d.layout = layout;
    d.entryCount = count;
    d.entries = count ? entries : NULL;
    WGPUBindGroup bg = wgpuDeviceCreateBindGroup(g->gpu->device, &d);
    wgpuBindGroupLayoutRelease(layout);
    return bg;
}

static WGPUBindGroup make_bind_group(HemFdtdGpu *g, WGPUComputePipeline pipe, const BindSpec *spec,
                                     size_t count) {
    return hem_fdtd_gpu_bind(g, pipe, 0, spec, count);
}

WGPUBuffer hem_fdtd_gpu_buffer(HemGpu *gpu, const char *label, uint64_t size, WGPUBufferUsage usage,
                               const void *data) {
    return make_buffer(gpu, label, size, usage, data);
}

int hem_fdtd_gpu_fail(HemFdtdGpu *g, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g->error, sizeof g->error, fmt, ap);
    va_end(ap);
    HEM_FAIL("fdtd: %s", g->error);
    return -1;
}

int hem_fdtd_gpu_check_size(HemFdtdGpu *g, const char *what, uint64_t bytes) {
    return check_size(g, what, bytes);
}

int hem_fdtd_gpu_init(HemFdtdGpu *g, HemGpu *gpu, const HemFdtdSetup *s) {
    memset(g, 0, sizeof *g);
    g->gpu = gpu;
    g->s = s;
    g->batch = 64;
    g->max_groups = gpu->limits.maxComputeWorkgroupsPerDimension
                        ? gpu->limits.maxComputeWorkgroupsPerDimension
                        : 65535u;
    const HemFieldShapeSource shape = hem_fdtd_field_shape(gpu, g->wg);
    if (shape != HEM_SHAPE_BUILTIN && shape != HEM_SHAPE_SET) {
        HEM_INFO("fdtd: field updates in %ux%ux%u workgroups (%s)", g->wg[0], g->wg[1], g->wg[2],
                 hem_fdtd_shape_source_name(shape));
    }
    g->tiling = gpu->tiling;
    g->mat = hem_fdtd_mat_pack(s);
    const char *no_half = hem_fdtd_preview_refusal(s);
    g->half = s->preview && gpu->shader_f16 && !no_half;
    if (s->preview && !gpu->shader_f16) {
        HEM_WARN("fdtd: this GPU has no 16-bit floats; the preview precision runs at full "
                 "precision");
    } else if (s->preview && no_half) {
        HEM_WARN("fdtd: %s, so the preview precision runs at full precision", no_half);
    }
    if (g->tiling) {
        /* the tiled kernels' shape is fixed: the tile is the workgroup */
        if (g->wg[0] != 8u || g->wg[1] != 8u || g->wg[2] != 4u) {
            HEM_INFO("fdtd: tiled field updates use 8x8x4 workgroups (HEM_FIELD_WG ignored)");
        }
        g->wg[0] = 8u;
        g->wg[1] = 8u;
        g->wg[2] = 4u;
    }
    g->err_mark = hem_gpu_error_mark(gpu);
    if (hem_gpu_error_since(gpu, g->err_mark)) {
        return gpu_fail(g, "%s", hem_gpu_error_since(gpu, g->err_mark));
    }

    /* f16 storage in the preview precision; a storage binding is a whole number of words */
    const uint64_t field_bytes =
        g->half ? (3ull * s->n * 2u + 3u) & ~(uint64_t)3u : 3ull * s->n * sizeof(float);
    const uint64_t steps = s->steps;
    if (s->dft_count >= 0xFFFFFFFFull || s->psi_count >= 0xFFFFFFFFull ||
        check_size(g, "the field grid", field_bytes) != 0 ||
        check_size(g, "the material map", hem_mat_pack_words(g->mat, s->n) * 4u) != 0 ||
        check_size(g, "the CPML auxiliary fields", s->psi_count * sizeof(float)) != 0 ||
        check_size(g, "the DFT monitors", s->dft_count * sizeof(float)) != 0 ||
        check_size(g, "the source waveforms", steps * s->nsrc * 4u) != 0 ||
        check_size(g, "the probe record", steps * s->nprobe * 4u) != 0 ||
        check_size(g, "the port voltage record", steps * s->nport * 4u) != 0 ||
        check_size(g, "the port edges", (uint64_t)s->nport_edge * 4u) != 0 ||
        check_size(g, "the plane-wave line", (uint64_t)s->inc_len * 4u) != 0 ||
        check_size(g, "the plane-wave waveform", s->inc_wave ? steps * 4u : 0u) != 0 ||
        check_size(g, "the dispersive state", (uint64_t)s->ndisp * 32u) != 0 ||
        check_size(g, "the conformal faces", (uint64_t)s->nconf * HEM_CONF_STRIDE * 4u) != 0 ||
        check_size(g, "the material table", (uint64_t)s->n_coef * HEM_MAX_POLES * 16u) != 0) {
        if (!g->error[0]) {
            gpu_fail(g, "the run is too large for the GPU");
        }
        return -1;
    }
    {
        const uint64_t pu = s->nx > s->ny ? s->nx : s->ny, pv = s->ny > s->nz ? s->ny : s->nz;
        if (check_groups(g, "the field update", (s->nx + g->wg[0] - 1u) / g->wg[0],
                         (s->ny + g->wg[1] - 1u) / g->wg[1],
                         (s->nz + g->wg[2] - 1u) / g->wg[2]) != 0 ||
            check_groups(g, "the slice packing", (s->ny + 7u) / 8u, (s->nz + 7u) / 8u, 1u) != 0 ||
            check_groups(g, "the slice packing", (s->nx + 7u) / 8u,
                         ((s->ny > s->nz ? s->ny : s->nz) + 7u) / 8u, 1u) != 0 ||
            check_groups(g, "the periodic boundaries", (pu + 7u) / 8u, (pv + 7u) / 8u, 3u) != 0) {
            return -1;
        }
        uint32_t ext = 0;
        for (int a = 0; a < 3; ++a) {
            const uint32_t e = s->tf_rhi[a] - s->tf_rlo[a] + 1u;
            ext = e > ext ? e : ext;
        }
        if (s->tfsf && check_groups(g, "the plane-wave box faces", (ext + 7u) / 8u, (ext + 7u) / 8u,
                                    18u) != 0) {
            return -1;
        }
        for (uint32_t i = 0; i < s->nmon; ++i) {
            if (check_groups(g, "a DFT monitor", (s->mon[i].w + 15u) / 16u,
                             (s->mon[i].h + 15u) / 16u, 1u) != 0) {
                return -1;
            }
        }
    }

    const WGPUBufferUsage st = WGPUBufferUsage_Storage;
    GpuParams p;
    memset(&p, 0, sizeof p);
    p.nx = s->nx;
    p.ny = s->ny;
    p.nz = s->nz;
    p.n = (uint32_t)s->n;
    p.inv_dx = (float)(1.0 / s->dx);
    p.inv_dy = (float)(1.0 / s->dy);
    p.inv_dz = (float)(1.0 / s->dz);
    p.nsrc = s->nsrc;
    p.nprobe = s->nprobe;
    p.total_steps = s->steps;
    p.npx = s->np[0];
    p.npy = s->np[1];
    p.npz = s->np[2];
    p.sx = (uint32_t)s->slab[0];
    p.sy = (uint32_t)s->slab[1];
    p.sz = (uint32_t)s->slab[2];
    p.ndisp = s->ndisp;
    p.nport = s->nport;
    p.nconf = s->nconf;
    p.inv_dt = (float)(1.0 / s->dt);
    p.periodic = s->periodic[0] | (s->periodic[1] << 1) | (s->periodic[2] << 2);
    p.tfsf = (uint32_t)s->tfsf;
    p.pw_axis = s->pw_axis;
    p.pw_dir = s->pw_dir;
    p.pw_e = s->pw_e;
    p.pw_h = s->pw_h;
    p.pw_hsign = s->pw_hsign;
    p.inc_off = s->inc_off;
    p.inc_len = s->inc_len;
    p.inc_src = s->inc_src;
    p.inc_ce = s->inc_ce;
    p.inc_ch = s->inc_ch;
    for (int a = 0; a < 3; ++a) {
        p.tf_lo2[a] = s->tf_lo2[a];
        p.tf_hi2[a] = s->tf_hi2[a];
        p.face_lo[a] = s->tf_face_lo[a];
        p.face_hi[a] = s->tf_face_hi[a];
        p.tf_rlo[a] = s->tf_rlo[a];
        p.tf_rhi[a] = s->tf_rhi[a];
        const uint32_t dims[3] = {s->nx, s->ny, s->nz};
        p.goff[a] = s->gn[a] ? s->goff[a] : 0u;
        p.gn[a] = s->gn[a] ? s->gn[a] : dims[a];
    }
    g->params = make_buffer_from(gpu, "fdtd-params", &p, sizeof p, WGPUBufferUsage_Uniform);
    g->E = make_buffer(gpu, "fdtd-E", field_bytes, st | WGPUBufferUsage_CopySrc, NULL);
    g->H = make_buffer(gpu, "fdtd-H", field_bytes, st | WGPUBufferUsage_CopySrc, NULL);
    if (g->mat.bits == 8u) {
        g->mat_e = make_buffer_from(gpu, "fdtd-mat-e", s->mat_e, s->n * sizeof(uint32_t), st);
        g->mat_h = make_buffer_from(gpu, "fdtd-mat-h", s->mat_h, s->n * sizeof(uint32_t), st);
    } else {
        /* fewer bits per index: pack, upload and free the packed copy */
        const uint64_t words = hem_mat_pack_words(g->mat, s->n);
        uint32_t *packed = (uint32_t *)malloc((size_t)words * sizeof(uint32_t));
        if (packed && hem_mat_pack(g->mat, s->mat_e, s->n, packed) == 0) {
            g->mat_e = make_buffer_from(gpu, "fdtd-mat-e", packed, words * 4u, st);
        }
        if (packed && hem_mat_pack(g->mat, s->mat_h, s->n, packed) == 0) {
            g->mat_h = make_buffer_from(gpu, "fdtd-mat-h", packed, words * 4u, st);
        }
        free(packed);
    }
    g->coef = make_buffer_from(gpu, "fdtd-coef", s->coef, (uint64_t)s->n_coef * 16u, st);
    g->src_idx = make_buffer_from(gpu, "fdtd-src-idx", s->src_idx, (uint64_t)s->nsrc * 4u, st);
    g->src_wave =
        make_buffer_from(gpu, "fdtd-src-wave", s->src_wave, (uint64_t)s->steps * s->nsrc * 4u, st);
    g->probe_idx =
        make_buffer_from(gpu, "fdtd-probe-idx", s->probe_idx, (uint64_t)s->nprobe * 4u, st);
    g->probe_out = make_buffer(gpu, "fdtd-probe-out", (uint64_t)s->steps * s->nprobe * 4u,
                               st | WGPUBufferUsage_CopySrc, NULL);
    g->prof = make_buffer_from(gpu, "fdtd-pml-prof", s->pml_prof,
                               2ull * (s->nx + s->ny + s->nz) * 16u, st);
    /* state arrays are read back for checkpoints (CopySrc) */
    const WGPUBufferUsage sts = st | WGPUBufferUsage_CopySrc;
    g->psi_e = make_buffer(gpu, "fdtd-psi-e", s->psi_count * 4u, sts, NULL);
    g->psi_h = make_buffer(gpu, "fdtd-psi-h", s->psi_count * 4u, sts, NULL);
    g->inc_e = make_buffer(gpu, "fdtd-inc-e", (uint64_t)s->inc_len * 4u, sts, NULL);
    g->inc_h = make_buffer(gpu, "fdtd-inc-h", (uint64_t)s->inc_len * 4u, sts, NULL);
    g->inc_wave = make_buffer_from(gpu, "fdtd-inc-wave", s->inc_wave,
                                   s->inc_wave ? (uint64_t)s->steps * 4u : 0u, st);
    g->dft = make_buffer(gpu, "fdtd-dft", s->dft_count * 4u, st | WGPUBufferUsage_CopySrc, NULL);
    g->disp_idx = make_buffer_from(gpu, "fdtd-disp-idx", s->disp_idx, (uint64_t)s->ndisp * 4u, st);
    g->disp_mat = make_buffer_from(gpu, "fdtd-disp-mat", s->disp_mat, (uint64_t)s->ndisp * 4u, st);
    g->pole_tab =
        make_buffer_from(gpu, "fdtd-pole-tab", s->pole_tab,
                         s->pole_tab ? (uint64_t)s->n_coef * HEM_MAX_POLES * 16u : 0u, st);
    g->disp_p = make_buffer(gpu, "fdtd-disp-p", (uint64_t)s->ndisp * 8u * 4u, sts, NULL);
    g->disp_dp = make_buffer(gpu, "fdtd-disp-dp", (uint64_t)s->ndisp * 4u, sts, NULL);
    {
        uint32_t tab[HEM_MAX_PORTS * 4];
        memset(tab, 0, sizeof tab);
        for (uint32_t q = 0; q < s->nport; ++q) {
            tab[q * 4 + 0] = s->port_off[q];
            tab[q * 4 + 1] = s->port_cnt[q];
            memcpy(&tab[q * 4 + 2], &s->port_scale[q], sizeof(float));
        }
        g->port_tab = make_buffer_from(gpu, "fdtd-port-tab", tab, sizeof tab, st);
    }
    g->port_edge =
        make_buffer_from(gpu, "fdtd-port-edge", s->port_edge, (uint64_t)s->nport_edge * 4u, st);
    g->port_v = make_buffer(gpu, "fdtd-port-v", (uint64_t)s->steps * s->nport * 4u,
                            st | WGPUBufferUsage_CopySrc, NULL);
    g->conf = make_buffer_from(gpu, "fdtd-conformal", s->conf,
                               (uint64_t)s->nconf * HEM_CONF_STRIDE * 4u, st);
    uint32_t zero[4] = {0, 0, 0, 0};
    g->counter = make_buffer_from(gpu, "fdtd-counter", zero, sizeof zero, sts);
    if (phasor_table(g) != 0) {
        gpu_fail(g, "out of memory");
        hem_fdtd_gpu_destroy(g);
        return -1;
    }
    g->phasor = make_buffer(gpu, "fdtd-phasor",
                            16ull * (1u + (uint64_t)g->batch * (g->phasor_nf ? g->phasor_nf : 1u)),
                            st, NULL);
    g->pack =
        make_buffer(gpu, "fdtd-pack", pack_floats(s) * 4u, st | WGPUBufferUsage_CopySrc, NULL);
    g->pack_args = make_buffer(gpu, "fdtd-pack-args", 16u, st, NULL);
    if (!g->params || !g->E || !g->H || !g->mat_e || !g->mat_h || !g->coef || !g->src_idx ||
        !g->src_wave || !g->probe_idx || !g->probe_out || !g->counter || !g->prof || !g->psi_e ||
        !g->psi_h || !g->inc_e || !g->inc_h || !g->inc_wave || !g->dft || !g->disp_idx ||
        !g->disp_mat || !g->pole_tab || !g->disp_p || !g->disp_dp || !g->port_tab ||
        !g->port_edge || !g->port_v || !g->conf || !g->phasor || !g->pack || !g->pack_args) {
        gpu_fail(g, "GPU buffer allocation failed");
        hem_fdtd_gpu_destroy(g);
        return -1;
    }

    char *src = field_shader(g->wg, g->half, g->mat);
    WGPUShaderModule mod = src ? hem_gpu_shader_module(gpu, "fdtd", src) : NULL;
    free(src);
    if (!mod) {
        gpu_fail(g, "the solver shader did not compile");
        hem_fdtd_gpu_destroy(g);
        return -1;
    }
    static const char *const entry[HEM_K_COUNT] = {
        "update_h",       "update_e",       "apply_sources", "record",       "sync_h",
        "sync_e",         "tfsf_h",         "tfsf_e",        "inc_update_h", "inc_update_e",
        "dft_plane",      "disp_pre",       "disp_post",     "conformal_h",  "pack_plane",
        "update_h_tiled", "update_e_tiled", "halo_pack",     "halo_unpack"};
    for (int k = 0; k < HEM_K_COUNT; ++k) {
        WGPUComputePipelineDescriptor pd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
        pd.label = hem_sv(entry[k]);
        pd.compute.module = mod;
        pd.compute.entryPoint = hem_sv(entry[k]);
        g->pipe[k] = wgpuDeviceCreateComputePipeline(gpu->device, &pd);
        if (!g->pipe[k]) {
            gpu_fail(g, "pipeline '%s' failed", entry[k]);
            wgpuShaderModuleRelease(mod);
            hem_fdtd_gpu_destroy(g);
            return -1;
        }
    }
    if (s->pic && hem_pic_gpu_init(g, mod) != 0) {
        wgpuShaderModuleRelease(mod);
        hem_fdtd_gpu_destroy(g);
        return -1;
    }
    wgpuShaderModuleRelease(mod);

    const BindSpec bh[] = {{0, g->params}, {1, g->E},     {2, g->H},      {4, g->mat_h},
                           {5, g->coef},   {11, g->prof}, {13, g->psi_h}, {10, g->counter}};
    const BindSpec be[] = {{0, g->params}, {1, g->E},     {2, g->H},     {3, g->mat_e},
                           {5, g->coef},   {11, g->prof}, {12, g->psi_e}};
    const BindSpec bs[] = {
        {0, g->params}, {1, g->E}, {6, g->src_idx}, {7, g->src_wave}, {10, g->counter}};
    const BindSpec bp[] = {{0, g->params},     {1, g->E},         {2, g->H},
                           {8, g->probe_idx},  {9, g->probe_out}, {10, g->counter},
                           {24, g->port_edge}, {25, g->port_tab}, {26, g->port_v}};
    g->bind[HEM_K_UPDATE_H] = make_bind_group(g, g->pipe[HEM_K_UPDATE_H], bh, 8);
    g->bind[HEM_K_UPDATE_E] = make_bind_group(g, g->pipe[HEM_K_UPDATE_E], be, 7);
    g->bind[HEM_K_UPDATE_H_TILED] = make_bind_group(g, g->pipe[HEM_K_UPDATE_H_TILED], bh, 8);
    g->bind[HEM_K_UPDATE_E_TILED] = make_bind_group(g, g->pipe[HEM_K_UPDATE_E_TILED], be, 7);
    g->bind[HEM_K_SOURCES] = make_bind_group(g, g->pipe[HEM_K_SOURCES], bs, 5);
    g->bind[HEM_K_RECORD] = make_bind_group(g, g->pipe[HEM_K_RECORD], bp, 9);
    const BindSpec bsh[] = {{0, g->params}, {2, g->H}};
    const BindSpec bse[] = {{0, g->params}, {1, g->E}};
    const BindSpec bth[] = {{0, g->params}, {2, g->H},      {4, g->mat_h},
                            {5, g->coef},   {14, g->inc_e}, {15, g->inc_h}};
    const BindSpec bte[] = {{0, g->params}, {1, g->E},      {3, g->mat_e},
                            {5, g->coef},   {14, g->inc_e}, {15, g->inc_h}};
    const BindSpec bih[] = {{0, g->params}, {14, g->inc_e}, {15, g->inc_h}};
    const BindSpec bie[] = {
        {0, g->params}, {10, g->counter}, {14, g->inc_e}, {15, g->inc_h}, {16, g->inc_wave}};
    g->bind[HEM_K_SYNC_H] = make_bind_group(g, g->pipe[HEM_K_SYNC_H], bsh, 2);
    g->bind[HEM_K_SYNC_E] = make_bind_group(g, g->pipe[HEM_K_SYNC_E], bse, 2);
    g->bind[HEM_K_TFSF_H] = make_bind_group(g, g->pipe[HEM_K_TFSF_H], bth, 6);
    g->bind[HEM_K_TFSF_E] = make_bind_group(g, g->pipe[HEM_K_TFSF_E], bte, 6);
    g->bind[HEM_K_INC_H] = make_bind_group(g, g->pipe[HEM_K_INC_H], bih, 3);
    g->bind[HEM_K_INC_E] = make_bind_group(g, g->pipe[HEM_K_INC_E], bie, 5);
    const BindSpec bdp[] = {{0, g->params},    {1, g->E},         {19, g->disp_idx},
                            {20, g->disp_mat}, {21, g->pole_tab}, {22, g->disp_p},
                            {23, g->disp_dp}};
    const BindSpec bdq[] = {{0, g->params},    {1, g->E},         {5, g->coef},
                            {19, g->disp_idx}, {20, g->disp_mat}, {23, g->disp_dp}};
    g->bind[HEM_K_DISP_PRE] = make_bind_group(g, g->pipe[HEM_K_DISP_PRE], bdp, 7);
    g->bind[HEM_K_DISP_POST] = make_bind_group(g, g->pipe[HEM_K_DISP_POST], bdq, 6);
    const BindSpec bcf[] = {{0, g->params}, {1, g->E}, {2, g->H}, {27, g->conf}};
    g->bind[HEM_K_CONFORMAL] = make_bind_group(g, g->pipe[HEM_K_CONFORMAL], bcf, 4);
    const BindSpec bpk[] = {
        {0, g->params}, {1, g->E}, {2, g->H}, {29, g->pack}, {30, g->pack_args}};
    g->bind[HEM_K_PACK_X] = make_bind_group(g, g->pipe[HEM_K_PACK_X], bpk, 5);
    /* every monitor in one table: the DFT kernel runs once per step for all of them */
    GpuMonitor *tab = (GpuMonitor *)calloc(s->nmon ? s->nmon : 1u, sizeof(GpuMonitor));
    if (!tab) {
        gpu_fail(g, "out of memory");
        hem_fdtd_gpu_destroy(g);
        return -1;
    }
    for (uint32_t i = 0; i < s->nmon; ++i) {
        const HemFdtdMonitor *m = &s->mon[i];
        GpuMonitor *gm = &tab[i];
        gm->axis = m->axis;
        gm->index = m->index;
        gm->w = m->w;
        gm->h = m->h;
        gm->nfreq = m->nfreq;
        gm->offset = (uint32_t)m->offset;
        gm->u0 = m->u0;
        gm->v0 = m->v0;
        gm->ncomp = m->ncomp;
        for (uint32_t c = 0; c < m->ncomp; ++c) {
            gm->code[c] = m->code[c];
        }
        for (uint32_t f = 0; f < m->nfreq; ++f) {
            gm->fslot[f] = phasor_slot(g, m->freq[f]);
        }
        const uint32_t mx = (m->w + 15u) / 16u, my = (m->h + 15u) / 16u;
        g->mon_gx = mx > g->mon_gx ? mx : g->mon_gx;
        g->mon_gy = my > g->mon_gy ? my : g->mon_gy;
    }
    g->mon_tab = make_buffer_from(gpu, "fdtd-monitors", tab,
                                  (uint64_t)(s->nmon ? s->nmon : 1u) * sizeof(GpuMonitor), st);
    free(tab);
    if (!g->mon_tab ||
        (s->nmon && check_groups(g, "the DFT monitors", g->mon_gx, g->mon_gy, s->nmon) != 0)) {
        if (!g->mon_tab) {
            gpu_fail(g, "out of GPU memory for the monitors");
        }
        hem_fdtd_gpu_destroy(g);
        return -1;
    }
    const BindSpec bm[] = {{0, g->params}, {1, g->E},        {2, g->H},      {10, g->counter},
                           {17, g->dft},   {18, g->mon_tab}, {28, g->phasor}};
    g->bind[HEM_K_DFT] = make_bind_group(g, g->pipe[HEM_K_DFT], bm, 7);
    for (int k = 0; k < HEM_K_COUNT; ++k) {
        if (k == HEM_K_HALO_PACK || k == HEM_K_HALO_UNPACK) {
            continue; /* bound when a multi-GPU run sets up its exchange */
        }
        if (!g->bind[k]) {
            gpu_fail(g, "bind group %d failed", k);
            hem_fdtd_gpu_destroy(g);
            return -1;
        }
    }
    /* wgpu hands back invalid objects rather than NULL: errors arrive through the device */
    if (check_device(g) != 0) {
        HEM_FAIL("fdtd: GPU setup failed: %s", g->error);
        hem_fdtd_gpu_destroy(g);
        return -1;
    }
    return 0;
}

static void dispatch(WGPUComputePassEncoder pass, HemFdtdGpu *g, int k, uint32_t x, uint32_t y,
                     uint32_t z) {
    ++g->dispatches_per_step;
    wgpuComputePassEncoderSetPipeline(pass, g->pipe[k]);
    wgpuComputePassEncoderSetBindGroup(pass, 0, g->bind[k], 0, NULL);
    wgpuComputePassEncoderDispatchWorkgroups(pass, x, y, z);
}

/* A 64-wide kernel over `groups` workgroups, folded into x * y when it exceeds the limit (the
 * kernels compute the flat index from num_workgroups and skip the overshoot). */
static void dispatch_1d(WGPUComputePassEncoder pass, HemFdtdGpu *g, int k, uint32_t groups) {
    uint32_t x = groups, y = 1;
    if (groups > g->max_groups) {
        y = (groups + g->max_groups - 1u) / g->max_groups;
        x = (groups + y - 1u) / y;
    }
    dispatch(pass, g, k, x, y, 1);
}

int hem_fdtd_gpu_run(HemFdtdGpu *g, uint32_t nsteps) {
    const HemFdtdSetup *s = g->s;
    if (begin_ops(g) != 0) {
        return -1;
    }
    if (g->step + nsteps > s->steps) {
        nsteps = s->steps - g->step;
    }
    const uint32_t gx = (s->nx + g->wg[0] - 1u) / g->wg[0];
    const uint32_t gy = (s->ny + g->wg[1] - 1u) / g->wg[1];
    const uint32_t gz = (s->nz + g->wg[2] - 1u) / g->wg[2];
    const uint32_t gs = (s->nsrc + 63u) / 64u;
    /* probes and ports: one workgroup per port, then 64 probes per workgroup */
    const uint32_t gr = s->nport + (s->nprobe + 63u) / 64u;
    const int periodic = s->periodic[0] || s->periodic[1] || s->periodic[2];
    const uint32_t pmax_u = s->nx > s->ny ? s->nx : s->ny;
    const uint32_t pmax_v = s->ny > s->nz ? s->ny : s->nz;
    const uint32_t sync_x = (pmax_u + 7u) / 8u, sync_y = (pmax_v + 7u) / 8u;
    uint32_t ext = 0; /* the plane-wave correction runs over 18 face slabs (fdtd.wgsl) */
    for (int a = 0; a < 3; ++a) {
        const uint32_t e = s->tf_rhi[a] - s->tf_rlo[a] + 1u;
        ext = e > ext ? e : ext;
    }
    const uint32_t tx = (ext + 7u) / 8u, ty = tx, tz = 18u;
    const uint32_t gi = (s->inc_len + 63u) / 64u;
    const uint32_t gd = (s->ndisp + 63u) / 64u;
    const uint32_t gc = (s->nconf + 63u) / 64u;
    while (nsteps > 0) {
        uint32_t chunk = nsteps < g->batch ? nsteps : g->batch;
        if (g->pic && hem_pic_gpu_prepare(g, chunk) != 0) {
            return -1;
        }
        if (s->nmon) {
            write_phasors(g, g->step, chunk);
        }
        WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g->gpu->device, NULL);
        WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, NULL);
        if (g->pic) {
            hem_pic_gpu_encode_pre(g, pass);
        }
        for (uint32_t i = 0; i < chunk; ++i) {
            g->dispatches_per_step = 0; /* counted by dispatch() (particle passes not included) */
            if (g->pic) {
                hem_pic_gpu_encode_gather(g, pass); /* H^{n-1/2} at the particles */
            }
            dispatch(pass, g, g->tiling ? HEM_K_UPDATE_H_TILED : HEM_K_UPDATE_H, gx, gy, gz);
            if (gc) {
                dispatch_1d(pass, g, HEM_K_CONFORMAL, gc);
            }
            if (s->tfsf) {
                dispatch(pass, g, HEM_K_TFSF_H, tx, ty, tz);
            }
            if (periodic) {
                dispatch(pass, g, HEM_K_SYNC_H, sync_x, sync_y, 3);
            }
            if (s->tfsf) {
                dispatch_1d(pass, g, HEM_K_INC_H, gi);
            }
            if (g->pic) {
                hem_pic_gpu_encode_push(g, pass, i); /* push, J^{n+1/2}, inject, emit */
            }
            if (gd) {
                dispatch_1d(pass, g, HEM_K_DISP_PRE, gd);
            }
            if (g->pic) {
                hem_pic_gpu_encode_update_e(g, pass, gx, gy, gz); /* with -Cb J */
            } else {
                dispatch(pass, g, g->tiling ? HEM_K_UPDATE_E_TILED : HEM_K_UPDATE_E, gx, gy, gz);
            }
            if (gd) {
                dispatch_1d(pass, g, HEM_K_DISP_POST, gd);
            }
            if (s->tfsf) {
                dispatch(pass, g, HEM_K_TFSF_E, tx, ty, tz);
            }
            if (gs) {
                dispatch_1d(pass, g, HEM_K_SOURCES, gs);
            }
            if (periodic) {
                dispatch(pass, g, HEM_K_SYNC_E, sync_x, sync_y, 3);
            }
            if (s->tfsf) {
                dispatch_1d(pass, g, HEM_K_INC_E, gi);
            }
            if (s->nmon && hem_dft_weight(g->step + i, s->steps, s->dft_every) != 0.0) {
                dispatch(pass, g, HEM_K_DFT, g->mon_gx, g->mon_gy, s->nmon);
            }
            if (gr) {
                dispatch_1d(pass, g, HEM_K_RECORD, gr);
            }
            if (g->e2) {
                hem_fdtd_gpu_e2_encode(g, pass); /* E^2 time sums stay on the GPU */
            }
            /* no step-counter dispatch: update_h moves the counter on (fdtd.wgsl) */
        }
        wgpuComputePassEncoderEnd(pass);
        WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
        wgpuQueueSubmit(g->gpu->queue, 1, &cmd);
        wgpuCommandBufferRelease(cmd);
        wgpuComputePassEncoderRelease(pass);
        wgpuCommandEncoderRelease(enc);
        wgpuDevicePoll(g->gpu->device, 0u, NULL);
        g->step += chunk;
        nsteps -= chunk;
        if (g->e2) {
            g->e2_steps += chunk;
        }
        if (check_device(g) != 0) {
            return -1; /* the batch was dropped: the fields are no longer valid */
        }
        if (g->pic && hem_pic_gpu_after(g) != 0) {
            return -1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ multi-GPU halo exchange */

static WGPUBuffer halo_list(HemFdtdGpu *g, const char *label, const uint32_t *kind,
                            const uint32_t *word, uint32_t n) {
    uint32_t *pairs = (uint32_t *)malloc(2u * (n ? n : 1u) * sizeof(uint32_t));
    if (!pairs) {
        return NULL;
    }
    for (uint32_t t = 0; t < n; ++t) {
        pairs[2u * t] = kind[t];
        pairs[2u * t + 1u] = word[t];
    }
    WGPUBuffer b = make_buffer_from(g->gpu, label, n ? pairs : NULL, 8u * (uint64_t)n,
                                    WGPUBufferUsage_Storage);
    free(pairs);
    return b;
}

static int read_buffer_at(HemFdtdGpu *g, WGPUBuffer src, uint64_t offset, uint64_t bytes,
                          void *dst);

int hem_fdtd_gpu_halo_init(HemFdtdGpu *g, const uint32_t *send_kind, const uint32_t *send_word,
                           uint32_t n_send, const uint32_t *recv_kind, const uint32_t *recv_word,
                           uint32_t n_recv) {
    if (begin_ops(g) != 0) {
        return -1;
    }
    const uint64_t words = (uint64_t)n_send + n_recv;
    if (check_size(g, "the halo exchange", 8u * (uint64_t)(n_send > n_recv ? n_send : n_recv)) !=
            0 ||
        check_size(g, "the halo exchange", 4u * words) != 0) {
        return -1;
    }
    g->halo_send = n_send;
    g->halo_recv = n_recv;
    g->halo_idx_send = halo_list(g, "fdtd-halo-send", send_kind, send_word, n_send);
    g->halo_idx_recv = halo_list(g, "fdtd-halo-recv", recv_kind, recv_word, n_recv);
    g->halo_buf = make_buffer(g->gpu, "fdtd-halo", 4u * words,
                              WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc, NULL);
    const uint32_t as[4] = {n_send, 0u, 0u, 0u}, ar[4] = {n_recv, n_send, 0u, 0u};
    g->halo_arg_send =
        make_buffer_from(g->gpu, "fdtd-halo-arg", as, sizeof as, WGPUBufferUsage_Uniform);
    g->halo_arg_recv =
        make_buffer_from(g->gpu, "fdtd-halo-arg", ar, sizeof ar, WGPUBufferUsage_Uniform);
    if (!g->halo_idx_send || !g->halo_idx_recv || !g->halo_buf || !g->halo_arg_send ||
        !g->halo_arg_recv) {
        return gpu_fail(g, "out of GPU memory for the halo exchange");
    }
    const BindSpec bs[] = {{1, g->E},         {2, g->H},
                           {12, g->psi_e},    {13, g->psi_h},
                           {22, g->disp_p},   {31, g->halo_idx_send},
                           {32, g->halo_buf}, {33, g->halo_arg_send}};
    const BindSpec br[] = {{1, g->E},         {2, g->H},
                           {12, g->psi_e},    {13, g->psi_h},
                           {22, g->disp_p},   {31, g->halo_idx_recv},
                           {32, g->halo_buf}, {33, g->halo_arg_recv}};
    g->bind[HEM_K_HALO_PACK] = make_bind_group(g, g->pipe[HEM_K_HALO_PACK], bs, 8);
    g->bind[HEM_K_HALO_UNPACK] = make_bind_group(g, g->pipe[HEM_K_HALO_UNPACK], br, 8);
    if (!g->bind[HEM_K_HALO_PACK] || !g->bind[HEM_K_HALO_UNPACK]) {
        return gpu_fail(g, "halo bind groups failed");
    }
    return check_device(g);
}

static int halo_pass(HemFdtdGpu *g, int k, uint32_t n) {
    if (n == 0) {
        return 0;
    }
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g->gpu->device, NULL);
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, NULL);
    dispatch_1d(pass, g, k, (n + 63u) / 64u);
    wgpuComputePassEncoderEnd(pass);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(g->gpu->queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    wgpuComputePassEncoderRelease(pass);
    wgpuCommandEncoderRelease(enc);
    wgpuDevicePoll(g->gpu->device, 0u, NULL);
    return 0;
}

int hem_fdtd_gpu_halo_pack(HemFdtdGpu *g) {
    if (!g->halo_buf || begin_ops(g) != 0) {
        return -1;
    }
    return halo_pass(g, HEM_K_HALO_PACK, g->halo_send);
}

int hem_fdtd_gpu_halo_read(HemFdtdGpu *g, float *out) {
    if (!g->halo_buf) {
        return -1;
    }
    if (g->halo_send == 0) {
        return 0;
    }
    return read_buffer_at(g, g->halo_buf, 0, 4u * (uint64_t)g->halo_send, out);
}

int hem_fdtd_gpu_halo_unpack(HemFdtdGpu *g, const float *in) {
    if (!g->halo_buf || begin_ops(g) != 0) {
        return -1;
    }
    if (g->halo_recv == 0) {
        return 0;
    }
    wgpuQueueWriteBuffer(g->gpu->queue, g->halo_buf, 4u * (uint64_t)g->halo_send, in,
                         4u * (size_t)g->halo_recv);
    return halo_pass(g, HEM_K_HALO_UNPACK, g->halo_recv);
}

/* The readback buffer, grown to at least `bytes` (kept between reads: no buffer per read). */
static WGPUBuffer staging_for(HemFdtdGpu *g, uint64_t bytes) {
    bytes = (bytes + 3u) & ~(uint64_t)3u;
    if (g->staging && g->staging_size >= bytes) {
        return g->staging;
    }
    if (g->staging) {
        wgpuBufferRelease(g->staging);
    }
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv("fdtd-readback");
    bd.size = bytes;
    bd.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
    g->staging = wgpuDeviceCreateBuffer(g->gpu->device, &bd);
    g->staging_size = g->staging ? bytes : 0u;
    return g->staging;
}

/* After a failed map the buffer may still be mapping: drop it rather than reuse it. */
static void staging_drop(HemFdtdGpu *g) {
    if (g->staging) {
        wgpuBufferRelease(g->staging);
    }
    g->staging = NULL;
    g->staging_size = 0;
}

/* Unified memory: map `bytes` at `off` of `src` in place (from the 8-byte boundary below it, as
 * mapping requires). NULL when the buffer cannot be read that way; *skip is where the bytes
 * start in what was mapped. hem_gpu_map_end(src) unmaps. */
static const unsigned char *map_direct(HemFdtdGpu *g, WGPUBuffer src, uint64_t off, uint64_t bytes,
                                       size_t *skip) {
    const uint64_t at = off & ~(uint64_t)7u, span = (off - at + bytes + 3u) & ~(uint64_t)3u;
    if (!hem_gpu_can_read_direct(g->gpu, src, at, span)) {
        return NULL;
    }
    *skip = (size_t)(off - at);
    return (const unsigned char *)hem_gpu_map_begin(g->gpu, src, (size_t)at, (size_t)span);
}

static int can_direct(const HemFdtdGpu *g, WGPUBuffer src, uint64_t off, uint64_t bytes) {
    const uint64_t at = off & ~(uint64_t)7u, span = (off - at + bytes + 3u) & ~(uint64_t)3u;
    return hem_gpu_can_read_direct(g->gpu, src, at, span);
}

static int read_direct(HemFdtdGpu *g, WGPUBuffer src, uint64_t off, uint64_t bytes, void *dst) {
    size_t skip = 0;
    const unsigned char *m = map_direct(g, src, off, bytes, &skip);
    if (!m) {
        return -1;
    }
    memcpy(dst, m + skip, (size_t)bytes);
    hem_gpu_map_end(src);
    return 0;
}

/* Copy up to two regions (src, offset, bytes) into dst0 / dst1 with one submit and one map. */
static int read_regions(HemFdtdGpu *g, WGPUBuffer src0, uint64_t off0, uint64_t bytes0, void *dst0,
                        WGPUBuffer src1, uint64_t off1, uint64_t bytes1, void *dst1) {
    if (bytes0 + bytes1 == 0) {
        return 0;
    }
    if (begin_ops(g) != 0) {
        return -1;
    }
    if ((!bytes0 || can_direct(g, src0, off0, bytes0)) &&
        (!bytes1 || can_direct(g, src1, off1, bytes1))) {
        /* unified memory: read the buffers in place, no staging copy */
        int rc = bytes0 ? read_direct(g, src0, off0, bytes0, dst0) : 0;
        if (rc == 0 && bytes1) {
            rc = read_direct(g, src1, off1, bytes1, dst1);
        }
        if (check_device(g) != 0) {
            return -1;
        }
        if (rc != 0) {
            snprintf(g->error, sizeof g->error, "GPU readback failed");
        }
        return rc;
    }
    const uint64_t pad0 = (bytes0 + 3u) & ~(uint64_t)3u, pad1 = (bytes1 + 3u) & ~(uint64_t)3u;
    WGPUBuffer staging = staging_for(g, pad0 + pad1);
    if (!staging) {
        snprintf(g->error, sizeof g->error, "GPU readback failed (no staging buffer)");
        return -1;
    }
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g->gpu->device, NULL);
    if (bytes0) {
        wgpuCommandEncoderCopyBufferToBuffer(enc, src0, off0, staging, 0, pad0);
    }
    if (bytes1) {
        wgpuCommandEncoderCopyBufferToBuffer(enc, src1, off1, staging, pad0, pad1);
    }
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(g->gpu->queue, 1, &cmd);
    int rc = 0;
    if (bytes1 == 0) {
        rc = hem_gpu_map_read(g->gpu, staging, 0, (size_t)bytes0, dst0);
    } else {
        unsigned char *both = (unsigned char *)malloc((size_t)(pad0 + bytes1));
        rc = both ? hem_gpu_map_read(g->gpu, staging, 0, (size_t)(pad0 + bytes1), both) : -1;
        if (rc == 0) {
            if (bytes0) {
                memcpy(dst0, both, (size_t)bytes0);
            }
            memcpy(dst1, both + pad0, (size_t)bytes1);
        }
        free(both);
    }
    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);
    if (rc != 0) {
        staging_drop(g);
    }
    if (check_device(g) != 0) {
        return -1;
    }
    if (rc != 0) {
        snprintf(g->error, sizeof g->error, "GPU readback failed");
    }
    return rc;
}

static int read_buffer_at(HemFdtdGpu *g, WGPUBuffer src, uint64_t offset, uint64_t bytes,
                          void *dst) {
    return read_regions(g, src, offset, bytes, dst, NULL, 0, 0, NULL);
}

int hem_fdtd_gpu_read(HemFdtdGpu *g, WGPUBuffer src, uint64_t offset, uint64_t bytes, void *dst) {
    return read_buffer_at(g, src, offset, bytes, dst);
}

static int read_buffer(HemFdtdGpu *g, WGPUBuffer src, uint64_t bytes, void *dst) {
    return read_buffer_at(g, src, 0, bytes, dst);
}

int hem_fdtd_gpu_read_probes(HemFdtdGpu *g, float *out) {
    return read_buffer(g, g->probe_out, (uint64_t)g->s->steps * g->s->nprobe * sizeof(float), out);
}

/* The preview precision: read `count` stored halves of `src` from half `first` on and widen
 * them to floats (scale: what the stored value is multiplied by, 1 or 1 / 256). */
static int read_half(HemFdtdGpu *g, WGPUBuffer src, uint64_t first, uint64_t count, float scale,
                     float *out) {
    const uint64_t lo = first & ~(uint64_t)1u;                /* copies start on a word */
    const uint64_t hi = (first + count + 1u) & ~(uint64_t)1u; /* and end on one */
    uint16_t *tmp = (uint16_t *)malloc((size_t)(hi - lo) * sizeof(uint16_t));
    if (!tmp) {
        snprintf(g->error, sizeof g->error, "out of memory reading the fields");
        return -1;
    }
    int rc = 0;
    for (uint64_t at = 0; at < hi - lo && rc == 0; at += 1u << 25) {
        const uint64_t n = hi - lo - at < (1u << 25) ? hi - lo - at : (1u << 25);
        rc = read_buffer_at(g, src, (lo + at) * 2u, n * 2u, tmp + at);
    }
    if (rc == 0) {
        const uint64_t skip = first - lo;
        for (uint64_t i = 0; i < count; ++i) {
            out[i] = hem_half_to_float(tmp[skip + i]) * scale;
        }
    }
    free(tmp);
    return rc;
}

int hem_fdtd_gpu_read_fields(HemFdtdGpu *g, float *E, float *H) {
    const uint64_t bytes = 3ull * g->s->n * sizeof(float);
    if (g->half) {
        if (E && read_half(g, g->E, 0, 3ull * g->s->n, 1.0f, E) != 0) {
            return -1;
        }
        return H ? read_half(g, g->H, 0, 3ull * g->s->n, 1.0f / 256.0f, H) : 0;
    }
    const WGPULimits *l = &g->gpu->limits;
    if (E && H && 2u * bytes <= l->maxBufferSize) {
        return read_regions(g, g->E, 0, bytes, E, g->H, 0, bytes, H); /* one submit, one map */
    }
    if (E && read_buffer(g, g->E, bytes, E) != 0) {
        return -1;
    }
    if (H && read_buffer(g, g->H, bytes, H) != 0) {
        return -1;
    }
    return 0;
}

int hem_fdtd_gpu_read_slice(HemFdtdGpu *g, int comp, int axis, uint32_t index, float *out) {
    const HemFdtdSetup *s = g->s;
    const uint64_t n = s->n;
    const WGPUBuffer src = comp < 3 ? g->E : g->H;
    const uint64_t base = (uint64_t)(comp % 3) * n; /* first float of the component */
    const uint64_t nxy = (uint64_t)s->nx * s->ny;
    if (g->half) {
        /* 16-bit storage: a kernel widens the plane into the packing buffer */
        const uint32_t dims[3] = {s->nx, s->ny, s->nz};
        if (axis < 0 || axis > 2 || index >= dims[axis] || begin_ops(g) != 0) {
            return -1;
        }
        const uint32_t w = axis == 0 ? s->ny : s->nx, h = axis == 2 ? s->ny : s->nz;
        const uint32_t args[4] = {(uint32_t)comp, index, (uint32_t)axis, 0u};
        wgpuQueueWriteBuffer(g->gpu->queue, g->pack_args, 0, args, sizeof args);
        WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g->gpu->device, NULL);
        WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, NULL);
        dispatch(pass, g, HEM_K_PACK_X, (w + 7u) / 8u, (h + 7u) / 8u, 1);
        wgpuComputePassEncoderEnd(pass);
        WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
        wgpuQueueSubmit(g->gpu->queue, 1, &cmd);
        wgpuCommandBufferRelease(cmd);
        wgpuComputePassEncoderRelease(pass);
        wgpuCommandEncoderRelease(enc);
        return read_buffer_at(g, g->pack, 0, (uint64_t)w * h * sizeof(float), out);
    }
    if (axis == 2) { /* contiguous */
        return read_buffer_at(g, src, (base + index * nxy) * sizeof(float), nxy * sizeof(float),
                              out);
    }
    if (axis == 1) { /* one row of nx floats per k, packed by one copy each */
        if (begin_ops(g) != 0) {
            return -1;
        }
        const uint64_t row = (uint64_t)s->nx * sizeof(float);
        const uint64_t first = (base + (uint64_t)index * s->nx) * sizeof(float);
        const uint64_t span = (uint64_t)(s->nz - 1u) * nxy * sizeof(float) + row;
        if (can_direct(g, src, first, span)) {
            /* unified memory: the rows straight from the mapped field, no copies on the GPU */
            size_t skip = 0;
            const unsigned char *m = map_direct(g, src, first, span, &skip);
            if (m) {
                for (uint32_t k = 0; k < s->nz; ++k) {
                    memcpy((unsigned char *)out + (size_t)k * row,
                           m + skip + (size_t)k * nxy * sizeof(float), (size_t)row);
                }
                hem_gpu_map_end(src);
            }
            if (check_device(g) != 0) {
                return -1;
            }
            return m ? 0 : -1;
        }
        WGPUBuffer staging = staging_for(g, row * s->nz);
        if (!staging) {
            return -1;
        }
        WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g->gpu->device, NULL);
        for (uint32_t k = 0; k < s->nz; ++k) {
            const uint64_t off =
                (base + (uint64_t)index * s->nx + (uint64_t)k * nxy) * sizeof(float);
            wgpuCommandEncoderCopyBufferToBuffer(enc, src, off, staging, k * row, row);
        }
        WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
        wgpuQueueSubmit(g->gpu->queue, 1, &cmd);
        int rc = hem_gpu_map_read(g->gpu, staging, 0, (size_t)(row * s->nz), out);
        wgpuCommandBufferRelease(cmd);
        wgpuCommandEncoderRelease(enc);
        if (rc != 0) {
            staging_drop(g);
        }
        if (check_device(g) != 0) {
            return -1;
        }
        return rc;
    }
    /* x planes are strided by nx: a kernel packs the plane, then ny nz floats come back */
    if (index >= s->nx || begin_ops(g) != 0) {
        return -1;
    }
    const uint32_t args[4] = {(uint32_t)comp, index, 0u, 0u};
    wgpuQueueWriteBuffer(g->gpu->queue, g->pack_args, 0, args, sizeof args);
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g->gpu->device, NULL);
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, NULL);
    dispatch(pass, g, HEM_K_PACK_X, (s->ny + 7u) / 8u, (s->nz + 7u) / 8u, 1);
    wgpuComputePassEncoderEnd(pass);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(g->gpu->queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    wgpuComputePassEncoderRelease(pass);
    wgpuCommandEncoderRelease(enc);
    return read_buffer_at(g, g->pack, 0, (uint64_t)s->ny * s->nz * sizeof(float), out);
}

int hem_fdtd_gpu_read_ports(HemFdtdGpu *g, float *out) {
    return read_buffer(g, g->port_v, (uint64_t)g->s->steps * g->s->nport * sizeof(float), out);
}

int hem_fdtd_gpu_read_dft(HemFdtdGpu *g, float *out) {
    return read_buffer(g, g->dft, g->s->dft_count * sizeof(float), out);
}

void hem_fdtd_gpu_destroy(HemFdtdGpu *g) {
    hem_fdtd_gpu_reduce_destroy(g);
    staging_drop(g);
    free(g->phasor_host);
    free(g->phasor_freq);
    hem_pic_gpu_destroy(g);
    if (g->mon_tab) {
        wgpuBufferRelease(g->mon_tab);
        g->mon_tab = NULL;
    }
    for (int k = 0; k < HEM_K_COUNT; ++k) {
        if (g->bind[k]) {
            wgpuBindGroupRelease(g->bind[k]);
        }
        if (g->pipe[k]) {
            wgpuComputePipelineRelease(g->pipe[k]);
        }
    }
    WGPUBuffer *bufs[] = {&g->params,
                          &g->E,
                          &g->H,
                          &g->mat_e,
                          &g->mat_h,
                          &g->coef,
                          &g->src_idx,
                          &g->src_wave,
                          &g->probe_idx,
                          &g->probe_out,
                          &g->counter,
                          &g->prof,
                          &g->psi_e,
                          &g->psi_h,
                          &g->inc_e,
                          &g->inc_h,
                          &g->inc_wave,
                          &g->dft,
                          &g->disp_idx,
                          &g->disp_mat,
                          &g->pole_tab,
                          &g->disp_p,
                          &g->disp_dp,
                          &g->port_edge,
                          &g->port_tab,
                          &g->port_v,
                          &g->conf,
                          &g->phasor,
                          &g->pack,
                          &g->pack_args,
                          &g->halo_idx_send,
                          &g->halo_idx_recv,
                          &g->halo_buf,
                          &g->halo_arg_send,
                          &g->halo_arg_recv};
    for (size_t i = 0; i < sizeof bufs / sizeof bufs[0]; ++i) {
        if (*bufs[i]) {
            wgpuBufferRelease(*bufs[i]);
        }
    }
    char error[sizeof g->error];
    memcpy(error, g->error, sizeof error); /* the reason outlives the cleanup */
    memset(g, 0, sizeof *g);
    memcpy(g->error, error, sizeof error);
}

/* ------------------------------------------------------------------ run state */

typedef struct GpuPart {
    const char *name;
    WGPUBuffer b;
    uint64_t floats;
    float half_scale; /* the preview precision: stored as halves times 1 / this (0: floats) */
} GpuPart;

/* the field arrays that change as the solver runs, named as the CPU solver names them */
static int gpu_parts(const HemFdtdGpu *g, GpuPart *out) {
    const HemFdtdSetup *s = g->s;
    const GpuPart parts[] = {
        {"E", g->E, 3ull * s->n, g->half ? 1.0f : 0.0f},
        {"H", g->H, 3ull * s->n, g->half ? 256.0f : 0.0f},
        {"psi_e", g->psi_e, s->psi_count, 0.0f},
        {"psi_h", g->psi_h, s->psi_count, 0.0f},
        {"inc_e", g->inc_e, s->tfsf ? s->inc_len : 0u, 0.0f},
        {"inc_h", g->inc_h, s->tfsf ? s->inc_len : 0u, 0.0f},
        {"disp_p", g->disp_p, (uint64_t)s->ndisp * 2u * HEM_MAX_POLES, 0.0f},
        {"disp_dp", g->disp_dp, s->ndisp, 0.0f},
        {"port_v", g->port_v, (uint64_t)s->steps * s->nport, 0.0f},
        {"dft", g->dft, s->dft_count, 0.0f},
        {"probes", g->probe_out, (uint64_t)s->steps * s->nprobe, 0.0f},
    };
    memcpy(out, parts, sizeof parts);
    return (int)(sizeof parts / sizeof parts[0]);
}

#define STATE_PIECE ((uint64_t)64 << 20) /* bytes read or written at a time */

int hem_fdtd_gpu_state_get(HemFdtdGpu *g, HemState *st, const char *prefix) {
    GpuPart parts[16];
    memset(parts, 0, sizeof parts);
    const int np = gpu_parts(g, parts);
    const uint64_t step = g->step;
    hem_state_put_u64(st, prefix, "step", &step, 1);
    uint32_t counter[4];
    if (hem_fdtd_gpu_read(g, g->counter, 0, sizeof counter, counter) != 0) {
        return -1;
    }
    hem_state_put(st, prefix, "counter", 0, counter, sizeof counter);
    for (int i = 0; i < np && !st->oom; ++i) {
        if (!parts[i].floats) {
            continue;
        }
        if (hem_state_put(st, prefix, parts[i].name, 1, NULL, parts[i].floats * 4u) != 0) {
            break;
        }
        unsigned char *dst = (unsigned char *)st->part[st->n - 1].data;
        if (parts[i].half_scale > 0.0f) { /* saved as floats whatever the precision */
            if (read_half(g, parts[i].b, 0, parts[i].floats, 1.0f / parts[i].half_scale,
                          (float *)(void *)dst) != 0) {
                return -1;
            }
            continue;
        }
        for (uint64_t at = 0; at < parts[i].floats * 4u; at += STATE_PIECE) {
            const uint64_t left = parts[i].floats * 4u - at;
            if (hem_fdtd_gpu_read(g, parts[i].b, at, left < STATE_PIECE ? left : STATE_PIECE,
                                  dst + at) != 0) {
                return -1;
            }
        }
    }
    if (g->pic && !st->oom) {
        char pre[64];
        snprintf(pre, sizeof pre, "%spic/", prefix);
        if (hem_pic_gpu_state_get(g, st, pre) != 0) {
            return -1;
        }
    }
    if (st->oom) {
        snprintf(g->error, sizeof g->error, "out of memory saving the run's state");
        return -1;
    }
    return 0;
}

int hem_fdtd_gpu_state_set(HemFdtdGpu *g, const HemState *st, const char *prefix, char *err,
                           size_t en) {
    GpuPart parts[16];
    memset(parts, 0, sizeof parts);
    const int np = gpu_parts(g, parts);
    uint64_t step = 0;
    if (hem_state_get_u64(st, prefix, "step", &step, 1, err, en) != 0 ||
        hem_state_check(st, prefix, "counter", 0, 16, err, en) != 0) {
        return -1;
    }
    if (step > g->s->steps) {
        snprintf(err, en, "the saved run is at step %llu, past this scene's %u steps",
                 (unsigned long long)step, g->s->steps);
        return -1;
    }
    for (int i = 0; i < np; ++i) {
        if (parts[i].floats &&
            hem_state_check(st, prefix, parts[i].name, 1, parts[i].floats * 4u, err, en) != 0) {
            return -1;
        }
    }
    if (g->pic) {
        char pre[64];
        snprintf(pre, sizeof pre, "%spic/", prefix);
        if (hem_pic_gpu_state_set(g, st, pre, err, en) != 0) {
            return -1;
        }
    }
    for (int i = 0; i < np; ++i) {
        if (!parts[i].floats) {
            continue;
        }
        const unsigned char *src =
            (const unsigned char *)hem_state_find(st, prefix, parts[i].name)->data;
        if (parts[i].half_scale > 0.0f) {
            const uint64_t nh = (parts[i].floats + 1u) & ~(uint64_t)1u;
            uint16_t *tmp = (uint16_t *)calloc((size_t)nh, sizeof(uint16_t));
            if (!tmp) {
                snprintf(err, en, "out of memory loading the run's state");
                return -1;
            }
            for (uint64_t k = 0; k < parts[i].floats; ++k) {
                float v;
                memcpy(&v, src + 4u * k, sizeof v);
                tmp[k] = hem_float_to_half(v * parts[i].half_scale);
            }
            wgpuQueueWriteBuffer(g->gpu->queue, parts[i].b, 0, tmp, (size_t)nh * 2u);
            free(tmp);
            continue;
        }
        for (uint64_t at = 0; at < parts[i].floats * 4u; at += STATE_PIECE) {
            const uint64_t left = parts[i].floats * 4u - at;
            wgpuQueueWriteBuffer(g->gpu->queue, parts[i].b, at, src + at,
                                 (size_t)(left < STATE_PIECE ? left : STATE_PIECE));
        }
    }
    wgpuQueueWriteBuffer(g->gpu->queue, g->counter, 0, hem_state_find(st, prefix, "counter")->data,
                         16);
    g->step = (uint32_t)step;
    if (check_device(g) != 0) {
        snprintf(err, en, "%s", g->error);
        return -1;
    }
    return 0;
}
