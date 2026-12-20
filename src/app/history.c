#include "app/history.h"

#include "doc/doc.h"

#include <cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *dup_str(const char *s) {
    if (!s) {
        return NULL;
    }
    const size_t n = strlen(s) + 1;
    char *d = (char *)malloc(n);
    if (d) {
        memcpy(d, s, n);
    }
    return d;
}

static HemDocHistory *steps_of(HemHistory *h) {
    if (!h->steps) {
        h->steps = hem_doc_history_new(h->budget);
    }
    return h->steps;
}

static void clear_note(HemHistory *h) {
    h->note_label[0] = '\0';
    h->note_site[0] = '\0';
    cJSON_Delete(h->note_calls);
    h->note_calls = NULL;
}

/* The scene as last tracked: its text and its parse. Takes ownership of text. */
static void set_cur(HemHistory *h, char *text) {
    free(h->cur);
    cJSON_Delete(h->cur_doc);
    h->cur = text;
    h->cur_doc = text ? cJSON_Parse(text) : NULL;
}

void hem_history_free(HemHistory *h) {
    hem_doc_history_free(h->steps);
    h->steps = NULL;
    set_cur(h, NULL);
    free(h->saved);
    free(h->applied);
    h->saved = h->applied = NULL;
    clear_note(h);
}

void hem_history_reset(HemHistory *h, const HemScene *s) {
    const size_t budget = h->budget;
    hem_history_free(h);
    h->budget = budget;
    set_cur(h, hem_scene_to_json(s));
    h->saved = dup_str(h->cur);
    h->applied = dup_str(h->cur);
}

void hem_history_note(HemHistory *h, const char *label, const cJSON *calls, const char *site) {
    clear_note(h);
    snprintf(h->note_label, sizeof h->note_label, "%s", label ? label : "");
    snprintf(h->note_site, sizeof h->note_site, "%s", site ? site : "");
    h->note_calls = calls ? cJSON_Duplicate(calls, 1) : NULL;
}

int hem_history_track(HemHistory *h, const HemScene *s) {
    char *now = hem_scene_to_json(s);
    if (!now) {
        return 0;
    }
    if (h->cur && strcmp(now, h->cur) == 0) {
        free(now);
        return 0;
    }
    cJSON *after = cJSON_Parse(now);
    if (h->cur_doc && after) {
        char label[96];
        if (h->note_label[0]) {
            snprintf(label, sizeof label, "%s", h->note_label);
        } else {
            hem_doc_change_label(h->cur_doc, after, label, sizeof label);
        }
        const HemDocStepInfo info = {label, h->note_calls, h->note_site[0] ? h->note_site : "app"};
        hem_doc_history_record_step(steps_of(h), &info, h->cur_doc, after);
    }
    cJSON_Delete(after);
    clear_note(h);
    set_cur(h, now);
    return 1;
}

/* Parse `text` into *s, keeping *s unchanged on failure. */
static int restore(const char *text, HemScene *s) {
    HemScene t;
    char err[256];
    if (hem_scene_parse_json(text, &t, err, sizeof err) != 0) {
        fprintf(stderr, "history: cannot restore scene: %s\n", err);
        return -1;
    }
    hem_scene_free(s);
    *s = t;
    return 0;
}

/* Apply the undo or redo patch to the scene and move. */
static int step(HemHistory *h, HemScene *s, int undo) {
    if (!h->steps || !h->cur_doc) {
        return -1;
    }
    const cJSON *patch = undo ? hem_doc_history_undo_patch(h->steps, NULL)
                              : hem_doc_history_redo_patch(h->steps, NULL);
    if (!patch) {
        return -1;
    }
    cJSON *doc = hem_json_merge(cJSON_Duplicate(h->cur_doc, 1), patch);
    char *text = doc ? cJSON_PrintUnformatted(doc) : NULL;
    cJSON_Delete(doc);
    const int rc = text ? restore(text, s) : -1;
    free(text);
    if (rc != 0) {
        return -1;
    }
    hem_doc_history_moved(h->steps, undo);
    /* the scene's own JSON (the same text the step was made from) */
    set_cur(h, hem_scene_to_json(s));
    return 0;
}

int hem_history_undo(HemHistory *h, HemScene *s) {
    hem_history_track(h, s);
    return step(h, s, 1);
}

int hem_history_redo(HemHistory *h, HemScene *s) {
    if (hem_history_track(h, s)) {
        return -1; /* an edit since the undo dropped the redo list */
    }
    return step(h, s, 0);
}

int hem_history_revert(HemHistory *h, HemScene *s) {
    hem_history_track(h, s);
    if (!h->applied || !h->cur || strcmp(h->applied, h->cur) == 0) {
        return -1;
    }
    if (restore(h->applied, s) != 0) {
        return -1;
    }
    hem_history_note(h, "Revert edits", NULL, "app");
    return hem_history_track(h, s) ? 0 : -1;
}

void hem_history_mark_unsaved(HemHistory *h) {
    free(h->saved);
    h->saved = NULL;
}

void hem_history_mark_saved(HemHistory *h) {
    free(h->saved);
    h->saved = dup_str(h->cur);
}

void hem_history_mark_applied(HemHistory *h) {
    free(h->applied);
    h->applied = dup_str(h->cur);
}

int hem_history_unsaved(const HemHistory *h) {
    return h->cur && (!h->saved || strcmp(h->cur, h->saved) != 0);
}

int hem_history_at_applied(const HemHistory *h) {
    return h->applied && h->cur && strcmp(h->applied, h->cur) == 0;
}

int hem_history_can_undo(const HemHistory *h) {
    return hem_doc_history_can_undo(h->steps);
}

int hem_history_can_redo(const HemHistory *h) {
    return hem_doc_history_can_redo(h->steps);
}

const char *hem_history_undo_label(const HemHistory *h) {
    return hem_doc_history_label(h->steps, 1);
}

const char *hem_history_redo_label(const HemHistory *h) {
    return hem_doc_history_label(h->steps, 0);
}

void hem_history_set_budget(HemHistory *h, size_t bytes) {
    h->budget = bytes;
    if (h->steps) {
        hem_doc_history_set_budget(h->steps, bytes);
    }
}

cJSON *hem_history_summary(const HemHistory *h) {
    if (h->steps) {
        return hem_doc_history_summary(h->steps);
    }
    HemDocHistory *none = hem_doc_history_new(h->budget);
    cJSON *o = hem_doc_history_summary(none);
    hem_doc_history_free(none);
    return o;
}

cJSON *hem_history_save(const HemHistory *h, size_t max_bytes) {
    return hem_doc_history_save(h->steps, max_bytes);
}

int hem_history_load(HemHistory *h, const cJSON *saved, const HemScene *s, char *err,
                     size_t err_size) {
    char *text = hem_scene_to_json(s);
    cJSON *doc = text ? cJSON_Parse(text) : NULL;
    int rc = -1;
    if (!doc) {
        snprintf(err, err_size, "out of memory");
    } else {
        rc = hem_doc_history_load(steps_of(h), saved, doc, err, err_size);
    }
    cJSON_Delete(doc);
    if (rc == 0) {
        set_cur(h, text);
    } else {
        free(text);
    }
    return rc;
}
