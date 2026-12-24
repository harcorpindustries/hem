#include "app/ui_drawdata.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

void hem_ui_mesh_free(HemUiMesh *m) {
    free(m->v);
    free(m->i);
    free(m->c);
    memset(m, 0, sizeof *m);
}

/* room for `n` more of an array of `size`-byte items; 0 when it can't grow */
static int grow(void **p, size_t *cap, size_t used, size_t n, size_t size) {
    if (used + n <= *cap) {
        return 1;
    }
    size_t c = *cap ? *cap : 1024;
    while (c < used + n) {
        if (c > SIZE_MAX / 2 / size) {
            return 0;
        }
        c *= 2;
    }
    void *q = realloc(*p, c * size);
    if (!q) {
        return 0;
    }
    *p = q;
    *cap = c;
    return 1;
}

/* ------------------------------------------------------------------ the radius cap */

static float g_radius_cap = 8.0f;

void hem_ui_set_radius_cap(float px) {
    g_radius_cap = px > 0.0f ? px : 8.0f;
}

float hem_ui_radius_cap(void) {
    return g_radius_cap;
}

/* ------------------------------------------------------------------ building */

typedef struct Build {
    HemUiMesh *m;
    struct nk_rect clip;
    struct nk_vec2 white;
    size_t prims;
} Build;

static int same_rect(struct nk_rect a, struct nk_rect b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

/* the draw command the next primitive goes into: the last one while its clip and texture
 * are the same (so a frame is a few draw calls, not one per shape) */
static HemUiCmd *command(Build *b, int texture) {
    HemUiMesh *m = b->m;
    if (m->nc > 0) {
        HemUiCmd *c = &m->c[m->nc - 1];
        if (c->texture == texture && same_rect(c->clip, b->clip)) {
            return c;
        }
        if (c->elem_count == 0) { /* nothing drawn with it: reuse it */
            c->texture = texture;
            c->clip = b->clip;
            return c;
        }
    }
    if (!grow((void **)&m->c, &m->cc, m->nc, 1, sizeof *m->c)) {
        m->oom = 1;
        return NULL;
    }
    HemUiCmd *c = &m->c[m->nc++];
    c->elem_count = 0;
    c->clip = b->clip;
    c->texture = texture;
    return c;
}

/* one quad: corners (x0, y0) to (x1, y1), texture corners uv0 to uv1, one colour per corner
 * (top left, top right, bottom right, bottom left), the primitive's kind and parameters */
static void quad(Build *b, int texture, float x0, float y0, float x1, float y1, struct nk_vec2 uv0,
                 struct nk_vec2 uv1, const struct nk_color col[4], int kind, const float pa[4],
                 const float pb[4]) {
    HemUiMesh *m = b->m;
    if (m->oom) {
        return;
    }
    HemUiCmd *c = command(b, texture);
    if (!c || !grow((void **)&m->v, &m->cv, m->nv, 4, sizeof *m->v) ||
        !grow((void **)&m->i, &m->ci, m->ni, 6, sizeof *m->i)) {
        m->oom = 1;
        return;
    }
    const float xs[4] = {x0, x1, x1, x0}, ys[4] = {y0, y0, y1, y1};
    const float us[4] = {uv0.x, uv1.x, uv1.x, uv0.x}, vs[4] = {uv0.y, uv0.y, uv1.y, uv1.y};
    const nk_draw_index base = (nk_draw_index)m->nv;
    for (int k = 0; k < 4; ++k) {
        UiVertex *v = &m->v[m->nv++];
        v->pos[0] = xs[k];
        v->pos[1] = ys[k];
        v->uv[0] = us[k];
        v->uv[1] = vs[k];
        v->col[0] = col[k].r;
        v->col[1] = col[k].g;
        v->col[2] = col[k].b;
        v->col[3] = col[k].a;
        v->kind = (float)kind;
        for (int j = 0; j < 4; ++j) {
            v->a[j] = pa ? pa[j] : 0.0f;
            v->b[j] = pb ? pb[j] : 0.0f;
        }
    }
    static const nk_draw_index order[6] = {0, 1, 2, 0, 2, 3};
    for (int k = 0; k < 6; ++k) {
        m->i[m->ni++] = base + order[k];
    }
    c->elem_count += 6;
    b->prims++;
}

/* a shape drawn with the atlas's white texel, one colour, bounds grown by `pad` px for its
 * antialiased edge */
static void shape(Build *b, float x0, float y0, float x1, float y1, float pad, struct nk_color col,
                  int kind, const float pa[4], const float pb[4]) {
    if (col.a == 0) {
        return;
    }
    const struct nk_color cs[4] = {col, col, col, col};
    quad(b, 0, x0 - pad, y0 - pad, x1 + pad, y1 + pad, b->white, b->white, cs, kind, pa, pb);
}

static void rbox(Build *b, float x, float y, float w, float h, float r, float stroke,
                 struct nk_color col) {
    if (w <= 0.0f || h <= 0.0f) {
        return;
    }
    const float half = fminf(w, h) * 0.5f;
    r = fminf(fminf(fmaxf(r, 0.0f), half), g_radius_cap);
    const float pa[4] = {x + w * 0.5f, y + h * 0.5f, w * 0.5f, h * 0.5f};
    const float pb[4] = {r, stroke, 0.0f, 0.0f};
    shape(b, x, y, x + w, y + h, 1.0f + stroke * 0.5f, col, HEM_UI_K_RBOX, pa, pb);
}

static void circle(Build *b, float cx, float cy, float r, float stroke, struct nk_color col) {
    if (r <= 0.0f) {
        return;
    }
    if (r > g_radius_cap + 0.01f) { /* too big to stay round: a square at the cap */
        rbox(b, cx - r, cy - r, 2.0f * r, 2.0f * r, g_radius_cap, stroke, col);
        return;
    }
    const float pa[4] = {cx, cy, r, 0.0f};
    const float pb[4] = {0.0f, stroke, 0.0f, 0.0f};
    shape(b, cx - r, cy - r, cx + r, cy + r, 1.0f + stroke * 0.5f, col, HEM_UI_K_CIRCLE, pa, pb);
}

static void segment(Build *b, float x0, float y0, float x1, float y1, float thick, int round_caps,
                    struct nk_color col) {
    if (thick <= 0.0f) {
        return;
    }
    const float pa[4] = {x0, y0, x1, y1};
    const float pb[4] = {thick * 0.5f, round_caps ? 1.0f : 0.0f, 0.0f, 0.0f};
    shape(b, fminf(x0, x1), fminf(y0, y1), fmaxf(x0, x1), fmaxf(y0, y1), 1.0f + thick * 0.5f, col,
          HEM_UI_K_SEG, pa, pb);
}

/* a triangle; `outer` says which of its edges (bit 0: a-b, 1: b-c, 2: c-a) are the shape's
 * outline and get the soft edge; the others are inside a polygon cut into triangles */
static void triangle(Build *b, float ax, float ay, float bx, float by, float cx, float cy,
                     int outer, struct nk_color col) {
    const float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    if (fabsf(area) < 1e-6f) {
        return;
    }
    const float pa[4] = {ax, ay, bx, by};
    const float pb[4] = {cx, cy, (float)outer, 0.0f};
    shape(b, fminf(ax, fminf(bx, cx)), fminf(ay, fminf(by, cy)), fmaxf(ax, fmaxf(bx, cx)),
          fmaxf(ay, fmaxf(by, cy)), 1.0f, col, HEM_UI_K_TRI, pa, pb);
}

/* a path of n points (x, y pairs) stroked with round joins and caps, closed or open */
static void stroke_path(Build *b, const float *p, int n, int closed, float thick,
                        struct nk_color col) {
    if (n == 1) {
        segment(b, p[0], p[1], p[0], p[1], thick, 1, col);
    }
    for (int k = 0; k + 1 < n; ++k) {
        segment(b, p[2 * k], p[2 * k + 1], p[2 * k + 2], p[2 * k + 3], thick, 1, col);
    }
    if (closed && n > 2) {
        segment(b, p[2 * n - 2], p[2 * n - 1], p[0], p[1], thick, 1, col);
    }
}

/* a convex (or, from its first point, star-shaped) polygon, cut into a fan; `ends` says
 * whether the fan's first (bit 0) and last (bit 1) spokes are the polygon's outline (they are
 * not where a long polygon is cut into several fans that share them) */
static void fill_fan(Build *b, const float *p, int n, int ends, struct nk_color col) {
    for (int k = 1; k + 1 < n; ++k) {
        const int outer =
            (k == 1 && (ends & 1) ? 1 : 0) | 2 | (k + 1 == n - 1 && (ends & 2) ? 4 : 0);
        triangle(b, p[0], p[1], p[2 * k], p[2 * k + 1], p[2 * k + 2], p[2 * k + 3], outer, col);
    }
}

int hem_ui_bezier_pieces(const float p[8], float tol) {
    /* Wang's formula for a cubic: n = sqrt(3 * 2 / 8 * M / tol), M the largest second
     * difference of the control points */
    float m = 0.0f;
    for (int k = 0; k < 2; ++k) {
        const float dx = p[2 * k] - 2.0f * p[2 * k + 2] + p[2 * k + 4];
        const float dy = p[2 * k + 1] - 2.0f * p[2 * k + 3] + p[2 * k + 5];
        m = fmaxf(m, sqrtf(dx * dx + dy * dy));
    }
    const int n = (int)ceilf(sqrtf(0.75f * m / fmaxf(tol, 1e-3f)));
    return n < 1 ? 1 : (n > 512 ? 512 : n);
}

int hem_ui_arc_pieces(float r, float sweep, float tol) {
    /* a chord of angle t falls r (1 - cos(t / 2)) from its arc */
    if (r <= tol) {
        return 1;
    }
    const float t = 2.0f * acosf(1.0f - fminf(tol / r, 1.0f));
    const int n = (int)ceilf(fabsf(sweep) / fmaxf(t, 1e-4f));
    return n < 1 ? 1 : (n > 1024 ? 1024 : n);
}

/* the arc's points: from a0 to a1 radians about (cx, cy), at most `max` */
static int arc_points(float cx, float cy, float r, float a0, float a1, float *out, int max) {
    int n = hem_ui_arc_pieces(r, a1 - a0, HEM_UI_TESS_TOL);
    n = n + 1 > max ? max - 1 : n;
    for (int k = 0; k <= n; ++k) {
        const float a = a0 + (a1 - a0) * (float)k / (float)n;
        out[2 * k] = cx + r * cosf(a);
        out[2 * k + 1] = cy + r * sinf(a);
    }
    return n + 1;
}

static void text(Build *b, const struct nk_command_text *t) {
    const struct nk_user_font *font = t->font;
    const struct nk_rect r = nk_rect(t->x, t->y, t->w, t->h);
    if (!font || t->length <= 0 || t->foreground.a == 0 ||
        !NK_INTERSECT(r.x, r.y, r.w, r.h, b->clip.x, b->clip.y, b->clip.w, b->clip.h)) {
        return;
    }
    const struct nk_color cs[4] = {t->foreground, t->foreground, t->foreground, t->foreground};
    const int len = t->length;
    nk_rune unicode = 0, next = 0;
    int at = 0, glyph_len = nk_utf_decode(t->string, &unicode, len);
    float x = r.x;
    while (at < len && glyph_len && unicode != NK_UTF_INVALID) {
        const int next_len = nk_utf_decode(t->string + at + glyph_len, &next, len - at);
        struct nk_user_font_glyph g;
        font->query(font->userdata, t->height, &g, unicode, next == NK_UTF_INVALID ? '\0' : next);
        const float gx = x + g.offset.x, gy = r.y + g.offset.y;
        if (g.width > 0.0f && g.height > 0.0f) {
            quad(b, (int)font->texture.id, gx, gy, gx + g.width, gy + g.height, g.uv[0], g.uv[1],
                 cs, HEM_UI_K_TEX, NULL, NULL);
        }
        x += g.xadvance;
        at += glyph_len;
        glyph_len = next_len;
        unicode = next;
    }
}

static void image(Build *b, const struct nk_command_image *c) {
    const struct nk_image *img = &c->img;
    struct nk_vec2 uv0 = nk_vec2(0.0f, 0.0f), uv1 = nk_vec2(1.0f, 1.0f);
    if (nk_image_is_subimage(img)) {
        uv0 = nk_vec2((float)img->region[0] / (float)img->w, (float)img->region[1] / (float)img->h);
        uv1 = nk_vec2((float)(img->region[0] + img->region[2]) / (float)img->w,
                      (float)(img->region[1] + img->region[3]) / (float)img->h);
    }
    const struct nk_color cs[4] = {c->col, c->col, c->col, c->col};
    quad(b, img->handle.id, c->x, c->y, (float)c->x + c->w, (float)c->y + c->h, uv0, uv1, cs,
         HEM_UI_K_TEX, NULL, NULL);
}

/* ------------------------------------------------------------------ exact shapes */

/* Their floats live in a ring the custom commands point into: a frame uses a small part of it,
 * and a frame's commands are converted before the ring comes round again. A path longer than
 * VEC_MAX_POINTS goes in several records (vec_stroke, hem_vec_fill_polygon). What is pushed
 * between two conversions never passes the ring's size: a shape that would overwrite one not
 * yet converted is left out instead (counted in g_vec_dropped). */
enum { VEC_CIRCLE = 1, VEC_SEG, VEC_TRI, VEC_STROKE, VEC_FILL };
#define VEC_RING       (1u << 21)
#define VEC_MAGIC      0x56454331u
#define VEC_MAX_POINTS 1024

typedef struct VecRec {
    uint32_t magic;
    uint8_t op, ends; /* ends: a fan's outline spokes (fill_fan) */
    uint16_t n;       /* floats that follow */
    struct nk_color col;
    float thick;
    float f[];
} VecRec;

static _Alignas(16) unsigned char g_ring[VEC_RING];
static size_t g_ring_at;
static size_t g_ring_live; /* bytes pushed since the last conversion */
static long g_vec_dropped;

long hem_vec_dropped(void) {
    return g_vec_dropped;
}

static void vec_callback(void *canvas, short x, short y, unsigned short w, unsigned short h,
                         nk_handle data) {
    /* read by hem_ui_convert; nothing to do when anything else walks the commands */
    (void)canvas, (void)x, (void)y, (void)w, (void)h, (void)data;
}

/* 1 when the record went into the ring */
static int vec_push(struct nk_command_buffer *cv, int op, int ends, const float *f, int n,
                    float thick, struct nk_color c, float x0, float y0, float x1, float y1) {
    if (!cv || c.a == 0 || n <= 0 || n > 2 * VEC_MAX_POINTS + 8) {
        return 0;
    }
    const size_t size = (sizeof(VecRec) + (size_t)n * sizeof(float) + 15u) & ~(size_t)15u;
    /* at the end of the ring the record starts again at 0; the tail skipped counts as used */
    const int wrap = g_ring_at + size > VEC_RING;
    const size_t tail = wrap ? VEC_RING - g_ring_at : 0; /* may be 0: the ring was full */
    if (g_ring_live + tail + size > VEC_RING) {
        ++g_vec_dropped; /* the ring holds no more until this frame is converted */
        return 0;
    }
    if (wrap) {
        g_ring_live += tail;
        g_ring_at = 0;
    }
    VecRec *r = (VecRec *)(void *)(g_ring + g_ring_at);
    r->magic = VEC_MAGIC;
    r->op = (uint8_t)op;
    r->ends = (uint8_t)ends;
    r->n = (uint16_t)n;
    r->col = c;
    r->thick = thick;
    memcpy(r->f, f, (size_t)n * sizeof(float));
    const float pad = thick * 0.5f + 2.0f;
    nk_push_custom(cv,
                   nk_rect(floorf(x0 - pad), floorf(y0 - pad), ceilf(x1 - x0 + 2 * pad) + 1,
                           ceilf(y1 - y0 + 2 * pad) + 1),
                   vec_callback, nk_handle_id((int)g_ring_at));
    g_ring_at += size;
    g_ring_live += size;
    return 1;
}

static void bounds_of(const float *p, int n, float b[4]) {
    b[0] = b[2] = p[0];
    b[1] = b[3] = p[1];
    for (int k = 1; k < n; ++k) {
        b[0] = fminf(b[0], p[2 * k]);
        b[1] = fminf(b[1], p[2 * k + 1]);
        b[2] = fmaxf(b[2], p[2 * k]);
        b[3] = fmaxf(b[3], p[2 * k + 1]);
    }
}

void hem_vec_fill_circle(struct nk_command_buffer *cv, struct nk_rect r, struct nk_color c) {
    const float f[4] = {r.x + r.w * 0.5f, r.y + r.h * 0.5f, r.w * 0.5f, 0.0f};
    vec_push(cv, VEC_CIRCLE, 0, f, 4, 0.0f, c, r.x, r.y, r.x + r.w, r.y + r.h);
}

void hem_vec_stroke_circle(struct nk_command_buffer *cv, struct nk_rect r, float thick,
                           struct nk_color c) {
    const float f[4] = {r.x + r.w * 0.5f, r.y + r.h * 0.5f, r.w * 0.5f, 0.0f};
    vec_push(cv, VEC_CIRCLE, 0, f, 4, thick, c, r.x, r.y, r.x + r.w, r.y + r.h);
}

void hem_vec_stroke_line(struct nk_command_buffer *cv, float x0, float y0, float x1, float y1,
                         float thick, struct nk_color c) {
    const float f[4] = {x0, y0, x1, y1};
    vec_push(cv, VEC_SEG, 0, f, 4, thick, c, fminf(x0, x1), fminf(y0, y1), fmaxf(x0, x1),
             fmaxf(y0, y1));
}

void hem_vec_fill_triangle(struct nk_command_buffer *cv, float x0, float y0, float x1, float y1,
                           float x2, float y2, struct nk_color c) {
    const float f[6] = {x0, y0, x1, y1, x2, y2};
    float b[4];
    bounds_of(f, 3, b);
    vec_push(cv, VEC_TRI, 0, f, 6, 0.0f, c, b[0], b[1], b[2], b[3]);
}

/* One record of up to VEC_MAX_POINTS points, bounded by them (so Nuklear culls a record off
 * the canvas). */
static int vec_record(struct nk_command_buffer *cv, int op, int ends, const float *pts, int n,
                      float thick, struct nk_color c) {
    float b[4];
    bounds_of(pts, n, b);
    return vec_push(cv, op, ends, pts, 2 * n, thick, c, b[0], b[1], b[2], b[3]);
}

static long g_vec_stroked;

long hem_vec_stroked_points(void) {
    return g_vec_stroked;
}

int hem_vec_path_records(int n, int closed) {
    if (n <= 0) {
        return 0;
    }
    const long total = closed && n > 2 ? (long)n + 1 : n; /* closed: the first point again */
    return total <= 1 ? 1 : (int)((total - 2) / (VEC_MAX_POINTS - 1) + 1);
}

/* A stroked path of any length, open or closed: records of up to VEC_MAX_POINTS points, each
 * starting on the point the one before ended on. A path is drawn segment by segment with round
 * caps (stroke_path), so the records join as the segments inside one do; a dashed curve keeps
 * its phase, as its dashes are cut before they get here (sketch_view.c). */
static void vec_stroke(struct nk_command_buffer *cv, const float *pts, int n, int closed,
                       float thick, struct nk_color c) {
    if (!pts || n <= 0) {
        return;
    }
    const long total = closed && n > 2 ? (long)n + 1 : n;
    const int records = hem_vec_path_records(n, closed);
    float q[2 * VEC_MAX_POINTS];
    for (int r = 0; r < records; ++r) {
        const long s = (long)r * (VEC_MAX_POINTS - 1);
        const int m = (int)(total - s < VEC_MAX_POINTS ? total - s : VEC_MAX_POINTS);
        for (int k = 0; k < m; ++k) {
            const long at = (s + k) % n;
            q[2 * k] = pts[2 * at];
            q[2 * k + 1] = pts[2 * at + 1];
        }
        if (vec_record(cv, VEC_STROKE, 0, q, m, thick, c)) {
            g_vec_stroked += r == 0 ? m : m - 1; /* the point shared with the record before */
        }
    }
}

void hem_vec_stroke_polyline(struct nk_command_buffer *cv, const float *pts, int n, float thick,
                             struct nk_color c) {
    vec_stroke(cv, pts, n, 0, thick, c);
}

void hem_vec_stroke_polygon(struct nk_command_buffer *cv, const float *pts, int n, float thick,
                            struct nk_color c) {
    vec_stroke(cv, pts, n, 1, thick, c);
}

/* A filled polygon of any length: fans from its first point over up to VEC_MAX_POINTS - 1
 * outline points each, each fan starting on the outline point the one before ended on; only
 * the polygon's own first and last spokes are outline (fill_fan). */
void hem_vec_fill_polygon(struct nk_command_buffer *cv, const float *pts, int n,
                          struct nk_color c) {
    if (!pts || n < 3) {
        return;
    }
    if (n <= VEC_MAX_POINTS) {
        vec_record(cv, VEC_FILL, 3, pts, n, 0.0f, c);
        return;
    }
    float q[2 * VEC_MAX_POINTS];
    q[0] = pts[0];
    q[1] = pts[1];
    for (int s = 1; s < n - 1; s += VEC_MAX_POINTS - 2) {
        const int e = s + VEC_MAX_POINTS - 2 < n - 1 ? s + VEC_MAX_POINTS - 2 : n - 1;
        memcpy(q + 2, pts + 2 * s, (size_t)(e - s + 1) * 2 * sizeof(float));
        vec_record(cv, VEC_FILL, (s == 1 ? 1 : 0) | (e == n - 1 ? 2 : 0), q, e - s + 2, 0.0f, c);
    }
}

/* the curves and arcs Nuklear's commands are cut into: hem_ui_bezier_pieces and
 * hem_ui_arc_pieces stay under it */
#define PATH_MAX_POINTS 2048

/* Nuklear's polylines, polygons and filled polygons, read from the command's own points (as
 * many as it has: no copy, no cap) */
static void stroke_points(Build *b, const struct nk_vec2i *p, int n, int closed, float thick,
                          struct nk_color col) {
    if (n == 1) {
        segment(b, p[0].x, p[0].y, p[0].x, p[0].y, thick, 1, col);
    }
    for (int k = 0; k + 1 < n; ++k) {
        segment(b, p[k].x, p[k].y, p[k + 1].x, p[k + 1].y, thick, 1, col);
    }
    if (closed && n > 2) {
        segment(b, p[n - 1].x, p[n - 1].y, p[0].x, p[0].y, thick, 1, col);
    }
}

static void fill_points(Build *b, const struct nk_vec2i *p, int n, struct nk_color col) {
    for (int k = 1; k + 1 < n; ++k) {
        const int outer = (k == 1 ? 1 : 0) | 2 | (k + 1 == n - 1 ? 4 : 0);
        triangle(b, p[0].x, p[0].y, p[k].x, p[k].y, p[k + 1].x, p[k + 1].y, outer, col);
    }
}

/* an exact shape's record, back from the ring */
static void vec_shape(Build *b, int at) {
    if (at < 0 || (size_t)at + sizeof(VecRec) > VEC_RING) {
        return;
    }
    const VecRec *r = (const VecRec *)(const void *)(g_ring + at);
    if (r->magic != VEC_MAGIC || (size_t)at + sizeof(VecRec) + r->n * sizeof(float) > VEC_RING) {
        return;
    }
    const float *f = r->f;
    switch (r->op) {
    case VEC_CIRCLE:
        circle(b, f[0], f[1], f[2], r->thick, r->col);
        break;
    case VEC_SEG:
        segment(b, f[0], f[1], f[2], f[3], r->thick, 1, r->col);
        break;
    case VEC_TRI:
        triangle(b, f[0], f[1], f[2], f[3], f[4], f[5], 7, r->col);
        break;
    case VEC_STROKE:
        stroke_path(b, f, r->n / 2, 0, r->thick, r->col);
        break;
    case VEC_FILL:
        fill_fan(b, f, r->n / 2, r->ends, r->col);
        break;
    default:
        break;
    }
}

HemUiDrawData hem_ui_convert(struct nk_context *ctx, HemUiMesh *m, struct nk_vec2 white_uv,
                             uint64_t max_bytes) {
    HemUiDrawData d;
    memset(&d, 0, sizeof d);
    m->nv = m->ni = m->nc = 0;
    m->oom = 0;
    g_ring_live = 0; /* the shapes pushed so far are read now; the ring is free again after */
    Build b = {m, nk_rect(-8192.0f, -8192.0f, 16384.0f, 16384.0f), white_uv, 0};
    static float pts[2 * (PATH_MAX_POINTS + 2)];
    /* what a glass request reads: the indices made before it (app/glass.c) */
    static struct nk_draw_list glass_list;
    const struct nk_command *cmd;
    nk_foreach(cmd, ctx) {
        switch (cmd->type) {
        case NK_COMMAND_SCISSOR: {
            const struct nk_command_scissor *s = (const struct nk_command_scissor *)cmd;
            b.clip = nk_rect(s->x, s->y, s->w, s->h);
        } break;
        case NK_COMMAND_LINE: {
            const struct nk_command_line *l = (const struct nk_command_line *)cmd;
            segment(&b, l->begin.x, l->begin.y, l->end.x, l->end.y, l->line_thickness, 0, l->color);
        } break;
        case NK_COMMAND_CURVE: {
            const struct nk_command_curve *q = (const struct nk_command_curve *)cmd;
            const float cp[8] = {q->begin.x,   q->begin.y,   q->ctrl[0].x, q->ctrl[0].y,
                                 q->ctrl[1].x, q->ctrl[1].y, q->end.x,     q->end.y};
            int n = hem_ui_bezier_pieces(cp, HEM_UI_TESS_TOL);
            n = n > PATH_MAX_POINTS - 1 ? PATH_MAX_POINTS - 1 : n;
            for (int k = 0; k <= n; ++k) {
                const float t = (float)k / (float)n, u = 1.0f - t;
                const float w0 = u * u * u, w1 = 3 * u * u * t, w2 = 3 * u * t * t, w3 = t * t * t;
                pts[2 * k] = w0 * cp[0] + w1 * cp[2] + w2 * cp[4] + w3 * cp[6];
                pts[2 * k + 1] = w0 * cp[1] + w1 * cp[3] + w2 * cp[5] + w3 * cp[7];
            }
            stroke_path(&b, pts, n + 1, 0, q->line_thickness, q->color);
        } break;
        case NK_COMMAND_RECT: {
            const struct nk_command_rect *r = (const struct nk_command_rect *)cmd;
            rbox(&b, r->x, r->y, r->w, r->h, r->rounding, r->line_thickness, r->color);
        } break;
        case NK_COMMAND_RECT_FILLED: {
            const struct nk_command_rect_filled *r = (const struct nk_command_rect_filled *)cmd;
            rbox(&b, r->x, r->y, r->w, r->h, r->rounding, 0.0f, r->color);
        } break;
        case NK_COMMAND_RECT_MULTI_COLOR: {
            const struct nk_command_rect_multi_color *r =
                (const struct nk_command_rect_multi_color *)cmd;
            const struct nk_color cs[4] = {r->left, r->top, r->right, r->bottom};
            quad(&b, 0, r->x, r->y, (float)r->x + r->w, (float)r->y + r->h, b.white, b.white, cs,
                 HEM_UI_K_TEX, NULL, NULL);
        } break;
        case NK_COMMAND_CIRCLE: {
            const struct nk_command_circle *c = (const struct nk_command_circle *)cmd;
            circle(&b, (float)c->x + (float)c->w * 0.5f, (float)c->y + (float)c->h * 0.5f,
                   (float)c->w * 0.5f, c->line_thickness, c->color);
        } break;
        case NK_COMMAND_CIRCLE_FILLED: {
            const struct nk_command_circle_filled *c = (const struct nk_command_circle_filled *)cmd;
            circle(&b, (float)c->x + (float)c->w * 0.5f, (float)c->y + (float)c->h * 0.5f,
                   (float)c->w * 0.5f, 0.0f, c->color);
        } break;
        case NK_COMMAND_ARC: {
            /* Nuklear's arc is a pie's outline: the centre, then the arc */
            const struct nk_command_arc *c = (const struct nk_command_arc *)cmd;
            pts[0] = c->cx;
            pts[1] = c->cy;
            const int n =
                arc_points(c->cx, c->cy, c->r, c->a[0], c->a[1], pts + 2, PATH_MAX_POINTS);
            stroke_path(&b, pts, n + 1, 1, c->line_thickness, c->color);
        } break;
        case NK_COMMAND_ARC_FILLED: {
            const struct nk_command_arc_filled *c = (const struct nk_command_arc_filled *)cmd;
            pts[0] = c->cx;
            pts[1] = c->cy;
            const int n =
                arc_points(c->cx, c->cy, c->r, c->a[0], c->a[1], pts + 2, PATH_MAX_POINTS);
            fill_fan(&b, pts, n + 1, 3, c->color);
        } break;
        case NK_COMMAND_TRIANGLE: {
            const struct nk_command_triangle *t = (const struct nk_command_triangle *)cmd;
            const float p[6] = {t->a.x, t->a.y, t->b.x, t->b.y, t->c.x, t->c.y};
            stroke_path(&b, p, 3, 1, t->line_thickness, t->color);
        } break;
        case NK_COMMAND_TRIANGLE_FILLED: {
            const struct nk_command_triangle_filled *t =
                (const struct nk_command_triangle_filled *)cmd;
            triangle(&b, t->a.x, t->a.y, t->b.x, t->b.y, t->c.x, t->c.y, 7, t->color);
        } break;
        case NK_COMMAND_POLYGON:
        case NK_COMMAND_POLYLINE: {
            /* the two share their layout */
            const struct nk_command_polygon *p = (const struct nk_command_polygon *)cmd;
            stroke_points(&b, p->points, p->point_count, cmd->type == NK_COMMAND_POLYGON,
                          p->line_thickness, p->color);
        } break;
        case NK_COMMAND_POLYGON_FILLED: {
            const struct nk_command_polygon_filled *p =
                (const struct nk_command_polygon_filled *)cmd;
            fill_points(&b, p->points, p->point_count, p->color);
        } break;
        case NK_COMMAND_TEXT:
            text(&b, (const struct nk_command_text *)cmd);
            break;
        case NK_COMMAND_IMAGE:
            image(&b, (const struct nk_command_image *)cmd);
            break;
        case NK_COMMAND_CUSTOM: {
            const struct nk_command_custom *c = (const struct nk_command_custom *)cmd;
            if (c->callback == vec_callback) {
                vec_shape(&b, c->callback_data.id);
                break;
            }
            glass_list.element_count = (unsigned int)m->ni;
            c->callback(&glass_list, c->x, c->y, c->w, c->h, c->callback_data);
        } break;
        default:
            break;
        }
    }
    d.vertices = m->nv;
    d.indices = m->ni;
    d.commands = m->nc;
    d.primitives = b.prims;
    if (m->oom) {
        d.overflow = 1; /* out of memory part way: draw none of it */
        return d;
    }
    const size_t vmax = (size_t)(max_bytes / sizeof(UiVertex));
    const size_t imax = (size_t)(max_bytes / sizeof(nk_draw_index));
    if (d.vertices <= vmax && d.indices <= imax) {
        d.vertices_up = d.vertices;
        d.drawable = d.indices;
        return d;
    }
    /* over the device's largest buffer: the commands that fit, the rest left out */
    d.overflow = 1;
    d.vertices_up = d.vertices < vmax ? d.vertices : vmax;
    d.drawable =
        hem_ui_drawable(m->c, m->nc, m->i, d.indices < imax ? d.indices : imax, d.vertices_up);
    return d;
}

size_t hem_ui_drawable(const HemUiCmd *cmds, size_t n_cmds, const nk_draw_index *idx, size_t n_idx,
                       size_t n_vert) {
    size_t at = 0;
    for (size_t c = 0; c < n_cmds; ++c) {
        const size_t n = cmds[c].elem_count;
        if (n > n_idx - at) {
            break; /* runs past the indices there are */
        }
        size_t k = 0;
        while (k < n && (size_t)idx[at + k] < n_vert) {
            ++k;
        }
        if (k < n) {
            break; /* refers to a vertex that is not there */
        }
        at += n;
    }
    return at;
}

/* ------------------------------------------------------------------ distances */

float hem_ui_sd_rbox(float px, float py, float cx, float cy, float hw, float hh, float r) {
    /* as sd_box in shaders/glass.wgsl and shaders/ui.wgsl */
    const float rr = fminf(r, fminf(hw, hh));
    const float qx = fabsf(px - cx) - hw + rr, qy = fabsf(py - cy) - hh + rr;
    const float ox = fmaxf(qx, 0.0f), oy = fmaxf(qy, 0.0f);
    return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0.0f) - rr;
}

float hem_ui_sd_segment(float px, float py, const float e[4], float half, int round_caps) {
    const float bx = e[2] - e[0], by = e[3] - e[1];
    const float len = sqrtf(bx * bx + by * by);
    const float qx = px - e[0], qy = py - e[1];
    if (len < 1e-4f) {
        return sqrtf(qx * qx + qy * qy) - half;
    }
    const float dx = bx / len, dy = by / len;
    const float u = qx * dx + qy * dy, v = -qx * dy + qy * dx;
    if (round_caps) {
        const float t = u - fminf(fmaxf(u, 0.0f), len);
        return sqrtf(t * t + v * v) - half;
    }
    const float ax = fabsf(u - 0.5f * len) - 0.5f * len, ay = fabsf(v) - half;
    const float ox = fmaxf(ax, 0.0f), oy = fmaxf(ay, 0.0f);
    return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(ax, ay), 0.0f);
}

float hem_ui_coverage(float d) {
    /* the distances are in device px, one px per px of screen (fwidth = 1) */
    const float c = 0.5f - d;
    return c < 0.0f ? 0.0f : (c > 1.0f ? 1.0f : c);
}

/* ------------------------------------------------------------------ the path it replaces */

void hem_ui_nk_convert_counts(struct nk_context *ctx, struct nk_draw_null_texture tex_null,
                              size_t *vertices, size_t *commands) {
    struct nk_draw_vertex_layout_element layout[] = {{NK_VERTEX_POSITION, NK_FORMAT_FLOAT, 0},
                                                     {NK_VERTEX_TEXCOORD, NK_FORMAT_FLOAT, 8},
                                                     {NK_VERTEX_COLOR, NK_FORMAT_R8G8B8A8, 16},
                                                     {NK_VERTEX_LAYOUT_END}};
    struct nk_convert_config cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.vertex_layout = layout;
    cfg.vertex_size = 20;
    cfg.vertex_alignment = 4;
    cfg.tex_null = tex_null;
    cfg.circle_segment_count = cfg.curve_segment_count = cfg.arc_segment_count = 22;
    cfg.global_alpha = 1.0f;
    cfg.shape_AA = cfg.line_AA = NK_ANTI_ALIASING_ON;
    struct nk_buffer c, v, i;
    nk_buffer_init_default(&c);
    nk_buffer_init_default(&v);
    nk_buffer_init_default(&i);
    nk_convert(ctx, &c, &v, &i, &cfg);
    *vertices = v.allocated / 20;
    size_t n = 0;
    const struct nk_draw_command *dc;
    nk_draw_foreach(dc, ctx, &c) {
        n += dc->elem_count > 0;
    }
    *commands = n;
    nk_buffer_free(&c);
    nk_buffer_free(&v);
    nk_buffer_free(&i);
}
