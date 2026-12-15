#include "app/ui_drawdata.h"

#include <string.h>

void hem_ui_convert_config(struct nk_convert_config *cfg, struct nk_draw_null_texture tex_null,
                           unsigned segments) {
    static const struct nk_draw_vertex_layout_element layout[] = {
        {NK_VERTEX_POSITION, NK_FORMAT_FLOAT, offsetof(UiVertex, pos)},
        {NK_VERTEX_TEXCOORD, NK_FORMAT_FLOAT, offsetof(UiVertex, uv)},
        {NK_VERTEX_COLOR, NK_FORMAT_R8G8B8A8, offsetof(UiVertex, col)},
        {NK_VERTEX_LAYOUT_END}};
    memset(cfg, 0, sizeof *cfg);
    cfg->vertex_layout = layout;
    cfg->vertex_size = sizeof(UiVertex);
    cfg->vertex_alignment = _Alignof(UiVertex);
    cfg->tex_null = tex_null;
    cfg->circle_segment_count = segments;
    cfg->curve_segment_count = segments;
    cfg->arc_segment_count = segments;
    cfg->global_alpha = 1.0f;
    cfg->shape_AA = NK_ANTI_ALIASING_ON;
    cfg->line_AA = NK_ANTI_ALIASING_ON;
}

size_t hem_ui_drawable(const struct nk_context *ctx, const struct nk_buffer *cmds,
                       const nk_draw_index *idx, size_t n_idx, size_t n_vert) {
    size_t at = 0;
    const struct nk_draw_command *cmd;
    nk_draw_foreach(cmd, ctx, cmds) {
        const size_t n = cmd->elem_count;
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

HemUiDrawData hem_ui_convert(struct nk_context *ctx, struct nk_buffer *cmds,
                             struct nk_buffer *verts, struct nk_buffer *idx,
                             const struct nk_convert_config *cfg, uint64_t max_bytes) {
    HemUiDrawData d;
    memset(&d, 0, sizeof d);
    nk_buffer_clear(cmds);
    nk_buffer_clear(verts);
    nk_buffer_clear(idx);
    d.convert = nk_convert(ctx, cmds, verts, idx, cfg);
    /* what was written (`allocated`), not the capacity (nk_buffer_total) */
    d.vertices = verts->allocated / sizeof(UiVertex);
    d.indices = idx->allocated / sizeof(nk_draw_index);
    if (d.convert != NK_CONVERT_SUCCESS) {
        /* out of memory part way: what was written cannot be trusted, draw none of it */
        d.overflow = 1;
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
    d.drawable = hem_ui_drawable(ctx, cmds, (const nk_draw_index *)nk_buffer_memory_const(idx),
                                 d.indices < imax ? d.indices : imax, d.vertices_up);
    return d;
}
