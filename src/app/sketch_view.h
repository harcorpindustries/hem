/*
 * The Sketch view (DESIGN.md, "Sketcher"; docs/suite/cad.md, "The app: placement of the
 * Sketcher"): a working-area view, view mode HEM_VIEW_SKETCH, that appears while a sketch is
 * open. It looks straight at the sketch plane with a grid, pans and zooms (no orbit), and draws
 * nothing over the view but the sketch, its constraint glyphs and dimensions, and the snapping
 * cues. The drawing tools (sketch_tools.c) place geometry with the pointer through the snapping
 * of src/cad/snap.c, and every change is a document operator.
 */
#ifndef HEM_APP_SKETCH_VIEW_H
#define HEM_APP_SKETCH_VIEW_H

#include "app/nk.h"

struct App;

#define HEM_VIEW_SKETCH 8 /* view_mode of the Sketch view */

typedef enum HemSketchTool {
    HEM_SKT_SELECT = 0, /* pick, and drag points */
    HEM_SKT_POINT,
    HEM_SKT_LINE,
    HEM_SKT_POLYLINE, /* clicks until Enter, Esc or a click on the first point */
    HEM_SKT_ARC,      /* centre, start, end */
    HEM_SKT_CIRCLE,   /* centre, a point on it */
    HEM_SKT_ELLIPSE,  /* centre, end of the major semi-axis, a point on it */
    HEM_SKT_SPLINE,   /* control points until Enter */
    HEM_SKT_RECTANGLE,
    HEM_SKT_COUNT
} HemSketchTool;

/* Open a sketch (id or name) in the Sketch view of the window being built; 0, or -1 when
 * there is no such sketch. Finish returns to the view shown before. */
int hem_sketch_edit(struct App *app, const char *sketch);
void hem_sketch_finish(struct App *app);
/* "Sketch · Sketch1": the view's title. */
const char *hem_sketch_view_title(const struct App *app);
/* The sketch being edited is still there (its view closes when it is gone). */
int hem_sketch_editing(const struct App *app);

/* Draw the view (and handle the pointer) inside `area` of the results window. */
void hem_sketch_view_draw(struct App *app, struct nk_rect area);
/* A key in the Sketch view, before the app's own shortcuts: 1 when it was used. */
int hem_sketch_view_key(struct App *app, int key, int mods);
/* The sketches as curves on their planes in the 3D view (marks over the image). */
void hem_sketch_marks_3d(struct App *app);

/* Choose a drawing tool (HEM_SKT_*); its clicks start again. */
void hem_sketch_set_tool(struct App *app, int tool);
const char *hem_sketch_tool_name(int tool);
const char *hem_sketch_tool_key(int tool);
const char *hem_sketch_tool_help(int tool);

/* hem --sketch-test: a scripted pointer draws a rectangle, constrains it to fully defined,
 * adds a conflicting length and undoes it. Called each frame; the failures, once, at the
 * end. */
int hem_sketch_self_test(struct App *app, long frame);

#endif
