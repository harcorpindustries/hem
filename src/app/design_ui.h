/*
 * The design in the app (docs/suite/cad.md, "The app: placement of the Sketcher"; DESIGN.md,
 * "Sketcher"): the Design group of the scene tree (Variables, Datums, Sketches), their pages
 * in Properties, and the design tools (variable, datum and sketch operators) listed by
 * relevance to the selection with their parameters in the panel. Every change is a document
 * operator (src/cad/sketch_ops.c) run through hem_inspect_op, so the app and MCP edit alike.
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
    /* the toolbar and guidance (DESIGN.md "Sketcher"; sketch_view.c) */
    int entry;               /* what typed keys go to: HEM_SKE_* (sketch_view.h), 0 nothing */
    int entry_field;         /* the field with the keys (0 or 1) */
    int entry_commit;        /* Enter was pressed: the next frame applies the typed values */
    char entry_text[2][64];  /* what is typed in each field ("": the live value) */
    char entry_target[48];   /* the dimension edited in place, or the editing operator waiting */
    float entry_x, entry_y;  /* where the in-place field sits (window px) */
    char hover_con[17];      /* the constraint whose badge or value the pointer is on */
    char made[2][17];        /* the curves the tool's last addition made (a rectangle: two
                                sides) */
    int menu;                /* the menu open over the view: HEM_SKM_* */
    int help;                /* the shortcut sheet is open */
    char hint[200];          /* the hint line as shown (agents read it) */
    int click_pending;       /* an agent's click in the plane, done on the next frame */
    double click_u, click_v; /* ... where (m) */
    double live_u, live_v;   /* the pointer in the plane the last time it was over the view */
    double chip_time;        /* when a dimension's value was last clicked (double click) */
    char chip_con[17];       /* ... which */
    /* direct manipulation (DESIGN.md "Sketcher") */
    int box;                /* a selection box is being dragged from (press_x, press_y) */
    int drag_curve;         /* the drag holds a curve (drag names it), not a point */
    double grab_u, grab_v;  /* where the curve was grabbed, in the plane (m) */
    int solve_skip;         /* frames a slow drag solve lets pass before the next one */
    int solving;            /* the last drag solve went past its budget ("Solving...") */
    double solve_ms;        /* how long the last drag solve took */
    long curve_points[2];   /* last frame: the solid curves' tessellated points, and how many
                             * of them were drawn (the same, as no path is cut) */
    int grid_off;           /* the grid is hidden (G) */
    float menu_x, menu_y;   /* where the right-click menu opened (window px) */
    double menu_u, menu_v;  /* ... in the plane (m) */
    int agent_box;          /* an agent's box selection for the next frame */
    double agent_box_uv[4]; /* ... its corners in the plane (m), first to second */
    int agent_context;      /* an agent's right click for the next frame */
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

/* While a sketch is open in the Sketch view, its tools in the toolbar's groups: Draw;
 * Constrain, what takes the selection first; Edit, what takes it first (the Tools tab and the
 * design tools under Properties show them). */
void hem_design_sketch_groups(struct App *app);
/* Does a constraint of `kind` (HemSkCon) take the picked geometry? Add it (0, or -1 with the
 * reason in the design message). Its title ("Horizontal") and its key in the Sketch view. */
int hem_design_con_fits(struct App *app, int kind);
int hem_design_constrain(struct App *app, int kind);
const char *hem_design_con_title(int kind);
const char *hem_design_con_key(int kind);
/* A constraint tool's key on the picked geometry (the Sketch view): 1 when the key is one. */
int hem_design_constraint_key(struct App *app, int key, int shift);
/* Run a design operator with `params` (taken: deleted). 0, or -1 with the reason in the
 * design message. *result (may be NULL) gets the operator's report. */
int hem_design_op(struct App *app, const char *op, cJSON *params, cJSON **result);
/* The selection as document paths (the Tools tab's relevance): up to max of them written to
 * paths (each up to 96 bytes). */
int hem_design_selection_paths(const struct App *app, char paths[][96], int max);

#endif
