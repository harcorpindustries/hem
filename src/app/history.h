/*
 * Undo / redo for scene edits, and the saved / applied markers behind the unsaved-changes
 * prompt and Revert. The steps are the document history (doc/doc.h, HemDocHistory) that hem-mcp
 * keeps too: each step is a pair of merge patches with a label, so a step costs what it
 * changed, not a copy of the scene, and the history is held within a budget in bytes
 * (Settings > Projects, 256 MiB by default) instead of a count of steps.
 *
 * Edits are picked up by hem_history_track, which the app calls when the user is not in
 * the middle of an interaction: a drag on a value field becomes one step, not hundreds. A
 * step is labelled from what changed ("Set world end time"), or by the operator that made it
 * when the caller says so first (hem_history_note), as MCP edits of the app's scene do.
 */
#ifndef HEM_APP_HISTORY_H
#define HEM_APP_HISTORY_H

#include "hem/scene.h"

#include <stddef.h>

struct cJSON;
struct HemDocHistory;

typedef struct HemHistory {
    struct HemDocHistory *steps; /* the undo steps (made on first use) */
    size_t budget;               /* bytes (0: HEM_DOC_HISTORY_BUDGET) */
    char *cur;                   /* the scene as last tracked */
    struct cJSON *cur_doc;       /* the same, parsed: the next step's "before" */
    char *saved;   /* as last loaded or saved (unsaved changes when it differs from cur) */
    char *applied; /* as the grid was last built (Revert goes back here) */
    /* what the next step is, when the caller knows (hem_history_note) */
    char note_label[96];
    char note_site[32];
    struct cJSON *note_calls;
} HemHistory;

/** Forget everything and start from `s` (a scene just loaded: saved and applied). */
void hem_history_reset(HemHistory *h, const HemScene *s);
void hem_history_free(HemHistory *h);

/** Record `s` as a new step if it differs from the last tracked state. Returns 1 when a
 *  step was added. Clears the redo list. */
int hem_history_track(HemHistory *h, const HemScene *s);
/** Say what the next tracked step is: its label, the operator calls that make it ([{op,
 *  params}], copied; NULL: none) and its site ("mcp"). Kept until that step is tracked. */
void hem_history_note(HemHistory *h, const char *label, const struct cJSON *calls,
                      const char *site);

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
/** 1 when the scene as last tracked is the one the grid was built from. */
int hem_history_at_applied(const HemHistory *h);
int hem_history_can_undo(const HemHistory *h);
int hem_history_can_redo(const HemHistory *h);
/** The label of the step Undo or Redo would take ("Add object plate"), or NULL. */
const char *hem_history_undo_label(const HemHistory *h);
const char *hem_history_redo_label(const HemHistory *h);

/** The memory budget in bytes (0: the default); what no longer fits is folded at once. */
void hem_history_set_budget(HemHistory *h, size_t bytes);
/** The steps as MCP `history` answers them (caller deletes). */
struct cJSON *hem_history_summary(const HemHistory *h);
/** The steps as the .hem chunk history.json keeps them, the oldest left out past max_bytes
 *  (0: no limit; caller deletes). */
struct cJSON *hem_history_save(const HemHistory *h, size_t max_bytes);
/** Take the steps of a saved history whose current scene is `s` (a project just opened);
 *  refused when they do not lead to `s`. 0, or -1 with the reason. */
int hem_history_load(HemHistory *h, const struct cJSON *saved, const HemScene *s, char *err,
                     size_t err_size);

#endif
