/*
 * The widgets' side of the accessibility tree (a11y_tree.h): while the main window is built,
 * each widget adds a node for itself here, under a pane for the panel (nk window) it is in,
 * and asks whether a screen reader pressed it, set its value or stepped it. Off (and free)
 * when nothing reads the tree: the screen-reader switch is off and no agent asks for it.
 */
#ifndef HEM_APP_A11Y_UI_H
#define HEM_APP_A11Y_UI_H

#include "app/a11y_tree.h"
#include "app/nk.h"

/** One OS window's recorder: its trees and the hub its adapter reads. */
typedef struct HemA11yUi HemA11yUi;
HemA11yUi *hem_a11y_ui_new(HemA11yHub *hub);
void hem_a11y_ui_free(HemA11yUi *u);
HemA11yHub *hem_a11y_ui_hub(const HemA11yUi *u);

/** Start window `u`'s tree for the frame (`on` 0: the widgets add nothing). Takes the actions
 *  a screen reader queued: focus moves now, the rest wait for their widget in this frame. */
void hem_a11y_ui_begin(HemA11yUi *u, int on, const char *title, float w, float h);
/** Finish the frame's tree and publish it when it changed. 1 when it changed. */
int hem_a11y_ui_end(void);
/** Is the recorder on for the window being built? */
int hem_a11y_ui_on(void);
/** Window `u`'s last finished tree (tests and the accessibility check). */
const HemA11yTree *hem_a11y_ui_tree(const HemA11yUi *u);

/** For agents (MCP app_ui_tree, app_ui_act): the revisions of window `u`'s tree, kept from the
 *  first call on (NULL when out of memory); how many trees it has finished; and whether an
 *  action for `target` was taken by no widget in tree number `build` (a stale target, or a
 *  control that ignores that action). */
struct HemA11yRevs *hem_a11y_ui_revs(HemA11yUi *u);
long hem_a11y_ui_builds(const HemA11yUi *u);
int hem_a11y_ui_dropped(const HemA11yUi *u, uint64_t target, long build);

/** Pause and resume recording (the view windows and anything outside the main window). */
void hem_a11y_ui_pause(int paused);

/** A node for a control just registered with the focus ring (it takes that place in the Tab
 *  order and the focus state). `name` NULL or "" takes the label drawn just before it in the
 *  same panel. NULL when recording is off. */
HemA11yNode *hem_a11y_ui_control(struct nk_context *ctx, HemA11yRole role, const char *name,
                                 struct nk_rect r);
/** A node that takes no focus (a label, a status, a heading, an image). */
HemA11yNode *hem_a11y_ui_add(struct nk_context *ctx, HemA11yRole role, const char *name,
                             struct nk_rect r);
/** The name of the next unnamed control in the same panel, without a node of its own (a
 *  control whose label is not drawn next to it). */
void hem_a11y_ui_name_next(struct nk_context *ctx, const char *name);
/** A label: a node, and the name of the next unnamed control in the same panel. */
void hem_a11y_ui_label(struct nk_context *ctx, const char *text, struct nk_rect r);
/** Name the current panel's pane, or make it a dialog (sheets, questions). */
void hem_a11y_ui_pane(struct nk_context *ctx, HemA11yRole role, const char *name);
/** Open and close a container inside the current panel (a segmented control's group). */
HemA11yNode *hem_a11y_ui_open(struct nk_context *ctx, HemA11yRole role, const char *name,
                              struct nk_rect r);
void hem_a11y_ui_close(void);
/** Make `n` (a node added just now) the container of the nodes added next. */
void hem_a11y_ui_enter(const HemA11yNode *n);

/* ------------------------------------------------------------------ text alternatives */

/** One series of a plot: values (floats or doubles, every `stride`-th element) and their
 *  name and unit. */
typedef struct HemA11ySeries {
    const char *name;
    const char *unit; /* SI unit ("V/m", "Pa"), "dB", or "" */
    const float *yf;
    const double *yd;
    size_t stride; /* 0 or 1: contiguous */
    int n;
} HemA11ySeries;

#define HEM_A11Y_PLOT_SERIES 8
#define HEM_A11Y_TABLE_ROWS  12 /* rows of a plot's table (the data decimated evenly) */

/** A plot for screen readers: a title, the x axis (uniform x0 + i dx, or the values x) and its
 *  series. */
typedef struct HemA11yPlot {
    const char *title;
    const char *x_name, *x_unit;
    double x0, dx;
    const double *x;
    int ns;
    HemA11ySeries s[HEM_A11Y_PLOT_SERIES];
    const char *note; /* said after the summary ("each trace scaled to its peak") */
} HemA11yPlot;

/** The plot's text alternative (WCAG 2.2 SC 1.1.1): an image node whose description names
 *  the series, the axes with their units, the ranges and each series' peak and where it is,
 *  and under it a table of the data (HEM_A11Y_TABLE_ROWS rows, evenly spaced; File > Export
 *  has every point). */
void hem_a11y_ui_plot(struct nk_context *ctx, struct nk_rect r, const HemA11yPlot *p);
/** A picture described in words (a field plane, the 3D view). */
void hem_a11y_ui_image(struct nk_context *ctx, struct nk_rect r, const char *name,
                       const char *description);

/** Format `v` with its unit for a screen reader ("12.5 mV/m", "-20 dB", "3.2"). */
void hem_a11y_format(double v, const char *unit, char *out, size_t n);

/** 1 when a screen reader asked `n` for an action of `kind` this frame (taken, with its
 *  value in *out when out is not NULL). */
int hem_a11y_ui_take(const HemA11yNode *n, unsigned kind, HemA11yAction *out);

#endif
