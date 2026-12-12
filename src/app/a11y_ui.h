/*
 * The widgets' side of the accessibility tree (a11y_tree.h): while the main window is built,
 * each widget adds a node for itself here, under a pane for the panel (nk window) it is in,
 * and asks whether a screen reader pressed it, set its value or stepped it. Off (and free)
 * when the screen-reader switch is off.
 */
#ifndef HEM_APP_A11Y_UI_H
#define HEM_APP_A11Y_UI_H

#include "app/a11y_tree.h"
#include "app/nk.h"

/** Start the frame's tree (`on` 0: the widgets add nothing). Takes the actions a screen
 *  reader queued: focus moves now, the rest wait for their widget in this frame. */
void hem_a11y_ui_begin(int on, const char *title, float w, float h);
/** Finish the frame's tree and publish it when it changed. 1 when it changed. */
int hem_a11y_ui_end(void);
/** Is the recorder on for the window being built? */
int hem_a11y_ui_on(void);
/** The last finished tree (tests and the accessibility check). */
const HemA11yTree *hem_a11y_ui_tree(void);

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

/** 1 when a screen reader asked `n` for an action of `kind` this frame (taken, with its
 *  value in *out when out is not NULL). */
int hem_a11y_ui_take(const HemA11yNode *n, unsigned kind, HemA11yAction *out);

#endif
