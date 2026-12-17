/*
 * Undo / redo for scene edits, and the saved / applied markers behind the unsaved-changes
 * prompt and Revert. Each state is the scene's JSON text (hem_scene_to_json round-trips
 * exactly), so a step costs a few kilobytes and restoring is a parse.
 *
 * Edits are picked up by hem_history_track, which the app calls when the user is not in
 * the middle of an interaction: a drag on a value field becomes one step, not hundreds.
 */
#ifndef HEM_APP_HISTORY_H
#define HEM_APP_HISTORY_H

#include "hem/scene.h"

#define HEM_HISTORY_MAX 100

typedef struct HemHistory {
    char *undo[HEM_HISTORY_MAX]; /* oldest first */
    int n_undo;
    char *redo[HEM_HISTORY_MAX]; /* most recently undone last */
    int n_redo;
    char *cur;     /* the scene as last tracked */
    char *saved;   /* as last loaded or saved (unsaved changes when it differs from cur) */
    char *applied; /* as the grid was last built (Revert goes back here) */
} HemHistory;

/** Forget everything and start from `s` (a scene just loaded: saved and applied). */
void hem_history_reset(HemHistory *h, const HemScene *s);
void hem_history_free(HemHistory *h);

/** Record `s` as a new step if it differs from the last tracked state. Returns 1 when a
 *  step was added. Clears the redo list. */
int hem_history_track(HemHistory *h, const HemScene *s);

/** Replace *s with the previous (undo) or next (redo) state. Track first so pending edits
 *  become a step of their own. 0 on success, -1 when there is nothing to go to or the
 *  state cannot be restored. */
int hem_history_undo(HemHistory *h, HemScene *s);
int hem_history_redo(HemHistory *h, HemScene *s);
/** Go back to the last applied state, as one undoable step. */
int hem_history_revert(HemHistory *h, HemScene *s);

void hem_history_mark_saved(HemHistory *h);
/** Forget the saved state: the scene counts as unsaved (work recovered after a crash). */
void hem_history_mark_unsaved(HemHistory *h);
void hem_history_mark_applied(HemHistory *h);
int hem_history_unsaved(const HemHistory *h);
int hem_history_can_undo(const HemHistory *h);
int hem_history_can_redo(const HemHistory *h);

#endif
