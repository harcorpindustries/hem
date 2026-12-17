/* Nuklear configuration shared by every translation unit that uses it. */
#ifndef HEM_APP_NK_H
#define HEM_APP_NK_H

#define NK_INCLUDE_FIXED_TYPES
#define NK_INCLUDE_STANDARD_IO
#define NK_INCLUDE_STANDARD_VARARGS
#define NK_INCLUDE_DEFAULT_ALLOCATOR
#define NK_INCLUDE_VERTEX_BUFFER_OUTPUT
#define NK_INCLUDE_FONT_BAKING
#define NK_INCLUDE_DEFAULT_FONT
#define NK_MAX_FLOAT_PRECISION 4 /* property editors show e.g. 0.0025 S/m */
/* 32-bit vertex indices: a frame with thousands of view markers passes 65 535 vertices, and
 * 16-bit indices would wrap and join unrelated vertices into stray triangles. Defined here,
 * so the implementation (nk_impl.c) and every user see the same nk_draw_index. */
#define NK_UINT_DRAW_INDEX
#include <nuklear.h>

#endif
