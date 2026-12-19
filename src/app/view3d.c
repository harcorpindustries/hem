#include "app/view3d.h"

#include "app/cam3d.h"

#include "app/theme.h"
#include "app/volume.h"
#include "hem/hem.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "embed/view3d_wgsl.h"

#define V3D_PI        3.14159265358979323846
#define V3D_MSAA      4u
#define V3D_DEPTH     WGPUTextureFormat_Depth24Plus
#define V3D_COLOR     WGPUTextureFormat_RGBA8Unorm
#define V3D_STRIDE    10 /* floats per vertex */
#define V3D_PICK_PX   7.0
#define V3D_MOVE_S    0.28 /* an eased camera move, seconds */
#define V3D_ALIGN_TOL 1e-3 /* radians: at an axis view */

typedef struct Uniforms {
    float mvp[16];
    float eye[4];
    float params[4];
    float corner[4][4];
    float uv[4][4];
} Uniforms;

/* ------------------------------------------------------------------ small vector helpers */

static void v_sub(const double a[3], const double b[3], double o[3]) {
    o[0] = a[0] - b[0];
    o[1] = a[1] - b[1];
    o[2] = a[2] - b[2];
}

static double v_dot(const double a[3], const double b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void v_cross(const double a[3], const double b[3], double o[3]) {
    const double x = a[1] * b[2] - a[2] * b[1];
    const double y = a[2] * b[0] - a[0] * b[2];
    const double z = a[0] * b[1] - a[1] * b[0];
    o[0] = x;
    o[1] = y;
    o[2] = z;
}

static void v_norm(double a[3]) {
    const double l = sqrt(v_dot(a, a));
    if (l > 0.0) {
        a[0] /= l;
        a[1] /= l;
        a[2] /= l;
    }
}

static void hex_rgba(unsigned hex, float a, float out[4]) {
    out[0] = (float)hem_theme_channel(hex, 16);
    out[1] = (float)hem_theme_channel(hex, 8);
    out[2] = (float)hem_theme_channel(hex, 0);
    out[3] = a;
}

/* ------------------------------------------------------------------ geometry building */

typedef struct Buf {
    float *v;
    uint32_t n, cap; /* vertices */
} Buf;

static int buf_reserve(Buf *b, uint32_t extra) {
    if (b->n + extra <= b->cap) {
        return 0;
    }
    uint32_t cap = b->cap ? b->cap : 4096;
    while (cap < b->n + extra) {
        cap *= 2;
    }
    float *g = (float *)realloc(b->v, (size_t)cap * V3D_STRIDE * sizeof(float));
    if (!g) {
        return -1;
    }
    b->v = g;
    b->cap = cap;
    return 0;
}

static void vtx(Buf *b, const double p[3], const double n[3], const float c[4]) {
    if (buf_reserve(b, 1) != 0) {
        return;
    }
    float *o = &b->v[(size_t)b->n * V3D_STRIDE];
    o[0] = (float)p[0];
    o[1] = (float)p[1];
    o[2] = (float)p[2];
    o[3] = (float)n[0];
    o[4] = (float)n[1];
    o[5] = (float)n[2];
    o[6] = c[0];
    o[7] = c[1];
    o[8] = c[2];
    o[9] = c[3];
    b->n++;
}

static void tri(Buf *b, const double p0[3], const double p1[3], const double p2[3],
                const float c[4]) {
    double e1[3], e2[3], n[3];
    v_sub(p1, p0, e1);
    v_sub(p2, p0, e2);
    v_cross(e1, e2, n);
    v_norm(n);
    vtx(b, p0, n, c);
    vtx(b, p1, n, c);
    vtx(b, p2, n, c);
}

static void quad(Buf *b, const double p0[3], const double p1[3], const double p2[3],
                 const double p3[3], const float c[4]) {
    tri(b, p0, p1, p2, c);
    tri(b, p0, p2, p3, c);
}

static void line(Buf *b, const double p0[3], const double p1[3], const float c[4]) {
    static const double z[3] = {0, 0, 0};
    vtx(b, p0, z, c);
    vtx(b, p1, z, c);
}

static void box_corner(const double mn[3], const double mx[3], int k, double o[3]) {
    o[0] = (k & 1) ? mx[0] : mn[0];
    o[1] = (k & 2) ? mx[1] : mn[1];
    o[2] = (k & 4) ? mx[2] : mn[2];
}

static void box_tris(Buf *b, const double mn[3], const double mx[3], const float c[4]) {
    static const int f[6][4] = {{0, 2, 6, 4}, {1, 5, 7, 3}, {0, 4, 5, 1},
                                {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 6, 7, 5}};
    for (int i = 0; i < 6; ++i) {
        double p[4][3];
        for (int k = 0; k < 4; ++k) {
            box_corner(mn, mx, f[i][k], p[k]);
        }
        quad(b, p[0], p[1], p[2], p[3], c);
    }
}

static void box_lines(Buf *b, const double mn[3], const double mx[3], const float c[4]) {
    static const int e[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3},
                                 {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (int i = 0; i < 12; ++i) {
        double p0[3], p1[3];
        box_corner(mn, mx, e[i][0], p0);
        box_corner(mn, mx, e[i][1], p1);
        line(b, p0, p1, c);
    }
}

static void sphere_tris(Buf *b, const double c0[3], double r, const float c[4]) {
    enum { ST = 18, SL = 36 };
    for (int i = 0; i < ST; ++i) {
        const double t0 = V3D_PI * i / ST, t1 = V3D_PI * (i + 1) / ST;
        for (int j = 0; j < SL; ++j) {
            const double f0 = 2 * V3D_PI * j / SL, f1 = 2 * V3D_PI * (j + 1) / SL;
            const double tt[4] = {t0, t0, t1, t1}, ff[4] = {f0, f1, f1, f0};
            double p[4][3], n[4][3];
            for (int k = 0; k < 4; ++k) {
                n[k][0] = sin(tt[k]) * cos(ff[k]);
                n[k][1] = sin(tt[k]) * sin(ff[k]);
                n[k][2] = cos(tt[k]);
                for (int a = 0; a < 3; ++a) {
                    p[k][a] = c0[a] + r * n[k][a];
                }
            }
            static const int idx[6] = {0, 2, 1, 0, 3, 2};
            for (int k = 0; k < 6; ++k) {
                vtx(b, p[idx[k]], n[idx[k]], c);
            }
        }
    }
}

/* Cylinder along axis a from base (centre) over length h. */
static void cylinder_tris(Buf *b, const double base[3], int a, double r, double h, int seg,
                          const float c[4]) {
    const int u = (a + 1) % 3, v = (a + 2) % 3;
    for (int j = 0; j < seg; ++j) {
        const double f0 = 2 * V3D_PI * j / seg, f1 = 2 * V3D_PI * (j + 1) / seg;
        double n0[3] = {0, 0, 0}, n1[3] = {0, 0, 0};
        n0[u] = cos(f0);
        n0[v] = sin(f0);
        n1[u] = cos(f1);
        n1[v] = sin(f1);
        double p[4][3];
        for (int k = 0; k < 4; ++k) {
            const double *nn = (k == 0 || k == 3) ? n0 : n1;
            for (int q = 0; q < 3; ++q) {
                p[k][q] = base[q] + r * nn[q];
            }
            p[k][a] += (k >= 2) ? h : 0.0;
        }
        vtx(b, p[0], n0, c);
        vtx(b, p[1], n1, c);
        vtx(b, p[2], n1, c);
        vtx(b, p[0], n0, c);
        vtx(b, p[2], n1, c);
        vtx(b, p[3], n0, c);
        for (int cap = 0; cap < 2; ++cap) {
            double ctr[3] = {base[0], base[1], base[2]};
            ctr[a] += cap ? h : 0.0;
            double q0[3], q1[3];
            for (int q = 0; q < 3; ++q) {
                q0[q] = base[q] + r * n0[q];
                q1[q] = base[q] + r * n1[q];
            }
            q0[a] = q1[a] = ctr[a];
            double nn[3] = {0, 0, 0};
            nn[a] = cap ? 1.0 : -1.0;
            vtx(b, ctr, nn, c);
            vtx(b, q0, nn, c);
            vtx(b, q1, nn, c);
        }
    }
}

static void marker_tris(Buf *b, const double p[3], double s, const float c[4]) {
    double v[6][3];
    for (int k = 0; k < 6; ++k) {
        v[k][0] = p[0];
        v[k][1] = p[1];
        v[k][2] = p[2];
        v[k][k / 2] += (k & 1) ? s : -s;
    }
    static const int f[8][3] = {{1, 3, 5}, {3, 0, 5}, {0, 2, 5}, {2, 1, 5},
                                {3, 1, 4}, {0, 3, 4}, {2, 0, 4}, {1, 2, 4}};
    for (int i = 0; i < 8; ++i) {
        tri(b, v[f[i][0]], v[f[i][1]], v[f[i][2]], c);
    }
}

static const unsigned k_palette[6] = HEM_OBJECT_COLORS;
#define COL_PEC    HEM_COL_3D_PEC
#define COL_SHEET  HEM_COL_3D_SHEET
#define COL_FFBOX  HEM_COL_3D_FFBOX
#define COL_AXIS_X HEM_COL_AXIS_X
#define COL_AXIS_Y HEM_COL_AXIS_Y
#define COL_AXIS_Z HEM_COL_AXIS_Z

static int shape_visible(const HemScene *s, const HemShape *sh) {
    const HemMaterial *m = &s->materials[sh->material];
    return sh->type == HEM_SHAPE_SHEET || m->pec || sh->material != HEM_MATERIAL_VACUUM;
}

static void shape_color(const HemScene *s, const HemShape *sh, int selected, float c[4]) {
    unsigned hex = COL_PEC;
    if (sh->type == HEM_SHAPE_SHEET && sh->sheet_resistance > 0.0) {
        hex = COL_SHEET;
    } else if (!s->materials[sh->material].pec) {
        hex = k_palette[(sh->material + 4) % 6];
    }
    hex_rgba(hex, sh->type == HEM_SHAPE_SHEET ? 0.85f : 1.0f, c);
    if (selected) {
        float a[4];
        hex_rgba(HEM_COL_ACCENT, 1.0f, a);
        for (int k = 0; k < 3; ++k) {
            c[k] = 0.45f * c[k] + 0.55f * a[k];
        }
    }
}

/* Bounding box of a shape (metres). */
static void shape_bounds(const HemShape *sh, double mn[3], double mx[3]) {
    switch (sh->type) {
    case HEM_SHAPE_SPHERE:
        for (int a = 0; a < 3; ++a) {
            mn[a] = sh->center[a] - sh->radius;
            mx[a] = sh->center[a] + sh->radius;
        }
        return;
    case HEM_SHAPE_CYLINDER:
        for (int a = 0; a < 3; ++a) {
            mn[a] = sh->center[a] - sh->radius;
            mx[a] = sh->center[a] + sh->radius;
        }
        mn[sh->axis] = sh->center[sh->axis];
        mx[sh->axis] = sh->center[sh->axis] + sh->height;
        return;
    case HEM_SHAPE_MESH: {
        double rmn[3], rmx[3];
        hem_mesh_raw_bounds(sh->mesh, rmn, rmx);
        for (int a = 0; a < 3; ++a) {
            mn[a] = rmn[a] * sh->scale + sh->translate[a];
            mx[a] = rmx[a] * sh->scale + sh->translate[a];
        }
        return;
    }
    case HEM_SHAPE_WIRE:
        for (int a = 0; a < 3; ++a) {
            mn[a] = fmin(sh->min[a], sh->max[a]) - (sh->min[a] == sh->max[a] ? sh->radius : 0);
            mx[a] = fmax(sh->min[a], sh->max[a]) + (sh->min[a] == sh->max[a] ? sh->radius : 0);
        }
        return;
    case HEM_SHAPE_BOX:
    case HEM_SHAPE_SHEET:
        for (int a = 0; a < 3; ++a) {
            mn[a] = fmin(sh->min[a], sh->max[a]);
            mx[a] = fmax(sh->min[a], sh->max[a]);
        }
        return;
    }
}

static int wire_axis(const HemShape *sh) {
    for (int a = 0; a < 3; ++a) {
        if (sh->min[a] != sh->max[a]) {
            return a;
        }
    }
    return 2;
}

static double min_cell(const HemScene *s) {
    return fmin(s->cell[0], fmin(s->cell[1], s->cell[2]));
}

static void shape_tris(Buf *b, const HemScene *s, const HemShape *sh, const float c[4]) {
    switch (sh->type) {
    case HEM_SHAPE_BOX:
        box_tris(b, sh->min, sh->max, c);
        break;
    case HEM_SHAPE_SPHERE:
        sphere_tris(b, sh->center, sh->radius, c);
        break;
    case HEM_SHAPE_CYLINDER:
        cylinder_tris(b, sh->center, sh->axis, sh->radius, sh->height, 40, c);
        break;
    case HEM_SHAPE_WIRE: {
        const int a = wire_axis(sh);
        double base[3] = {sh->min[0], sh->min[1], sh->min[2]};
        base[a] = fmin(sh->min[a], sh->max[a]);
        /* drawn at least a fifth of a cell thick so it stays visible */
        cylinder_tris(b, base, a, fmax(sh->radius, 0.2 * min_cell(s)),
                      fabs(sh->max[a] - sh->min[a]), 12, c);
        break;
    }
    case HEM_SHAPE_SHEET: {
        int na = 2;
        for (int a = 0; a < 3; ++a) {
            if (sh->min[a] == sh->max[a]) {
                na = a;
            }
        }
        const int u = (na + 1) % 3, v = (na + 2) % 3;
        double p[4][3];
        for (int k = 0; k < 4; ++k) {
            p[k][na] = sh->min[na];
            p[k][u] = (k == 1 || k == 2) ? sh->max[u] : sh->min[u];
            p[k][v] = (k >= 2) ? sh->max[v] : sh->min[v];
        }
        quad(b, p[0], p[1], p[2], p[3], c);
        break;
    }
    case HEM_SHAPE_MESH: {
        unsigned nt = 0;
        const float *raw = hem_mesh_raw_triangles(sh->mesh, &nt);
        if (!raw || buf_reserve(b, 3 * nt) != 0) {
            break;
        }
        for (unsigned t = 0; t < nt; ++t) {
            double p[3][3];
            for (int k = 0; k < 3; ++k) {
                for (int a = 0; a < 3; ++a) {
                    p[k][a] = raw[(size_t)t * 9 + k * 3 + a] * sh->scale + sh->translate[a];
                }
            }
            tri(b, p[0], p[1], p[2], c);
        }
        break;
    }
    }
}

static uint64_t fnv(uint64_t h, const void *data, size_t n) {
    const unsigned char *p = (const unsigned char *)data;
    for (size_t i = 0; i < n; ++i) {
        h = (h ^ p[i]) * 1099511628211ull;
    }
    return h;
}

static uint64_t scene_hash(const HemScene *s, const HemFdtdSetup *g, int sel_kind, int sel_index,
                           int xray) {
    uint64_t h = 1469598103934665603ull;
    h = fnv(h, s->domain_min, sizeof s->domain_min);
    h = fnv(h, s->domain_max, sizeof s->domain_max);
    h = fnv(h, s->cell, sizeof s->cell);
    h = fnv(h, &s->n_materials, sizeof s->n_materials);
    for (int i = 0; i < s->n_materials; ++i) {
        h = fnv(h, &s->materials[i].pec, sizeof(int));
    }
    if (s->n_shapes) {
        h = fnv(h, s->shapes, (size_t)s->n_shapes * sizeof *s->shapes);
    }
    if (s->n_sources) {
        h = fnv(h, s->sources, (size_t)s->n_sources * sizeof *s->sources);
    }
    if (s->n_probes) {
        h = fnv(h, s->probes, (size_t)s->n_probes * sizeof *s->probes);
    }
    if (s->n_ports) {
        h = fnv(h, s->ports, (size_t)s->n_ports * sizeof *s->ports);
    }
    h = fnv(h, &s->plane_wave, sizeof s->plane_wave);
    h = fnv(h, &s->far_field, sizeof s->far_field);
    h = fnv(h, &s->n_shapes, sizeof s->n_shapes);
    h = fnv(h, &s->n_sources, sizeof s->n_sources);
    h = fnv(h, &s->n_probes, sizeof s->n_probes);
    h = fnv(h, &s->n_ports, sizeof s->n_ports);
    if (g) {
        h = fnv(h, g->origin, sizeof g->origin);
        h = fnv(h, &g->nx, 3 * sizeof g->nx);
    }
    h = fnv(h, &sel_kind, sizeof sel_kind);
    h = fnv(h, &sel_index, sizeof sel_index);
    h = fnv(h, &xray, sizeof xray);
    return h;
}

static double scene_extent(const HemScene *s) {
    double e = 0.0;
    for (int a = 0; a < 3; ++a) {
        e = fmax(e, s->domain_max[a] - s->domain_min[a]);
    }
    return e > 0.0 ? e : 1.0;
}

/* Object `i` is hidden in this view. */
static int object_hidden(const HemView3D *v, int i) {
    return v->hidden && i < v->n_hidden && v->hidden[i];
}

static void build_geometry(HemView3D *v, const HemScene *s, const HemFdtdSetup *g, int sel_kind,
                           int sel_index) {
    Buf t = {v->verts, 0, v->cap};
    Buf l = {NULL, 0, 0};
    const double ext = scene_extent(s);
    const double ms = 0.012 * ext;
    float c[4];
    for (int i = 0; i < s->n_shapes; ++i) {
        const HemShape *sh = &s->shapes[i];
        const int sel = sel_kind == 2 && sel_index == i;
        double mn[3], mx[3];
        shape_bounds(sh, mn, mx);
        if (object_hidden(v, i)) {
            /* hidden: nothing, or the selection's outline */
        } else if (shape_visible(s, sh)) {
            shape_color(s, sh, sel, c);
            shape_tris(&t, s, sh, c);
        } else { /* vacuum carves a hole: outline only */
            hex_rgba(HEM_COL_TEXT_DIM, 0.8f, c);
            box_lines(&l, mn, mx, c);
        }
        if (sel) {
            hex_rgba(HEM_COL_ACCENT, 1.0f, c);
            box_lines(&l, mn, mx, c);
        }
    }
    for (int i = 0; i < s->n_sources; ++i) {
        hex_rgba(HEM_COL_WARN, 1.0f, c);
        if (sel_kind == 3 && sel_index == i) {
            hex_rgba(HEM_COL_ACCENT, 1.0f, c);
        }
        marker_tris(&t, s->sources[i].position, ms, c);
    }
    for (int i = 0; i < s->n_probes; ++i) {
        hex_rgba(HEM_COL_PROBE_3D, 1.0f, c);
        if (sel_kind == 4 && sel_index == i) {
            hex_rgba(HEM_COL_ACCENT, 1.0f, c);
        }
        marker_tris(&t, s->probes[i].position, 0.8 * ms, c);
    }
    for (int i = 0; i < s->n_ports; ++i) {
        const HemPort *p = &s->ports[i];
        double mn[3], mx[3];
        for (int a = 0; a < 3; ++a) {
            mn[a] = fmin(p->min[a], p->max[a]) - (p->min[a] == p->max[a] ? 0.3 * ms : 0.0);
            mx[a] = fmax(p->min[a], p->max[a]) + (p->min[a] == p->max[a] ? 0.3 * ms : 0.0);
        }
        hex_rgba(HEM_COL_WARN, 1.0f, c);
        box_tris(&t, mn, mx, c);
    }
    v->ntri_verts = t.n;

    /* lines: domain, PML, TF/SF box, far-field box, axes */
    hex_rgba(HEM_COL_TEXT, 0.55f, c);
    box_lines(&l, s->domain_min, s->domain_max, c);
    if (g && (g->np[0] || g->np[1] || g->np[2])) {
        const double d[3] = {g->dx, g->dy, g->dz};
        const uint32_t n[3] = {g->nx, g->ny, g->nz};
        double mn[3], mx[3];
        for (int a = 0; a < 3; ++a) {
            mn[a] = g->origin[a];
            mx[a] = g->origin[a] + (double)(n[a] - 1) * d[a];
        }
        hex_rgba(HEM_COL_TEXT_DIM, 0.45f, c);
        box_lines(&l, mn, mx, c);
    }
    if (s->plane_wave.enabled) {
        double mn[3], mx[3];
        for (int a = 0; a < 3; ++a) {
            const double inset = 4.0 * s->cell[a];
            mn[a] = s->plane_wave.has_box ? s->plane_wave.box_min[a] : s->domain_min[a] + inset;
            mx[a] = s->plane_wave.has_box ? s->plane_wave.box_max[a] : s->domain_max[a] - inset;
            mn[a] = fmax(mn[a], s->domain_min[a]);
            mx[a] = fmin(mx[a], s->domain_max[a]);
        }
        hex_rgba(HEM_COL_WARN, 0.75f, c);
        box_lines(&l, mn, mx, c);
    }
    if (s->far_field.enabled) {
        hex_rgba(COL_FFBOX, 0.7f, c);
        box_lines(&l, s->far_field.box_min, s->far_field.box_max, c);
    }
    {
        const unsigned ac[3] = {COL_AXIS_X, COL_AXIS_Y, COL_AXIS_Z};
        for (int a = 0; a < 3; ++a) {
            double p1[3] = {s->domain_min[0], s->domain_min[1], s->domain_min[2]};
            p1[a] += 0.18 * ext;
            hex_rgba(ac[a], 1.0f, c);
            line(&l, s->domain_min, p1, c);
        }
    }
    v->nline_verts = l.n;
    if (buf_reserve(&t, l.n) == 0 && l.n) {
        memcpy(&t.v[(size_t)t.n * V3D_STRIDE], l.v, (size_t)l.n * V3D_STRIDE * sizeof(float));
        t.n += l.n;
    } else if (l.n) {
        v->nline_verts = 0;
    }
    free(l.v);
    v->verts = t.v;
    v->cap = t.cap;
    v->nverts = t.n;
}

/* ------------------------------------------------------------------ pipelines */

static WGPURenderPipeline make_pipe(HemView3D *v, WGPUShaderModule mod, const char *vs,
                                    const char *fs, WGPUPrimitiveTopology topo, int with_vertices,
                                    int depth_write, WGPUCompareFunction cmp, int offscreen) {
    WGPUVertexAttribute attrs[3];
    memset(attrs, 0, sizeof attrs);
    attrs[0].format = WGPUVertexFormat_Float32x3;
    attrs[0].offset = 0;
    attrs[0].shaderLocation = 0;
    attrs[1].format = WGPUVertexFormat_Float32x3;
    attrs[1].offset = 12;
    attrs[1].shaderLocation = 1;
    attrs[2].format = WGPUVertexFormat_Float32x4;
    attrs[2].offset = 24;
    attrs[2].shaderLocation = 2;
    WGPUVertexBufferLayout vbl = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
    vbl.arrayStride = V3D_STRIDE * sizeof(float);
    vbl.stepMode = WGPUVertexStepMode_Vertex;
    vbl.attributeCount = 3;
    vbl.attributes = attrs;

    WGPUBlendState blend = WGPU_BLEND_STATE_INIT;
    blend.color.operation = WGPUBlendOperation_Add;
    blend.color.srcFactor = WGPUBlendFactor_One;
    blend.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    blend.alpha.operation = WGPUBlendOperation_Add;
    blend.alpha.srcFactor = WGPUBlendFactor_One;
    blend.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
    target.format = offscreen ? V3D_COLOR : v->target_format;
    target.blend = &blend;
    target.writeMask = WGPUColorWriteMask_All;
    WGPUFragmentState fst = WGPU_FRAGMENT_STATE_INIT;
    fst.module = mod;
    fst.entryPoint = hem_sv(fs);
    fst.targetCount = 1;
    fst.targets = &target;

    WGPUDepthStencilState ds = WGPU_DEPTH_STENCIL_STATE_INIT;
    ds.format = V3D_DEPTH;
    ds.depthWriteEnabled = depth_write ? WGPUOptionalBool_True : WGPUOptionalBool_False;
    ds.depthCompare = cmp;

    WGPURenderPipelineDescriptor rpd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    rpd.label = hem_sv(fs);
    rpd.vertex.module = mod;
    rpd.vertex.entryPoint = hem_sv(vs);
    if (with_vertices) {
        rpd.vertex.bufferCount = 1;
        rpd.vertex.buffers = &vbl;
    }
    rpd.primitive.topology = topo;
    rpd.primitive.cullMode = WGPUCullMode_None;
    rpd.multisample.count = offscreen ? V3D_MSAA : 1u;
    rpd.multisample.mask = 0xFFFFFFFFu;
    rpd.fragment = &fst;
    if (offscreen) {
        rpd.depthStencil = &ds;
    }
    return wgpuDeviceCreateRenderPipeline(v->gpu->device, &rpd);
}

int hem_view3d_init(HemView3D *v, HemGpu *gpu, WGPUTextureFormat target_format) {
    memset(v, 0, sizeof *v);
    v->gpu = gpu;
    v->target_format = target_format;
    v->fov = 35.0 * V3D_PI / 180.0;
    v->show_slice = 1;
    v->yaw = -0.9;
    v->pitch = 0.45;
    v->dist = 1.0;
    v->extent = 1.0;
    v->anim_last = -1.0;
    v->grid = 1;
    v->grid_min_px = HEM_UI_GRID3D_MIN_PX; /* the app scales it with the interface */
    WGPUShaderModule mod = hem_gpu_shader_module(gpu, "view3d", hem_embed_view3d_wgsl);
    if (!mod) {
        return -1;
    }
    v->mesh_solid = make_pipe(v, mod, "vs_mesh", "fs_mesh", WGPUPrimitiveTopology_TriangleList, 1,
                              1, WGPUCompareFunction_Less, 1);
    v->mesh_xray = make_pipe(v, mod, "vs_mesh", "fs_mesh", WGPUPrimitiveTopology_TriangleList, 1, 0,
                             WGPUCompareFunction_Always, 1);
    v->lines = make_pipe(v, mod, "vs_mesh", "fs_line", WGPUPrimitiveTopology_LineList, 1, 0,
                         WGPUCompareFunction_LessEqual, 1);
    v->plane = make_pipe(v, mod, "vs_plane", "fs_plane", WGPUPrimitiveTopology_TriangleList, 0, 0,
                         WGPUCompareFunction_Less, 1);
    v->blit = make_pipe(v, mod, "vs_blit", "fs_blit", WGPUPrimitiveTopology_TriangleList, 0, 0,
                        WGPUCompareFunction_Always, 0);
    v->mark_pipe = make_pipe(v, mod, "vs_mark", "fs_mark", WGPUPrimitiveTopology_TriangleList, 1, 0,
                             WGPUCompareFunction_Always, 0);
    wgpuShaderModuleRelease(mod);
    if (!v->mesh_solid || !v->mesh_xray || !v->lines || !v->plane || !v->blit || !v->mark_pipe) {
        HEM_FAIL("view3d: pipeline creation failed");
        return -1;
    }
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv("view3d-uniforms");
    bd.size = sizeof(Uniforms);
    bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    v->ubo = wgpuDeviceCreateBuffer(gpu->device, &bd);
    bd.label = hem_sv("view3d-blit");
    bd.size = 16;
    v->blit_ubo = wgpuDeviceCreateBuffer(gpu->device, &bd);
    /* the field slice in 3D is interpolated between cells, like the smooth 2D display */
    WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sd.magFilter = WGPUFilterMode_Linear;
    sd.minFilter = WGPUFilterMode_Linear;
    v->sampler = wgpuDeviceCreateSampler(gpu->device, &sd);
    return v->ubo && v->blit_ubo && v->sampler ? 0 : -1;
}

static void release_targets(HemView3D *v) {
    WGPUTextureView *views[3] = {&v->msaa_view, &v->resolve_view, &v->depth_view};
    WGPUTexture *texs[3] = {&v->msaa, &v->resolve, &v->depth};
    for (int i = 0; i < 3; ++i) {
        if (*views[i]) {
            wgpuTextureViewRelease(*views[i]);
            *views[i] = NULL;
        }
        if (*texs[i]) {
            wgpuTextureRelease(*texs[i]);
            *texs[i] = NULL;
        }
    }
    if (v->bind_blit) {
        wgpuBindGroupRelease(v->bind_blit);
        v->bind_blit = NULL;
    }
    v->tw = v->th = 0;
}

void hem_view3d_destroy(HemView3D *v) {
    if (!v->gpu) {
        return;
    }
    release_targets(v);
    WGPUBindGroup *bgs[4] = {&v->bind_mesh[0], &v->bind_mesh[1], &v->bind_mesh[2], &v->bind_plane};
    for (int i = 0; i < 4; ++i) {
        if (*bgs[i]) {
            wgpuBindGroupRelease(*bgs[i]);
        }
    }
    WGPURenderPipeline ps[6] = {v->mesh_solid, v->mesh_xray, v->lines,
                                v->plane,      v->blit,      v->mark_pipe};
    for (int i = 0; i < 6; ++i) {
        if (ps[i]) {
            wgpuRenderPipelineRelease(ps[i]);
        }
    }
    WGPUBuffer bs[6] = {v->ubo, v->blit_ubo, v->vbuf, v->pbuf, v->gbuf, v->mbuf};
    for (int i = 0; i < 6; ++i) {
        if (bs[i]) {
            wgpuBufferRelease(bs[i]);
        }
    }
    if (v->sampler) {
        wgpuSamplerRelease(v->sampler);
    }
    free(v->verts);
    free(v->pverts);
    free(v->gverts);
    free(v->mverts);
    memset(v, 0, sizeof *v);
}

void hem_view3d_set_particles(HemView3D *v, const float *pos, const unsigned *rgb, long n,
                              double size) {
    v->np_verts = 0;
    v->p_dirty = 1;
    if (!pos || !rgb || n <= 0) {
        return;
    }
    const uint64_t need = (uint64_t)n * 6u; /* three short segments per particle */
    if (need > v->p_cap) {
        float *g = (float *)realloc(v->pverts, (size_t)need * V3D_STRIDE * sizeof(float));
        if (!g) {
            return;
        }
        v->pverts = g;
        v->p_cap = (uint32_t)need;
    }
    const float h = (float)(0.5 * size);
    float *o = v->pverts;
    for (long i = 0; i < n; ++i) {
        float c[4];
        hex_rgba(rgb[i], 1.0f, c);
        for (int a = 0; a < 3; ++a) {
            for (int e = -1; e <= 1; e += 2) {
                o[0] = pos[3 * i];
                o[1] = pos[3 * i + 1];
                o[2] = pos[3 * i + 2];
                o[a] += (float)e * h;
                o[3] = o[4] = o[5] = 0.0f;
                memcpy(&o[6], c, sizeof c);
                o += V3D_STRIDE;
            }
        }
    }
    v->np_verts = (uint32_t)need;
}

static WGPUTexture make_tex(HemView3D *v, WGPUTextureFormat fmt, uint32_t samples,
                            WGPUTextureUsage usage, WGPUTextureView *view) {
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.label = hem_sv("view3d-target");
    td.size.width = v->tw;
    td.size.height = v->th;
    td.size.depthOrArrayLayers = 1;
    td.format = fmt;
    td.sampleCount = samples;
    td.mipLevelCount = 1;
    td.dimension = WGPUTextureDimension_2D;
    td.usage = usage;
    WGPUTexture t = wgpuDeviceCreateTexture(v->gpu->device, &td);
    *view = t ? wgpuTextureCreateView(t, NULL) : NULL;
    return t;
}

static WGPUBindGroup make_bind(HemView3D *v, WGPURenderPipeline pipe, const WGPUBindGroupEntry *e,
                               size_t n) {
    WGPUBindGroupLayout layout = wgpuRenderPipelineGetBindGroupLayout(pipe, 0);
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    d.layout = layout;
    d.entryCount = n;
    d.entries = e;
    WGPUBindGroup bg = wgpuDeviceCreateBindGroup(v->gpu->device, &d);
    wgpuBindGroupLayoutRelease(layout);
    return bg;
}

static int ensure_targets(HemView3D *v, uint32_t w, uint32_t h) {
    if (v->msaa && v->tw == w && v->th == h) {
        return 0;
    }
    release_targets(v);
    /* the volume's draw bind group points at the old depth view: rebuild it, rather than rely
     * on the new view having a different address */
    hem_volume_forget_targets(v->volume);
    v->tw = w;
    v->th = h;
    v->msaa = make_tex(v, V3D_COLOR, V3D_MSAA, WGPUTextureUsage_RenderAttachment, &v->msaa_view);
    v->resolve = make_tex(v, V3D_COLOR, 1,
                          WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
                          &v->resolve_view);
    /* the volume pass reads the geometry's depth to stop its rays */
    v->depth = make_tex(v, V3D_DEPTH, V3D_MSAA,
                        WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
                        &v->depth_view);
    if (!v->msaa_view || !v->resolve_view || !v->depth_view) {
        release_targets(v);
        return -1;
    }
    WGPUBindGroupEntry e[3];
    for (int i = 0; i < 3; ++i) {
        WGPUBindGroupEntry z = WGPU_BIND_GROUP_ENTRY_INIT;
        e[i] = z;
    }
    e[0].binding = 2;
    e[0].sampler = v->sampler;
    e[1].binding = 3;
    e[1].buffer = v->blit_ubo;
    e[1].size = 16;
    e[2].binding = 4;
    e[2].textureView = v->resolve_view;
    v->bind_blit = make_bind(v, v->blit, e, 3);
    return v->bind_blit ? 0 : -1;
}

/* ------------------------------------------------------------------ camera */

void hem_view3d_reset_camera(HemView3D *v, const HemScene *scene) {
    v->extent = scene_extent(scene);
    double r = 0.0;
    for (int a = 0; a < 3; ++a) {
        v->target[a] = 0.5 * (scene->domain_min[a] + scene->domain_max[a]);
        const double h = 0.5 * (scene->domain_max[a] - scene->domain_min[a]);
        r += h * h;
    }
    r = sqrt(r);
    v->dist = 0.92 * r / sin(0.5 * v->fov);
    v->yaw = -0.9;
    v->pitch = 0.45;
    v->anim = 0;
    v->framed = 1;
    memcpy(v->framed_box, scene->domain_min, sizeof scene->domain_min);
    memcpy(v->framed_box + 3, scene->domain_max, sizeof scene->domain_max);
}

void hem_view3d_camera(const HemView3D *v, HemCam3d *c) {
    memset(c, 0, sizeof *c);
    memcpy(c->target, v->target, sizeof c->target);
    c->yaw = v->yaw;
    c->pitch = v->pitch;
    c->dist = v->dist;
    c->fov = v->fov;
    c->extent = v->extent;
    c->ortho = v->ortho;
    c->vp[0] = v->vx;
    c->vp[1] = v->vy;
    c->vp[2] = v->vw;
    c->vp[3] = v->vh;
    c->safe[0] = v->sx;
    c->safe[1] = v->sy;
    c->safe[2] = v->sw;
    c->safe[3] = v->sh;
    hem_cam3d_basis(c);
}

/* Ease from the camera now to target t, angles (yaw, pitch) and dist; at once when the
 * system asks for less motion. */
static void move_to(HemView3D *v, const double t[3], double yaw, double pitch, double dist) {
    const double to[6] = {t[0], t[1], t[2], hem_cam3d_near_angle(v->yaw, yaw), pitch, dist};
    if (v->instant) {
        memcpy(v->target, to, 3 * sizeof(double));
        v->yaw = to[3];
        v->pitch = to[4];
        v->dist = to[5];
        v->anim = 0;
        return;
    }
    const double from[6] = {v->target[0], v->target[1], v->target[2], v->yaw, v->pitch, v->dist};
    memcpy(v->anim_from, from, sizeof from);
    memcpy(v->anim_to, to, sizeof to);
    v->anim_t = 0.0;
    v->anim = 1;
}

int hem_view3d_tick(HemView3D *v, double now) {
    const double dt = v->anim_last >= 0.0 && now > v->anim_last ? now - v->anim_last : 0.0;
    v->anim_last = now;
    if (!v->anim) {
        return 0;
    }
    v->anim_t += fmin(dt, 0.1) / V3D_MOVE_S; /* a stalled frame does not skip the move */
    if (v->instant || v->anim_t >= 1.0) {
        v->anim_t = 1.0;
    }
    const double e = hem_cam3d_ease(v->anim_t);
    double x[6];
    for (int k = 0; k < 6; ++k) {
        x[k] = v->anim_from[k] + (v->anim_to[k] - v->anim_from[k]) * e;
    }
    memcpy(v->target, x, 3 * sizeof(double));
    v->yaw = x[3];
    v->pitch = x[4];
    v->dist = x[5];
    if (v->anim_t >= 1.0) {
        v->anim = 0;
    }
    return 1;
}

void hem_view3d_look_along(HemView3D *v, int axis, int sign) {
    double yaw, pitch;
    hem_cam3d_look_angles(axis, sign, &yaw, &pitch);
    move_to(v, v->target, yaw, pitch, v->dist);
}

int hem_view3d_view(const HemView3D *v) {
    return hem_cam3d_aligned(v->anim ? v->anim_to[3] : v->yaw, v->anim ? v->anim_to[4] : v->pitch,
                             V3D_ALIGN_TOL);
}

int hem_view3d_look_from(HemView3D *v, int view) {
    if (view < 0 || view > 5) {
        return -1;
    }
    if (hem_view3d_view(v) == view) {
        view ^= 1; /* already there: the opposite side */
    }
    hem_view3d_look_along(v, view / 2, (view & 1) ? -1 : 1);
    return view;
}

void hem_view3d_frame_box(HemView3D *v, const double mn[3], const double mx[3]) {
    double t[3], r = 0.0;
    for (int a = 0; a < 3; ++a) {
        t[a] = 0.5 * (mn[a] + mx[a]);
        const double h = 0.5 * fabs(mx[a] - mn[a]);
        r += h * h;
    }
    r = sqrt(r);
    if (!(r > 0.0)) {
        r = 0.02 * v->extent;
    }
    const double dist = fmax(0.02 * v->extent, 0.92 * r / sin(0.5 * v->fov));
    move_to(v, t, v->anim ? v->anim_to[3] : v->yaw, v->anim ? v->anim_to[4] : v->pitch, dist);
}

void hem_view3d_frame_all(HemView3D *v, const HemScene *scene) {
    v->extent = scene_extent(scene);
    hem_view3d_frame_box(v, scene->domain_min, scene->domain_max);
}

int hem_view3d_frame_selected(HemView3D *v, const HemScene *scene, int sel_kind, int sel_index) {
    double mn[3], mx[3];
    const double ms = 0.06 * scene_extent(scene); /* a point: a small box about it */
    const double *p = NULL;
    if (sel_kind == 2 && sel_index >= 0 && sel_index < scene->n_shapes) {
        shape_bounds(&scene->shapes[sel_index], mn, mx);
    } else if (sel_kind == 3 && sel_index >= 0 && sel_index < scene->n_sources) {
        p = scene->sources[sel_index].position;
    } else if (sel_kind == 4 && sel_index >= 0 && sel_index < scene->n_probes) {
        p = scene->probes[sel_index].position;
    } else {
        return 0;
    }
    if (p) {
        for (int a = 0; a < 3; ++a) {
            mn[a] = p[a] - ms;
            mx[a] = p[a] + ms;
        }
    }
    hem_view3d_frame_box(v, mn, mx);
    return 1;
}

void hem_view3d_orbit(HemView3D *v, double dx, double dy) {
    v->anim = 0;
    v->yaw -= dx * 0.008;
    v->pitch += dy * 0.008;
    /* straight down or up at most: the camera never turns over */
    v->pitch = fmax(-0.5 * V3D_PI, fmin(0.5 * V3D_PI, v->pitch));
}

void hem_view3d_set_safe(HemView3D *v, float x, float y, float w, float h) {
    v->sx = x;
    v->sy = y;
    v->sw = w;
    v->sh = h;
}

void hem_view3d_pan(HemView3D *v, double dx, double dy) {
    HemCam3d c;
    hem_view3d_camera(v, &c);
    const double s = hem_cam3d_px_size(&c); /* the same in either projection */
    v->anim = 0;
    for (int a = 0; a < 3; ++a) {
        v->target[a] += (-c.right[a] * dx + c.up[a] * dy) * s;
    }
}

void hem_view3d_zoom(HemView3D *v, double steps) {
    v->anim = 0;
    v->dist *= pow(1.15, -steps);
    v->dist = fmax(0.02 * v->extent, fmin(60.0 * v->extent, v->dist));
}

static void camera_basis(HemView3D *v) {
    HemCam3d c;
    hem_view3d_camera(v, &c);
    memcpy(v->eye, c.eye, sizeof v->eye);
    memcpy(v->fwd, c.fwd, sizeof v->fwd);
    memcpy(v->right, c.right, sizeof v->right);
    memcpy(v->up, c.up, sizeof v->up);
}

/* column-major view-projection (WebGPU depth 0..1), framed on the safe area (cam3d.h) */
static void view_proj(const HemView3D *v, float out[16]) {
    HemCam3d c;
    hem_view3d_camera(v, &c);
    hem_cam3d_view_proj(&c, out);
}

/* ------------------------------------------------------------------ ground grid */

/* The ground grid: lines on the XY plane at the domain's floor (z = domain_min z, so it lies
 * under the scene and never cuts through it), V3D_GRID_HALF spacings each way about the point
 * under the target, snapped to the spacing so it does not swim as the camera pans. The
 * spacing is the 1-2-5 step that keeps the lines grid_min_px apart at the target; every tenth
 * line is brighter, and the lines fade out towards the edge (each is cut into segments whose
 * vertex alphas fall with the distance from the centre). The X axis (y = 0) is drawn red and
 * the Y axis (x = 0) green where they cross the grid. Rebuilt only when the spacing, the
 * centre or the floor change. */
#define V3D_GRID_HALF 40 /* lines each side of the centre */
#define V3D_GRID_SEGS 16 /* segments per line, for the fade */

static void grid_line(Buf *b, double x0, double y0, double x1, double y1, double z, double cx,
                      double cy, double reach, unsigned hex, float a0) {
    for (int k = 0; k < V3D_GRID_SEGS; ++k) {
        double p[2][3];
        float c[2][4];
        for (int e = 0; e < 2; ++e) {
            const double t = (double)(k + e) / V3D_GRID_SEGS;
            p[e][0] = x0 + (x1 - x0) * t;
            p[e][1] = y0 + (y1 - y0) * t;
            p[e][2] = z;
            const double r = hypot(p[e][0] - cx, p[e][1] - cy) / reach;
            const double f = r >= 1.0 ? 0.0 : (1.0 - r) * (1.0 - r);
            hex_rgba(hex, (float)(a0 * f), c[e]);
        }
        static const double n[3] = {0.0, 0.0, 1.0};
        vtx(b, p[0], n, c[0]);
        vtx(b, p[1], n, c[1]);
    }
}

static void build_grid(HemView3D *v, const HemScene *s) {
    if (!v->grid || !s) {
        v->ngverts = 0;
        v->grid_spacing = 0.0;
        return;
    }
    HemCam3d cam;
    hem_view3d_camera(v, &cam);
    const double sp = hem_grid_spacing(hem_cam3d_px_size(&cam), v->grid_min_px);
    const double z = s->domain_min[2];
    const double cx = floor(v->target[0] / sp + 0.5) * sp, cy = floor(v->target[1] / sp + 0.5) * sp;
    v->grid_spacing = sp;
    const double key[4] = {sp, cx, cy, z};
    /* values, not bytes, are compared (EXP42-C, FLP37-C) */
    int same = v->ngverts > 0;
    for (int k = 0; k < 4 && same; ++k) {
        same = key[k] == v->gkey[k];
    }
    if (same) {
        return;
    }
    memcpy(v->gkey, key, sizeof key);
    Buf b = {v->gverts, 0, v->gcap};
    const double reach = V3D_GRID_HALF * sp;
    const long i0 = lround(cx / sp), j0 = lround(cy / sp);
    for (int k = -V3D_GRID_HALF; k <= V3D_GRID_HALF; ++k) {
        const double x = cx + k * sp, y = cy + k * sp;
        /* lines of constant x (along y), then of constant y (along x); the axes after */
        if (i0 + k != 0) {
            grid_line(&b, x, cy - reach, x, cy + reach, z, cx, cy, reach, HEM_COL_GRID3D,
                      (i0 + k) % 10 == 0 ? HEM_A3D_GRID_MAJOR : HEM_A3D_GRID_MINOR);
        }
        if (j0 + k != 0) {
            grid_line(&b, cx - reach, y, cx + reach, y, z, cx, cy, reach, HEM_COL_GRID3D,
                      (j0 + k) % 10 == 0 ? HEM_A3D_GRID_MAJOR : HEM_A3D_GRID_MINOR);
        }
    }
    if (fabs(cy) <= reach) { /* the X axis: y = 0 */
        grid_line(&b, cx - reach, 0.0, cx + reach, 0.0, z, cx, cy, reach, COL_AXIS_X,
                  HEM_A3D_GRID_AXIS);
    }
    if (fabs(cx) <= reach) { /* the Y axis: x = 0 */
        grid_line(&b, 0.0, cy - reach, 0.0, cy + reach, z, cx, cy, reach, COL_AXIS_Y,
                  HEM_A3D_GRID_AXIS);
    }
    v->gverts = b.v;
    v->gcap = b.cap;
    v->ngverts = b.n;
    const uint64_t bytes = (uint64_t)(b.n ? b.n : 1) * V3D_STRIDE * sizeof(float);
    if (!v->gbuf || v->gbuf_size < bytes) {
        if (v->gbuf) {
            wgpuBufferRelease(v->gbuf);
        }
        WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
        bd.label = hem_sv("view3d-grid");
        bd.size = (bytes + 255u) & ~(uint64_t)255u;
        bd.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst;
        v->gbuf = wgpuDeviceCreateBuffer(v->gpu->device, &bd);
        v->gbuf_size = v->gbuf ? bd.size : 0;
    }
    if (!v->gbuf) {
        v->ngverts = 0;
        return;
    }
    if (b.n) {
        wgpuQueueWriteBuffer(v->gpu->queue, v->gbuf, 0, b.v,
                             (size_t)b.n * V3D_STRIDE * sizeof(float));
    }
}

/* Inverse of a column-major 4x4 matrix (cofactors); 0 when singular. */
static int mat4_inverse(const float in[16], float out[16]) {
    double m[16], inv[16];
    for (int i = 0; i < 16; ++i) {
        m[i] = (double)in[i];
    }
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] +
             m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] -
             m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] +
             m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] -
              m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] -
             m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] +
             m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] -
             m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] +
              m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] +
             m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] -
             m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] +
              m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] -
              m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] -
             m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] +
             m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] -
              m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] +
              m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    const double det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (fabs(det) < 1e-300) {
        return 0;
    }
    for (int i = 0; i < 16; ++i) {
        out[i] = (float)(inv[i] / det);
    }
    return 1;
}

static void upload_marks(HemView3D *v, int fb_w, int fb_h);

/* ------------------------------------------------------------------ per frame */

void hem_view3d_prepare(HemView3D *v, const HemScene *scene, const HemFdtdSetup *setup,
                        const HemSlice *slice, const HemSliceSettings *st, int sel_kind,
                        int sel_index, float x, float y, float w, float h, int fb_w, int fb_h) {
    v->ready = 0;
    v->vx = x;
    v->vy = y;
    v->vw = w;
    v->vh = h;
    if (w < 2.0f || h < 2.0f || !scene) {
        return;
    }
    /* values, not bytes, are compared (EXP42-C, FLP37-C) */
    int same_box = v->framed;
    for (int a = 0; a < 3; ++a) {
        same_box = same_box && v->framed_box[a] == scene->domain_min[a] &&
                   v->framed_box[3 + a] == scene->domain_max[a];
    }
    if (!same_box) {
        hem_view3d_reset_camera(v, scene);
    }
    if (ensure_targets(v, (uint32_t)w, (uint32_t)h) != 0) {
        return;
    }
    uint64_t hsh = scene_hash(scene, setup, sel_kind, sel_index, v->xray);
    if (v->hidden && v->n_hidden > 0) {
        hsh = fnv(hsh, v->hidden, (size_t)v->n_hidden);
    }
    if (hsh != v->hash || !v->vbuf) {
        build_geometry(v, scene, setup, sel_kind, sel_index);
        const uint64_t bytes = (uint64_t)(v->nverts ? v->nverts : 1) * V3D_STRIDE * sizeof(float);
        if (!v->vbuf || v->vbuf_size < bytes) {
            if (v->vbuf) {
                wgpuBufferRelease(v->vbuf);
            }
            WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
            bd.label = hem_sv("view3d-vertices");
            bd.size = (bytes + 255u) & ~(uint64_t)255u;
            bd.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst;
            v->vbuf = wgpuDeviceCreateBuffer(v->gpu->device, &bd);
            v->vbuf_size = v->vbuf ? bd.size : 0;
        }
        if (!v->vbuf) {
            return;
        }
        if (v->nverts) {
            wgpuQueueWriteBuffer(v->gpu->queue, v->vbuf, 0, v->verts,
                                 (size_t)v->nverts * V3D_STRIDE * sizeof(float));
        }
        v->hash = hsh;
    }
    if (v->p_dirty && v->np_verts) {
        const uint64_t bytes = (uint64_t)v->np_verts * V3D_STRIDE * sizeof(float);
        if (!v->pbuf || v->pbuf_size < bytes) {
            if (v->pbuf) {
                wgpuBufferRelease(v->pbuf);
            }
            WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
            bd.label = hem_sv("view3d-particles");
            bd.size = (bytes + 255u) & ~(uint64_t)255u;
            bd.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst;
            v->pbuf = wgpuDeviceCreateBuffer(v->gpu->device, &bd);
            v->pbuf_size = v->pbuf ? bd.size : 0;
        }
        if (v->pbuf) {
            wgpuQueueWriteBuffer(v->gpu->queue, v->pbuf, 0, v->pverts, (size_t)bytes);
        } else {
            v->np_verts = 0;
        }
    }
    v->p_dirty = 0;
    if (!v->bind_mesh[0]) {
        /* bind groups from auto layouts only fit the pipeline they came from */
        const WGPURenderPipeline pipes[3] = {v->mesh_solid, v->mesh_xray, v->lines};
        WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
        e.binding = 0;
        e.buffer = v->ubo;
        e.size = sizeof(Uniforms);
        for (int i = 0; i < 3; ++i) {
            v->bind_mesh[i] = make_bind(v, pipes[i], &e, 1);
        }
    }

    camera_basis(v);
    Uniforms U;
    memset(&U, 0, sizeof U);
    view_proj(v, U.mvp);
    if (!mat4_inverse(U.mvp, v->inv_vp)) {
        memset(v->inv_vp, 0, sizeof v->inv_vp);
    }
    /* the shading's view direction: towards the eye in perspective; in orthographic the same
     * everywhere, -fwd, flagged by w = 1 (shaders/view3d.wgsl) */
    for (int a = 0; a < 3; ++a) {
        U.eye[a] = (float)(v->ortho ? -v->fwd[a] : v->eye[a]);
    }
    U.eye[3] = v->ortho ? 1.0f : 0.0f;
    build_grid(v, scene);
    U.params[0] = v->xray ? 0.30f : 1.0f;
    U.params[1] = 0.0f;
    if (v->show_slice && setup && slice && slice->valid && slice->view && st) {
        if (slice->view != v->plane_src || !v->bind_plane) {
            if (v->bind_plane) {
                wgpuBindGroupRelease(v->bind_plane);
            }
            WGPUBindGroupEntry e[3];
            for (int i = 0; i < 3; ++i) {
                WGPUBindGroupEntry z = WGPU_BIND_GROUP_ENTRY_INIT;
                e[i] = z;
            }
            e[0].binding = 0;
            e[0].buffer = v->ubo;
            e[0].size = sizeof(Uniforms);
            e[1].binding = 1;
            e[1].textureView = slice->view;
            e[2].binding = 2;
            e[2].sampler = v->sampler;
            v->bind_plane = make_bind(v, v->plane, e, 3);
            v->plane_src = slice->view;
        }
        const int a = st->axis, ua = a == 0 ? 1 : 0, va = a == 2 ? 1 : 2;
        const double d[3] = {setup->dx, setup->dy, setup->dz};
        uint32_t sw, shh;
        hem_slice_dims(setup, a, &sw, &shh);
        const double u0 = setup->origin[ua], u1 = setup->origin[ua] + (double)(sw - 1) * d[ua];
        const double w0 = setup->origin[va], w1 = setup->origin[va] + (double)(shh - 1) * d[va];
        const double pa = setup->origin[a] + (double)st->index * d[a];
        const double cu[4] = {u0, u1, u1, u0}, cv[4] = {w0, w0, w1, w1};
        const float tu[4] = {0.5f / (float)sw, 1.0f - 0.5f / (float)sw, 1.0f - 0.5f / (float)sw,
                             0.5f / (float)sw};
        const float tv[4] = {1.0f - 0.5f / (float)shh, 1.0f - 0.5f / (float)shh, 0.5f / (float)shh,
                             0.5f / (float)shh};
        for (int k = 0; k < 4; ++k) {
            U.corner[k][a] = (float)pa;
            U.corner[k][ua] = (float)cu[k];
            U.corner[k][va] = (float)cv[k];
            U.uv[k][0] = tu[k];
            U.uv[k][1] = tv[k];
        }
        U.params[1] = v->bind_plane ? 0.85f : 0.0f;
    }
    wgpuQueueWriteBuffer(v->gpu->queue, v->ubo, 0, &U, sizeof U);
    const float rect[4] = {x / (float)fb_w * 2.0f - 1.0f, 1.0f - (y + h) / (float)fb_h * 2.0f,
                           (x + w) / (float)fb_w * 2.0f - 1.0f, 1.0f - y / (float)fb_h * 2.0f};
    wgpuQueueWriteBuffer(v->gpu->queue, v->blit_ubo, 0, rect, sizeof rect);
    upload_marks(v, fb_w, fb_h);
    v->ready = v->bind_mesh[0] && v->bind_mesh[1] && v->bind_mesh[2] && v->bind_blit;
}

void hem_view3d_encode(HemView3D *v, WGPUCommandEncoder enc) {
    if (!v->ready) {
        return;
    }
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    ca.view = v->msaa_view;
    ca.resolveTarget = v->resolve_view;
    ca.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    ca.loadOp = WGPULoadOp_Clear;
    ca.storeOp = WGPUStoreOp_Discard;
    ca.clearValue.r = ca.clearValue.g = ca.clearValue.b = ca.clearValue.a = 0.0;
    WGPURenderPassDepthStencilAttachment da = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
    da.view = v->depth_view;
    da.depthLoadOp = WGPULoadOp_Clear;
    /* kept only when the volume pass reads it */
    da.depthStoreOp =
        v->volume && v->volume_set.mode != HEM_VOLUME_OFF ? WGPUStoreOp_Store : WGPUStoreOp_Discard;
    da.depthClearValue = 1.0f;
    WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rp.label = hem_sv("view3d");
    rp.colorAttachmentCount = 1;
    rp.colorAttachments = &ca;
    rp.depthStencilAttachment = &da;
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
    const uint64_t vbytes = (uint64_t)v->nverts * V3D_STRIDE * sizeof(float);
    if (v->nverts) {
        wgpuRenderPassEncoderSetVertexBuffer(pass, 0, v->vbuf, 0, vbytes);
    }
    if (v->grid && v->ngverts && v->gbuf) {
        /* the ground grid under everything else */
        wgpuRenderPassEncoderSetVertexBuffer(pass, 0, v->gbuf, 0,
                                             (uint64_t)v->ngverts * V3D_STRIDE * sizeof(float));
        wgpuRenderPassEncoderSetPipeline(pass, v->lines);
        wgpuRenderPassEncoderSetBindGroup(pass, 0, v->bind_mesh[2], 0, NULL);
        wgpuRenderPassEncoderDraw(pass, v->ngverts, 1, 0, 0);
        if (v->nverts) {
            wgpuRenderPassEncoderSetVertexBuffer(pass, 0, v->vbuf, 0, vbytes);
        }
    }
    /* lines first so solid fills in x-ray mode stay on top of hidden edges */
    if (v->nline_verts) {
        wgpuRenderPassEncoderSetPipeline(pass, v->lines);
        wgpuRenderPassEncoderSetBindGroup(pass, 0, v->bind_mesh[2], 0, NULL);
        wgpuRenderPassEncoderDraw(pass, v->nline_verts, 1, v->ntri_verts, 0);
    }
    if (v->ntri_verts) {
        wgpuRenderPassEncoderSetPipeline(pass, v->xray ? v->mesh_xray : v->mesh_solid);
        wgpuRenderPassEncoderSetBindGroup(pass, 0, v->bind_mesh[v->xray ? 1 : 0], 0, NULL);
        wgpuRenderPassEncoderDraw(pass, v->ntri_verts, 1, 0, 0);
    }
    if (v->np_verts && v->pbuf) {
        wgpuRenderPassEncoderSetVertexBuffer(pass, 0, v->pbuf, 0,
                                             (uint64_t)v->np_verts * V3D_STRIDE * sizeof(float));
        wgpuRenderPassEncoderSetPipeline(pass, v->lines);
        wgpuRenderPassEncoderSetBindGroup(pass, 0, v->bind_mesh[2], 0, NULL);
        wgpuRenderPassEncoderDraw(pass, v->np_verts, 1, 0, 0);
    }
    if (v->show_slice && v->bind_plane && v->plane_src) {
        wgpuRenderPassEncoderSetPipeline(pass, v->plane);
        wgpuRenderPassEncoderSetBindGroup(pass, 0, v->bind_plane, 0, NULL);
        wgpuRenderPassEncoderDraw(pass, 6, 1, 0, 0);
    }
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    if (v->volume && v->volume_set.mode != HEM_VOLUME_OFF) {
        hem_volume_encode(v->volume, enc, v->resolve_view, v->depth_view, v->tw, v->th, v->inv_vp,
                          v->eye, v->ortho, &v->volume_set, v->interacting);
    }
}

void hem_view3d_blit(HemView3D *v, WGPURenderPassEncoder pass) {
    if (!v->ready) {
        return;
    }
    wgpuRenderPassEncoderSetPipeline(pass, v->blit);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, v->bind_blit, 0, NULL);
    wgpuRenderPassEncoderDraw(pass, 6, 1, 0, 0);
    if (v->nm_drawn && v->mbuf) {
        wgpuRenderPassEncoderSetVertexBuffer(pass, 0, v->mbuf, 0,
                                             (uint64_t)v->nm_drawn * V3D_STRIDE * sizeof(float));
        wgpuRenderPassEncoderSetPipeline(pass, v->mark_pipe);
        wgpuRenderPassEncoderDraw(pass, v->nm_drawn, 1, 0, 0);
    }
}

/* ------------------------------------------------------------------ marks over the view */

/* Each mark is a quad of two triangles in the view's vertex layout: pos.xy the corner in
 * framebuffer px (made clip space in upload_marks), pos.z what it is (0 a disc, > 0 a ring
 * that wide, < 0 a line half that wide), nrm.xy the corner in the mark's own px (from the
 * centre; along and across a line), nrm.z its radius (a line's length), col its colour. */
static void mark_quad(HemView3D *v, const float c[4][2], const float l[4][2], float kind, float n2,
                      unsigned rgb, float a) {
    Buf b = {v->mverts, v->nmverts, v->mcap};
    float col[4];
    hex_rgba(rgb, a, col);
    static const int tri[6] = {0, 1, 2, 0, 2, 3};
    for (int k = 0; k < 6; ++k) {
        const int i = tri[k];
        const double p[3] = {c[i][0], c[i][1], kind}, n[3] = {l[i][0], l[i][1], n2};
        vtx(&b, p, n, col);
    }
    v->mverts = b.v;
    v->mcap = b.cap;
    v->nmverts = b.n;
}

void hem_view3d_marks_clear(HemView3D *v) {
    v->nmverts = 0;
}

void hem_view3d_mark_disc(HemView3D *v, float x, float y, float r, float rim, unsigned rgb,
                          float a) {
    const float e = r + 1.0f; /* a pixel round it for the edge's smoothing */
    const float c[4][2] = {{x - e, y - e}, {x + e, y - e}, {x + e, y + e}, {x - e, y + e}};
    const float l[4][2] = {{-e, -e}, {e, -e}, {e, e}, {-e, e}};
    mark_quad(v, c, l, rim > 0.0f ? rim : 0.0f, r, rgb, a);
}

void hem_view3d_mark_line(HemView3D *v, float x0, float y0, float x1, float y1, float w,
                          unsigned rgb, float a) {
    const float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
    const float ux = len > 0.0f ? dx / len : 1.0f, uy = len > 0.0f ? dy / len : 0.0f;
    const float h = 0.5f * w, e = h + 1.0f;
    /* along u from -e to len + e, across from -e to e */
    const float c[4][2] = {{x0 - ux * e + uy * e, y0 - uy * e - ux * e},
                           {x1 + ux * e + uy * e, y1 + uy * e - ux * e},
                           {x1 + ux * e - uy * e, y1 + uy * e + ux * e},
                           {x0 - ux * e - uy * e, y0 - uy * e + ux * e}};
    const float l[4][2] = {{-e, -e}, {len + e, -e}, {len + e, e}, {-e, e}};
    mark_quad(v, c, l, -h, len, rgb, a);
}

/* the marks to clip space for this framebuffer, uploaded for the blit */
static void upload_marks(HemView3D *v, int fb_w, int fb_h) {
    v->nm_drawn = 0;
    if (!v->nmverts || fb_w < 1 || fb_h < 1) {
        return;
    }
    const uint64_t bytes = (uint64_t)v->nmverts * V3D_STRIDE * sizeof(float);
    if (!v->mbuf || v->mbuf_size < bytes) {
        if (v->mbuf) {
            wgpuBufferRelease(v->mbuf);
        }
        WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
        bd.label = hem_sv("view3d-marks");
        bd.size = (bytes + 255u) & ~(uint64_t)255u;
        bd.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst;
        v->mbuf = wgpuDeviceCreateBuffer(v->gpu->device, &bd);
        v->mbuf_size = v->mbuf ? bd.size : 0;
    }
    if (!v->mbuf) {
        return;
    }
    float *t = (float *)malloc((size_t)bytes);
    if (!t) {
        return;
    }
    memcpy(t, v->mverts, (size_t)bytes);
    for (uint32_t i = 0; i < v->nmverts; ++i) {
        float *o = &t[(size_t)i * V3D_STRIDE];
        o[0] = o[0] / (float)fb_w * 2.0f - 1.0f;
        o[1] = 1.0f - o[1] / (float)fb_h * 2.0f;
    }
    wgpuQueueWriteBuffer(v->gpu->queue, v->mbuf, 0, t, (size_t)bytes);
    free(t);
    v->nm_drawn = v->nmverts;
}

/* ------------------------------------------------------------------ picking */

static int ray_box(const double o[3], const double d[3], const double mn[3], const double mx[3],
                   double *t) {
    double t0 = 0.0, t1 = DBL_MAX;
    for (int a = 0; a < 3; ++a) {
        if (fabs(d[a]) < 1e-300) {
            if (o[a] < mn[a] || o[a] > mx[a]) {
                return 0;
            }
            continue;
        }
        double ta = (mn[a] - o[a]) / d[a], tb = (mx[a] - o[a]) / d[a];
        if (ta > tb) {
            const double s = ta;
            ta = tb;
            tb = s;
        }
        t0 = fmax(t0, ta);
        t1 = fmin(t1, tb);
        if (t0 > t1) {
            return 0;
        }
    }
    *t = t0;
    return 1;
}

static int ray_sphere(const double o[3], const double d[3], const double c[3], double r,
                      double *t) {
    double oc[3];
    v_sub(o, c, oc);
    const double b = v_dot(oc, d), cc = v_dot(oc, oc) - r * r;
    const double disc = b * b - cc;
    if (disc < 0.0) {
        return 0;
    }
    const double s = sqrt(disc);
    const double t0 = -b - s, t1 = -b + s;
    if (t1 < 0.0) {
        return 0;
    }
    *t = t0 >= 0.0 ? t0 : t1;
    return 1;
}

/* Finite cylinder along axis a (base centre, length h), sides and caps. */
static int ray_cylinder(const double o[3], const double d[3], const double base[3], int a, double r,
                        double h, double *t) {
    const int u = (a + 1) % 3, v = (a + 2) % 3;
    double best = DBL_MAX;
    const double ou = o[u] - base[u], ov = o[v] - base[v];
    const double A = d[u] * d[u] + d[v] * d[v], B = ou * d[u] + ov * d[v],
                 C = ou * ou + ov * ov - r * r;
    if (A > 1e-300) {
        const double disc = B * B - A * C;
        if (disc >= 0.0) {
            const double s = sqrt(disc);
            for (int k = 0; k < 2; ++k) {
                const double tt = (-B + (k ? s : -s)) / A;
                const double z = o[a] + tt * d[a] - base[a];
                if (tt >= 0.0 && z >= 0.0 && z <= h) {
                    best = fmin(best, tt);
                }
            }
        }
    }
    if (fabs(d[a]) > 1e-300) {
        for (int k = 0; k < 2; ++k) {
            const double tt = (base[a] + (k ? h : 0.0) - o[a]) / d[a];
            const double pu = o[u] + tt * d[u] - base[u], pv = o[v] + tt * d[v] - base[v];
            if (tt >= 0.0 && pu * pu + pv * pv <= r * r) {
                best = fmin(best, tt);
            }
        }
    }
    if (best == DBL_MAX) {
        return 0;
    }
    *t = best;
    return 1;
}

static int ray_mesh(const double o[3], const double d[3], const HemShape *sh, double *t) {
    double mn[3], mx[3], tb;
    shape_bounds(sh, mn, mx);
    if (!ray_box(o, d, mn, mx, &tb)) {
        return 0;
    }
    unsigned nt = 0;
    const float *raw = hem_mesh_raw_triangles(sh->mesh, &nt);
    double best = DBL_MAX;
    for (unsigned i = 0; raw && i < nt; ++i) {
        double p[3][3];
        for (int k = 0; k < 3; ++k) {
            for (int a = 0; a < 3; ++a) {
                p[k][a] = raw[(size_t)i * 9 + k * 3 + a] * sh->scale + sh->translate[a];
            }
        }
        double e1[3], e2[3], pv[3], tv[3], qv[3];
        v_sub(p[1], p[0], e1);
        v_sub(p[2], p[0], e2);
        v_cross(d, e2, pv);
        const double det = v_dot(e1, pv);
        if (fabs(det) < 1e-300) {
            continue;
        }
        const double inv = 1.0 / det;
        v_sub(o, p[0], tv);
        const double uu = v_dot(tv, pv) * inv;
        if (uu < 0.0 || uu > 1.0) {
            continue;
        }
        v_cross(tv, e1, qv);
        const double vv = v_dot(d, qv) * inv;
        if (vv < 0.0 || uu + vv > 1.0) {
            continue;
        }
        const double tt = v_dot(e2, qv) * inv;
        if (tt >= 0.0) {
            best = fmin(best, tt);
        }
    }
    if (best == DBL_MAX) {
        return 0;
    }
    *t = best;
    return 1;
}

static int ray_shape(const HemView3D *v, const HemScene *s, const double o[3], const double d[3],
                     const HemShape *sh, double tol, double *t) {
    (void)v;
    switch (sh->type) {
    case HEM_SHAPE_BOX:
        return ray_box(o, d, sh->min, sh->max, t);
    case HEM_SHAPE_SPHERE:
        return ray_sphere(o, d, sh->center, sh->radius, t);
    case HEM_SHAPE_CYLINDER:
        return ray_cylinder(o, d, sh->center, sh->axis, sh->radius, sh->height, t);
    case HEM_SHAPE_MESH:
        return ray_mesh(o, d, sh, t);
    case HEM_SHAPE_WIRE: {
        const int a = wire_axis(sh);
        double base[3] = {sh->min[0], sh->min[1], sh->min[2]};
        base[a] = fmin(sh->min[a], sh->max[a]);
        const double r = fmax(fmax(sh->radius, 0.2 * min_cell(s)), tol);
        return ray_cylinder(o, d, base, a, r, fabs(sh->max[a] - sh->min[a]), t);
    }
    case HEM_SHAPE_SHEET: {
        double mn[3], mx[3];
        shape_bounds(sh, mn, mx);
        for (int a = 0; a < 3; ++a) {
            if (mn[a] == mx[a]) {
                mn[a] -= 0.5 * tol;
                mx[a] += 0.5 * tol;
            }
        }
        return ray_box(o, d, mn, mx, t);
    }
    }
    return 0;
}

HemPick hem_view3d_pick(const HemView3D *v, const HemScene *scene, double px, double py) {
    HemPick best = {0, 0};
    if (!scene || v->vw < 2.0f || v->vh < 2.0f) {
        return best;
    }
    /* the ray through the pixel: from the eye in perspective, parallel to the view in
     * orthographic (cam3d.h) */
    HemCam3d cam;
    hem_view3d_camera(v, &cam);
    double o[3], d[3];
    hem_cam3d_ray(&cam, px, py, o, d);
    /* pick tolerance: a few pixels at the target distance */
    const double tol = V3D_PICK_PX * hem_cam3d_px_size(&cam);
    const double ms = 0.012 * scene_extent(scene);
    double tbest = DBL_MAX, tvac = DBL_MAX;
    HemPick vac = {0, 0};
    double t;
    for (int i = 0; i < scene->n_shapes; ++i) {
        const HemShape *sh = &scene->shapes[i];
        if (object_hidden(v, i) || !ray_shape(v, scene, o, d, sh, tol, &t)) {
            continue;
        }
        if (shape_visible(scene, sh) || v->xray) {
            if (t < tbest) {
                tbest = t;
                best.kind = 2;
                best.index = i;
            }
        } else if (t < tvac) { /* vacuum holes: only when nothing solid is hit */
            tvac = t;
            vac.kind = 2;
            vac.index = i;
        }
    }
    for (int i = 0; i < scene->n_sources; ++i) {
        if (ray_sphere(o, d, scene->sources[i].position, fmax(ms, tol), &t) && t <= tbest + ms) {
            tbest = t;
            best.kind = 3;
            best.index = i;
        }
    }
    for (int i = 0; i < scene->n_probes; ++i) {
        if (ray_sphere(o, d, scene->probes[i].position, fmax(ms, tol), &t) && t <= tbest + ms) {
            tbest = t;
            best.kind = 4;
            best.index = i;
        }
    }
    return best.kind ? best : vac;
}
