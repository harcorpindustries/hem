/*
 * The particle step on the GPU (shaders/particles.wgsl), kernel for kernel the CPU reference
 * (particles_core.c). The store lives in two buffers (A and its gather target B, swapped every
 * step); keys, indices, cell ranges and counters live in the shared numerics' integer scratch U,
 * whose in-place scan (hem_gpu_num_scan_scratch) carries the radix sort. Nothing is read back
 * during a step: the particles held are counted on the GPU, and the host bounds the work by
 * what it last read plus what it injected since.
 *
 * With mpm species the state carries their side arrays after the eight base arrays (F, C, V0,
 * plastic state: PT_MPM_AUX more), C holds the grid (node velocity and mass) after the
 * deposits, and each step runs the stress pass (affine matrices into B, free until the gather)
 * and the node gather before the push. With grains (dem) their rows follow (radius, angular
 * velocity, force, torque, the history slots' partners and floats: PT_DEM_ROWS), and their
 * forces, second half kick and cells' sums run after the gather. With sph species the state's
 * last two arrays are their density and pressure, and each step runs the three neighbour passes
 * (density, the equation of state, the rates into B) after the mpm ones and before the push.
 */
#include "particles/particles.h"

#include "embed/particles_wgsl.h"
#include "gpu/gpu_context.h"
#include "numerics/gpu_num.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    K_INJECT = 0,
    K_INJ_COUNT,
    K_PUSH,
    K_FLAG,
    K_SCATTER,
    K_RANGES,
    K_COUNT,
    K_GATHER,
    K_DEPOSIT,
    K_RAND,
    K_FORCE,
    K_EXCHANGE,
    K_MPM_STRESS,
    K_MPM_GRID,
    K_SPH_DENSITY,
    K_SPH_APPLY,
    K_SPH_RATES,
    K_DEM_FORCES,
    K_DEM_KICK,
    K_DEM_TALLY,
    K_N
};

/* header words of C (shaders/particles.wgsl) */
enum {
    H_METHOD = 0,
    H_MASS = 16,
    H_VOLUME = 32,
    H_CAP = 48,
    H_NCELL,
    H_KEYS,
    H_VALS,
    H_KEYS2,
    H_VALS2,
    H_FLAGS,
    H_RANGES,
    H_COUNT,
    H_CARRIER,
    H_GRAVITY,
    H_DEPOSIT,
    H_NSPECIES,
    H_DRAG = 64, /* droplets, 16 each: drag law, material density, diameter, Stokes time */
    H_RHOP = 80,
    H_DIAM = 96,
    H_TAUS = 112,
    H_RHOF = 128, /* carrier density and viscosity (no field) */
    H_MUF,
    H_CRHO,  /* carrier density field [ncell] */
    H_FACC,  /* impulse on the carrier, summed [3 ncell] */
    H_IMP,   /* drag impulse of each particle this step [3 cap] */
    H_JPUB,  /* the impulse published last, not in the carrier yet [3 ncell] */
    H_GRID,  /* mpm: the grid: node velocity [3 ncell], node mass [ncell] */
    H_WIDTH, /* arrays per particle in the state (8, + PT_MPM_AUX, + PT_DEM_ROWS, + PT_SPH_AUX) */
    H_MPM,   /* 1 when a species is mpm */
    H_MAT = 144,                              /* mpm: PT_MAT floats per species */
    H_FRIC = H_MAT + PT_MAT * PT_MAX_SPECIES, /* mpm: friction of the six faces */
    H_RHO0 = H_FRIC + 8, /* SPH, 16 each: rest density, kernel mass, Tait coefficient */
    H_KMASS = H_RHO0 + PT_MAX_SPECIES,
    H_BCOEF = H_KMASS + PT_MAX_SPECIES,
    H_SH = H_BCOEF + PT_MAX_SPECIES, /* SPH scalars */
    H_C0,
    H_ALPHA,
    H_DELTA,
    H_SUMMATION,
    H_DIMS,
    H_NORM,
    H_SPHAUX,            /* the state array of the density (the pressure follows; 0: no SPH) */
    H_DEMROW = H_SH + 8, /* grains: the state array of the radius (their rows follow; 0: none) */
    H_DPS,               /* grains: per grain after the forces [PT_DEM_PS cap] */
    H_DTAL,              /* grains: per cell [PT_DEM_TALLY ncell] */
    H_GROUND,
    H_GZ,
    H_GCX,
    H_GCY,
    H_GR,
    /* grains' contact constants: per species pair (16 x 16) and per species against walls */
    H_ESTAR,
    H_GSTAR = H_ESTAR + PT_MAX_SPECIES * PT_MAX_SPECIES,
    H_ZETA = H_GSTAR + PT_MAX_SPECIES * PT_MAX_SPECIES,
    H_MU = H_ZETA + PT_MAX_SPECIES * PT_MAX_SPECIES,
    H_MUR = H_MU + PT_MAX_SPECIES * PT_MAX_SPECIES,
    H_WESTAR = H_MUR + PT_MAX_SPECIES * PT_MAX_SPECIES,
    H_WGSTAR = H_WESTAR + PT_MAX_SPECIES,
    H_WZETA = H_WGSTAR + PT_MAX_SPECIES,
    H_WMU = H_WZETA + PT_MAX_SPECIES,
    H_WMUR = H_WMU + PT_MAX_SPECIES,
    H_WORDS = H_WMUR + PT_MAX_SPECIES
};

#define COUNTERS (2 + PT_MAX_SPECIES) /* held, dropped, removed per species */

struct PtGpu {
    HemGpu gpu;
    int have_gpu;
    HemGpuNum *num;
    int kernel;
    WGPUBuffer a, b, c;
    uint32_t cap, ncell, n[3], width;
    int has_mpm;
    uint32_t hdr[H_WORDS];
    uint32_t scratch; /* first word of the scan's scratch in U */
    uint32_t upper;   /* bound on the particles held */
    uint64_t c_len;
    int droplets;    /* a species is a droplet: the drag on the carrier is summed */
    int dem;         /* a species is a grain */
    uint32_t demrow; /* the state array of the grains' first row */
};

static float u2f(uint32_t u) {
    float f;
    memcpy(&f, &u, 4);
    return f;
}

const char *pt_gpu_adapter(const PtGpu *g) {
    return g ? g->gpu.adapter_name : "";
}

void pt_gpu_destroy(PtGpu *g) {
    if (!g) {
        return;
    }
    if (g->num) {
        WGPUBuffer bs[3] = {g->a, g->b, g->c};
        for (int i = 0; i < 3; ++i) {
            if (bs[i]) {
                hem_gpu_num_forget(g->num, bs[i]);
                wgpuBufferRelease(bs[i]);
            }
        }
        hem_gpu_num_destroy(g->num);
    }
    if (g->have_gpu) {
        hem_gpu_destroy(&g->gpu);
    }
    free(g);
}

static HemGpuNumParams params(const PtGpu *g, uint32_t n) {
    HemGpuNumParams p;
    memset(&p, 0, sizeof p);
    p.nx = g->n[0];
    p.ny = g->n[1];
    p.nz = g->n[2];
    p.n = n;
    return p;
}

static int run(PtGpu *g, int k, HemGpuNumParams *p, uint64_t items) {
    return hem_gpu_num_run(g->num, g->kernel + k, g->a, g->b, g->c, p, items);
}

PtGpu *pt_gpu_create(long cap, const PtStep *st, char *err, size_t err_size) {
    PtGpu *g = (PtGpu *)calloc(1, sizeof *g);
    if (!g) {
        snprintf(err, err_size, "out of memory");
        return NULL;
    }
    HemGpuOptions opt;
    hem_gpu_options_from_env(&opt);
    if (hem_gpu_create_instance(&g->gpu, &opt) != 0 ||
        hem_gpu_create_device(&g->gpu, &opt, NULL) != 0) {
        snprintf(err, err_size, "no GPU");
        hem_gpu_destroy(&g->gpu);
        free(g);
        return NULL;
    }
    g->have_gpu = 1;
    const uint64_t ncell = (uint64_t)st->n[0] * st->n[1] * st->n[2];
    const uint64_t c = cap > 0 ? (uint64_t)cap : 1u;
    const uint64_t words = 5u * c + ncell + 3u + COUNTERS + 8u + c / 128u + 64u;
    g->has_mpm = st->has_mpm;
    for (int k = 0; k < st->nspecies; ++k) {
        g->dem |= st->method[k] == PT_DEM;
    }
    /* the state's rows: the eight base arrays, mpm's side arrays, the grains', sph's last */
    g->demrow = g->dem ? 8u + (st->has_mpm ? PT_MPM_AUX : 0u) : 0u;
    g->width = 8u + (st->has_mpm ? PT_MPM_AUX : 0u) + (g->dem ? PT_DEM_ROWS : 0u) +
               (st->sph ? PT_SPH_AUX : 0u);
    const uint64_t state = (uint64_t)g->width * c;
    g->c_len = H_WORDS + 27u * ncell + 3u * c +
               (g->dem ? (uint64_t)PT_DEM_TALLY * ncell + (uint64_t)PT_DEM_PS * c : 0u);
    uint64_t big = state > g->c_len ? state : g->c_len;
    big = big > words ? big : words;
    if (big > 0x3FFFFFF0u || (g->gpu.limits.maxStorageBufferBindingSize &&
                              big * 4u > g->gpu.limits.maxStorageBufferBindingSize)) {
        snprintf(err, err_size, "the particles need %.0f MB per GPU buffer; the GPU allows %.0f MB",
                 (double)big * 4e-6, (double)g->gpu.limits.maxStorageBufferBindingSize / 1e6);
        pt_gpu_destroy(g);
        return NULL;
    }
    g->cap = (uint32_t)c;
    g->ncell = (uint32_t)ncell;
    memcpy(g->n, st->n, sizeof g->n);
    g->num = hem_gpu_num_create(&g->gpu, (uint32_t)words, err, err_size);
    if (!g->num) {
        pt_gpu_destroy(g);
        return NULL;
    }
    static const char *const entries[K_N] = {
        "pt_inject",    "pt_inject_count", "pt_push",       "pt_flag",     "pt_scatter",
        "pt_ranges",    "pt_count",        "pt_gather",     "pt_deposit",  "pt_rand",
        "pt_force",     "pt_exchange",     "pt_mpm_stress", "pt_mpm_grid", "pt_sph_density",
        "pt_sph_apply", "pt_sph_rates",    "pt_dem_forces", "pt_dem_kick", "pt_dem_tally"};
    g->kernel =
        hem_gpu_num_add_kernels(g->num, "particles", hem_embed_particles_wgsl, entries, K_N);
    g->a = hem_gpu_num_buffer(g->num, "pt-state", state * 4u);
    g->b = hem_gpu_num_buffer(g->num, "pt-gather", state * 4u);
    g->c = hem_gpu_num_buffer(g->num, "pt-model", g->c_len * 4u);
    if (g->kernel < 0 || !g->a || !g->b || !g->c) {
        const char *e = hem_gpu_num_error(g->num);
        snprintf(err, err_size, "particle GPU set-up failed: %s", e ? e : "out of memory");
        pt_gpu_destroy(g);
        return NULL;
    }
    uint32_t *h = g->hdr;
    h[H_CAP] = g->cap;
    h[H_NCELL] = g->ncell;
    h[H_KEYS] = 0;
    h[H_VALS] = g->cap;
    h[H_KEYS2] = 2u * g->cap;
    h[H_VALS2] = 3u * g->cap;
    h[H_FLAGS] = 4u * g->cap;
    h[H_RANGES] = 5u * g->cap;
    h[H_COUNT] = h[H_RANGES] + g->ncell + 3u;
    g->scratch = h[H_COUNT] + COUNTERS + 8u;
    h[H_CARRIER] = H_WORDS;
    h[H_GRAVITY] = H_WORDS + 3u * g->ncell;
    h[H_DEPOSIT] = H_WORDS + 6u * g->ncell;
    h[H_CRHO] = H_WORDS + 16u * g->ncell;
    h[H_FACC] = H_WORDS + 17u * g->ncell;
    h[H_IMP] = H_WORDS + 20u * g->ncell;
    h[H_JPUB] = H_WORDS + 20u * g->ncell + 3u * g->cap;
    h[H_GRID] = H_WORDS + 23u * g->ncell + 3u * g->cap;
    h[H_WIDTH] = g->width;
    h[H_MPM] = g->has_mpm ? 1u : 0u;
    h[H_SPHAUX] = st->sph ? g->width - PT_SPH_AUX : 0u;
    h[H_DEMROW] = g->demrow;
    h[H_DTAL] = H_WORDS + 27u * g->ncell + 3u * g->cap;
    h[H_DPS] = h[H_DTAL] + (uint32_t)PT_DEM_TALLY * g->ncell;
    for (int k = 0; k < st->nspecies; ++k) {
        g->droplets |= st->method[k] == PT_DROPLET;
    }
    uint32_t zero[COUNTERS] = {0};
    float *fz = (float *)calloc(3u * (size_t)g->ncell, sizeof(float));
    const int zrc = fz ? hem_gpu_num_upload(g->num, g->c, (uint64_t)h[H_FACC] * 4u, fz,
                                            3u * (uint64_t)g->ncell * 4u) |
                             hem_gpu_num_upload(g->num, g->c, (uint64_t)h[H_JPUB] * 4u, fz,
                                                3u * (uint64_t)g->ncell * 4u)
                       : -1;
    free(fz);
    if (zrc != 0 || pt_gpu_set_fields(g, st) != 0 ||
        hem_gpu_num_upload(g->num, hem_gpu_num_scratch(g->num), (uint64_t)h[H_COUNT] * 4u, zero,
                           sizeof zero) != 0) {
        snprintf(err, err_size, "particle GPU upload failed: %s", hem_gpu_num_error(g->num));
        pt_gpu_destroy(g);
        return NULL;
    }
    return g;
}

int pt_gpu_set_fields(PtGpu *g, const PtStep *st) {
    float head[H_WORDS];
    memset(head, 0, sizeof head);
    for (int s = 0; s < PT_MAX_SPECIES; ++s) {
        head[H_METHOD + s] = u2f(st->method[s]);
        head[H_MASS + s] = st->mass[s];
        head[H_VOLUME + s] = st->volume[s];
        head[H_DRAG + s] = u2f(st->drag[s]);
        head[H_RHOP + s] = st->rho_p[s];
        head[H_DIAM + s] = st->diam[s];
        head[H_TAUS + s] = st->tau_s[s];
        for (int k = 0; k < PT_MAT; ++k) {
            head[H_MAT + PT_MAT * s + k] = st->mat[s][k];
        }
        head[H_RHO0 + s] = st->rho0[s];
        head[H_KMASS + s] = st->kmass[s];
        head[H_BCOEF + s] = st->bcoef[s];
    }
    for (int f = 0; f < 6; ++f) {
        head[H_FRIC + f] = st->friction[f];
    }
    for (int w = H_CAP; w < H_DRAG; ++w) {
        head[w] = u2f(g->hdr[w]);
    }
    for (int w = H_CRHO; w < H_MAT; ++w) {
        head[w] = u2f(g->hdr[w]);
    }
    head[H_NSPECIES] = u2f((uint32_t)st->nspecies);
    head[H_RHOF] = st->rho_f;
    head[H_MUF] = st->mu_f;
    head[H_SH] = st->sh;
    head[H_C0] = st->c0;
    head[H_ALPHA] = st->alpha;
    head[H_DELTA] = st->delta;
    head[H_SUMMATION] = u2f(st->summation);
    head[H_DIMS] = u2f(st->dims);
    head[H_NORM] = st->norm;
    head[H_SPHAUX] = u2f(g->hdr[H_SPHAUX]);
    for (int w = H_DEMROW; w <= H_DTAL; ++w) {
        head[w] = u2f(g->hdr[w]);
    }
    head[H_GROUND] = u2f(st->ground);
    head[H_GZ] = st->ground_z;
    head[H_GCX] = st->ground_c[0];
    head[H_GCY] = st->ground_c[1];
    head[H_GR] = st->ground_r;
    for (int k = 0; k < PT_MAX_SPECIES * PT_MAX_SPECIES; ++k) {
        head[H_ESTAR + k] = st->estar[k];
        head[H_GSTAR + k] = st->gstar[k];
        head[H_ZETA + k] = st->zeta[k];
        head[H_MU + k] = st->mu[k];
        head[H_MUR + k] = st->mur[k];
    }
    for (int k = 0; k < PT_MAX_SPECIES; ++k) {
        head[H_WESTAR + k] = st->w_estar[k];
        head[H_WGSTAR + k] = st->w_gstar[k];
        head[H_WZETA + k] = st->w_zeta[k];
        head[H_WMU + k] = st->w_mu[k];
        head[H_WMUR + k] = st->w_mur[k];
    }
    if (hem_gpu_num_upload(g->num, g->c, 0, head, sizeof head) != 0) {
        return -1;
    }
    const uint64_t f = 3u * (uint64_t)g->ncell * 4u;
    if (st->carrier &&
        hem_gpu_num_upload(g->num, g->c, (uint64_t)g->hdr[H_CARRIER] * 4u, st->carrier, f) != 0) {
        return -1;
    }
    if (st->gravity &&
        hem_gpu_num_upload(g->num, g->c, (uint64_t)g->hdr[H_GRAVITY] * 4u, st->gravity, f) != 0) {
        return -1;
    }
    if (st->carrier_rho && hem_gpu_num_upload(g->num, g->c, (uint64_t)g->hdr[H_CRHO] * 4u,
                                              st->carrier_rho, (uint64_t)g->ncell * 4u) != 0) {
        return -1;
    }
    return 0;
}

/* The state array of the store's side array k: mpm's after the base arrays, sph's after the
 * grains' rows. */
static uint64_t aux_row(const PtGpu *g, uint64_t k) {
    const uint64_t mpm = g->has_mpm ? PT_MPM_AUX : 0u;
    return 8u + k + (g->dem && k >= mpm ? (uint64_t)PT_DEM_ROWS : 0u);
}

int pt_gpu_set_store(PtGpu *g, const PtStore *s) {
    if (s->n > (long)g->cap || s->cap != (long)g->cap ||
        (uint32_t)s->naux + 8u + (g->dem ? PT_DEM_ROWS : 0u) != g->width) {
        return -1;
    }
    const uint64_t c = g->cap, n = (uint64_t)s->n;
    for (uint64_t a = 0; a < 3 && n > 0; ++a) {
        if (hem_gpu_num_upload(g->num, g->a, a * c * 4u, s->x + a * c, n * 4u) != 0 ||
            hem_gpu_num_upload(g->num, g->a, (3u + a) * c * 4u, s->v + a * c, n * 4u) != 0) {
            return -1;
        }
    }
    if (n > 0 && (hem_gpu_num_upload(g->num, g->a, 6u * c * 4u, s->sp, n * 4u) != 0 ||
                  hem_gpu_num_upload(g->num, g->a, 7u * c * 4u, s->id, n * 4u) != 0)) {
        return -1;
    }
    for (uint64_t k = 0; k < (uint64_t)s->naux && n > 0; ++k) {
        if (hem_gpu_num_upload(g->num, g->a, aux_row(g, k) * c * 4u, s->aux + k * c, n * 4u) != 0) {
            return -1;
        }
    }
    for (uint64_t k = 0; g->dem && n > 0 && k < PT_DEM_ROWS; ++k) {
        const void *src = k < PT_DEM_FLOATS ? (const void *)(s->dem + k * c)
                          : k < PT_DEM_FLOATS + PT_DEM_SLOTS
                              ? (const void *)(s->cid + (k - PT_DEM_FLOATS) * c)
                              : (const void *)(s->hist + (k - PT_DEM_FLOATS - PT_DEM_SLOTS) * c);
        if (hem_gpu_num_upload(g->num, g->a, (g->demrow + k) * c * 4u, src, n * 4u) != 0) {
            return -1;
        }
    }
    uint32_t cnt[COUNTERS] = {0};
    cnt[0] = (uint32_t)n;
    g->upper = (uint32_t)n;
    return hem_gpu_num_upload(g->num, hem_gpu_num_scratch(g->num), (uint64_t)g->hdr[H_COUNT] * 4u,
                              cnt, sizeof cnt);
}

/* Sort the first n keys of U (values alongside) and find the ranges of nkeys keys. */
static int sort_and_bin(PtGpu *g, uint32_t n, uint32_t nkeys) {
    const int bits = pt_key_bits(nkeys - 1u);
    uint32_t src = g->hdr[H_KEYS], dst = g->hdr[H_KEYS2];
    for (int b = 0; b < bits && n > 0; ++b) {
        HemGpuNumParams p = params(g, n);
        p.u0 = src;
        p.u1 = dst;
        p.u2 = (uint32_t)b;
        if (run(g, K_FLAG, &p, n) != 0 ||
            hem_gpu_num_scan_scratch(g->num, g->hdr[H_FLAGS], n, g->scratch) != 0 ||
            run(g, K_SCATTER, &p, n) != 0) {
            return -1;
        }
        const uint32_t t = src;
        src = dst;
        dst = t;
    }
    HemGpuNumParams r = params(g, n);
    r.u0 = nkeys;
    return run(g, K_RANGES, &r, (uint64_t)n + 1u);
}

/* The parameters of the push and the mpm kernels: cell size and dt in ga, region size in gb,
 * the faces in u0 (2 bits each: the particle walls from bit 0, the mpm walls from bit 12),
 * what fields there are in u1, uniform gravity in ihx2..ihz2. */
static HemGpuNumParams step_params(const PtGpu *g, const PtStep *st, uint32_t n) {
    HemGpuNumParams p = params(g, n);
    p.ga[0] = st->h[0];
    p.ga[1] = st->h[1];
    p.ga[2] = st->h[2];
    p.ga[3] = st->dt;
    p.gb[0] = st->L[0];
    p.gb[1] = st->L[1];
    p.gb[2] = st->L[2];
    for (int a = 0; a < 3; ++a) {
        p.u0 |= (st->wall[2 * a] & 3u) << (4 * a);
        p.u0 |= (st->wall[2 * a + 1] & 3u) << (4 * a + 2);
    }
    for (int f = 0; f < 6; ++f) {
        p.u0 |= (st->mpm_wall[f] & 3u) << (12 + 2 * f);
    }
    p.u1 = (st->carrier ? 1u : 0u) | (st->gravity ? 2u : 0u) | (st->carrier_rho ? 8u : 0u) |
           (st->two_way ? 16u : 0u);
    p.gb[3] = st->vol;
    p.ihx2 = st->g[0];
    p.ihy2 = st->g[1];
    p.ihz2 = st->g[2];
    return p;
}

static int rebin(PtGpu *g, const PtStep *st) {
    const uint32_t n = g->upper;
    if (n == 0) {
        return 0;
    }
    HemGpuNumParams p = params(g, n);
    p.ga[0] = st->h[0];
    p.ga[1] = st->h[1];
    p.ga[2] = st->h[2];
    p.u1 = 4u;
    if (run(g, K_PUSH, &p, n) != 0 || sort_and_bin(g, n, g->ncell + 2u) != 0) {
        return -1;
    }
    HemGpuNumParams q = params(g, n);
    if (run(g, K_GATHER, &q, n) != 0 || run(g, K_COUNT, &q, 1) != 0) {
        return -1;
    }
    const WGPUBuffer t = g->a;
    g->a = g->b;
    g->b = t;
    return 0;
}

int pt_gpu_step(PtGpu *g, const PtStep *st, const PtInject *inj, int ninj, uint64_t seed) {
    int injected = 0;
    for (int k = 0; k < ninj; ++k) {
        const PtInject *q = &inj[k];
        if (q->count == 0) {
            continue;
        }
        HemGpuNumParams p = params(g, q->count);
        p.u0 = q->first_id;
        p.u1 = q->species;
        p.color = (uint32_t)seed;
        p.u3 = (uint32_t)(seed >> 32);
        for (int a = 0; a < 3; ++a) {
            p.ga[a] = q->lo[a];
            p.gb[a] = q->ext[a];
        }
        p.ihx2 = q->vel[0];
        p.ihy2 = q->vel[1];
        p.ihz2 = q->vel[2];
        p.omega = q->vol;
        memcpy(&p.cx, &q->spread[0], 4);
        memcpy(&p.cy, &q->spread[1], 4);
        memcpy(&p.cz, &q->spread[2], 4);
        p.gb[3] = q->radius; /* grains (omega: mpm's volume) */
        p.ga[3] = q->size_spread;
        if (run(g, K_INJECT, &p, q->count) != 0) {
            return -1;
        }
        HemGpuNumParams c = params(g, q->count);
        if (run(g, K_INJ_COUNT, &c, 1) != 0) {
            return -1;
        }
        const uint64_t up = (uint64_t)g->upper + q->count;
        g->upper = up > g->cap ? g->cap : (uint32_t)up;
        injected = 1;
    }
    const uint32_t n = g->upper;
    if (n == 0) {
        return 0;
    }
    if (g->has_mpm) {
        /* the grid half reads the cell ranges: new particles binned first (as the CPU) */
        if (injected && rebin(g, st) != 0) {
            return -1;
        }
        HemGpuNumParams m = step_params(g, st, n);
        if (run(g, K_MPM_STRESS, &m, n) != 0) {
            return -1;
        }
        HemGpuNumParams gp = step_params(g, st, g->ncell);
        if (run(g, K_MPM_GRID, &gp, g->ncell) != 0) {
            return -1;
        }
    }
    HemGpuNumParams p = step_params(g, st, n);
    if (st->two_way) {
        /* the cells' droplets and fluid relax together (pt_cpu_exchange) */
        HemGpuNumParams e = p;
        e.n = g->ncell;
        if (run(g, K_EXCHANGE, &e, g->ncell) != 0) {
            return -1;
        }
    }
    /* SPH: the neighbour sums over the ranges of the last sort: the densities (into B), the
     * new densities and pressures, then the accelerations (into B) the push reads (after the
     * mpm grid, the last reader of B) */
    if (st->sph && (run(g, K_SPH_DENSITY, &p, n) != 0 || run(g, K_SPH_APPLY, &p, n) != 0 ||
                    run(g, K_SPH_RATES, &p, n) != 0)) {
        return -1;
    }
    if (run(g, K_PUSH, &p, n) != 0 || sort_and_bin(g, n, g->ncell + 2u) != 0) {
        return -1;
    }
    if (g->droplets) {
        HemGpuNumParams f = params(g, g->ncell);
        if (run(g, K_FORCE, &f, g->ncell) != 0) {
            return -1;
        }
    }
    HemGpuNumParams q = params(g, n);
    if (run(g, K_GATHER, &q, n) != 0 || run(g, K_COUNT, &q, 1) != 0) {
        return -1;
    }
    const WGPUBuffer t = g->a;
    g->a = g->b;
    g->b = t;
    if (g->dem) {
        /* the grains' forces on the sorted store, the second half kick, the cells' sums */
        HemGpuNumParams d = p, c = p;
        c.n = g->ncell;
        if (run(g, K_DEM_FORCES, &d, n) != 0 || run(g, K_DEM_KICK, &d, n) != 0 ||
            run(g, K_DEM_TALLY, &c, g->ncell) != 0) {
            return -1;
        }
    }
    return 0;
}

int pt_gpu_rebin(PtGpu *g, const PtStep *st) {
    return rebin(g, st);
}

int pt_gpu_count(PtGpu *g, long *n) {
    uint32_t c = 0;
    if (hem_gpu_num_download(g->num, hem_gpu_num_scratch(g->num), (uint64_t)g->hdr[H_COUNT] * 4u,
                             &c, 4) != 0) {
        return -1;
    }
    *n = (long)c;
    return 0;
}

int pt_gpu_get_store(PtGpu *g, PtStore *s, long *removed, long *dropped) {
    uint32_t cnt[COUNTERS];
    const WGPUBuffer U = hem_gpu_num_scratch(g->num);
    if (hem_gpu_num_download(g->num, U, (uint64_t)g->hdr[H_COUNT] * 4u, cnt, sizeof cnt) != 0 ||
        cnt[0] > g->cap || s->cap != (long)g->cap ||
        (uint32_t)s->naux + 8u + (g->dem ? PT_DEM_ROWS : 0u) != g->width) {
        return -1;
    }
    const uint64_t c = g->cap, n = cnt[0];
    for (uint64_t a = 0; a < 3 && n > 0; ++a) {
        if (hem_gpu_num_download(g->num, g->a, a * c * 4u, s->x + a * c, n * 4u) != 0 ||
            hem_gpu_num_download(g->num, g->a, (3u + a) * c * 4u, s->v + a * c, n * 4u) != 0) {
            return -1;
        }
    }
    if (n > 0 && (hem_gpu_num_download(g->num, g->a, 6u * c * 4u, s->sp, n * 4u) != 0 ||
                  hem_gpu_num_download(g->num, g->a, 7u * c * 4u, s->id, n * 4u) != 0)) {
        return -1;
    }
    for (uint64_t k = 0; k < (uint64_t)s->naux && n > 0; ++k) {
        if (hem_gpu_num_download(g->num, g->a, aux_row(g, k) * c * 4u, s->aux + k * c, n * 4u) !=
            0) {
            return -1;
        }
    }
    for (uint64_t k = 0; g->dem && s->dem && n > 0 && k < PT_DEM_ROWS; ++k) {
        void *dst = k < PT_DEM_FLOATS ? (void *)(s->dem + k * c)
                    : k < PT_DEM_FLOATS + PT_DEM_SLOTS
                        ? (void *)(s->cid + (k - PT_DEM_FLOATS) * c)
                        : (void *)(s->hist + (k - PT_DEM_FLOATS - PT_DEM_SLOTS) * c);
        if (hem_gpu_num_download(g->num, g->a, (g->demrow + k) * c * 4u, dst, n * 4u) != 0) {
            return -1;
        }
    }
    s->n = (long)n;
    *dropped += (long)cnt[1];
    for (int k = 0; k < PT_MAX_SPECIES; ++k) {
        removed[k] += (long)cnt[2 + k];
    }
    /* the counters start again; the bound is exact now */
    memset(cnt + 1, 0, sizeof cnt - sizeof cnt[0]);
    g->upper = (uint32_t)n;
    return hem_gpu_num_upload(g->num, U, (uint64_t)g->hdr[H_COUNT] * 4u, cnt, sizeof cnt);
}

int pt_gpu_take_force(PtGpu *g, float *facc) {
    const uint64_t bytes = 3u * (uint64_t)g->ncell * 4u;
    if (hem_gpu_num_download(g->num, g->c, (uint64_t)g->hdr[H_FACC] * 4u, facc, bytes) != 0) {
        return -1;
    }
    float *z = (float *)calloc(3u * (size_t)g->ncell, sizeof(float));
    const int rc =
        z ? hem_gpu_num_upload(g->num, g->c, (uint64_t)g->hdr[H_FACC] * 4u, z, bytes) : -1;
    free(z);
    return rc;
}

int pt_gpu_take_dem(PtGpu *g, float *tal) {
    if (!g->dem) {
        return 0;
    }
    const uint64_t nc = g->ncell;
    if (hem_gpu_num_download(g->num, g->c, (uint64_t)g->hdr[H_DTAL] * 4u, tal,
                             (uint64_t)PT_DEM_TALLY * nc * 4u) != 0) {
        return -1;
    }
    float *z = (float *)calloc(4u * (size_t)nc, sizeof(float));
    const int rc =
        z ? hem_gpu_num_upload(g->num, g->c, (uint64_t)g->hdr[H_DTAL] * 4u, z, 4u * nc * 4u) : -1;
    free(z);
    return rc;
}

int pt_gpu_set_dem(PtGpu *g, const float *tal) {
    if (!g->dem) {
        return 0;
    }
    return hem_gpu_num_upload(g->num, g->c, (uint64_t)g->hdr[H_DTAL] * 4u, tal,
                              (uint64_t)PT_DEM_TALLY * g->ncell * 4u);
}

int pt_gpu_set_published(PtGpu *g, const float *jpub) {
    return hem_gpu_num_upload(g->num, g->c, (uint64_t)g->hdr[H_JPUB] * 4u, jpub,
                              3u * (uint64_t)g->ncell * 4u);
}

int pt_gpu_deposit(PtGpu *g, float *dep) {
    HemGpuNumParams p = params(g, g->ncell);
    if (run(g, K_DEPOSIT, &p, g->ncell) != 0) {
        return -1;
    }
    return hem_gpu_num_download(g->num, g->c, (uint64_t)g->hdr[H_DEPOSIT] * 4u, dep,
                                (uint64_t)g->ncell * PT_DEPOSIT * 4u);
}

int pt_gpu_sort_test(PtGpu *g, const uint32_t *keys, uint32_t n, size_t nkeys, uint32_t *out_keys,
                     uint32_t *out_vals, uint32_t *cell_start) {
    if (n > g->cap || nkeys + 1u > (size_t)g->ncell + 3u) {
        return -1;
    }
    uint32_t *vals = (uint32_t *)malloc((n ? n : 1u) * sizeof(uint32_t));
    if (!vals) {
        return -1;
    }
    for (uint32_t i = 0; i < n; ++i) {
        vals[i] = i;
    }
    const WGPUBuffer U = hem_gpu_num_scratch(g->num);
    int rc = hem_gpu_num_upload(g->num, U, (uint64_t)g->hdr[H_KEYS] * 4u, keys, (uint64_t)n * 4u);
    rc = rc ? rc
            : hem_gpu_num_upload(g->num, U, (uint64_t)g->hdr[H_VALS] * 4u, vals, (uint64_t)n * 4u);
    free(vals);
    rc = rc ? rc : sort_and_bin(g, n, (uint32_t)nkeys);
    rc = rc ? rc
            : hem_gpu_num_download(g->num, U, (uint64_t)g->hdr[H_KEYS] * 4u, out_keys,
                                   (uint64_t)n * 4u);
    rc = rc ? rc
            : hem_gpu_num_download(g->num, U, (uint64_t)g->hdr[H_VALS] * 4u, out_vals,
                                   (uint64_t)n * 4u);
    return rc ? rc
              : hem_gpu_num_download(g->num, U, (uint64_t)g->hdr[H_RANGES] * 4u, cell_start,
                                     ((uint64_t)nkeys + 1u) * 4u);
}

int pt_gpu_rand_test(PtGpu *g, uint64_t seed, uint32_t purpose, uint32_t n, uint32_t *out) {
    if ((uint64_t)4u * n > g->hdr[H_COUNT]) {
        return -1;
    }
    HemGpuNumParams p = params(g, n);
    p.u0 = purpose;
    p.u1 = (uint32_t)seed;
    p.u2 = (uint32_t)(seed >> 32);
    if (run(g, K_RAND, &p, n) != 0) {
        return -1;
    }
    return hem_gpu_num_download(g->num, hem_gpu_num_scratch(g->num), 0, out, (uint64_t)n * 16u);
}
