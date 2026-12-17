#include "app/history.h"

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

static void clear_list(char **list, int *n) {
    for (int i = 0; i < *n; ++i) {
        free(list[i]);
        list[i] = NULL;
    }
    *n = 0;
}

/* Append, dropping the oldest entry when full. Takes ownership of `text`. */
static void push(char **list, int *n, char *text) {
    if (*n == HEM_HISTORY_MAX) {
        free(list[0]);
        memmove(list, list + 1, (HEM_HISTORY_MAX - 1) * sizeof list[0]);
        --*n;
    }
    list[(*n)++] = text;
}

void hem_history_free(HemHistory *h) {
    clear_list(h->undo, &h->n_undo);
    clear_list(h->redo, &h->n_redo);
    free(h->cur);
    free(h->saved);
    free(h->applied);
    h->cur = h->saved = h->applied = NULL;
}

void hem_history_reset(HemHistory *h, const HemScene *s) {
    hem_history_free(h);
    h->cur = hem_scene_to_json(s);
    h->saved = dup_str(h->cur);
    h->applied = dup_str(h->cur);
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
    if (h->cur) {
        push(h->undo, &h->n_undo, h->cur);
    }
    h->cur = now;
    clear_list(h->redo, &h->n_redo);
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

int hem_history_undo(HemHistory *h, HemScene *s) {
    hem_history_track(h, s);
    if (h->n_undo == 0 || restore(h->undo[h->n_undo - 1], s) != 0) {
        return -1;
    }
    push(h->redo, &h->n_redo, h->cur);
    h->cur = h->undo[--h->n_undo];
    h->undo[h->n_undo] = NULL;
    return 0;
}

int hem_history_redo(HemHistory *h, HemScene *s) {
    if (hem_history_track(h, s)) {
        return -1; /* an edit since the undo dropped the redo list */
    }
    if (h->n_redo == 0 || restore(h->redo[h->n_redo - 1], s) != 0) {
        return -1;
    }
    push(h->undo, &h->n_undo, h->cur);
    h->cur = h->redo[--h->n_redo];
    h->redo[h->n_redo] = NULL;
    return 0;
}

int hem_history_revert(HemHistory *h, HemScene *s) {
    hem_history_track(h, s);
    if (!h->applied || !h->cur || strcmp(h->applied, h->cur) == 0) {
        return -1;
    }
    if (restore(h->applied, s) != 0) {
        return -1;
    }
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

int hem_history_can_undo(const HemHistory *h) {
    return h->n_undo > 0;
}

int hem_history_can_redo(const HemHistory *h) {
    return h->n_redo > 0;
}
