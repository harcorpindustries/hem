/*
 * A frame's UI draw data, made and checked before it reaches the GPU (DESIGN.md, "Rendering
 * the interface"). Nuklear's command list is walked here instead of through nk_convert: every
 * shape (rectangles and rounded rectangles, circles, lines, polylines, triangles, polygons,
 * curves and arcs, filled or stroked) becomes one quad per primitive whose fragment shader
 * (shaders/ui.wgsl) evaluates the shape's exact signed distance and covers each pixel from it,
 * so edges are smooth at any size with no facets; text and images keep the glyph atlas and
 * texture path. Curves and arcs are cut into straight pieces at the device's pixel size with
 * an error under HEM_UI_TESS_TOL px first, each piece then drawn with the same analytic edge.
 * No GPU code, so the unit tests run it without a device.
 */
#ifndef HEM_APP_UI_DRAWDATA_H
#define HEM_APP_UI_DRAWDATA_H

#include "app/nk.h"

#include <stddef.h>
#include <stdint.h>

/* the primitive a vertex belongs to: the fragment shader's distance function */
enum {
    HEM_UI_K_TEX = 0,    /* text, images and flat colour: texture times colour */
    HEM_UI_K_RBOX = 1,   /* rounded rectangle: a = centre, half size; b.x radius, b.y stroke */
    HEM_UI_K_CIRCLE = 2, /* circle: a.xy centre, a.z radius; b.y stroke */
    HEM_UI_K_SEG = 3,    /* line segment: a = ends; b.x half thickness, b.y round caps */
    HEM_UI_K_TRI = 4     /* triangle: a = two corners, b.xy the third, b.z its outer edges */
};

/* the largest distance a curve or arc may fall from its straight pieces, in device px */
#define HEM_UI_TESS_TOL 0.2f

typedef struct UiVertex {
    float pos[2]; /* framebuffer px */
    float uv[2];  /* texture coordinate (shapes: the atlas's white texel) */
    nk_byte col[4];
    float kind; /* HEM_UI_K_* */
    float a[4], b[4];
} UiVertex;

/* the renderer binds the index buffer as 32-bit (WGPUIndexFormat_Uint32) */
_Static_assert(sizeof(nk_draw_index) == 4, "nk.h must define NK_UINT_DRAW_INDEX");

/* one draw call: a run of indices with one scissor rectangle and one texture */
typedef struct HemUiCmd {
    uint32_t elem_count;
    struct nk_rect clip;
    int texture; /* nk_handle id: 0 the font atlas, 1.. the images */
} HemUiCmd;

/* the frame's draw data, kept from frame to frame (its arrays grow as needed) */
typedef struct HemUiMesh {
    UiVertex *v;
    nk_draw_index *i;
    HemUiCmd *c;
    size_t nv, ni, nc;
    size_t cv, ci, cc;
    int oom; /* an array could not grow: the frame is not drawn */
} HemUiMesh;

typedef struct HemUiDrawData {
    size_t vertices;    /* vertices made */
    size_t indices;     /* indices made */
    size_t commands;    /* draw calls (before the glass splits them) */
    size_t primitives;  /* quads */
    size_t vertices_up; /* vertices to upload: all of them, or as many as fit the cap */
    size_t drawable;    /* indices safe to draw: whole draw commands from the frame's start */
    int overflow;       /* some of the frame is not drawn (out of memory or over the cap) */
} HemUiDrawData;

void hem_ui_mesh_free(HemUiMesh *m);

/** Walk the frame's commands into `m` (cleared first) and decide what is safe to draw when
 *  neither buffer may exceed `max_bytes` (the device's largest buffer). `white_uv` is a
 *  texel of the font atlas that is opaque white. Out of memory draws nothing; over the cap,
 *  the draw commands that fit are drawn. Glass requests (nk_push_custom) are called with
 *  a draw list whose element_count is the number of indices before them. */
HemUiDrawData hem_ui_convert(struct nk_context *ctx, HemUiMesh *m, struct nk_vec2 white_uv,
                             uint64_t max_bytes);

/** Of `n_idx` indices into `n_vert` vertices, how many are safe to draw: the frame's draw
 *  commands are taken whole from the start while each lies within the indices and refers only
 *  to existing vertices. */
size_t hem_ui_drawable(const HemUiCmd *cmds, size_t n_cmds, const nk_draw_index *idx, size_t n_idx,
                       size_t n_vert);

/** Straight pieces for a cubic Bezier curve within `tol` px (Wang's formula). */
int hem_ui_bezier_pieces(const float p[8], float tol);
/** Straight pieces for an arc of radius `r` px through `sweep` radians within `tol` px. */
int hem_ui_arc_pieces(float r, float sweep, float tol);

/* The shapes' signed distances (negative inside), as shaders/ui.wgsl computes them, and the
 * pixel coverage made from one: for the unit tests. */
float hem_ui_sd_rbox(float px, float py, float cx, float cy, float hw, float hh, float r);
float hem_ui_sd_segment(float px, float py, const float ends[4], float half, int round_caps);
float hem_ui_coverage(float d);

/* Exact shapes at float precision: Nuklear's commands keep positions and thicknesses in whole
 * px, which suits rectangles (their edges stay on device pixels) but makes a small circle, a
 * moving switch knob or an icon's arc wobble. These take the same arguments as Nuklear's and
 * carry floats through its command buffer (as custom commands, read back by hem_ui_convert).
 * ui_widgets.c draws its round shapes, lines and icons with them. */
void hem_vec_fill_circle(struct nk_command_buffer *cv, struct nk_rect r, struct nk_color c);
void hem_vec_stroke_circle(struct nk_command_buffer *cv, struct nk_rect r, float thick,
                           struct nk_color c);
void hem_vec_stroke_line(struct nk_command_buffer *cv, float x0, float y0, float x1, float y1,
                         float thick, struct nk_color c);
void hem_vec_fill_triangle(struct nk_command_buffer *cv, float x0, float y0, float x1, float y1,
                           float x2, float y2, struct nk_color c);
void hem_vec_stroke_polyline(struct nk_command_buffer *cv, const float *pts, int n, float thick,
                             struct nk_color c);
void hem_vec_stroke_polygon(struct nk_command_buffer *cv, const float *pts, int n, float thick,
                            struct nk_color c);
void hem_vec_fill_polygon(struct nk_command_buffer *cv, const float *pts, int n, struct nk_color c);
/** Paths of any length are drawn whole: one longer than a record holds goes in several, each
 *  starting on the point the one before ended on. How many records an `n`-point path (closed:
 *  its first point again at the end) takes. */
int hem_vec_path_records(int n, int closed);
/** Shapes left out since start because a frame pushed more than the shapes' ring holds before
 *  it was converted (none in any frame the app draws; a test can check). */
long hem_vec_dropped(void);
/** Points of stroked paths taken for drawing since start (a closed path's first point counted
 *  again at its end; a point two records share, once): a path drawn whole adds its count. */
long hem_vec_stroked_points(void);

/** The largest corner radius any shape or glass layer is drawn with, in device px: HEM's
 *  8 px (HEM_UI_RADIUS_MAX, a user exception to Harc's larger radii) times the window's scale.
 *  A rounded rectangle's radius is held to it, and a circle larger than it is drawn as a
 *  square with that radius: only circles no larger stay round (status dots, small marks). */
void hem_ui_set_radius_cap(float px);
float hem_ui_radius_cap(void);

/** What nk_convert, the tessellating path this replaces, makes of the same frame with its
 *  22 segments per circle: vertices and draw commands, for comparison in the logs. */
void hem_ui_nk_convert_counts(struct nk_context *ctx, struct nk_draw_null_texture tex_null,
                              size_t *vertices, size_t *commands);

#endif
