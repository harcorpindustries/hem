/*
 * The UI's draw data without a GPU (src/app/ui_drawdata.h): Nuklear is built with 32-bit
 * vertex indices, a frame of thousands of markers and labels converts past 65 535 vertices
 * with every index in range (16-bit indices would wrap and join unrelated vertices into stray
 * triangles), and a frame over the buffer cap draws whole commands from its start that refer
 * only to vertices there are.
 */
#include "hem_test.h"

#include "app/ui_drawdata.h"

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

/* One frame like the slice view with the Rodin coil before the fix: `n` marker circles,
 * diamonds and names on one canvas. */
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
    struct nk_buffer cmds, verts, idx;
    nk_buffer_init_default(&cmds);
    nk_buffer_init_default(&verts);
    nk_buffer_init_default(&idx);
    struct nk_convert_config cfg;
    hem_ui_convert_config(&cfg, g_null, 22);
    frame(2638);
    const HemUiDrawData d = hem_ui_convert(&g_ctx, &cmds, &verts, &idx, &cfg, (uint64_t)1 << 30);
    printf("2638 markers: %zu vertices, %zu indices\n", d.vertices, d.indices);
    CHECK(d.convert == NK_CONVERT_SUCCESS);
    CHECK(!d.overflow);
    CHECK(d.vertices > 65535); /* past what 16-bit indices reach */
    CHECK(d.vertices_up == d.vertices);
    CHECK(d.drawable == d.indices);
    const nk_draw_index *ix = (const nk_draw_index *)nk_buffer_memory_const(&idx);
    size_t top = 0, out = 0;
    for (size_t i = 0; i < d.indices; ++i) {
        top = ix[i] > top ? ix[i] : top;
        out += ix[i] >= d.vertices;
    }
    CHECK(out == 0);
    CHECK(top == d.vertices - 1); /* the last vertex is reached: nothing wrapped */
    CHECK(hem_ui_drawable(&g_ctx, &cmds, ix, d.indices, d.vertices) == d.indices);

    /* over a cap: whole commands from the start, each within the vertices uploaded */
    const uint64_t cap = (uint64_t)40000 * sizeof(UiVertex);
    const HemUiDrawData c = hem_ui_convert(&g_ctx, &cmds, &verts, &idx, &cfg, cap);
    CHECK(c.convert == NK_CONVERT_SUCCESS);
    CHECK(c.overflow);
    CHECK(c.vertices_up == 40000);
    CHECK(c.drawable < c.indices);
    ix = (const nk_draw_index *)nk_buffer_memory_const(&idx);
    out = 0;
    for (size_t i = 0; i < c.drawable; ++i) {
        out += ix[i] >= c.vertices_up;
    }
    CHECK(out == 0);
    size_t at = 0;
    int boundary = c.drawable == 0;
    const struct nk_draw_command *cmd;
    nk_draw_foreach(cmd, &g_ctx, &cmds) {
        at += cmd->elem_count;
        boundary |= at == c.drawable;
    }
    CHECK(boundary); /* the cut falls between commands */
    nk_clear(&g_ctx);

    /* a small frame fits whole */
    frame(10);
    const HemUiDrawData s = hem_ui_convert(&g_ctx, &cmds, &verts, &idx, &cfg, cap);
    CHECK(!s.overflow && s.drawable == s.indices && s.indices > 0);
    nk_clear(&g_ctx);
    nk_buffer_free(&cmds);
    nk_buffer_free(&verts);
    nk_buffer_free(&idx);
}

int main(void) {
    if (setup() != 0) {
        fprintf(stderr, "could not set up Nuklear\n");
        return 1;
    }
    RUN_TEST(test_index_size);
    RUN_TEST(test_many_markers);
    nk_free(&g_ctx);
    nk_font_atlas_clear(&g_atlas);
    return TEST_EXIT();
}
