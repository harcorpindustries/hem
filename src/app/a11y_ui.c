#include "app/a11y_ui.h"

#include "app/a11y_json.h"
#include "app/ui_widgets.h"
#include "io/si_units.h"

#include <math.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Two trees: the one being built and the last finished one (which the actions found their
 * targets in). Large: kept off the stack. */
/* One per OS window: its two trees, what it last published and its hub; for agents, the
 * revisions of its tree and the actions no widget took. */
#define MAX_DROPPED 16
struct HemA11yUi {
    HemA11yTree *build, *done;
    uint64_t last_hash;
    HemA11yHub *hub;
    HemA11yRevs *revs; /* made when an agent first reads the tree */
    long builds;       /* trees finished */
    struct {
        uint64_t target;
        long build;
    } dropped[MAX_DROPPED];
    int next_dropped;
};

static HemA11yUi *g_ui; /* the window being built */
static HemA11yTree *g_build, *g_done;
static int g_on, g_paused;
static const struct nk_window *g_win; /* the panel whose pane is open */
static char g_pending[96];            /* the label drawn last in that panel */

#define MAX_HELD 32
static HemA11yAction g_held[MAX_HELD]; /* actions waiting for their widget this frame */
static int g_n_held;

/* Friendly names of the panels (nk window names). */
static const char *pane_name(const char *win) {
    static const char *const map[][2] = {
        {"status", "Top bar"},         {"scene", "Scene"},
        {"properties", "Properties"},  {"control", "Simulation"},
        {"probes", "Probes"},          {"log", "Log"},
        {"log_strip", "Log"},          {"viewport", "Working area"},
        {"view3dbar", "3D view"},      {"view3dlegend", "3D view legend"},
        {"results", "Results"},        {"viewtabs", "Views"},
        {"viewfocus", "Working area"}, {"timeline", "Timeline"},
        {"notice", "Notice"},          {"agent", "Agent link"},
        {"caption", "Tour"},           {"sheet", "Dialog"},
        {"confirm", "Question"},       {"start", "Welcome"},
        {"scene_strip", "Scene"},      {"control_strip", "Simulation"},
        {"menu_drop", "Menu"},         {"menu_sub", "Submenu"},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; ++i) {
        if (strcmp(win, map[i][0]) == 0) {
            return map[i][1];
        }
    }
    return win;
}

HemA11yUi *hem_a11y_ui_new(HemA11yHub *hub) {
    HemA11yUi *u = (HemA11yUi *)calloc(1, sizeof *u);
    if (u) {
        u->hub = hub;
    }
    return u;
}

void hem_a11y_ui_free(HemA11yUi *u) {
    if (u) {
        if (g_ui == u) {
            g_ui = NULL;
            g_build = g_done = NULL;
            g_on = 0;
        }
        free(u->build);
        free(u->done);
        hem_a11y_revs_free(u->revs);
        free(u);
    }
}

HemA11yHub *hem_a11y_ui_hub(const HemA11yUi *u) {
    return u ? u->hub : NULL;
}

/* An action for `target` that no widget took in tree `build`. */
static void note_dropped(HemA11yUi *u, uint64_t target, long build) {
    u->dropped[u->next_dropped].target = target;
    u->dropped[u->next_dropped].build = build;
    u->next_dropped = (u->next_dropped + 1) % MAX_DROPPED;
}

HemA11yRevs *hem_a11y_ui_revs(HemA11yUi *u) {
    if (u && !u->revs) {
        u->revs = hem_a11y_revs_new();
        if (u->revs && u->done && u->builds > 0) {
            hem_a11y_revs_update(u->revs, u->done);
        }
    }
    return u ? u->revs : NULL;
}

long hem_a11y_ui_builds(const HemA11yUi *u) {
    return u ? u->builds : 0;
}

int hem_a11y_ui_dropped(const HemA11yUi *u, uint64_t target, long build) {
    for (int i = 0; u && i < MAX_DROPPED; ++i) {
        if (u->dropped[i].target == target && u->dropped[i].build == build) {
            return 1;
        }
    }
    return 0;
}

void hem_a11y_ui_begin(HemA11yUi *u, int on, const char *title, float w, float h) {
    g_ui = u;
    g_on = on && u;
    g_paused = 0;
    g_win = NULL;
    g_pending[0] = '\0';
    g_n_held = 0;
    if (!g_on) {
        return;
    }
    if (!u->build) {
        u->build = (HemA11yTree *)calloc(1, sizeof *u->build);
        u->done = (HemA11yTree *)calloc(1, sizeof *u->done);
        if (!u->build || !u->done) {
            free(u->build);
            free(u->done);
            u->build = u->done = NULL;
            g_on = 0;
            return;
        }
    }
    g_build = u->build;
    g_done = u->done;
    /* actions from a screen reader: focus moves now; the rest wait for their widget */
    HemA11yAction acts[HEM_A11Y_MAX_ACTIONS];
    const int n = hem_a11y_hub_take(u->hub, acts, HEM_A11Y_MAX_ACTIONS);
    for (int i = 0; i < n; ++i) {
        const HemA11yNode *t = hem_a11y_tree_find(g_done, acts[i].target);
        if (!t) {
            note_dropped(u, acts[i].target, u->builds + 1);
            continue;
        }
        if (acts[i].kind == HEM_A11Y_ACT_FOCUS) {
            if (t->ring && t->ring_index > 0) {
                hem_ui_focus_set((HemUiFocus *)t->ring, t->ring_index);
            } else {
                note_dropped(u, acts[i].target, u->builds + 1);
            }
        } else if (g_n_held < MAX_HELD) {
            g_held[g_n_held++] = acts[i];
        } else {
            note_dropped(u, acts[i].target, u->builds + 1);
        }
    }
    hem_a11y_tree_begin(g_build, title, w, h);
}

int hem_a11y_ui_end(void) {
    if (!g_on || !g_build || !g_ui) {
        return 0;
    }
    hem_a11y_tree_end(g_build);
    for (int i = 0; i < g_n_held; ++i) { /* no widget took these */
        note_dropped(g_ui, g_held[i].target, g_ui->builds + 1);
    }
    g_n_held = 0;
    g_ui->builds++;
    HemA11yTree *t = g_done;
    g_done = g_build;
    g_build = t;
    g_ui->build = g_build;
    g_ui->done = g_done;
    g_on = 0;
    const uint64_t h = hem_a11y_tree_hash(g_done);
    if (g_ui->revs && (h != g_ui->last_hash || hem_a11y_revs_revision(g_ui->revs) == 0)) {
        hem_a11y_revs_update(g_ui->revs, g_done);
    }
    if (h == g_ui->last_hash) {
        return 0;
    }
    g_ui->last_hash = h;
    hem_a11y_hub_publish(g_ui->hub, g_done);
    return 1;
}

int hem_a11y_ui_on(void) {
    return g_on && !g_paused && g_build;
}

const HemA11yTree *hem_a11y_ui_tree(const HemA11yUi *u) {
    return u ? u->done : NULL;
}

void hem_a11y_ui_pause(int paused) {
    g_paused = paused;
}

/* The pane of the panel being drawn: opened when the panel changes. */
static void enter_window(struct nk_context *ctx) {
    const struct nk_window *w = ctx->current;
    if (w == g_win) {
        return;
    }
    while (g_build->depth > 1) {
        hem_a11y_tree_close(g_build);
    }
    g_win = w;
    g_pending[0] = '\0';
    if (w) {
        hem_a11y_tree_open(g_build, HEM_A11Y_PANE, pane_name(w->name_string), w->bounds.x,
                           w->bounds.y, w->bounds.w, w->bounds.h);
    }
}

HemA11yNode *hem_a11y_ui_add(struct nk_context *ctx, HemA11yRole role, const char *name,
                             struct nk_rect r) {
    if (!hem_a11y_ui_on()) {
        return NULL;
    }
    enter_window(ctx);
    return hem_a11y_tree_add(g_build, role, name, r.x, r.y, r.w, r.h);
}

HemA11yNode *hem_a11y_ui_control(struct nk_context *ctx, HemA11yRole role, const char *name,
                                 struct nk_rect r) {
    if (!hem_a11y_ui_on()) {
        return NULL;
    }
    enter_window(ctx);
    const char *nm = name && name[0] ? name : g_pending;
    HemA11yNode *n = hem_a11y_tree_add(g_build, role, nm, r.x, r.y, r.w, r.h);
    g_pending[0] = '\0';
    if (!n) {
        return NULL;
    }
    const HemUiFocus *ring = NULL;
    int index = 0, focused = 0;
    hem_ui_focus_last(&ring, &index, &focused);
    n->ring = ring;
    n->ring_index = index;
    n->focused = focused;
    n->actions |= HEM_A11Y_ACT_FOCUS;
    return n;
}

void hem_a11y_ui_label(struct nk_context *ctx, const char *text, struct nk_rect r) {
    if (!hem_a11y_ui_on() || !text || !text[0]) {
        return;
    }
    hem_a11y_ui_add(ctx, HEM_A11Y_LABEL, text, r);
    snprintf(g_pending, sizeof g_pending, "%s", text);
}

void hem_a11y_ui_name_next(struct nk_context *ctx, const char *name) {
    if (!hem_a11y_ui_on() || !name) {
        return;
    }
    enter_window(ctx);
    snprintf(g_pending, sizeof g_pending, "%s", name);
}

void hem_a11y_ui_pane(struct nk_context *ctx, HemA11yRole role, const char *name) {
    if (!hem_a11y_ui_on()) {
        return;
    }
    enter_window(ctx);
    if (g_build->depth < 2) {
        return;
    }
    HemA11yNode *p = hem_a11y_tree_find_mut(g_build, g_build->stack[1]);
    if (p) {
        p->role = role;
        p->modal = role == HEM_A11Y_DIALOG;
        if (name && name[0]) {
            snprintf(p->name, sizeof p->name, "%s", name);
        }
    }
}

HemA11yNode *hem_a11y_ui_open(struct nk_context *ctx, HemA11yRole role, const char *name,
                              struct nk_rect r) {
    if (!hem_a11y_ui_on()) {
        return NULL;
    }
    enter_window(ctx);
    return hem_a11y_tree_open(g_build, role, name, r.x, r.y, r.w, r.h);
}

void hem_a11y_ui_enter(const HemA11yNode *n) {
    if (hem_a11y_ui_on() && n && g_build->depth < HEM_A11Y_MAX_DEPTH) {
        g_build->stack[g_build->depth++] = n->id;
    }
}

void hem_a11y_ui_close(void) {
    if (hem_a11y_ui_on() && g_build->depth > 2) {
        hem_a11y_tree_close(g_build);
    }
}

void hem_a11y_format(double v, const char *unit, char *out, size_t n) {
    if (!isfinite(v)) {
        snprintf(out, n, "not a number");
    } else if (!unit || !unit[0] || strcmp(unit, "dB") == 0 || strcmp(unit, "\xc2\xb0") == 0 ||
               strcmp(unit, "%") == 0) {
        /* units that take no prefix: four significant digits, the minus sign, "x 10^n" outside
         * 10^-3 to 10^6, and the SI Brochure's spacing (none before the degree sign) */
        char num[48];
        hem_format_number(v, 4, num, sizeof num);
        const int gap = unit && unit[0] && strcmp(unit, "\xc2\xb0") != 0;
        snprintf(out, n, "%s%s%s", num, gap ? " " : "", unit ? unit : "");
    } else {
        hem_format_si(v, unit, 4, 1, out, n);
    }
}

static double series_at(const HemA11ySeries *s, int i) {
    const size_t k = (size_t)i * (s->stride ? s->stride : 1u);
    return s->yf ? (double)s->yf[k] : (s->yd ? s->yd[k] : 0.0);
}

static double plot_x(const HemA11yPlot *p, int i) {
    return p->x ? p->x[i] : p->x0 + p->dx * (double)i;
}

void hem_a11y_ui_image(struct nk_context *ctx, struct nk_rect r, const char *name,
                       const char *description) {
    HemA11yNode *n = hem_a11y_ui_add(ctx, HEM_A11Y_IMAGE, name, r);
    if (n && description) {
        snprintf(n->description, sizeof n->description, "%s", description);
    }
}

void hem_a11y_ui_plot(struct nk_context *ctx, struct nk_rect r, const HemA11yPlot *p) {
    if (!hem_a11y_ui_on() || !p) {
        return;
    }
    HemA11yNode *img = hem_a11y_ui_add(ctx, HEM_A11Y_IMAGE, p->title, r);
    if (!img) {
        return;
    }
    int n = 0;
    for (int k = 0; k < p->ns; ++k) {
        n = p->s[k].n > n ? p->s[k].n : n;
    }
    char x0[48], x1[48], d[320];
    size_t at = 0;
    if (n > 0) {
        hem_a11y_format(plot_x(p, 0), p->x_unit, x0, sizeof x0);
        hem_a11y_format(plot_x(p, n - 1), p->x_unit, x1, sizeof x1);
        at += (size_t)snprintf(d + at, sizeof d - at, "%d point%s of %s from %s to %s.", n,
                               n == 1 ? "" : "s", p->x_name, x0, x1);
    } else {
        at += (size_t)snprintf(d + at, sizeof d - at, "No data yet.");
    }
    at = at < sizeof d ? at : sizeof d - 1;
    for (int k = 0; k < p->ns && at < sizeof d - 1; ++k) {
        const HemA11ySeries *s = &p->s[k];
        double lo = INFINITY, hi = -INFINITY, peak = 0.0;
        int ip = 0;
        for (int i = 0; i < s->n; ++i) {
            const double v = series_at(s, i);
            if (!isfinite(v)) {
                continue;
            }
            lo = v < lo ? v : lo;
            hi = v > hi ? v : hi;
            if (fabs(v) > fabs(peak)) {
                peak = v;
                ip = i;
            }
        }
        if (s->n == 0 || !isfinite(lo)) {
            continue;
        }
        char a[48], b[48], c[48], xp[48];
        hem_a11y_format(lo, s->unit, a, sizeof a);
        hem_a11y_format(hi, s->unit, b, sizeof b);
        hem_a11y_format(peak, s->unit, c, sizeof c);
        hem_a11y_format(plot_x(p, ip), p->x_unit, xp, sizeof xp);
        at += (size_t)snprintf(d + at, sizeof d - at, " %s: %s to %s, peak %s at %s.", s->name, a,
                               b, c, xp);
        at = at < sizeof d ? at : sizeof d - 1; /* full: the rest is cut */
    }
    if (p->note && at < sizeof d - 1) {
        snprintf(d + at, sizeof d - at, " %s.", p->note);
    }
    snprintf(img->description, sizeof img->description, "%s", d);
    if (n == 0) {
        return;
    }
    /* the data as a table: a header row, then rows evenly spread over the data */
    hem_a11y_ui_enter(img);
    HemA11yNode *table = hem_a11y_ui_add(ctx, HEM_A11Y_TABLE, "Data", r);
    hem_a11y_ui_enter(table);
    HemA11yNode *hdr = hem_a11y_ui_add(ctx, HEM_A11Y_ROW, "Columns", r);
    hem_a11y_ui_enter(hdr);
    char label[120];
    snprintf(label, sizeof label, "%s%s%s%s", p->x_name, p->x_unit && p->x_unit[0] ? " (" : "",
             p->x_unit ? p->x_unit : "", p->x_unit && p->x_unit[0] ? ")" : "");
    hem_a11y_ui_add(ctx, HEM_A11Y_COLUMN_HEADER, label, r);
    for (int k = 0; k < p->ns; ++k) {
        snprintf(label, sizeof label, "%s%s%s%s", p->s[k].name,
                 p->s[k].unit && p->s[k].unit[0] ? " (" : "", p->s[k].unit ? p->s[k].unit : "",
                 p->s[k].unit && p->s[k].unit[0] ? ")" : "");
        hem_a11y_ui_add(ctx, HEM_A11Y_COLUMN_HEADER, label, r);
    }
    hem_a11y_ui_close();
    const int rows = n < HEM_A11Y_TABLE_ROWS ? n : HEM_A11Y_TABLE_ROWS;
    for (int j = 0; j < rows; ++j) {
        const int i = rows > 1 ? (int)((double)j * (n - 1) / (rows - 1) + 0.5) : 0;
        char cell[48];
        hem_a11y_format(plot_x(p, i), p->x_unit, cell, sizeof cell);
        HemA11yNode *row = hem_a11y_ui_add(ctx, HEM_A11Y_ROW, cell, r);
        hem_a11y_ui_enter(row);
        hem_a11y_ui_add(ctx, HEM_A11Y_CELL, cell, r);
        for (int k = 0; k < p->ns; ++k) {
            if (i < p->s[k].n) {
                hem_a11y_format(series_at(&p->s[k], i), p->s[k].unit, cell, sizeof cell);
            } else {
                snprintf(cell, sizeof cell, "none");
            }
            hem_a11y_ui_add(ctx, HEM_A11Y_CELL, cell, r);
        }
        hem_a11y_ui_close();
    }
    hem_a11y_ui_close(); /* the table */
    hem_a11y_ui_close(); /* the image */
}

int hem_a11y_ui_take(const HemA11yNode *n, unsigned kind, HemA11yAction *out) {
    if (!n) {
        return 0;
    }
    for (int i = 0; i < g_n_held; ++i) {
        if (g_held[i].target == n->id && (g_held[i].kind & kind)) {
            if (out) {
                *out = g_held[i];
            }
            g_held[i] = g_held[--g_n_held];
            return 1;
        }
    }
    return 0;
}
