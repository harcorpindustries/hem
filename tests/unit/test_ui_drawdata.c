/*
 * The UI's draw data without a GPU (src/app/ui_drawdata.h).
 *
 * - Nuklear is built with 32-bit vertex indices, and a frame of thousands of markers and
 *   labels passes 65 535 vertices with every index in range (16-bit indices would wrap and
 *   join unrelated vertices into stray triangles).
 * - A frame over the buffer cap draws whole commands from its start that refer only to
 *   vertices there are.
 * - Shapes are one quad each, batched into few draw calls, against nk_convert's tessellation.
 * - The edges are exact: along curved edges (circles, rounded corners, capsules) the pixel
 *   coverage made from the signed distance puts the edge within 1/4 px of the true curve at
 *   every size, where 22 segments per circle are more than 1/4 px off past a 24 px radius;
 *   and the pieces curves and arcs are cut into stay within HEM_UI_TESS_TOL.
 */
#include "hem_test.h"

#include "app/ui_drawdata.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static struct nk_font_atlas g_atlas;
static struct nk_draw_null_texture g_null;
static struct nk_context g_ctx;

static int setup(void) {
    nk_font_atlas_init_default(&g_atlas);
    nk_font_atlas_begin(&g_atlas);
    struct nk_font *font = nk_font_atlas_add_default(&g_atlas, 13.0f, NULL);
    int w = 0, h = 0;
    if (!font || !nk_font_atlas_bake(&g_atlas, &w, &h, NK_FONT_ATLAS_RGBA32)) {
        return -1;
    }
    nk_font_atlas_end(&g_atlas, nk_handle_id(0), &g_null);
    return nk_init_default(&g_ctx, &font->handle) ? 0 : -1;
}

/* One frame like the slice view with the Rodin coil: `n` marker diamonds, circles and names
 * on one canvas. */
static void frame(int n) {
    if (nk_begin(&g_ctx, "view", nk_rect(0, 0, 1600, 900), NK_WINDOW_NO_SCROLLBAR)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(&g_ctx);
        const struct nk_user_font *f = g_ctx.style.font;
        char name[16];
        for (int i = 0; i < n; ++i) {
            const float x = 20.0f + (float)(i % 70) * 22.0f, y = 20.0f + (float)(i / 70) * 20.0f;
            const float pts[8] = {x, y - 6, x + 6, y, x, y + 6, x - 6, y};
            nk_stroke_polygon(cv, pts, 4, 1.5f, nk_rgba(255, 180, 0, 255));
            nk_stroke_circle(cv, nk_rect(x - 6, y - 6, 12, 12), 1.2f, nk_rgba(0, 220, 120, 255));
            snprintf(name, sizeof name, "w%d", i);
            nk_draw_text(cv, nk_rect(x + 9, y - 6, 60, f->height), name, (int)strlen(name), f,
                         nk_rgba(0, 0, 0, 0), nk_rgba(255, 180, 0, 255));
        }
    }
    nk_end(&g_ctx);
}

static void test_index_size(void) {
    CHECK(sizeof(nk_draw_index) == 4);
}

static void test_many_markers(void) {
    HemUiMesh m;
    memset(&m, 0, sizeof m);
    frame(5000);
    const HemUiDrawData d = hem_ui_convert(&g_ctx, &m, g_null.uv, (uint64_t)1 << 30);
    size_t nk_v = 0, nk_c = 0;
    hem_ui_nk_convert_counts(&g_ctx, g_null, &nk_v, &nk_c);
    printf("5000 markers: %zu vertices, %zu indices, %zu quads, %zu draw calls; nk_convert: %zu "
           "vertices, %zu draw calls\n",
           d.vertices, d.indices, d.primitives, d.commands, nk_v, nk_c);
    CHECK(!d.overflow);
    CHECK(d.vertices > 65535); /* past what 16-bit indices reach */
    CHECK(d.vertices == 4 * d.primitives && d.indices == 6 * d.primitives);
    CHECK(d.vertices < nk_v); /* fewer vertices than the tessellation */
    CHECK(d.commands <= 2);   /* one texture, one clip: batched */
    CHECK(d.vertices_up == d.vertices);
    CHECK(d.drawable == d.indices);
    size_t top = 0, out = 0;
    for (size_t i = 0; i < d.indices; ++i) {
        top = m.i[i] > top ? m.i[i] : top;
        out += m.i[i] >= d.vertices;
    }
    CHECK(out == 0);
    CHECK(top == d.vertices - 1); /* the last vertex is reached: nothing wrapped */
    CHECK(hem_ui_drawable(m.c, m.nc, m.i, d.indices, d.vertices) == d.indices);

    /* over a cap: whole commands from the start, each within the vertices uploaded */
    const uint64_t cap = (uint64_t)40000 * sizeof(UiVertex);
    const HemUiDrawData c = hem_ui_convert(&g_ctx, &m, g_null.uv, cap);
    CHECK(c.overflow);
    CHECK(c.vertices_up == 40000);
    CHECK(c.drawable < c.indices);
    out = 0;
    for (size_t i = 0; i < c.drawable; ++i) {
        out += m.i[i] >= c.vertices_up;
    }
    CHECK(out == 0);
    size_t at = 0;
    int boundary = c.drawable == 0;
    for (size_t k = 0; k < m.nc; ++k) {
        at += m.c[k].elem_count;
        boundary |= at == c.drawable;
    }
    CHECK(boundary); /* the cut falls between commands */
    nk_clear(&g_ctx);

    /* a small frame fits whole */
    frame(10);
    const HemUiDrawData s = hem_ui_convert(&g_ctx, &m, g_null.uv, cap);
    CHECK(!s.overflow && s.drawable == s.indices && s.indices > 0);
    nk_clear(&g_ctx);
    hem_ui_mesh_free(&m);
}

/* the edge a pixel row sees: where the coverage made from the distance crosses 1/2 along the
 * normal through a point of the true edge, found by bisection over +-2 px */
static double edge_error(float (*sd)(float, float, const float *), const float *shape, float ex,
                         float ey, float nx, float ny) {
    float lo = -2.0f, hi = 2.0f;
    for (int k = 0; k < 40; ++k) {
        const float mid = 0.5f * (lo + hi);
        const float c = hem_ui_coverage(sd(ex + nx * mid, ey + ny * mid, shape));
        if (c > 0.5f) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return fabs(0.5 * (lo + hi));
}

static float sd_circle(float x, float y, const float *s) {
    return hem_ui_sd_rbox(x, y, s[0], s[1], s[2], s[2], s[2]); /* a box as round as it is big */
}

static float sd_rbox(float x, float y, const float *s) {
    return hem_ui_sd_rbox(x, y, s[0], s[1], s[2], s[3], s[4]);
}

static float sd_capsule(float x, float y, const float *s) {
    return hem_ui_sd_segment(x, y, s, s[4], 1);
}

static void test_curved_edges(void) {
    double worst = 0.0;
    /* circles (a switch's knob, a slider's handle, a status dot) from 3 to 120 px */
    for (float r = 3.0f; r <= 120.0f; r *= 1.37f) {
        const float s[3] = {200.3f, 150.7f, r};
        for (int k = 0; k < 64; ++k) {
            const float a = 6.2831853f * (float)k / 64.0f;
            const float nx = cosf(a), ny = sinf(a);
            worst = fmax(worst, edge_error(sd_circle, s, s[0] + r * nx, s[1] + r * ny, nx, ny));
        }
    }
    /* rounded corners (buttons, fields, the switch's track) */
    for (float r = 2.0f; r <= 40.0f; r *= 1.5f) {
        const float s[5] = {100.0f, 80.0f, 60.0f, 20.0f + r, r};
        const float cx = s[0] + s[2] - r, cy = s[1] + s[3] - r; /* the corner's centre */
        for (int k = 0; k <= 16; ++k) {
            const float a = 1.5707963f * (float)k / 16.0f;
            const float nx = cosf(a), ny = sinf(a);
            worst = fmax(worst, edge_error(sd_rbox, s, cx + r * nx, cy + r * ny, nx, ny));
        }
    }
    /* a capsule's round cap (an icon's stroke end) */
    {
        const float s[5] = {10.0f, 10.0f, 40.0f, 25.0f, 1.6f};
        const float dx = 30.0f / sqrtf(30.0f * 30.0f + 15.0f * 15.0f);
        const float dy = 15.0f / sqrtf(30.0f * 30.0f + 15.0f * 15.0f);
        for (int k = -8; k <= 8; ++k) {
            const float a = 1.5707963f * (float)k / 8.0f;
            const float nx = dx * cosf(a) - dy * sinf(a), ny = dx * sinf(a) + dy * cosf(a);
            worst =
                fmax(worst, edge_error(sd_capsule, s, s[2] + s[4] * nx, s[3] + s[4] * ny, nx, ny));
        }
    }
    printf("curved edges: the drawn edge within %.4f px of the true one\n", worst);
    CHECK(worst < 0.25);
    /* what it replaces: 22 segments per circle fall r (1 - cos(pi / 22)) inside the curve */
    const double sag = 48.0 * (1.0 - cos(3.14159265358979 / 22.0));
    printf("  (22 segments on a 48 px circle: %.3f px off)\n", sag);
    CHECK(sag > 0.25);
}

static void test_tessellation(void) {
    /* arcs and curves are cut into pieces within the tolerance at every size */
    for (float r = 1.0f; r <= 2000.0f; r *= 1.7f) {
        const int n = hem_ui_arc_pieces(r, 6.2831853f, HEM_UI_TESS_TOL);
        const double sag = r * (1.0 - cos(3.14159265358979 / n));
        CHECK(sag <= HEM_UI_TESS_TOL + 1e-4);
    }
    const float p[8] = {0.0f, 0.0f, 300.0f, -200.0f, 500.0f, 400.0f, 800.0f, 0.0f};
    const int n = hem_ui_bezier_pieces(p, HEM_UI_TESS_TOL);
    double worst = 0.0;
    for (int k = 0; k < n; ++k) {
        /* the curve's furthest point from each chord, sampled */
        float c0[2], c1[2];
        for (int e = 0; e < 2; ++e) {
            const float t = (float)(k + e) / (float)n, u = 1.0f - t;
            c0[0] = e ? c0[0] : 0.0f;
            const float x =
                u * u * u * p[0] + 3 * u * u * t * p[2] + 3 * u * t * t * p[4] + t * t * t * p[6];
            const float y =
                u * u * u * p[1] + 3 * u * u * t * p[3] + 3 * u * t * t * p[5] + t * t * t * p[7];
            if (e) {
                c1[0] = x;
                c1[1] = y;
            } else {
                c0[0] = x;
                c0[1] = y;
            }
        }
        for (int j = 1; j < 16; ++j) {
            const float t = ((float)k + (float)j / 16.0f) / (float)n, u = 1.0f - t;
            const float x =
                u * u * u * p[0] + 3 * u * u * t * p[2] + 3 * u * t * t * p[4] + t * t * t * p[6];
            const float y =
                u * u * u * p[1] + 3 * u * u * t * p[3] + 3 * u * t * t * p[5] + t * t * t * p[7];
            const float dx = c1[0] - c0[0], dy = c1[1] - c0[1];
            const double d =
                fabs((double)(dx * (y - c0[1]) - dy * (x - c0[0]))) / sqrt(dx * dx + dy * dy);
            worst = fmax(worst, d);
        }
    }
    printf("a cubic in %d pieces: within %.3f px\n", n, worst);
    CHECK(worst <= HEM_UI_TESS_TOL + 1e-3);
}

int main(void) {
    if (setup() != 0) {
        fprintf(stderr, "could not set up Nuklear\n");
        return 1;
    }
    RUN_TEST(test_index_size);
    RUN_TEST(test_many_markers);
    RUN_TEST(test_curved_edges);
    RUN_TEST(test_tessellation);
    nk_free(&g_ctx);
    nk_font_atlas_clear(&g_atlas);
    return TEST_EXIT();
}
