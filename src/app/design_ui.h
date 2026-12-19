/*
 * The design in the app (docs/suite/cad.md, "The app: placement of the Sketcher"; DESIGN.md,
 * "Sketcher"): the Design group of the scene tree (Variables, Datums, Sketches), their pages
 * in Properties, and the design tools (variable, datum and sketch operators) listed by
 * relevance to the selection with their parameters in the panel. Every change is a document
 * operator (src/cad/sketch_ops.c) run through hem_inspect_run, so the app and MCP edit alike.
 */
#ifndef HEM_APP_DESIGN_UI_H
#define HEM_APP_DESIGN_UI_H

#include <cJSON.h>
#include <stddef.h>

struct App;

#define HEM_DESIGN_MAX_PICKS 64
#define HEM_DESIGN_FORM_MAX  16

typedef struct HemDesignUi {
    char sketch[17];                      /* id of the sketch whose entities are picked ("" none) */
    char picks[HEM_DESIGN_MAX_PICKS][17]; /* picked entities of that sketch (ids) */
    int n_picks;
    char constraint[17]; /* the constraint picked in its list ("" none) */
    int show_free;       /* Show free points */
    /* the tool whose parameters are open, and its form: one text per parameter */
    char tool[48];
    char form[HEM_DESIGN_FORM_MAX][256];
    int form_on[HEM_DESIGN_FORM_MAX]; /* booleans */
    /* the text field being edited (its key), so typing is kept until Enter or leaving it */
    char edit_key[160];
    char edit_buf[512];
    char message[256]; /* the last design operator's refusal, or "" */
    /* the Sketch view (sketch_view.c) */
    char editing[17];      /* the sketch open in the Sketch view ("" none) */
    int prev_view;         /* the view mode Finish sketch goes back to */
    double cx, cy, ppm;    /* the view's centre in the plane (m) and pixels per metre (0: fit) */
    int draw_tool;         /* HemSketchTool */
    int construction;      /* new geometry is construction geometry */
    double clicks[64][2];  /* the tool's clicks so far, snapped */
    int click_snap[64];    /* the snap of each (HemSnapKind) */
    char click_on[64][17]; /* what it snapped to: a point or curve id ("" none) */
    int click_axis[64];    /* aligned: 0 level with, 1 above or below the point it names */
    char click_ref[64][17];
    int n_clicks;
    char drag[17];        /* the point being dragged ("" none) */
    int pressed, panning; /* the left button went down in the view; the view is being panned */
    double press_x, press_y, last_x, last_y;
    /* a scripted pointer for the self test (--sketch-test): used instead of the mouse */
    int fake, fake_down;
    double fake_x, fake_y;
} HemDesignUi;

/** sel_index of HEM_SEL_DESIGN: a list (0 variables, 1 datums, 2 sketches) and its item
 *  (-1: the list itself). */
static inline int hem_design_sel(int list, int item) {
    return list + 3 * (item + 1);
}
static inline int hem_design_sel_list(int index) {
    return index % 3;
}
static inline int hem_design_sel_item(int index) {
    return index / 3 - 1;
}

/* The Design group of the scene tree (after the World group). */
void hem_design_tree(struct App *app);
/* Properties of the selected design item. */
void hem_design_properties(struct App *app);
/* The Properties title for it ("width", "Sketch1"); "" when none. */
const char *hem_design_selection_name(const struct App *app, char *buf, size_t size);
/* The design tools: operators of the variable, datum and sketch categories, ranked by
 * relevance to the selection, each with its name, description and shortcut; the one chosen
 * opens its parameters, drawn from its option set, with a Run button. */
void hem_design_tools(struct App *app);

/* A constraint tool's key on the picked geometry (the Sketch view): 1 when the key is one. */
int hem_design_constraint_key(struct App *app, int key, int shift);
/* Run a design operator with `params` (taken: deleted). 0, or -1 with the reason in the
 * design message. *result (may be NULL) gets the operator's report. */
int hem_design_op(struct App *app, const char *op, cJSON *params, cJSON **result);
/* The selection as document paths (the Tools tab's relevance): up to max of them written to
 * paths (each up to 96 bytes). */
int hem_design_selection_paths(const struct App *app, char paths[][96], int max);

#endif
