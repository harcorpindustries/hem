/*
 * Structures view: the scene's structures module (struct), run as part of its world
 * (world_run.h), on a plane of cells. A colour map of one quantity (the displacement's
 * magnitude or a component, the von Mises stress, a stress component or the yield ratio) with
 * the void in the well's colour and a colour bar, optionally on the deformed shape (the plane's
 * cells moved by their in-plane displacement times a magnification, over the undeformed
 * outline), and a side bar with the module's report: the analysis, the energy, the steps or
 * solves, the largest displacement and von Mises stress, and for a modal analysis the natural
 * frequencies with the mode shown. The mode shown is the scene's mode_shown: picking one is an
 * edit of the document (undoable). Exports the plane as CSV.
 */
#ifndef HEM_APP_STRUCT_VIEW_H
#define HEM_APP_STRUCT_VIEW_H

#include "app/struct_model.h"

#define HEM_STV_WINDOWS 4  /* windows that can show the view at once */
#define HEM_STV_MODES   50 /* modes listed (the most mode_shown takes) */

typedef struct HemStructView {
    char quantity[24];    /* a key of struct_model.h's quantities */
    int axis;             /* normal of the plane: 0 x, 1 y, 2 z; -1 the thinnest axis */
    double position;      /* m along the axis; NAN: the middle */
    double range[2];      /* colour scale; range[1] <= range[0]: automatic */
    int deformed;         /* draw the deformed shape */
    double magnification; /* of the displacements drawn; 0: automatic */
    /* what the last frame showed (for the agent's state and the hover readout) */
    double shown_lo, shown_hi;
    char shown_unit[32];
    double shown_position;
    int shown_axis;
    double shown_magnification;
    /* the plane's picture in each window's renderer that showed it */
    const void *img_owner[HEM_STV_WINDOWS];
    int img_id[HEM_STV_WINDOWS];
} HemStructView;

struct App;
struct nk_rect;
struct cJSON;

/** Default settings; stv must be zeroed (or initialised) before the first call. */
void hem_struct_init(HemStructView *stv);
/** Draw the view in `area` of the results window. */
void hem_struct_draw(struct App *app, struct nk_rect area);
/** The first structures module of the app's world (its name, or NULL), and its state. */
const char *hem_struct_module_name(struct App *app);
void *hem_struct_module_state(struct App *app);
/** Show the mode the scene names (its mode_shown) when the module shows another one. */
void hem_struct_sync(struct App *app);
/** Show mode `mode` (1 the lowest): sets the scene's mode_shown (an undo step) and the module's
 *  fields. 0, or -1 with a message. */
int hem_struct_pick_mode(struct App *app, int mode, char *err, size_t n);
/** The plane shown, as CSV (x, y, z in m, the quantity, the displacement). 0 on success. */
int hem_struct_export(struct App *app, const char *path);
/** The view's settings and what it shows, for the agent link's state (view.structures). */
void hem_struct_state(struct App *app, struct cJSON *out);

#endif
