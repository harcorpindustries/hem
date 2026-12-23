/*
 * The Sketch view (DESIGN.md, "Sketcher"; docs/suite/cad.md, "The app: placement of the
 * Sketcher"): a working-area view, view mode HEM_VIEW_SKETCH, whose tab is there while
 * Modelling is on; with no sketch open it shows the Start a sketch card. With one open it looks
 * straight at the sketch plane with a grid, pans and zooms (no orbit), and draws nothing over
 * the view but the sketch, its constraint glyphs and dimensions, and the snapping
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
    HEM_SKT_DIMENSION, /* click a line, circle or arc, or two points: its dimension */
    HEM_SKT_TRIM,      /* click the piece of a curve to cut away */
    HEM_SKT_EXTEND,    /* click near the end of a line or arc */
    HEM_SKT_SPLIT,     /* click where a curve is cut in two */
    HEM_SKT_COUNT
} HemSketchTool;

/* What typed keys go to in the Sketch view. */
enum {
    HEM_SKE_NONE = 0,
    HEM_SKE_DRAW, /* exact values while drawing: length and angle, width and height, radius */
    HEM_SKE_DIM,  /* a dimension's value, edited in place */
    HEM_SKE_VALUE /* the value an editing tool asks for (offset distance, fillet radius ...) */
};

/* The menus over the Sketch view. */
enum { HEM_SKM_NONE = 0, HEM_SKM_EDIT, HEM_SKM_CONSTRAIN, HEM_SKM_MORE, HEM_SKM_CONTEXT };

/* Keys typed into the Sketch view's value fields (a dimension's value, exact values while
 * drawing): called before the app's focus keys. 1 when the key was used. */
int hem_sketch_view_entry_key(struct App *app, int key, int mods);
/* The Sketch view for agents (app_control): choose a tool by name ("line"; 0, or -1), click
 * a point of the plane (m) on the next frame, press a key by name ("L", "Enter", "Tab",
 * "Escape", "?") or type text into the value fields. */
int hem_sketch_tool_by_name(struct App *app, const char *name);
void hem_sketch_agent_click(struct App *app, double u, double v);
int hem_sketch_agent_key(struct App *app, const char *name);
void hem_sketch_agent_type(struct App *app, const char *text);
/* Agents: a box selection from (u0, v0) to (u1, v1) in the plane (left to right takes what is
 * inside, right to left what it crosses; `add` keeps the selection), and the right-click menu
 * at (u, v), as the pointer would do them, on the next frame. */
void hem_sketch_agent_box(struct App *app, const double uv[4], int add);
void hem_sketch_agent_context(struct App *app, double u, double v);
/* The editing tools, for the Tools tab: how many, a tool's title and key, whether it takes the
 * selection, and choose it as the Edit menu does. */
int hem_sketch_edit_count(void);
const char *hem_sketch_edit_title(int i);
const char *hem_sketch_edit_key(int i);
int hem_sketch_edit_fits(struct App *app, int i);
void hem_sketch_edit_pick(struct App *app, int i);
/* A sketch is open in the main window's Sketch view while the run goes: the run keeps to
 * the drag's frame budget (sim.h), so sketching stays smooth, and the Simulation panel says
 * so. */
int hem_sketch_slows_run(const struct App *app);
/* The view's state for agents: tool, hint, picks, typed values, menu, sketch state. */
struct cJSON;
void hem_sketch_view_state(const struct App *app, struct cJSON *out);

/* Open a sketch (id or name) in the Sketch view of the window being built; 0, or -1 when
 * there is no such sketch. Finish returns to the view shown before. */
int hem_sketch_edit(struct App *app, const char *sketch);
void hem_sketch_finish(struct App *app);
/* New sketch: sketch.create on `plane` (XY, YZ, ZX or a plane datum; one undo step, as the
 * Tools tab and MCP run it), then the new sketch opens in the Sketch view. 0, or -1 (a notice
 * says why). The Sketch view's empty state, Insert > New sketch and the Scene panel's Insert
 * list use it. */
int hem_sketch_new(struct App *app, const char *plane);
/* The scene tree's dashed New sketch row, under the Sketches (Modelling): makes a sketch on XY
 * and opens it, as Insert > New sketch does. 1 when it was chosen. */
int hem_sketch_new_row(struct App *app);
/* The Sketcher's Tools tab hooks (tools_tab.c): New sketch opens what it made. */
const struct HemAppTool *hem_sketch_app_tools(int *count);
/* "Sketch · Sketch1": the view's title ("Sketch" with none open). */
const char *hem_sketch_view_title(const struct App *app);
/* The sketch being edited is still there (its view closes when it is gone). */
int hem_sketch_editing(const struct App *app);

/* Draw the view (and handle the pointer) inside `area` of the results window. */
void hem_sketch_view_draw(struct App *app, struct nk_rect area);
/* A key in the Sketch view, before the app's own shortcuts: 1 when it was used. */
int hem_sketch_view_key(struct App *app, int key, int mods);
/* The sketches as curves on their planes in the 3D view (marks over the image). */
void hem_sketch_marks_3d(struct App *app);

/* A zoom (pixels per metre) within what the view allows: 1e-3 to 1e12. */
double hem_sketch_zoom_clamp(double ppm);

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
