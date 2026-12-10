/*
 * The lattice Boltzmann step on the GPU (shaders/lbm.wgsl) in single precision, kernel for
 * kernel the CPU reference (fluid_cpu.c). Steps are recorded in batches into one command
 * stream; probes and forces are recorded on the GPU after the steps that are sampled and come
 * back in one read per batch.
 */
#include "fluid/fluid.h"

#include "embed/lbm_wgsl.h"
#include "hem/hem.h"
#include "gpu/gpu_context.h"
#include "numerics/gpu_num.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { K_STEP = 0, K_PROBE, K_FLINK, K_FORCE, K_WHEAT, K_N };

/* header words of the model buffer (shaders/lbm.wgsl) */
enum {
    H_INFO = 0,
    H_MASK,
    H_LBASE,
    H_LINK,
    H_MAC0,
    H_MAC1,
    H_OMEGA,
    H_SLOT,
    H_FACE,
    H_FLINK,
    H_FDEF,
    H_PROBE,
    H_REC,
    H_NFORCE,
    H_NPROBE,
    H_STRIDE,
    H_COLLISION,
    H_TURB,
    H_CLES,
    H_MAGIC,
    H_FORCE,
    H_PERIODIC = 23,
    H_Q,
    H_G,      /* word of A and B where the advection-diffusion distributions start */
    H_ND,     /* their fields */
    H_FIELD0, /* 1 when field 0 is the temperature */
    H_NMAC,   /* macroscopic values per cell */
    H_OMEGAG, /* FL_MAX_FIELDS x 256 relaxation rates */
    H_TURBG,  /* FL_MAX_FIELDS: 4 / turbulent Prandtl or Schmidt */
    H_BETA,   /* 256: expansion of each material */
    H_RHOCP,  /* 256: rho cp of each material */
    H_TFACE,  /* 6 x FL_MAX_FIELDS x (condition, value) */
    H_TSLOT,  /* FL_MAX_SLOTS x FL_MAX_FIELDS x (condition, value) */
    H_GRAV,   /* 3 n: gravity (lattice), when there is buoyancy */
    H_GSRC,   /* nd n: sources per step, when there are sources */
    H_WALLT,  /* n: coupled wall temperatures (theta) */
    H_WALL,   /* nwall: the solid cells next to the fluid */
    H_WHEAT,  /* nwall: heat into each (J), summed over steps */
    H_NWALL,
    H_DV, /* the cell's volume, m^3 */
    H_HASGRAV,
    H_HASGSRC,
    H_HASWALLT,
    H_FSCR = 45, /* 3 per force link: its force this step */
    H_NFL,       /* force links in all */
    H_WORDS = 64
};

#define BATCH 256u /* steps recorded per submit at most */

struct FlGpu {
    HemGpu gpu;
    int have_gpu;
    HemGpuNum *num;
    int kernel;
    WGPUBuffer f[2], c;
    int cur;
    int half; /* half-float storage */
    uint32_t hdr[H_WORDS];
    uint64_t f_words, c_words;
    uint64_t fw; /* words of the flow distributions at the start of each f buffer */
    uint32_t stride, nforce;
    uint32_t *host; /* staging */
    size_t host_len;
};

const char *fl_gpu_adapter(const FlGpu *g) {
    return g ? g->gpu.adapter_name : "";
}

void fl_gpu_destroy(FlGpu *g) {
    if (!g) {
        return;
    }
    if (g->num) {
        WGPUBuffer bs[3] = {g->f[0], g->f[1], g->c};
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
    free(g->host);
    free(g);
}

static uint32_t f2u(float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

static float u2f(uint32_t u) {
    float f;
    memcpy(&f, &u, 4);
    return f;
}

/* IEEE binary16 from binary32, rounding to nearest even. */
static uint32_t to_half(float v) {
    const uint32_t x = f2u(v);
    const uint32_t sign = (x >> 16) & 0x8000u;
    uint32_t mant = x & 0x7FFFFFu;
    const int exp = (int)((x >> 23) & 0xFFu);
    if (exp == 255) {
        return sign | 0x7C00u | (mant ? 0x200u : 0u);
    }
    const int e = exp - 127 + 15;
    if (e >= 31) {
        return sign | 0x7C00u;
    }
    if (e <= 0) {
        if (e < -10) {
            return sign;
        }
        mant |= 0x800000u;
        const int shift = 14 - e;
        uint32_t hm = mant >> shift;
        const uint32_t rem = mant & ((1u << shift) - 1u), halfway = 1u << (shift - 1);
        if (rem > halfway || (rem == halfway && (hm & 1u))) {
            ++hm;
        }
        return sign | hm;
    }
    uint32_t h = sign | ((uint32_t)e << 10) | (mant >> 13);
    const uint32_t rem = mant & 0x1FFFu;
    if (rem > 0x1000u || (rem == 0x1000u && (h & 1u))) {
        ++h;
    }
    return h;
}

static float from_half(uint32_t h) {
    const uint32_t sign = (h & 0x8000u) << 16, e = (h >> 10) & 0x1Fu, m = h & 0x3FFu;
    if (e == 0) {
        const float v = (float)m * 5.9604644775390625e-8f;
        return sign ? -v : v;
    }
    if (e == 31) {
        return u2f(sign | 0x7F800000u | (m << 13));
    }
    return u2f(sign | ((e - 15u + 127u) << 23) | (m << 13));
}

static uint32_t *staging(FlGpu *g, size_t words) {
    if (words > g->host_len) {
        uint32_t *h = (uint32_t *)realloc(g->host, words * sizeof(uint32_t));
        if (!h) {
            return NULL;
        }
        g->host = h;
        g->host_len = words;
    }
    return g->host;
}

static int upload(FlGpu *g, WGPUBuffer buf, uint64_t at, const uint32_t *src, uint64_t count) {
    return count ? hem_gpu_num_upload(g->num, buf, at * 4u, src, count * 4u) : 0;
}

static uint32_t words_per_cell(const FlGpu *g, const FlModel *m) {
    return g->half ? (uint32_t)((m->q + 1) / 2) : (uint32_t)m->q;
}

FlGpu *fl_gpu_create(const FlModel *m, FlStorage storage, char *err, size_t err_size) {
    if (m->ncell >= (1u << 27)) {
        snprintf(err, err_size, "too many cells for the GPU flow solver (%zu)", m->ncell);
        return NULL;
    }
    FlGpu *g = (FlGpu *)calloc(1, sizeof *g);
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
    g->half = storage == FL_STORE_F16;
    const uint64_t n = m->ncell;
    g->nforce = (uint32_t)m->nforce;
    g->stride = 4u * (uint32_t)m->nprobe + 3u * (uint32_t)m->nforce;
    uint64_t nfl = 0;
    for (int k = 0; k < m->nforce; ++k) {
        nfl += (uint64_t)m->force_count[k];
    }
    uint32_t *h = g->hdr;
    uint64_t off = H_WORDS;
    h[H_INFO] = (uint32_t)off;
    h[H_MASK] = (uint32_t)(off += n);
    h[H_LBASE] = (uint32_t)(off += n);
    h[H_LINK] = (uint32_t)(off += n);
    h[H_MAC0] = (uint32_t)(off += 2u * (uint64_t)m->nlink);
    h[H_MAC1] = (uint32_t)(off += (uint64_t)FL_NMAC(m) * n);
    h[H_OMEGA] = (uint32_t)(off += (uint64_t)FL_NMAC(m) * n);
    h[H_SLOT] = (uint32_t)(off += 256u);
    h[H_FACE] = (uint32_t)(off += 16u * FL_MAX_SLOTS);
    h[H_FLINK] = (uint32_t)(off += 16u * 6u);
    h[H_FDEF] = (uint32_t)(off += 2u * nfl);
    h[H_PROBE] = (uint32_t)(off += 2u * (uint64_t)m->nforce);
    h[H_REC] = (uint32_t)(off += 16u * (uint64_t)m->nprobe);
    h[H_FSCR] = (uint32_t)(off += (uint64_t)BATCH * g->stride);
    h[H_OMEGAG] = (uint32_t)(off += 3u * nfl);
    h[H_NFL] = (uint32_t)nfl;
    h[H_TURBG] = (uint32_t)(off += 256u * FL_MAX_FIELDS);
    h[H_BETA] = (uint32_t)(off += 16u);
    h[H_RHOCP] = (uint32_t)(off += 256u);
    h[H_TFACE] = (uint32_t)(off += 256u);
    h[H_TSLOT] = (uint32_t)(off += 2u * 6u * FL_MAX_FIELDS);
    h[H_GRAV] = (uint32_t)(off += 2u * FL_MAX_SLOTS * FL_MAX_FIELDS);
    h[H_GSRC] = (uint32_t)(off += m->grav ? 3u * n : 0u);
    h[H_WALLT] = (uint32_t)(off += m->gsrc ? (uint64_t)m->nd * n : 0u);
    h[H_WALL] = (uint32_t)(off += m->wall_theta ? n : 0u);
    h[H_WHEAT] = (uint32_t)(off += (uint64_t)m->nwall);
    off += (uint64_t)m->nwall;
    g->c_words = off;
    h[H_ND] = (uint32_t)m->nd;
    h[H_FIELD0] = (uint32_t)m->field0;
    h[H_NMAC] = (uint32_t)FL_NMAC(m);
    h[H_NWALL] = (uint32_t)m->nwall;
    h[H_DV] = f2u((float)(m->units.dx * m->units.dx * m->units.dx));
    h[H_HASGRAV] = m->grav ? 1u : 0u;
    h[H_HASGSRC] = m->gsrc ? 1u : 0u;
    h[H_HASWALLT] = m->wall_theta ? 1u : 0u;
    h[H_NFORCE] = (uint32_t)m->nforce;
    h[H_NPROBE] = (uint32_t)m->nprobe;
    h[H_STRIDE] = g->stride;
    h[H_COLLISION] = (uint32_t)m->collision;
    h[H_TURB] = (uint32_t)m->turbulence;
    h[H_CLES] = f2u((float)m->c_les);
    h[H_MAGIC] = f2u((float)m->magic);
    for (int a = 0; a < 3; ++a) {
        h[H_FORCE + a] = f2u((float)m->force[a]);
    }
    h[H_PERIODIC] = m->periodic;
    h[H_Q] = (uint32_t)m->q;
    g->fw = (uint64_t)words_per_cell(g, m) * n;
    h[H_G] = (uint32_t)g->fw;
    g->f_words = g->fw + (uint64_t)m->nd * FL_TQ * n;
    const uint64_t biggest = g->c_words > g->f_words ? g->c_words : g->f_words;
    if (off > 0xFFFFFFF0u || (g->gpu.limits.maxStorageBufferBindingSize &&
                              biggest * 4u > g->gpu.limits.maxStorageBufferBindingSize)) {
        snprintf(err, err_size, "the region needs %.0f MB per GPU buffer; the GPU allows %.0f MB",
                 (double)biggest * 4e-6, (double)g->gpu.limits.maxStorageBufferBindingSize / 1e6);
        fl_gpu_destroy(g);
        return NULL;
    }
    g->num = hem_gpu_num_create(&g->gpu, 1u << 12, err, err_size);
    if (!g->num) {
        fl_gpu_destroy(g);
        return NULL;
    }
    static const char *const entries[K_N] = {"lbm_step", "lbm_probe", "lbm_force_links",
                                             "lbm_force", "lbm_wall_heat"};
    /* one shader module per kernel, each compiled on its own: a driver that fails on one names
     * it in the log (kernel ids follow each other either way) */
    g->kernel = -1;
    for (int k = 0; k < K_N; ++k) {
        HEM_INFO("fluid: compiling the GPU kernel %s", entries[k]);
        const int id =
            hem_gpu_num_add_kernels(g->num, entries[k], hem_embed_lbm_wgsl, entries + k, 1);
        if (k == 0) {
            g->kernel = id;
        }
        if (id < 0 || id != g->kernel + k) {
            g->kernel = -1;
            break;
        }
    }
    g->f[0] = hem_gpu_num_buffer(g->num, "lbm-f0", g->f_words * 4u);
    g->f[1] = hem_gpu_num_buffer(g->num, "lbm-f1", g->f_words * 4u);
    g->c = hem_gpu_num_buffer(g->num, "lbm-model", g->c_words * 4u);
    if (g->kernel < 0 || !g->f[0] || !g->f[1] || !g->c) {
        const char *e = hem_gpu_num_error(g->num);
        snprintf(err, err_size, "flow GPU set-up failed: %s", e ? e : "out of memory");
        fl_gpu_destroy(g);
        return NULL;
    }
    /* the model: everything up to the macroscopic halves, then the tables after them */
    uint32_t *s = staging(g, (size_t)h[H_MAC0]);
    int rc = s ? 0 : -1;
    if (s) {
        memcpy(s, h, sizeof g->hdr);
        for (size_t q = 0; q < n; ++q) {
            s[h[H_INFO] + q] = m->info[q];
            s[h[H_MASK] + q] = m->mask[q];
            s[h[H_LBASE] + q] = m->lbase[q];
        }
        for (int k = 0; k < m->nlink; ++k) {
            s[h[H_LINK] + 2u * (uint32_t)k] = f2u(m->lq[k]);
            s[h[H_LINK] + 2u * (uint32_t)k + 1u] = m->lslot[k];
        }
        rc = upload(g, g->c, 0, s, h[H_MAC0]);
    }
    const uint64_t tab = (uint64_t)h[H_REC] - h[H_OMEGA];
    s = staging(g, (size_t)tab);
    if (s && rc == 0) {
        memset(s, 0, (size_t)tab * 4u);
        const uint32_t b0 = h[H_OMEGA]; /* s[w - b0] holds model word w */
        for (int i = 0; i < m->nmat; ++i) {
            s[(uint32_t)i] = f2u((float)m->omega[i]);
        }
        for (int k = 0; k < m->nslot; ++k) {
            uint32_t *sl = s + (h[H_SLOT] - b0) + 16u * (uint32_t)k;
            sl[0] = (uint32_t)m->slot[k].bouzidi;
            sl[1] = (uint32_t)m->slot[k].wall_function;
            for (int a = 0; a < 3; ++a) {
                sl[2 + a] = f2u((float)m->slot[k].v[a]);
                sl[5 + a] = f2u((float)m->slot[k].w[a]);
                sl[8 + a] = f2u((float)m->slot[k].c[a]);
            }
            sl[11] = f2u((float)m->slot[k].ramp);
        }
        for (int f = 0; f < 6; ++f) {
            uint32_t *fc = s + (h[H_FACE] - b0) + 16u * (uint32_t)f;
            fc[0] = (uint32_t)m->face[f].type;
            fc[1] = (uint32_t)m->face[f].profile;
            fc[2] = (uint32_t)m->face[f].wall_function;
            for (int a = 0; a < 3; ++a) {
                fc[3 + a] = f2u((float)m->face[f].v[a]);
            }
            fc[6] = f2u((float)m->face[f].rho);
            fc[7] = f2u((float)m->face[f].ramp);
        }
        uint32_t at = 0;
        for (int k = 0; k < m->nforce; ++k) {
            s[h[H_FDEF] - b0 + 2u * (uint32_t)k] = at;
            s[h[H_FDEF] - b0 + 2u * (uint32_t)k + 1u] = (uint32_t)m->force_count[k];
            for (int e = 0; e < m->force_count[k]; ++e) {
                const int lk = m->force_link[m->force_first[k] + e];
                s[h[H_FLINK] - b0 + 2u * at] = (uint32_t)lk;
                s[h[H_FLINK] - b0 + 2u * at + 1u] = (m->lcell[lk] << 5) | m->ldir[lk];
                ++at;
            }
        }
        for (int p = 0; p < m->nprobe; ++p) {
            uint32_t *pr = s + (h[H_PROBE] - b0) + 16u * (uint32_t)p;
            for (int c = 0; c < 8; ++c) {
                pr[c] = m->probe_cell[p][c];
                pr[8 + c] = f2u((float)m->probe_w[p][c]);
            }
        }
        rc = upload(g, g->c, h[H_OMEGA], s, tab);
    } else {
        rc = -1;
    }
    /* heat and scalars: rates, materials, conditions, sources and the wall cells */
    const uint64_t th = (uint64_t)h[H_GRAV] - h[H_OMEGAG];
    s = rc == 0 ? staging(g, (size_t)th) : NULL;
    if (s) {
        memset(s, 0, (size_t)th * 4u);
        const uint32_t b1 = h[H_OMEGAG];
        for (int d = 0; d < m->nd; ++d) {
            for (int i = 0; i < m->nmat; ++i) {
                s[h[H_OMEGAG] - b1 + 256u * (uint32_t)d + (uint32_t)i] =
                    f2u((float)m->omega_g[d][i]);
            }
            s[h[H_TURBG] - b1 + (uint32_t)d] = f2u((float)m->turb_g[d]);
            for (int f = 0; f < 6; ++f) {
                const uint32_t at =
                    h[H_TFACE] - b1 + 2u * ((uint32_t)f * FL_MAX_FIELDS + (uint32_t)d);
                s[at] = (uint32_t)m->tface[f].type[d];
                s[at + 1u] = f2u((float)m->tface[f].value[d]);
            }
            for (int k = 0; k < m->nslot; ++k) {
                const uint32_t at =
                    h[H_TSLOT] - b1 + 2u * ((uint32_t)k * FL_MAX_FIELDS + (uint32_t)d);
                s[at] = (uint32_t)m->tslot[k].type[d];
                s[at + 1u] = f2u((float)m->tslot[k].value[d]);
            }
        }
        for (int i = 0; i < m->nmat; ++i) {
            s[h[H_BETA] - b1 + (uint32_t)i] = f2u((float)m->beta[i]);
            s[h[H_RHOCP] - b1 + (uint32_t)i] = f2u((float)m->rhocp[i]);
        }
        rc = upload(g, g->c, h[H_OMEGAG], s, th);
    } else {
        rc = -1;
    }
    if (rc == 0 && m->gsrc) {
        const size_t ns = (size_t)m->nd * n;
        s = staging(g, ns);
        for (size_t i = 0; s && i < ns; ++i) {
            s[i] = f2u((float)m->gsrc[i]);
        }
        rc = s ? upload(g, g->c, h[H_GSRC], s, ns) : -1;
    }
    if (rc == 0 && m->nwall) {
        s = staging(g, (size_t)m->nwall);
        for (int i = 0; s && i < m->nwall; ++i) {
            s[i] = m->wall_cell[i];
        }
        rc = s ? upload(g, g->c, h[H_WALL], s, (uint64_t)m->nwall) : -1;
    }
    if (rc == 0) {
        rc = fl_gpu_upload_fields(g, m);
    }
    if (rc != 0) {
        const char *e = hem_gpu_num_error(g->num);
        snprintf(err, err_size, "flow GPU upload failed: %s", e ? e : "out of memory");
        fl_gpu_destroy(g);
        return NULL;
    }
    return g;
}

int fl_gpu_set_state(FlGpu *g, const FlModel *m, const FlState *st) {
    const size_t n = m->ncell;
    const uint32_t wpc = words_per_cell(g, m);
    const uint64_t nm0 = (uint64_t)FL_NMAC(m) * n;
    uint32_t *s = staging(g, (size_t)(g->f_words > nm0 ? g->f_words : nm0));
    if (!s) {
        return -1;
    }
    const double *f = st->f[st->cur];
    for (uint32_t k = 0; k < wpc; ++k) {
        for (size_t q = 0; q < n; ++q) {
            if (g->half) {
                const uint32_t lo = to_half((float)f[(size_t)(2u * k) * n + q]);
                const uint32_t hi = 2u * k + 1u < (uint32_t)m->q
                                        ? to_half((float)f[(size_t)(2u * k + 1u) * n + q])
                                        : 0u;
                s[(size_t)k * n + q] = lo | (hi << 16);
            } else {
                s[(size_t)k * n + q] = f2u((float)f[(size_t)k * n + q]);
            }
        }
    }
    const size_t ng = (size_t)m->nd * FL_TQ * n;
    for (size_t i = 0; i < ng; ++i) {
        s[g->fw + i] = f2u((float)st->g[st->cur][i]);
    }
    g->cur = st->cur;
    if (upload(g, g->f[g->cur], 0, s, g->f_words) != 0) {
        return -1;
    }
    const double *mac = st->mac[st->cur];
    const size_t nm = (size_t)FL_NMAC(m) * n;
    for (size_t i = 0; i < nm; ++i) {
        s[i] = f2u((float)mac[i]);
    }
    return upload(g, g->c, g->hdr[g->cur ? H_MAC1 : H_MAC0], s, nm);
}

int fl_gpu_get_state(FlGpu *g, const FlModel *m, FlState *st) {
    const size_t n = m->ncell;
    const uint32_t wpc = words_per_cell(g, m);
    const uint64_t nm0 = (uint64_t)FL_NMAC(m) * n;
    uint32_t *s = staging(g, (size_t)(g->f_words > nm0 ? g->f_words : nm0));
    if (!s || hem_gpu_num_download(g->num, g->f[g->cur], 0, s, g->f_words * 4u) != 0) {
        return -1;
    }
    st->cur = g->cur;
    double *f = st->f[st->cur];
    for (uint32_t k = 0; k < wpc; ++k) {
        for (size_t q = 0; q < n; ++q) {
            const uint32_t w = s[(size_t)k * n + q];
            if (g->half) {
                f[(size_t)(2u * k) * n + q] = from_half(w & 0xFFFFu);
                if (2u * k + 1u < (uint32_t)m->q) {
                    f[(size_t)(2u * k + 1u) * n + q] = from_half(w >> 16);
                }
            } else {
                f[(size_t)k * n + q] = u2f(w);
            }
        }
    }
    const size_t ng = (size_t)m->nd * FL_TQ * n;
    for (size_t i = 0; i < ng; ++i) {
        st->g[st->cur][i] = u2f(s[g->fw + i]);
    }
    if (hem_gpu_num_download(g->num, g->c, (uint64_t)g->hdr[g->cur ? H_MAC1 : H_MAC0] * 4u, s,
                             nm0 * 4u) != 0) {
        return -1;
    }
    for (size_t i = 0; i < nm0; ++i) {
        st->mac[st->cur][i] = u2f(s[i]);
    }
    return 0;
}

int fl_gpu_upload_fields(FlGpu *g, const FlModel *m) {
    const size_t n = m->ncell;
    int rc = 0;
    if (m->grav) {
        uint32_t *s = staging(g, 3 * n);
        for (size_t i = 0; s && i < 3 * n; ++i) {
            s[i] = f2u((float)m->grav[i]);
        }
        rc |= s ? upload(g, g->c, g->hdr[H_GRAV], s, 3u * (uint64_t)n) : -1;
    }
    if (m->wall_theta) {
        uint32_t *s = staging(g, n);
        for (size_t i = 0; s && i < n; ++i) {
            s[i] = f2u((float)m->wall_theta[i]);
        }
        rc |= s ? upload(g, g->c, g->hdr[H_WALLT], s, (uint64_t)n) : -1;
    }
    return rc;
}

int fl_gpu_take_wall_heat(FlGpu *g, const FlModel *m, double *acc) {
    const size_t nw = (size_t)m->nwall;
    if (nw == 0) {
        return 0;
    }
    uint32_t *s = staging(g, nw);
    if (!s || hem_gpu_num_download(g->num, g->c, (uint64_t)g->hdr[H_WHEAT] * 4u, s, nw * 4u) != 0) {
        return -1;
    }
    for (size_t i = 0; i < nw; ++i) {
        acc[i] += u2f(s[i]);
        s[i] = 0u;
    }
    return upload(g, g->c, g->hdr[H_WHEAT], s, nw);
}

int fl_gpu_set_wall_heat(FlGpu *g, const FlModel *m, const double *acc) {
    const size_t nw = (size_t)m->nwall;
    uint32_t *s = nw ? staging(g, nw) : NULL;
    for (size_t i = 0; s && i < nw; ++i) {
        s[i] = f2u((float)acc[i]);
    }
    return nw == 0 ? 0 : s ? upload(g, g->c, g->hdr[H_WHEAT], s, nw) : -1;
}

int fl_gpu_get_mac(FlGpu *g, const FlModel *m, float *mac) {
    return hem_gpu_num_download(g->num, g->c, (uint64_t)g->hdr[g->cur ? H_MAC1 : H_MAC0] * 4u, mac,
                                (uint64_t)FL_NMAC(m) * m->ncell * 4u);
}

uint32_t fl_gpu_batch_cap(const FlGpu *g) {
    (void)g;
    return BATCH;
}

uint32_t fl_gpu_stride(const FlGpu *g) {
    return g->stride;
}

int fl_gpu_run(FlGpu *g, const FlModel *m, long first, int steps, const uint8_t *sample, float *rec,
               int *rows, char *err, size_t err_size) {
    *rows = 0;
    if (steps < 1 || (uint32_t)steps > BATCH) {
        snprintf(err, err_size, "flow GPU: bad batch of %d steps", steps);
        return -1;
    }
    int rc = 0, row = 0;
    for (int s = 0; rc == 0 && s < steps; ++s) {
        HemGpuNumParams p;
        memset(&p, 0, sizeof p);
        p.nx = m->n[0];
        p.ny = m->n[1];
        p.nz = m->n[2];
        p.n = (uint32_t)m->ncell;
        p.cx = (uint32_t)(first + s);
        p.cy = (uint32_t)g->cur;
        p.cz = (uint32_t)row;
        p.u0 = g->half ? 1u : 0u;
        p.u1 = g->nforce;
        WGPUBuffer src = g->f[g->cur], dst = g->f[1 - g->cur];
        rc |= hem_gpu_num_run(g->num, g->kernel + K_STEP, src, dst, g->c, &p, m->ncell);
        if (m->nwall > 0) {
            rc |= hem_gpu_num_run(g->num, g->kernel + K_WHEAT, src, dst, g->c, &p,
                                  (uint64_t)m->nwall);
        }
        if (sample[s] && g->stride) {
            if (m->nprobe) {
                rc |= hem_gpu_num_run(g->num, g->kernel + K_PROBE, src, dst, g->c, &p,
                                      (uint64_t)m->nprobe);
            }
            if (m->nforce) {
                rc |= hem_gpu_num_run(g->num, g->kernel + K_FLINK, src, dst, g->c, &p,
                                      (uint64_t)g->hdr[H_NFL]);
                rc |= hem_gpu_num_run(g->num, g->kernel + K_FORCE, src, dst, g->c, &p,
                                      (uint64_t)m->nforce);
            }
        }
        row += sample[s] ? 1 : 0;
        g->cur = 1 - g->cur;
    }
    if (rc == 0 && row > 0 && g->stride) {
        rc = hem_gpu_num_download(g->num, g->c, (uint64_t)g->hdr[H_REC] * 4u, rec,
                                  (uint64_t)row * g->stride * 4u);
    } else if (rc == 0) {
        rc = hem_gpu_num_flush(g->num);
    }
    if (rc != 0) {
        const char *e = hem_gpu_num_error(g->num);
        snprintf(err, err_size, "flow GPU step failed: %s", e ? e : "unknown error");
        return -1;
    }
    *rows = row;
    return 0;
}
