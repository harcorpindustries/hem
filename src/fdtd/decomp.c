#include "fdtd/decomp.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fail(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static void dims_of(const HemFdtdSetup *s, uint32_t n[3]) {
    n[0] = s->nx;
    n[1] = s->ny;
    n[2] = s->nz;
}

/* Node coordinates and component block of a field index (block * n + i + nx (j + ny k)). */
static void decode(const HemFdtdSetup *s, uint64_t idx, uint32_t q[3], uint32_t *block) {
    const uint64_t c = idx % s->n;
    *block = (uint32_t)(idx / s->n);
    q[0] = (uint32_t)(c % s->nx);
    q[1] = (uint32_t)((c / s->nx) % s->ny);
    q[2] = (uint32_t)(c / ((uint64_t)s->nx * s->ny));
}

static uint64_t encode(const HemFdtdSetup *s, const uint32_t q[3], uint32_t block) {
    return (uint64_t)block * s->n + q[0] + (uint64_t)s->nx * (q[1] + (uint64_t)s->ny * q[2]);
}

int hem_decomp_owner(const HemDecomp *d, uint32_t q) {
    for (int p = 0; p < d->parts; ++p) {
        if (q >= d->part[p].own_lo && q < d->part[p].own_hi) {
            return p;
        }
    }
    return -1;
}

/* Global field index -> part p's local index; 0 when the node is outside its local grid. */
static int to_local(const HemFdtdSetup *g, const HemDecomp *d, int p, uint64_t idx, uint64_t *out) {
    const HemDecompPart *pt = &d->part[p];
    uint32_t q[3], block;
    decode(g, idx, q, &block);
    if (q[d->axis] < pt->a || q[d->axis] >= pt->b) {
        return 0;
    }
    q[d->axis] -= pt->a;
    *out = encode(&pt->setup, q, block);
    return 1;
}

/* ------------------------------------------------------------------ cuts */

/* A lumped port straddles a cut at B when its edges lie on both sides. */
static int port_straddles(const HemFdtdSetup *g, int axis, uint32_t B) {
    for (uint32_t p = 0; p < g->nport; ++p) {
        uint32_t lo = UINT32_MAX, hi = 0;
        for (uint32_t e = 0; e < g->port_cnt[p]; ++e) {
            uint32_t q[3], block;
            decode(g, g->port_edge[g->port_off[p] + e], q, &block);
            lo = q[axis] < lo ? q[axis] : lo;
            hi = q[axis] > hi ? q[axis] : hi;
        }
        if (g->port_cnt[p] && lo < B && hi >= B) {
            return 1;
        }
    }
    return 0;
}

static int plan_cuts(const HemFdtdSetup *g, int parts, uint32_t halo, int axis, uint32_t *B,
                     char *err, size_t err_size) {
    uint32_t n[3];
    dims_of(g, n);
    const uint32_t len = n[axis];
    const uint32_t minw = halo > 2u ? halo : 2u;
    B[0] = 0;
    B[parts] = len;
    for (int p = 1; p < parts; ++p) {
        const uint32_t ideal =
            (uint32_t)(((uint64_t)len * (uint64_t)p + (uint64_t)parts / 2u) / (uint64_t)parts);
        int found = 0;
        for (uint32_t step = 0; step < len && !found; ++step) {
            for (int sgn = 0; sgn < 2 && !found; ++sgn) {
                if (step == 0 && sgn == 1) {
                    continue;
                }
                const int64_t c = sgn ? (int64_t)ideal - (int64_t)step : (int64_t)ideal + step;
                if (c < (int64_t)B[p - 1] + minw || c + (int64_t)(parts - p) * minw > len) {
                    continue;
                }
                if (!port_straddles(g, axis, (uint32_t)c)) {
                    B[p] = (uint32_t)c;
                    found = 1;
                }
            }
        }
        if (!found) {
            const char an = (char)('x' + axis);
            return fail(err, err_size,
                        "cannot cut the grid into %d parts along %c (%u nodes, %u ghost layers%s)",
                        parts, an, len, halo, g->nport ? ", lumped ports in the way" : "");
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ local grids */

/* Sorted (index, entry) pairs of the dispersive nodes, for lookups by field index. */
typedef struct DispKey {
    uint64_t idx;
    uint32_t entry;
} DispKey;

static int cmp_key(const void *x, const void *y) {
    const DispKey *a = (const DispKey *)x, *b = (const DispKey *)y;
    return a->idx < b->idx ? -1 : a->idx > b->idx;
}

static DispKey *disp_keys(const HemFdtdSetup *s) {
    DispKey *k = (DispKey *)malloc((s->ndisp ? s->ndisp : 1u) * sizeof(DispKey));
    if (!k) {
        return NULL;
    }
    for (uint32_t e = 0; e < s->ndisp; ++e) {
        k[e].idx = s->disp_idx[e];
        k[e].entry = e;
    }
    qsort(k, s->ndisp, sizeof(DispKey), cmp_key);
    return k;
}

static long disp_find(const DispKey *k, uint32_t n, uint64_t idx) {
    uint32_t lo = 0, hi = n;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2u;
        if (k[mid].idx < idx) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    return lo < n && k[lo].idx == idx ? (long)k[lo].entry : -1;
}

static void *dup(const void *src, size_t bytes) {
    void *p = malloc(bytes ? bytes : 1u);
    if (p && src && bytes) {
        memcpy(p, src, bytes);
    }
    return p;
}

/* Slice the global setup into part p's local grid. 0 on success. */
static int build_local(const HemFdtdSetup *g, HemDecomp *d, int p, char *err, size_t err_size) {
    HemDecompPart *pt = &d->part[p];
    HemFdtdSetup *L = &pt->setup;
    const int ax = d->axis;
    uint32_t gn[3];
    dims_of(g, gn);
    *L = *g;
    /* nothing of the global setup's heap is shared */
    L->pml_prof = NULL;
    L->inc_wave = NULL;
    L->disp_idx = NULL;
    L->disp_mat = NULL;
    L->pole_tab = NULL;
    L->port_edge = NULL;
    L->mon = NULL;
    L->mat_e = L->mat_h = NULL;
    L->coef = NULL;
    L->src_idx = NULL;
    L->src_wave = NULL;
    L->probe_idx = NULL;
    L->probe_comp = NULL;
    L->probe_name = NULL;
    L->conf = NULL;
    L->pic = NULL;

    uint32_t ln[3] = {gn[0], gn[1], gn[2]};
    ln[ax] = pt->b - pt->a;
    L->nx = ln[0];
    L->ny = ln[1];
    L->nz = ln[2];
    L->n = (uint64_t)ln[0] * ln[1] * ln[2];
    const double dd[3] = {g->dx, g->dy, g->dz};
    L->origin[ax] = g->origin[ax] + (double)pt->a * dd[ax];
    for (int a = 0; a < 3; ++a) {
        L->goff[a] = a == ax ? pt->a : 0u;
        L->gn[a] = gn[a];
    }
    /* CPML: same half-width (slots follow the global position), local slab sizes */
    for (int a = 0; a < 3; ++a) {
        const uint64_t w = L->np[a] ? 2ull * L->np[a] + 1ull : 0ull;
        uint64_t other = 1;
        for (int b = 0; b < 3; ++b) {
            if (b != a) {
                other *= ln[b];
            }
        }
        L->slab[a] = w * other;
    }
    L->psi_count = 2ull * (L->slab[0] + L->slab[1] + L->slab[2]);
    L->pml_prof = (float *)calloc(2u * ((size_t)ln[0] + ln[1] + ln[2]) * 4u, sizeof(float));
    if (!L->pml_prof) {
        return fail(err, err_size, "out of memory");
    }
    {
        size_t go = 0, lo = 0;
        for (int kind = 0; kind < 2; ++kind) {
            for (int a = 0; a < 3; ++a) {
                const uint32_t first = a == ax ? pt->a : 0u;
                memcpy(&L->pml_prof[lo * 4], &g->pml_prof[(go + first) * 4],
                       (size_t)ln[a] * 4u * sizeof(float));
                go += gn[a];
                lo += ln[a];
            }
        }
    }

    /* materials */
    L->mat_e = (uint32_t *)malloc((size_t)L->n * sizeof(uint32_t));
    L->mat_h = (uint32_t *)malloc((size_t)L->n * sizeof(uint32_t));
    L->coef = (float *)dup(g->coef, (size_t)g->n_coef * 4u * sizeof(float));
    if (!L->mat_e || !L->mat_h || !L->coef) {
        return fail(err, err_size, "out of memory");
    }
    for (uint32_t k = 0; k < ln[2]; ++k) {
        for (uint32_t j = 0; j < ln[1]; ++j) {
            uint32_t gq[3] = {0, j, k}; /* local row (0, j, k) is global row gq */
            gq[ax] += pt->a;
            const uint64_t gl = gq[0] + (uint64_t)gn[0] * (gq[1] + (uint64_t)gn[1] * gq[2]);
            const uint64_t ll = (uint64_t)ln[0] * (j + (uint64_t)ln[1] * k);
            memcpy(&L->mat_e[ll], &g->mat_e[gl], (size_t)ln[0] * sizeof(uint32_t));
            memcpy(&L->mat_h[ll], &g->mat_h[gl], (size_t)ln[0] * sizeof(uint32_t));
        }
    }

    /* plane wave: the incident grid is the same everywhere; the TF/SF box moves */
    if (g->tfsf) {
        L->inc_wave = (float *)dup(g->inc_wave, (size_t)g->steps * sizeof(float));
        if (!L->inc_wave) {
            return fail(err, err_size, "out of memory");
        }
        const int32_t sh = (int32_t)pt->a;
        L->tf_lo2[ax] = g->tf_lo2[ax] - 2 * sh;
        L->tf_hi2[ax] = g->tf_hi2[ax] - 2 * sh;
        L->tf_face_lo[ax] = g->tf_face_lo[ax] >= 0 ? g->tf_face_lo[ax] - sh : -1;
        L->tf_face_hi[ax] = g->tf_face_hi[ax] >= 0 ? g->tf_face_hi[ax] - sh : -1;
        if (L->tf_face_lo[ax] < -1) {
            L->tf_face_lo[ax] = -2; /* below the local grid: no node near it */
        }
        if (L->tf_face_hi[ax] < -1) {
            L->tf_face_hi[ax] = -2;
        }
        const uint32_t rlo = g->tf_rlo[ax] > pt->a ? g->tf_rlo[ax] : pt->a;
        const uint32_t rhi = g->tf_rhi[ax] < pt->b - 1u ? g->tf_rhi[ax] : pt->b - 1u;
        if (rlo > rhi) {
            L->tfsf = 0; /* the box's faces miss this part: no corrections here */
            L->tf_rlo[ax] = L->tf_rhi[ax] = 0;
        } else {
            L->tf_rlo[ax] = rlo - pt->a;
            L->tf_rhi[ax] = rhi - pt->a;
        }
        if ((int)g->pw_axis == ax) {
            /* inc index = s2 / 2 + inc_off with s2 the doubled position along the wave */
            L->inc_off =
                g->pw_dir > 0 ? g->inc_off + pt->a : g->inc_off + (gn[ax] - ln[ax]) - pt->a;
        }
    }

    /* dispersive nodes */
    if (g->ndisp) {
        L->disp_idx = (uint32_t *)malloc((size_t)g->ndisp * sizeof(uint32_t));
        L->disp_mat = (uint32_t *)malloc((size_t)g->ndisp * sizeof(uint32_t));
        L->pole_tab =
            (float *)dup(g->pole_tab, (size_t)g->n_coef * HEM_MAX_POLES * 4u * sizeof(float));
        if (!L->disp_idx || !L->disp_mat || !L->pole_tab) {
            return fail(err, err_size, "out of memory");
        }
        uint32_t m = 0;
        for (uint32_t e = 0; e < g->ndisp; ++e) {
            uint64_t li;
            if (to_local(g, d, p, g->disp_idx[e], &li)) {
                L->disp_idx[m] = (uint32_t)li;
                L->disp_mat[m] = g->disp_mat[e];
                ++m;
            }
        }
        L->ndisp = m;
    } else if (g->pole_tab) {
        L->pole_tab =
            (float *)dup(g->pole_tab, (size_t)g->n_coef * HEM_MAX_POLES * 4u * sizeof(float));
        if (!L->pole_tab) {
            return fail(err, err_size, "out of memory");
        }
    }

    /* conformal faces: those whose H and E nodes are all in the local grid */
    if (g->nconf) {
        L->conf = (uint32_t *)malloc((size_t)g->nconf * HEM_CONF_STRIDE * sizeof(uint32_t));
        if (!L->conf) {
            return fail(err, err_size, "out of memory");
        }
        uint32_t m = 0;
        for (uint32_t f = 0; f < g->nconf; ++f) {
            const uint32_t *in = &g->conf[(size_t)f * HEM_CONF_STRIDE];
            uint32_t *out = &L->conf[(size_t)m * HEM_CONF_STRIDE];
            uint64_t li;
            int ok = to_local(g, d, p, in[0], &li);
            out[0] = (uint32_t)li;
            for (int t = 1; ok && t < 5; ++t) {
                ok = to_local(g, d, p, in[t], &li);
                out[t] = (uint32_t)li;
            }
            if (ok) {
                memcpy(&out[5], &in[5], 4u * sizeof(uint32_t));
                ++m;
            }
        }
        L->nconf = m;
    }

    /* sources: everywhere their node is (ghost layers too) */
    L->nsrc = 0;
    if (g->nsrc) {
        uint32_t *keep = (uint32_t *)malloc((size_t)g->nsrc * sizeof(uint32_t));
        L->src_idx = (uint32_t *)malloc((size_t)g->nsrc * sizeof(uint32_t));
        if (!keep || !L->src_idx) {
            free(keep);
            return fail(err, err_size, "out of memory");
        }
        for (uint32_t q = 0; q < g->nsrc; ++q) {
            uint64_t li;
            if (to_local(g, d, p, g->src_idx[q], &li)) {
                keep[L->nsrc] = q;
                L->src_idx[L->nsrc++] = (uint32_t)li;
            }
        }
        L->src_wave = (float *)malloc((size_t)g->steps * (L->nsrc ? L->nsrc : 1u) * sizeof(float));
        if (!L->src_wave) {
            free(keep);
            return fail(err, err_size, "out of memory");
        }
        for (uint32_t st = 0; st < g->steps; ++st) {
            for (uint32_t q = 0; q < L->nsrc; ++q) {
                L->src_wave[(size_t)st * L->nsrc + q] = g->src_wave[(size_t)st * g->nsrc + keep[q]];
            }
        }
        free(keep);
    }

    /* probes: on their owner only */
    L->nprobe = 0;
    pt->probe_g = (uint32_t *)malloc((g->nprobe ? g->nprobe : 1u) * sizeof(uint32_t));
    L->probe_idx = (uint32_t *)malloc((g->nprobe ? g->nprobe : 1u) * sizeof(uint32_t));
    L->probe_comp = (HemComponent *)malloc((g->nprobe ? g->nprobe : 1u) * sizeof(HemComponent));
    L->probe_name = calloc(g->nprobe ? g->nprobe : 1u, sizeof *L->probe_name);
    if (!pt->probe_g || !L->probe_idx || !L->probe_comp || !L->probe_name) {
        return fail(err, err_size, "out of memory");
    }
    for (uint32_t q = 0; q < g->nprobe; ++q) {
        const uint32_t code = g->probe_idx[q];
        const uint32_t flag = code & HEM_PROBE_H_FLAG;
        uint32_t c[3], block;
        decode(g, code & ~HEM_PROBE_H_FLAG, c, &block);
        if (hem_decomp_owner(d, c[ax]) != p) {
            continue;
        }
        uint64_t li = 0;
        to_local(g, d, p, code & ~HEM_PROBE_H_FLAG, &li);
        pt->probe_g[L->nprobe] = q;
        L->probe_idx[L->nprobe] = (uint32_t)li | flag;
        L->probe_comp[L->nprobe] = g->probe_comp[q];
        memcpy(L->probe_name[L->nprobe], g->probe_name[q], sizeof *L->probe_name);
        ++L->nprobe;
    }

    /* lumped ports: on their owner (cuts never split one) */
    L->nport = 0;
    L->nport_edge = 0;
    pt->port_g = (uint32_t *)malloc(HEM_MAX_PORTS * sizeof(uint32_t));
    L->port_edge = (uint32_t *)malloc((g->nport_edge ? g->nport_edge : 1u) * sizeof(uint32_t));
    if (!pt->port_g || !L->port_edge) {
        return fail(err, err_size, "out of memory");
    }
    for (uint32_t q = 0; q < g->nport; ++q) {
        uint32_t c[3], block;
        if (g->port_cnt[q] == 0) {
            continue;
        }
        decode(g, g->port_edge[g->port_off[q]], c, &block);
        if (hem_decomp_owner(d, c[ax]) != p) {
            continue;
        }
        const uint32_t lp = L->nport++;
        pt->port_g[lp] = q;
        L->port_off[lp] = L->nport_edge;
        L->port_cnt[lp] = g->port_cnt[q];
        L->port_mat[lp] = g->port_mat[q];
        L->port_scale[lp] = g->port_scale[q];
        L->port_z[lp] = g->port_z[q];
        L->port_excited[lp] = g->port_excited[q];
        memcpy(L->port_name[lp], g->port_name[q], sizeof L->port_name[lp]);
        for (uint32_t e = 0; e < g->port_cnt[q]; ++e) {
            uint64_t li = 0;
            to_local(g, d, p, g->port_edge[g->port_off[q] + e], &li);
            L->port_edge[L->nport_edge++] = (uint32_t)li;
        }
    }

    /* DFT monitors: on their owner; a plane across the cut is split */
    L->nmon = 0;
    L->dft_count = 0;
    L->nf2ff = 0; /* the host transforms the merged faces */
    const size_t nm = g->nmon ? g->nmon : 1u;
    L->mon = (HemFdtdMonitor *)calloc(nm, sizeof(HemFdtdMonitor));
    pt->mon_g = (uint32_t *)malloc(nm * sizeof(uint32_t));
    pt->mon_du = (uint32_t *)malloc(nm * sizeof(uint32_t));
    pt->mon_dv = (uint32_t *)malloc(nm * sizeof(uint32_t));
    if (!L->mon || !pt->mon_g || !pt->mon_du || !pt->mon_dv) {
        return fail(err, err_size, "out of memory");
    }
    for (uint32_t m = 0; m < g->nmon; ++m) {
        const HemFdtdMonitor *gm = &g->mon[m];
        HemFdtdMonitor lm = *gm;
        uint32_t du = 0, dv = 0;
        if ((int)gm->axis == ax) {
            if (hem_decomp_owner(d, gm->index) != p) {
                continue;
            }
            lm.index = gm->index - pt->a;
        } else {
            /* in-plane axes: normal x -> (y, z), y -> (x, z), z -> (x, y) */
            const int ua = gm->axis == 0 ? 1 : 0;
            const int along_u = ua == ax;
            const uint32_t s0 = along_u ? gm->u0 : gm->v0;
            const uint32_t sw = along_u ? gm->w : gm->h;
            const uint32_t lo = s0 > pt->own_lo ? s0 : pt->own_lo;
            const uint32_t hi = s0 + sw < pt->own_hi ? s0 + sw : pt->own_hi;
            if (lo >= hi) {
                continue;
            }
            if (along_u) {
                lm.u0 = lo - pt->a;
                lm.w = hi - lo;
                du = lo - s0;
            } else {
                lm.v0 = lo - pt->a;
                lm.h = hi - lo;
                dv = lo - s0;
            }
        }
        lm.offset = L->dft_count;
        L->dft_count += (uint64_t)lm.nfreq * lm.ncomp * 2u * lm.w * lm.h;
        pt->mon_g[L->nmon] = m;
        pt->mon_du[L->nmon] = du;
        pt->mon_dv[L->nmon] = dv;
        L->mon[L->nmon++] = lm;
    }
    return 0;
}

/* ------------------------------------------------------------------ halo lists */

typedef struct List {
    uint32_t n, cap;
    uint32_t *kind, *index;
} List;

static int push(List *l, uint32_t kind, uint64_t index) {
    if (l->n == l->cap) {
        const uint32_t cap = l->cap ? 2u * l->cap : 4096u;
        uint32_t *k = (uint32_t *)realloc(l->kind, cap * sizeof(uint32_t));
        if (!k) {
            return -1;
        }
        l->kind = k;
        uint32_t *i = (uint32_t *)realloc(l->index, cap * sizeof(uint32_t));
        if (!i) {
            return -1;
        }
        l->index = i;
        l->cap = cap;
    }
    l->kind[l->n] = kind;
    l->index[l->n] = (uint32_t)index;
    ++l->n;
    return 0;
}

/* psi word of block b (0..5: two per axis) at local node q, or -1 outside that axis' PML */
static int64_t psi_word(const HemFdtdSetup *s, int b, const uint32_t q[3]) {
    const int a = b / 2;
    const long sl = hem_pml_slot_at(s, a, q[a]);
    if (sl < 0) {
        return -1;
    }
    const uint64_t Sx = s->slab[0], Sy = s->slab[1], Sz = s->slab[2];
    const uint64_t off[6] = {0, Sx, 2 * Sx, 2 * Sx + Sy, 2 * Sx + 2 * Sy, 2 * Sx + 2 * Sy + Sz};
    const uint64_t wx = s->np[0] ? 2ull * s->np[0] + 1ull : 0ull;
    const uint64_t wy = s->np[1] ? 2ull * s->np[1] + 1ull : 0ull;
    const uint64_t nx = s->nx, ny = s->ny;
    uint64_t w;
    if (a == 0) {
        w = (uint64_t)sl + wx * (q[1] + ny * q[2]);
    } else if (a == 1) {
        w = q[0] + nx * ((uint64_t)sl + wy * q[2]);
    } else {
        w = q[0] + nx * (q[1] + ny * (uint64_t)sl);
    }
    return (int64_t)(off[b] + w);
}

/* Every state word of the global layers [g0, g1) along the cut, as part p's local words, in
 * a fixed order (the same for every part that holds those layers). */
static int list_layers(const HemDecomp *d, int p, const DispKey *keys, uint32_t g0, uint32_t g1,
                       List *l) {
    const HemDecompPart *pt = &d->part[p];
    const HemFdtdSetup *s = &pt->setup;
    const int ax = d->axis, b1 = ax == 0 ? 1 : 0, b2 = ax == 2 ? 1 : 2;
    uint32_t n[3];
    dims_of(s, n);
    for (uint32_t gq = g0; gq < g1; ++gq) {
        for (uint32_t t2 = 0; t2 < n[b2]; ++t2) {
            for (uint32_t t1 = 0; t1 < n[b1]; ++t1) {
                uint32_t q[3];
                q[ax] = gq - pt->a;
                q[b1] = t1;
                q[b2] = t2;
                const uint64_t c = q[0] + (uint64_t)s->nx * (q[1] + (uint64_t)s->ny * q[2]);
                for (uint32_t comp = 0; comp < 3; ++comp) {
                    if (push(l, HEM_HALO_E, comp * s->n + c) != 0) {
                        return -1;
                    }
                }
                for (uint32_t comp = 0; comp < 3; ++comp) {
                    if (push(l, HEM_HALO_H, comp * s->n + c) != 0) {
                        return -1;
                    }
                }
                for (int kind = HEM_HALO_PSI_E; kind <= HEM_HALO_PSI_H && s->psi_count; ++kind) {
                    for (int b = 0; b < 6; ++b) {
                        const int64_t w = psi_word(s, b, q);
                        if (w >= 0 && push(l, (uint32_t)kind, (uint64_t)w) != 0) {
                            return -1;
                        }
                    }
                }
                for (uint32_t comp = 0; comp < 3 && s->ndisp; ++comp) {
                    const long e = disp_find(keys, s->ndisp, comp * s->n + c);
                    for (uint32_t w = 0; e >= 0 && w < 2u * HEM_MAX_POLES; ++w) {
                        if (push(l, HEM_HALO_DISP_P, (uint64_t)e * 2u * HEM_MAX_POLES + w) != 0) {
                            return -1;
                        }
                    }
                }
            }
        }
    }
    return 0;
}

static int build_halo(HemDecomp *d, int p) {
    HemDecompPart *pt = &d->part[p];
    DispKey *keys = disp_keys(&pt->setup);
    if (!keys) {
        return -1;
    }
    const uint32_t k = d->halo;
    List send = {0, 0, NULL, NULL}, recv = {0, 0, NULL, NULL};
    int rc = 0;
    if (p > 0) {
        rc |= list_layers(d, p, keys, pt->own_lo, pt->own_lo + k, &send);
        rc |= list_layers(d, p, keys, pt->own_lo - k, pt->own_lo, &recv);
    }
    pt->send.n_lower = send.n;
    pt->recv.n_lower = recv.n;
    if (p + 1 < d->parts) {
        rc |= list_layers(d, p, keys, pt->own_hi - k, pt->own_hi, &send);
        rc |= list_layers(d, p, keys, pt->own_hi, pt->own_hi + k, &recv);
    }
    free(keys);
    pt->send.count = send.n;
    pt->send.kind = send.kind;
    pt->send.index = send.index;
    pt->recv.count = recv.n;
    pt->recv.kind = recv.kind;
    pt->recv.index = recv.index;
    return rc ? -1 : 0;
}

/* ------------------------------------------------------------------ build */

int hem_decomp_build(const HemFdtdSetup *g, int parts, uint32_t halo, HemDecomp *d, char *err,
                     size_t err_size) {
    memset(d, 0, sizeof *d);
    if (parts < 2 || parts > HEM_DECOMP_MAX_PARTS) {
        return fail(err, err_size, "between 2 and %d GPUs", HEM_DECOMP_MAX_PARTS);
    }
    if (halo < 1 || halo > HEM_DECOMP_MAX_HALO) {
        return fail(err, err_size, "ghost layers must be 1 to %d", HEM_DECOMP_MAX_HALO);
    }
    if (g->pic) {
        return fail(err, err_size, "charged particles need a single GPU in this version");
    }
    uint32_t n[3];
    dims_of(g, n);
    int ax = -1;
    for (int a = 0; a < 3; ++a) {
        if (!g->periodic[a] && (ax < 0 || n[a] > n[ax])) {
            ax = a;
        }
    }
    if (ax < 0) {
        return fail(err, err_size, "every axis is periodic: the grid cannot be cut");
    }
    d->parts = parts;
    d->axis = ax;
    d->halo = halo;
    uint32_t B[HEM_DECOMP_MAX_PARTS + 1];
    if (plan_cuts(g, parts, halo, ax, B, err, err_size) != 0) {
        memset(d, 0, sizeof *d);
        return -1;
    }
    for (int p = 0; p < parts; ++p) {
        HemDecompPart *pt = &d->part[p];
        pt->own_lo = B[p];
        pt->own_hi = B[p + 1];
        pt->a = p > 0 ? B[p] - halo : 0u;
        pt->b = p + 1 < parts ? B[p + 1] + halo : n[ax];
    }
    for (int p = 0; p < parts; ++p) {
        if (build_local(g, d, p, err, err_size) != 0) {
            hem_decomp_free(d);
            return -1;
        }
    }
    for (int p = 0; p < parts; ++p) {
        if (build_halo(d, p) != 0) {
            hem_decomp_free(d);
            return fail(err, err_size, "out of memory (halo lists)");
        }
    }
    /* each send list matches its neighbour's receive list */
    for (int p = 0; p + 1 < parts; ++p) {
        const HemDecompPart *lo = &d->part[p], *hi = &d->part[p + 1];
        if (lo->send.count - lo->send.n_lower != hi->recv.n_lower ||
            hi->send.n_lower != lo->recv.count - lo->recv.n_lower) {
            hem_decomp_free(d);
            return fail(err, err_size, "internal error: halo lists do not match");
        }
    }
    return 0;
}

void hem_decomp_free(HemDecomp *d) {
    for (int p = 0; p < HEM_DECOMP_MAX_PARTS; ++p) {
        HemDecompPart *pt = &d->part[p];
        if (pt->setup.n) {
            hem_fdtd_setup_free(&pt->setup);
        }
        free(pt->probe_g);
        free(pt->port_g);
        free(pt->mon_g);
        free(pt->mon_du);
        free(pt->mon_dv);
        free(pt->send.kind);
        free(pt->send.index);
        free(pt->recv.kind);
        free(pt->recv.index);
    }
    memset(d, 0, sizeof *d);
}

/* ------------------------------------------------------------------ exchange */

void hem_decomp_route(const HemDecomp *d, float *const *send, float *const *recv) {
    for (int p = 0; p < d->parts; ++p) {
        const HemDecompPart *pt = &d->part[p];
        if (p > 0) {
            const HemDecompPart *lo = &d->part[p - 1];
            memcpy(recv[p - 1] + lo->recv.n_lower, send[p], pt->send.n_lower * sizeof(float));
        }
        if (p + 1 < d->parts) {
            memcpy(recv[p + 1], send[p] + pt->send.n_lower,
                   (pt->send.count - pt->send.n_lower) * sizeof(float));
        }
    }
}

void hem_decomp_gather(const HemDecompHalo *h, float *const *arrays, float *out) {
    for (uint32_t t = 0; t < h->count; ++t) {
        out[t] = arrays[h->kind[t]][h->index[t]];
    }
}

void hem_decomp_scatter(const HemDecompHalo *h, float *const *arrays, const float *in) {
    for (uint32_t t = 0; t < h->count; ++t) {
        arrays[h->kind[t]][h->index[t]] = in[t];
    }
}

/* ------------------------------------------------------------------ merging outputs */

void hem_decomp_merge_probes(const HemDecomp *d, const HemFdtdSetup *g, uint32_t steps,
                             const float *const *part_rows, float *out) {
    for (int p = 0; p < d->parts; ++p) {
        const HemDecompPart *pt = &d->part[p];
        const uint32_t ln = pt->setup.nprobe;
        for (uint32_t q = 0; q < ln; ++q) {
            for (uint32_t st = 0; st < steps; ++st) {
                out[(size_t)st * g->nprobe + pt->probe_g[q]] = part_rows[p][(size_t)st * ln + q];
            }
        }
    }
}

void hem_decomp_merge_ports(const HemDecomp *d, const HemFdtdSetup *g, uint32_t steps,
                            const float *const *part_rows, float *out) {
    for (int p = 0; p < d->parts; ++p) {
        const HemDecompPart *pt = &d->part[p];
        const uint32_t ln = pt->setup.nport;
        for (uint32_t q = 0; q < ln; ++q) {
            for (uint32_t st = 0; st < steps; ++st) {
                out[(size_t)st * g->nport + pt->port_g[q]] = part_rows[p][(size_t)st * ln + q];
            }
        }
    }
}

void hem_decomp_merge_dft(const HemDecomp *d, const HemFdtdSetup *g, const float *const *part_dft,
                          float *out) {
    for (int p = 0; p < d->parts; ++p) {
        const HemDecompPart *pt = &d->part[p];
        for (uint32_t lm = 0; lm < pt->setup.nmon; ++lm) {
            const HemFdtdMonitor *L = &pt->setup.mon[lm];
            const HemFdtdMonitor *G = &g->mon[pt->mon_g[lm]];
            const size_t lc = (size_t)L->w * L->h, gc = (size_t)G->w * G->h;
            const uint32_t rows = L->nfreq * L->ncomp * 2u;
            for (uint32_t r = 0; r < rows; ++r) {
                const float *src = part_dft[p] + L->offset + (size_t)r * lc;
                float *dst = out + G->offset + (size_t)r * gc;
                for (uint32_t v = 0; v < L->h; ++v) {
                    memcpy(dst + (pt->mon_du[lm] + (size_t)G->w * (v + pt->mon_dv[lm])),
                           src + (size_t)L->w * v, L->w * sizeof(float));
                }
            }
        }
    }
}

void hem_decomp_merge_field(const HemDecomp *d, const HemFdtdSetup *g, const float *const *part_f,
                            float *out) {
    const int ax = d->axis;
    for (int p = 0; p < d->parts; ++p) {
        const HemDecompPart *pt = &d->part[p];
        const HemFdtdSetup *L = &pt->setup;
        for (uint32_t block = 0; block < 3; ++block) {
            for (uint32_t k = 0; k < g->nz; ++k) {
                for (uint32_t j = 0; j < g->ny; ++j) {
                    const uint32_t q[3] = {0, j, k};
                    uint32_t i0 = 0, i1 = g->nx;
                    if (ax == 0) {
                        i0 = pt->own_lo;
                        i1 = pt->own_hi;
                    } else if (q[ax] < pt->own_lo || q[ax] >= pt->own_hi) {
                        continue;
                    }
                    const uint32_t gq[3] = {i0, j, k};
                    uint32_t lq[3] = {i0, j, k};
                    lq[ax] -= pt->a;
                    const uint64_t gi = encode(g, gq, block);
                    const uint64_t li = encode(L, lq, block);
                    memcpy(out + gi, part_f[p] + li, (size_t)(i1 - i0) * sizeof(float));
                }
            }
        }
    }
}
