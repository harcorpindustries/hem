/*
 * Signed distance fields in a sparse narrow band on the GPU (sdf_gpu.h; kernels in
 * shaders/sdf.wgsl, run through the shared GPU numerics context).
 */
#include "cad/sdf_gpu.h"

#include "cad/predicates.h"
#include "embed/sdf_wgsl.h"
#include "gpu/gpu_context.h"
#include "numerics/gpu_num.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TWO_PI      6.28318530717958647692
#define INSTR_WORDS 16
#define BRICK_CELLS 512
#define MAX_INDEX   16777216.0 /* floats hold indices exactly below 2^24 */

static int perr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

/* ------------------------------------------------------------------ programs */

void hem_sdf_program_free(HemSdfProgram *p) {
    free(p->ins);
    free(p->pd);
    memset(p, 0, sizeof *p);
}

static int push_ins(HemSdfProgram *p, const HemSdfInstr *in) {
    if (p->n == p->cap) {
        const int cap = p->cap ? 2 * p->cap : 16;
        HemSdfInstr *ni = (HemSdfInstr *)realloc(p->ins, (size_t)cap * sizeof *ni);
        if (!ni) {
            return -1;
        }
        p->ins = ni;
        p->cap = cap;
    }
    p->ins[p->n++] = *in;
    return 0;
}

static int push_pd(HemSdfProgram *p, const double *v, int n) {
    if (p->npd + n > p->cap_pd) {
        int cap = p->cap_pd ? p->cap_pd : 64;
        while (cap < p->npd + n) {
            cap *= 2;
        }
        double *nd = (double *)realloc(p->pd, (size_t)cap * sizeof *nd);
        if (!nd) {
            return -1;
        }
        p->pd = nd;
        p->cap_pd = cap;
    }
    memcpy(p->pd + p->npd, v, (size_t)n * sizeof *v);
    p->npd += n;
    return 0;
}

static int push_ins_all(HemSdfProgram *p, const HemSdfProgram *src) {
    for (int i = 0; i < src->n; ++i) {
        if (push_ins(p, &src->ins[i]) != 0) {
            return -1;
        }
    }
    return 0;
}

/* The stack depth the program needs, or -1 when it is malformed. */
static int program_depth(const HemSdfProgram *p) {
    int sp = 0, deepest = 0;
    for (int i = 0; i < p->n; ++i) {
        const int op = p->ins[i].op;
        if (op >= HEM_SDFOP_UNION && op <= HEM_SDFOP_SUBTRACT) {
            if (sp < 2) {
                return -1;
            }
            sp -= 1;
        } else if (op == HEM_SDFOP_OFFSET || op == HEM_SDFOP_SHELL) {
            if (sp < 1) {
                return -1;
            }
        } else {
            ++sp;
        }
        deepest = sp > deepest ? sp : deepest;
    }
    return sp == 1 ? deepest : -1;
}

/* A profile's data: header, primitives (exact segments and arcs; other curves as segments
 * within the profile's tolerance), then the even-odd polygon's edges. The header's index. */
static int emit_profile(HemSdfProgram *p, const HemProfile *pr, char *err, size_t en) {
    if (!pr->poly || !pr->poly_start) {
        return perr(err, en, "a profile must be prepared (hem_profile_prepare) first");
    }
    const int hdr = p->npd;
    double h[4] = {0, 4, 0, 0};
    if (push_pd(p, h, 4) != 0) {
        return perr(err, en, "out of memory");
    }
    int nprim = 0;
    double lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY};
    for (int i = 0; i < pr->n_curves; ++i) {
        double a[2], b[2];
        hem_curve2_box(&pr->curves[i], a, b);
        for (int k = 0; k < 2; ++k) {
            lo[k] = fmin(lo[k], a[k]);
            hi[k] = fmax(hi[k], b[k]);
        }
    }
    const double size = fmax(hi[0] - lo[0], hi[1] - lo[1]);
    const double tol = pr->tol > 0.0 ? pr->tol : 1e-6 * (size > 0.0 ? size : 1.0);
    for (int i = 0; i < pr->n_curves; ++i) {
        const HemCurve2 *c = &pr->curves[i];
        if (c->kind == HEM_CURVE_LINE) {
            const double v[6] = {0, c->p0[0], c->p0[1], c->p1[0], c->p1[1], 0};
            if (push_pd(p, v, 6) != 0) {
                return perr(err, en, "out of memory");
            }
            ++nprim;
        } else if (c->kind == HEM_CURVE_ARC) {
            const double v[6] = {1, c->c[0], c->c[1], c->r, c->a0, c->a1 - c->a0};
            if (push_pd(p, v, 6) != 0) {
                return perr(err, en, "out of memory");
            }
            ++nprim;
        } else {
            double *pts, *ts;
            const int m = hem_curve2_tessellate(c, tol, 0.5, &pts, &ts);
            if (m < 2) {
                free(pts);
                free(ts);
                return perr(err, en, "a profile curve could not be tessellated");
            }
            for (int k = 0; k + 1 < m; ++k) {
                const double v[6] = {0, pts[2 * k], pts[2 * k + 1], pts[2 * k + 2], pts[2 * k + 3],
                                     0};
                if (push_pd(p, v, 6) != 0) {
                    free(pts);
                    free(ts);
                    return perr(err, en, "out of memory");
                }
                ++nprim;
            }
            free(pts);
            free(ts);
        }
    }
    const int edges_at = p->npd - hdr;
    int nedge = 0;
    for (int l = 0; l < pr->n_loops; ++l) {
        const int a = pr->poly_start[l], b = pr->poly_start[l + 1];
        for (int i = a; i < b; ++i) {
            const int j = i + 1 < b ? i + 1 : a;
            const double v[4] = {pr->poly[2 * i], pr->poly[2 * i + 1], pr->poly[2 * j],
                                 pr->poly[2 * j + 1]};
            if (push_pd(p, v, 4) != 0) {
                return perr(err, en, "out of memory");
            }
            ++nedge;
        }
    }
    p->pd[hdr] = nprim;
    p->pd[hdr + 2] = nedge;
    p->pd[hdr + 3] = edges_at;
    return hdr;
}

static int emit(HemSdfProgram *p, const HemSdf *f, int level, char *err, size_t en) {
    if (!f) {
        return perr(err, en, "a field node is missing");
    }
    if (level > 64) {
        return perr(err, en, "the field tree is too deep");
    }
    HemSdfInstr in;
    memset(&in, 0, sizeof in);
    in.profile = -1;
    memcpy(in.centre, f->centre, sizeof in.centre);
    in.a = f->a;
    in.b = f->b;
    in.k = f->k;
    memcpy(in.v, f->v, sizeof in.v);
    switch (f->kind) {
    case HEM_SDF_SPHERE:
    case HEM_SDF_BOX:
    case HEM_SDF_CYLINDER:
    case HEM_SDF_TORUS:
        in.op = (int)f->kind; /* the first four opcodes are the kinds */
        return push_ins(p, &in) == 0 ? 0 : perr(err, en, "out of memory");
    case HEM_SDF_EXTRUDE:
    case HEM_SDF_REVOLVE: {
        if (!f->profile) {
            return perr(err, en, "an extrusion or revolution needs a profile");
        }
        const int hdr = emit_profile(p, f->profile, err, en);
        if (hdr < 0) {
            return -1;
        }
        in.op = f->kind == HEM_SDF_EXTRUDE ? HEM_SDFOP_EXTRUDE : HEM_SDFOP_REVOLVE;
        in.profile = hdr;
        return push_ins(p, &in) == 0 ? 0 : perr(err, en, "out of memory");
    }
    case HEM_SDF_UNION:
    case HEM_SDF_INTERSECT:
    case HEM_SDF_SUBTRACT: {
        if (f->n_children <= 0) {
            /* the reference's empty boolean: nothing anywhere */
            HemSdfInstr e = in;
            e.op = HEM_SDFOP_SPHERE;
            e.a = -INFINITY;
            return push_ins(p, &e) == 0 ? 0 : perr(err, en, "out of memory");
        }
        if (emit(p, f->children[0], level + 1, err, en) != 0) {
            return -1;
        }
        in.op = f->kind == HEM_SDF_UNION
                    ? HEM_SDFOP_UNION
                    : (f->kind == HEM_SDF_INTERSECT ? HEM_SDFOP_INTERSECT : HEM_SDFOP_SUBTRACT);
        for (int i = 1; i < f->n_children; ++i) {
            if (emit(p, f->children[i], level + 1, err, en) != 0 || push_ins(p, &in) != 0) {
                return -1;
            }
        }
        return 0;
    }
    case HEM_SDF_OFFSET:
    case HEM_SDF_SHELL:
        if (f->n_children <= 0) {
            return perr(err, en, "an offset or shell needs a child");
        }
        if (emit(p, f->children[0], level + 1, err, en) != 0) {
            return -1;
        }
        in.op = f->kind == HEM_SDF_OFFSET ? HEM_SDFOP_OFFSET : HEM_SDFOP_SHELL;
        return push_ins(p, &in) == 0 ? 0 : perr(err, en, "out of memory");
    }
    return perr(err, en, "unknown field kind %d", (int)f->kind);
}

int hem_sdf_program_build(const HemSdf *f, HemSdfProgram *out, char *err, size_t en) {
    memset(out, 0, sizeof *out);
    if (emit(out, f, 0, err, en) != 0) {
        hem_sdf_program_free(out);
        return -1;
    }
    out->depth = program_depth(out);
    if (out->depth < 0 || out->depth > HEM_SDF_STACK) {
        hem_sdf_program_free(out);
        return perr(err, en, "the field needs a stack deeper than %d (nest fewer booleans)",
                    HEM_SDF_STACK);
    }
    return 0;
}

int hem_sdf_program_combine(HemSdfOpcode op, const HemSdfProgram *a, const HemSdfProgram *b,
                            double k, double value, HemSdfProgram *out, char *err, size_t en) {
    memset(out, 0, sizeof *out);
    const int binary = op >= HEM_SDFOP_UNION && op <= HEM_SDFOP_SUBTRACT;
    const int unary = op == HEM_SDFOP_OFFSET || op == HEM_SDFOP_SHELL;
    if ((!binary && !unary) || !a || (binary && !b) || !isfinite(k) || !isfinite(value)) {
        return perr(err, en, "a combination is a boolean of two fields or an offset or shell");
    }
    for (int i = 0; i < a->n; ++i) {
        if (push_ins(out, &a->ins[i]) != 0) {
            hem_sdf_program_free(out);
            return perr(err, en, "out of memory");
        }
    }
    if (a->npd && push_pd(out, a->pd, a->npd) != 0) {
        hem_sdf_program_free(out);
        return perr(err, en, "out of memory");
    }
    if (binary) {
        for (int i = 0; i < b->n; ++i) {
            HemSdfInstr in = b->ins[i];
            if (in.profile >= 0) {
                in.profile += a->npd;
            }
            if (push_ins(out, &in) != 0) {
                hem_sdf_program_free(out);
                return perr(err, en, "out of memory");
            }
        }
        if (b->npd && push_pd(out, b->pd, b->npd) != 0) {
            hem_sdf_program_free(out);
            return perr(err, en, "out of memory");
        }
    }
    HemSdfInstr in;
    memset(&in, 0, sizeof in);
    in.op = (int)op;
    in.profile = -1;
    in.k = binary ? k : 0.0;
    in.a = unary ? value : 0.0;
    if (push_ins(out, &in) != 0) {
        hem_sdf_program_free(out);
        return perr(err, en, "out of memory");
    }
    out->depth = program_depth(out);
    if (out->depth < 0 || out->depth > HEM_SDF_STACK) {
        hem_sdf_program_free(out);
        return perr(err, en, "the combined field needs a stack deeper than %d", HEM_SDF_STACK);
    }
    return 0;
}

/* ---- binary64 evaluation, the same arithmetic as the shader */

static double prim_distance(const double *v, const double p[2]) {
    if (v[0] < 0.5) {
        const double ax = v[1], ay = v[2], bx = v[3] - v[1], by = v[4] - v[2];
        const double l2 = bx * bx + by * by;
        double u = 0.0;
        if (l2 > 0.0) {
            u = ((p[0] - ax) * bx + (p[1] - ay) * by) / l2;
            u = u < 0.0 ? 0.0 : (u > 1.0 ? 1.0 : u);
        }
        return hypot(p[0] - (ax + u * bx), p[1] - (ay + u * by));
    }
    const double cx = v[1], cy = v[2], r = v[3], a0 = v[4], sweep = v[5];
    const double wx = p[0] - cx, wy = p[1] - cy;
    double rel = atan2(wy, wx) - a0;
    rel -= TWO_PI * floor(rel / TWO_PI);
    if (rel <= sweep) {
        return fabs(hypot(wx, wy) - r);
    }
    const double d0 = hypot(p[0] - (cx + r * cos(a0)), p[1] - (cy + r * sin(a0)));
    const double d1 = hypot(p[0] - (cx + r * cos(a0 + sweep)), p[1] - (cy + r * sin(a0 + sweep)));
    return fmin(d0, d1);
}

static double profile_distance(const double *pd, int hdr, const double p[2]) {
    const double *h = pd + hdr;
    const int np = (int)h[0], ne = (int)h[2];
    const double *prim = h + (int)h[1], *edge = h + (int)h[3];
    double d = INFINITY;
    for (int i = 0; i < np; ++i) {
        d = fmin(d, prim_distance(prim + 6 * i, p));
    }
    int in = 0;
    for (int i = 0; i < ne; ++i) {
        const double *u = edge + 4 * i, *v = u + 2;
        const int up = u[1] <= p[1], vp = v[1] <= p[1];
        if (up && !vp && hem_orient2d(u, v, p) > 0) {
            in = !in;
        } else if (!up && vp && hem_orient2d(u, v, p) < 0) {
            in = !in;
        }
    }
    return in ? -d : d;
}

static double slab(double d2, double z, double hh) {
    const double wx = d2, wy = fabs(z) - hh;
    return fmin(fmax(wx, wy), 0.0) + hypot(fmax(wx, 0.0), fmax(wy, 0.0));
}

static double smin(double a, double b, double k) {
    if (!(k > 0.0)) {
        return fmin(a, b);
    }
    const double h = fmax(k - fabs(a - b), 0.0) / k;
    return fmin(a, b) - h * h * k * 0.25;
}

double hem_sdf_program_eval(const HemSdfProgram *p, const double x[3]) {
    double st[HEM_SDF_STACK];
    int sp = 0;
    for (int i = 0; i < p->n; ++i) {
        const HemSdfInstr *in = &p->ins[i];
        const double q[3] = {x[0] - in->centre[0], x[1] - in->centre[1], x[2] - in->centre[2]};
        double d = INFINITY;
        switch (in->op) {
        case HEM_SDFOP_SPHERE:
            d = sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]) - in->a;
            break;
        case HEM_SDFOP_BOX: {
            const double b[3] = {fabs(q[0]) - in->v[0], fabs(q[1]) - in->v[1],
                                 fabs(q[2]) - in->v[2]};
            const double o =
                sqrt(fmax(b[0], 0.0) * fmax(b[0], 0.0) + fmax(b[1], 0.0) * fmax(b[1], 0.0) +
                     fmax(b[2], 0.0) * fmax(b[2], 0.0));
            d = o + fmin(fmax(b[0], fmax(b[1], b[2])), 0.0);
            break;
        }
        case HEM_SDFOP_CYLINDER:
            d = slab(hypot(q[0], q[1]) - in->a, q[2], in->b);
            break;
        case HEM_SDFOP_TORUS:
            d = hypot(hypot(q[0], q[1]) - in->a, q[2]) - in->b;
            break;
        case HEM_SDFOP_EXTRUDE: {
            const double r[2] = {q[0], q[1]};
            d = slab(profile_distance(p->pd, in->profile, r), q[2], in->b);
            break;
        }
        case HEM_SDFOP_REVOLVE: {
            const double r[2] = {hypot(q[0], q[1]), q[2]};
            d = profile_distance(p->pd, in->profile, r);
            break;
        }
        case HEM_SDFOP_UNION:
        case HEM_SDFOP_INTERSECT:
        case HEM_SDFOP_SUBTRACT: {
            const double e = st[sp - 1], f = st[sp - 2];
            sp -= 2;
            d = in->op == HEM_SDFOP_UNION       ? smin(f, e, in->k)
                : in->op == HEM_SDFOP_INTERSECT ? -smin(-f, -e, in->k)
                                                : -smin(-f, e, in->k);
            break;
        }
        case HEM_SDFOP_OFFSET:
            d = st[--sp] - in->a;
            break;
        case HEM_SDFOP_SHELL:
            d = fabs(st[--sp]) - 0.5 * in->a;
            break;
        default:
            break;
        }
        if (sp < HEM_SDF_STACK) {
            st[sp++] = d;
        }
    }
    return sp > 0 ? st[0] : INFINITY;
}

/* ------------------------------------------------------------------ the GPU context */

enum { K_RESET, K_COUNT, K_CLASSIFY, K_EVAL, K_FILL, K_GATHER, K_SCATTER, K_N };

struct HemSdfGpu {
    HemGpu gpu;
    HemGpuNum *num;
    int k0;
};

struct HemSdfGrid {
    HemSdfGpu *g;
    HemSdfGridDesc d;
    HemSdfProgram prog;
    uint32_t nb[3], nbricks, nactive, nch;
    uint32_t off_table, off_list, model_floats;
    double thresh;
    WGPUBuffer model, pool;
    float *table; /* host copy of the brick table */
};

HemSdfGpu *hem_sdf_gpu_create(char *err, size_t en) {
    HemSdfGpu *g = (HemSdfGpu *)calloc(1, sizeof *g);
    if (!g) {
        perr(err, en, "out of memory");
        return NULL;
    }
    HemGpuOptions opt;
    hem_gpu_options_from_env(&opt);
    if (hem_gpu_create_instance(&g->gpu, &opt) != 0 ||
        hem_gpu_create_device(&g->gpu, &opt, NULL) != 0) {
        perr(err, en, "no GPU");
        hem_gpu_destroy(&g->gpu);
        free(g);
        return NULL;
    }
    g->num = hem_gpu_num_create(&g->gpu, 64, err, en);
    if (!g->num) {
        hem_gpu_destroy(&g->gpu);
        free(g);
        return NULL;
    }
    static const char *const entries[K_N] = {"sdf_reset",       "sdf_count", "sdf_classify",
                                             "sdf_eval_bricks", "sdf_fill",  "sdf_gather",
                                             "sdf_scatter"};
    g->k0 = hem_gpu_num_add_kernels(g->num, "sdf", hem_embed_sdf_wgsl, entries, K_N);
    if (g->k0 < 0) {
        const char *e = hem_gpu_num_error(g->num);
        perr(err, en, "field kernels: %s", e ? e : "failed");
        hem_sdf_gpu_destroy(g);
        return NULL;
    }
    return g;
}

void hem_sdf_gpu_destroy(HemSdfGpu *g) {
    if (!g) {
        return;
    }
    hem_gpu_num_destroy(g->num);
    hem_gpu_destroy(&g->gpu);
    free(g);
}

const char *hem_sdf_gpu_adapter(const HemSdfGpu *g) {
    return g ? g->gpu.adapter_name : "";
}

const char *hem_sdf_grid_error(const HemSdfGrid *grid) {
    const char *e = grid ? hem_gpu_num_error(grid->g->num) : NULL;
    return e ? e : "";
}

static void release_buffer(HemSdfGpu *g, WGPUBuffer *b) {
    if (*b) {
        hem_gpu_num_forget(g->num, *b);
        wgpuBufferRelease(*b);
        *b = NULL;
    }
}

void hem_sdf_grid_free(HemSdfGrid *grid) {
    if (!grid) {
        return;
    }
    release_buffer(grid->g, &grid->model);
    release_buffer(grid->g, &grid->pool);
    hem_sdf_program_free(&grid->prog);
    free(grid->table);
    free(grid);
}

static HemGpuNumParams grid_params(const HemSdfGrid *grid, uint32_t items) {
    HemGpuNumParams p;
    memset(&p, 0, sizeof p);
    p.nx = (uint32_t)grid->d.n[0];
    p.ny = (uint32_t)grid->d.n[1];
    p.nz = (uint32_t)grid->d.n[2];
    p.n = items;
    p.cx = grid->nb[0];
    p.cy = grid->nb[1];
    p.cz = grid->nb[2];
    p.color = grid->nch;
    p.u0 = (uint32_t)grid->prog.n;
    p.u2 = grid->off_table;
    p.u3 = grid->off_list;
    p.ga[0] = (float)grid->d.h;
    p.ga[1] = (float)grid->thresh;
    p.ga[2] = (float)(0.5 * sqrt(3.0) * grid->d.h);
    return p;
}

static int run(HemSdfGrid *grid, int k, WGPUBuffer a, WGPUBuffer b, const HemGpuNumParams *p,
               uint64_t items) {
    return hem_gpu_num_run(grid->g->num, grid->g->k0 + k, a, b, grid->model, p, items);
}

static int same_desc(const HemSdfGridDesc *a, const HemSdfGridDesc *b) {
    return a->origin[0] == b->origin[0] && a->origin[1] == b->origin[1] &&
           a->origin[2] == b->origin[2] && a->h == b->h && a->n[0] == b->n[0] &&
           a->n[1] == b->n[1] && a->n[2] == b->n[2];
}

/* Build a grid from a program: classify the bricks (mode 0: all from the field; 1 .. 3: a
 * sharp boolean of operands whose tables are ta and tb), then evaluate the active ones. */
static HemSdfGrid *build(HemSdfGpu *g, const HemSdfProgram *prog, const HemSdfGridDesc *din,
                         int mode, const float *ta, const float *tb, char *err, size_t en) {
    if (!g || !prog || !din) {
        perr(err, en, "no GPU context, program or grid");
        return NULL;
    }
    HemSdfGridDesc d = *din;
    if (d.band == 0) {
        d.band = 3;
    }
    if (!(d.h > 0.0) || !isfinite(d.h) || d.n[0] < 1 || d.n[1] < 1 || d.n[2] < 1 || d.band < 1 ||
        d.channels < 0 || d.channels > HEM_SDF_MAX_CHANNEL || !isfinite(d.origin[0]) ||
        !isfinite(d.origin[1]) || !isfinite(d.origin[2])) {
        perr(err, en,
             "a grid needs a positive cell size, cells on every axis, a band of at "
             "least one cell and 0 to %d channels",
             HEM_SDF_MAX_CHANNEL);
        return NULL;
    }
    const uint64_t ncell = (uint64_t)d.n[0] * (uint64_t)d.n[1] * (uint64_t)d.n[2];
    if (ncell > 0xFFFFFFFFull) {
        perr(err, en, "the grid has more than 2^32 cells");
        return NULL;
    }
    if (prog->n < 1 || program_depth(prog) < 0 || program_depth(prog) > HEM_SDF_STACK) {
        perr(err, en, "the program is empty or malformed");
        return NULL;
    }
    HemSdfGrid *grid = (HemSdfGrid *)calloc(1, sizeof *grid);
    if (!grid) {
        perr(err, en, "out of memory");
        return NULL;
    }
    grid->g = g;
    grid->d = d;
    grid->nch = 1u + (uint32_t)d.channels;
    for (int a = 0; a < 3; ++a) {
        grid->nb[a] = (uint32_t)((d.n[a] + HEM_SDF_BRICK - 1) / HEM_SDF_BRICK);
    }
    const uint64_t nbricks = (uint64_t)grid->nb[0] * grid->nb[1] * grid->nb[2];
    if ((double)nbricks >= MAX_INDEX) {
        free(grid);
        perr(err, en, "the grid has too many bricks (at most 2^24)");
        return NULL;
    }
    grid->nbricks = (uint32_t)nbricks;
    /* a brick is stored when its centre is within the band plus the brick's half diagonal,
     * with one cell more for binary32 rounding */
    grid->thresh = (sqrt(3.0) * 0.5 * HEM_SDF_BRICK + d.band + 1.0) * d.h;
    if ((prog->n && push_ins_all(&grid->prog, prog) != 0) ||
        (prog->npd && push_pd(&grid->prog, prog->pd, prog->npd) != 0)) {
        hem_sdf_grid_free(grid);
        perr(err, en, "out of memory");
        return NULL;
    }
    grid->prog.depth = program_depth(&grid->prog);
    /* the model */
    const uint32_t ni = (uint32_t)grid->prog.n;
    const uint64_t prog_floats = (uint64_t)ni * INSTR_WORDS + (uint64_t)grid->prog.npd;
    const uint64_t floats = prog_floats + 2ull * nbricks + (mode ? 2ull * nbricks : 0ull);
    if ((double)floats >= MAX_INDEX * 16.0) {
        hem_sdf_grid_free(grid);
        perr(err, en, "the field program is too large");
        return NULL;
    }
    grid->off_table = (uint32_t)prog_floats;
    grid->off_list = (uint32_t)(prog_floats + nbricks);
    grid->model_floats = (uint32_t)floats;
    float *host = (float *)calloc((size_t)floats, sizeof(float));
    grid->table = (float *)malloc((size_t)nbricks * sizeof(float));
    if (!host || !grid->table) {
        free(host);
        hem_sdf_grid_free(grid);
        perr(err, en, "out of memory");
        return NULL;
    }
    const uint32_t pd0 = ni * INSTR_WORDS;
    for (uint32_t i = 0; i < ni; ++i) {
        const HemSdfInstr *in = &grid->prog.ins[i];
        float *w = host + (size_t)i * INSTR_WORDS;
        w[0] = (float)in->op;
        w[1] = in->profile >= 0 ? (float)(pd0 + (uint32_t)in->profile) : 0.0f;
        w[2] = (float)in->k;
        w[3] = (float)in->a;
        w[4] = (float)in->b;
        for (int a = 0; a < 3; ++a) {
            w[5 + a] = (float)(in->centre[a] - d.origin[a]); /* the floating origin */
            w[8 + a] = (float)in->v[a];
        }
    }
    for (int i = 0; i < grid->prog.npd; ++i) {
        host[pd0 + (uint32_t)i] = (float)grid->prog.pd[i];
    }
    const uint32_t off_ta = grid->off_list + grid->nbricks, off_tb = off_ta + grid->nbricks;
    if (mode) {
        memcpy(host + off_ta, ta, (size_t)nbricks * sizeof(float));
        memcpy(host + off_tb, tb, (size_t)nbricks * sizeof(float));
    }
    HemGpuNum *num = g->num;
    grid->model = hem_gpu_num_buffer(num, "sdf-model", floats * 4u);
    const int up = grid->model ? hem_gpu_num_upload(num, grid->model, 0, host, floats * 4u) : -1;
    free(host);
    if (up != 0) {
        perr(err, en, "field model upload failed: %s", hem_sdf_grid_error(grid));
        hem_sdf_grid_free(grid);
        return NULL;
    }
    /* classify the bricks and count the active ones */
    HemGpuNumParams p = grid_params(grid, 1);
    float cnt[2] = {0, 0};
    int rc = run(grid, K_RESET, NULL, NULL, &p, 1);
    p = grid_params(grid, grid->nbricks);
    p.u1 = (uint32_t)mode;
    p.gb[0] = (float)off_ta;
    p.gb[1] = (float)off_tb;
    rc = rc ? rc : run(grid, K_CLASSIFY, NULL, NULL, &p, grid->nbricks);
    p = grid_params(grid, 1);
    rc = rc ? rc : run(grid, K_COUNT, NULL, NULL, &p, 1);
    rc = rc ? rc : hem_gpu_num_read_scalars(num, 16, cnt, 2);
    if (rc != 0) {
        perr(err, en, "classifying the bricks failed: %s", hem_sdf_grid_error(grid));
        hem_sdf_grid_free(grid);
        return NULL;
    }
    grid->nactive = (uint32_t)cnt[0] + 65536u * (uint32_t)cnt[1];
    const uint64_t pool_bytes = (uint64_t)grid->nactive * grid->nch * BRICK_CELLS * 4u;
    const uint64_t limit = g->gpu.limits.maxStorageBufferBindingSize;
    if (grid->nactive > grid->nbricks || (limit && pool_bytes > limit)) {
        perr(err, en, "the band needs %.0f MB in one GPU buffer; the GPU allows %.0f MB",
             (double)pool_bytes / 1e6, (double)limit / 1e6);
        hem_sdf_grid_free(grid);
        return NULL;
    }
    grid->pool = hem_gpu_num_buffer(num, "sdf-pool", pool_bytes);
    p = grid_params(grid, grid->nactive * BRICK_CELLS);
    rc = grid->pool ? 0 : -1;
    rc = rc ? rc : run(grid, K_EVAL, grid->pool, NULL, &p, (uint64_t)grid->nactive * BRICK_CELLS);
    rc = rc ? rc
            : hem_gpu_num_download(num, grid->model, (uint64_t)grid->off_table * 4u, grid->table,
                                   nbricks * 4u);
    if (rc != 0) {
        perr(err, en, "evaluating the band failed: %s", hem_sdf_grid_error(grid));
        hem_sdf_grid_free(grid);
        return NULL;
    }
    return grid;
}

HemSdfGrid *hem_sdf_grid_from_program(HemSdfGpu *g, const HemSdfProgram *p, const HemSdfGridDesc *d,
                                      char *err, size_t en) {
    return build(g, p, d, 0, NULL, NULL, err, en);
}

HemSdfGrid *hem_sdf_grid_eval(HemSdfGpu *g, const HemSdf *f, const HemSdfGridDesc *d, char *err,
                              size_t en) {
    HemSdfProgram p;
    if (hem_sdf_program_build(f, &p, err, en) != 0) {
        return NULL;
    }
    HemSdfGrid *grid = build(g, &p, d, 0, NULL, NULL, err, en);
    hem_sdf_program_free(&p);
    return grid;
}

HemSdfGrid *hem_sdf_grid_boolean(HemSdfOpcode op, const HemSdfGrid *a, const HemSdfGrid *b,
                                 double k, char *err, size_t en) {
    if (!a || !b || a->g != b->g || !same_desc(&a->d, &b->d)) {
        perr(err, en, "a boolean needs two grids on the same cells of one GPU context");
        return NULL;
    }
    if (op != HEM_SDFOP_UNION && op != HEM_SDFOP_INTERSECT && op != HEM_SDFOP_SUBTRACT) {
        perr(err, en, "a boolean is a union, an intersection or a subtraction");
        return NULL;
    }
    if (!isfinite(k) || k < 0.0) {
        perr(err, en, "the blend radius must be zero or positive");
        return NULL;
    }
    HemSdfProgram p;
    if (hem_sdf_program_combine(op, &a->prog, &b->prog, k, 0.0, &p, err, en) != 0) {
        return NULL;
    }
    /* a sharp boolean's band lies in its operands' bands (equal thresholds); a smooth blend
     * can move the surface by up to k / 4, so every brick is classified */
    const int mode = k > 0.0 ? 0 : 1 + (op - HEM_SDFOP_UNION);
    HemSdfGrid *grid = build(a->g, &p, &a->d, mode, a->table, b->table, err, en);
    hem_sdf_program_free(&p);
    return grid;
}

static HemSdfGrid *unary(HemSdfOpcode op, const HemSdfGrid *a, double v, char *err, size_t en) {
    if (!a || !isfinite(v)) {
        perr(err, en, "an offset or shell needs a grid and a finite size");
        return NULL;
    }
    HemSdfProgram p;
    if (hem_sdf_program_combine(op, &a->prog, NULL, 0.0, v, &p, err, en) != 0) {
        return NULL;
    }
    HemSdfGrid *grid = build(a->g, &p, &a->d, 0, NULL, NULL, err, en);
    hem_sdf_program_free(&p);
    return grid;
}

HemSdfGrid *hem_sdf_grid_offset(const HemSdfGrid *a, double d, char *err, size_t en) {
    return unary(HEM_SDFOP_OFFSET, a, d, err, en);
}

HemSdfGrid *hem_sdf_grid_shell(const HemSdfGrid *a, double t, char *err, size_t en) {
    if (!(t >= 0.0)) {
        perr(err, en, "a shell's thickness must be zero or positive");
        return NULL;
    }
    return unary(HEM_SDFOP_SHELL, a, t, err, en);
}

void hem_sdf_grid_stats(const HemSdfGrid *grid, HemSdfGridStats *st) {
    memset(st, 0, sizeof *st);
    if (!grid) {
        return;
    }
    const uint64_t ncell = (uint64_t)grid->d.n[0] * grid->d.n[1] * grid->d.n[2];
    st->bricks = grid->nbricks;
    st->active = grid->nactive;
    st->bytes_sparse = (uint64_t)grid->nactive * grid->nch * BRICK_CELLS * 4u +
                       (uint64_t)grid->nbricks * 4u + (uint64_t)grid->nactive * 4u;
    st->bytes_dense = ncell * grid->nch * 4u;
}

const HemSdfProgram *hem_sdf_grid_program(const HemSdfGrid *grid) {
    return grid ? &grid->prog : NULL;
}

/* Run a kernel writing (or reading) a dense cell array. */
static int dense_pass(HemSdfGrid *grid, int k, HemGpuNumParams *p, uint64_t items, float *out,
                      const float *in) {
    HemGpuNum *num = grid->g->num;
    const uint64_t ncell = (uint64_t)grid->d.n[0] * grid->d.n[1] * grid->d.n[2];
    WGPUBuffer buf = hem_gpu_num_buffer(num, "sdf-dense", ncell * 4u);
    int rc = buf ? 0 : -1;
    if (rc == 0 && in) {
        rc = hem_gpu_num_upload(num, buf, 0, in, ncell * 4u);
    }
    rc = rc ? rc : run(grid, k, grid->pool, buf, p, items);
    if (rc == 0 && out) {
        rc = hem_gpu_num_download(num, buf, 0, out, ncell * 4u);
    }
    if (rc == 0 && !out) {
        rc = hem_gpu_num_flush(num);
    }
    release_buffer(grid->g, &buf);
    return rc;
}

int hem_sdf_grid_fill(HemSdfGrid *grid, int s, float *out) {
    if (!grid || !out || s < 1 || s > 64) {
        return -1;
    }
    const uint64_t ncell = (uint64_t)grid->d.n[0] * grid->d.n[1] * grid->d.n[2];
    HemGpuNumParams p = grid_params(grid, (uint32_t)ncell);
    p.ga[3] = (float)s;
    return dense_pass(grid, K_FILL, &p, ncell, out, NULL);
}

int hem_sdf_grid_read(HemSdfGrid *grid, int c, float outside, float inside, float *out) {
    if (!grid || !out || c < 0 || (uint32_t)c >= grid->nch) {
        return -1;
    }
    const uint64_t ncell = (uint64_t)grid->d.n[0] * grid->d.n[1] * grid->d.n[2];
    HemGpuNumParams p = grid_params(grid, (uint32_t)ncell);
    p.u1 = (uint32_t)c;
    p.gb[0] = outside;
    p.gb[1] = inside;
    return dense_pass(grid, K_SCATTER, &p, ncell, out, NULL);
}

int hem_sdf_grid_write(HemSdfGrid *grid, int c, const float *in) {
    if (!grid || !in || c < 1 || (uint32_t)c >= grid->nch) {
        return -1;
    }
    HemGpuNumParams p = grid_params(grid, grid->nactive * BRICK_CELLS);
    p.u1 = (uint32_t)c;
    return dense_pass(grid, K_GATHER, &p, (uint64_t)grid->nactive * BRICK_CELLS, NULL, in);
}
