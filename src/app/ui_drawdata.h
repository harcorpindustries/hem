/*
 * A frame's Nuklear draw data, made and checked before it reaches the GPU: the vertex layout
 * and convert settings of the UI renderer, and how much of the converted data is safe to
 * draw. No GPU code, so the unit tests run it without a device.
 */
#ifndef HEM_APP_UI_DRAWDATA_H
#define HEM_APP_UI_DRAWDATA_H

#include "app/nk.h"

#include <stddef.h>
#include <stdint.h>

typedef struct UiVertex {
    float pos[2];
    float uv[2];
    nk_byte col[4];
} UiVertex;

/* the renderer binds the index buffer as 32-bit (WGPUIndexFormat_Uint32) */
_Static_assert(sizeof(nk_draw_index) == 4, "nk.h must define NK_UINT_DRAW_INDEX");

typedef struct HemUiDrawData {
    nk_flags convert;   /* nk_convert's result (NK_CONVERT_SUCCESS or NK_CONVERT_* flags) */
    size_t vertices;    /* vertices converted */
    size_t indices;     /* indices converted */
    size_t vertices_up; /* vertices to upload: all of them, or as many as fit the cap */
    size_t drawable;    /* indices safe to draw: whole draw commands from the frame's start */
    int overflow;       /* some of the frame is not drawn (convert failed or over the cap) */
} HemUiDrawData;

/** The renderer's convert settings: its vertex layout, anti-aliased shapes and lines, and
 *  `segments` segments for circles, curves and arcs. */
void hem_ui_convert_config(struct nk_convert_config *cfg, struct nk_draw_null_texture tex_null,
                           unsigned segments);

/** Convert the frame's commands into cmds / verts / idx (cleared first) and decide what is
 *  safe to draw when neither buffer may exceed `max_bytes` (the device's largest buffer).
 *  A failed convert draws nothing; over the cap, the draw commands that fit are drawn. */
HemUiDrawData hem_ui_convert(struct nk_context *ctx, struct nk_buffer *cmds,
                             struct nk_buffer *verts, struct nk_buffer *idx,
                             const struct nk_convert_config *cfg, uint64_t max_bytes);

/** Of `n_idx` indices into `n_vert` vertices, how many are safe to draw: the frame's draw
 *  commands are taken whole from the start while each lies within the indices and refers only
 *  to existing vertices. */
size_t hem_ui_drawable(const struct nk_context *ctx, const struct nk_buffer *cmds,
                       const nk_draw_index *idx, size_t n_idx, size_t n_vert);

#endif
