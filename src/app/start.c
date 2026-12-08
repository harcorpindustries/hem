/*
 * Start screen: shown at launch (unless turned off) and from the Home button in the Scene
 * panel. It covers the three middle columns and offers the bundled examples as cards,
 * the recent scene files, Open, and a few tips. The log stays visible below it so load
 * errors are seen.
 */
#include "app/app.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "platform/paths.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define S(x) ((x) * app->scale)

typedef struct StartExample {
    const char *file; /* in the examples folder; NULL for the built-in demo */
    const char *kicker, *title, *body;
    int view; /* view to open: 0 slice, 1 far field, 2 S-parameters, 3 3D, 4 photons */
} StartExample;

static const StartExample k_examples[] = {
    {NULL, "Quick look", "Guided demo",
     "A dipole, a ceramic sphere and metal plates in one scene. Press Run and watch the "
     "fields.",
     0},
    {"dipole_freespace.json", "Antennas", "Dipole in free space",
     "A short dipole radiating into open space; the wave leaves through the absorbing "
     "boundary.",
     0},
    {"thin_wire_dipole.json", "Antennas", "Half-wave wire dipole",
     "A thin wire fed by a lumped port. Run the sweep to see where it is matched.", 2},
    {"plane_wave_sphere.json", "Scattering", "Dielectric sphere",
     "A plane wave hits a ceramic sphere. Run, then open Far field for its radar "
     "cross-section.",
     0},
    {"pec_sphere_conformal.json", "Scattering", "Metal sphere",
     "Plane-wave scattering from a metal sphere with conformal cells for an accurate "
     "surface.",
     0},
    {"stl_corner_reflector.json", "Scattering", "Corner reflector (STL)",
     "A trihedral reflector imported from an STL mesh, a strong target over wide angles.", 3},
    {"parallel_plate_ports.json", "Circuits", "Two-port line",
     "A line between two ports. Sweep it for S11 and S21 and export a Touchstone file.", 2},
    {"absorber_layer.json", "Materials", "Absorber on metal",
     "A lossy layer on a metal plate. The reflection dips near 7.5 GHz, where it is a quarter "
     "wave thick.",
     0},
    {"pec_cavity.json", "Resonators", "Metal cavity",
     "A closed 200 x 150 x 100 mm box. The probe spectra show its resonant modes.", 0},
    {"double_slit.json", "Light as particles", "Double slit",
     "A wave through two slits, then caught photon by photon on a detector: the fringes "
     "build up dot by dot.",
     4},
};

static const char *k_tips[] = {
    "Drop a .json scene on the window to open it.",
    "Space runs or pauses, R resets, V toggles 3D.",
    "In 3D, click an object to edit it.",
    "Far field and S-parameters: tabs above the view.",
    "Esc closes this screen; Home reopens it.",
};

static const char *base_name(const char *p) {
    const char *b = p;
    for (; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            b = p + 1;
        }
    }
    return b;
}

void hem_start_show(App *app) {
    app->start_open = 1;
    if (!app->examples_dir[0]) {
        (void)hem_path_examples_dir(app->examples_dir, sizeof app->examples_dir);
    }
    for (int i = 0; i < app->prefs.n_recent && i < HEM_RECENT_MAX; ++i) {
        app->recent_ok[i] = (unsigned char)hem_path_is_file(app->prefs.recent[i]);
    }
}

static int example_available(const App *app, const StartExample *e) {
    if (!e->file) {
        return 1;
    }
    if (!app->examples_dir[0]) {
        return 0;
    }
    char p[2048];
    snprintf(p, sizeof p, "%s/%s", app->examples_dir, e->file);
    return hem_path_is_file(p);
}

/* Queue a load of `path` (too long a path is reported instead of truncated). */
static void request_load(App *app, const char *path) {
    const size_t n = strlen(path);
    if (n >= sizeof app->path_edit) {
        HEM_WARN("path too long to open: %s", path);
        return;
    }
    memcpy(app->path_edit, path, n + 1);
    app->request_load = 1;
}

static void open_example(App *app, const StartExample *e) {
    app->start_view = e->view + 1;
    if (!e->file) {
        app->request_demo = 1;
        return;
    }
    char p[2048];
    snprintf(p, sizeof p, "%s/%s", app->examples_dir, e->file);
    request_load(app, p);
}

static void spacer(struct nk_context *ctx, float h) {
    nk_layout_row_dynamic(ctx, h, 1);
    nk_spacing(ctx, 1);
}

void hem_start_screen(App *app) {
    struct nk_context *ctx = &app->nk;
    const struct nk_rect R =
        nk_rect(app->r_left.x, app->r_left.y, app->r_right.x + app->r_right.w - app->r_left.x,
                app->r_left.h);
    const float colw = fminf(R.w - S(64), S(1180));
    const float padx = fmaxf(S(32), (R.w - colw) * 0.5f);
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(padx, S(32)));
    if (!nk_begin(ctx, "start", R, NK_WINDOW_BORDER)) {
        nk_end(ctx);
        nk_style_pop_vec2(ctx);
        return;
    }
    const struct nk_user_font *display = &app->ui.font_display->handle;
    const struct nk_user_font *lead = &app->ui.font_lead->handle;
    const float gap = ctx->style.window.spacing.y;

    /* heading */
    nk_style_push_font(ctx, display);
    nk_layout_row_dynamic(ctx, display->height + S(6), 1);
    hem_ui_label(ctx, "Welcome to HEM", HEM_COL_TITLE, NK_TEXT_LEFT);
    nk_style_pop_font(ctx);
    nk_style_push_font(ctx, lead);
    nk_layout_row_dynamic(ctx, lead->height + S(4), 1);
    hem_ui_label(ctx, "Simulate antennas, scattering and circuits on your GPU.", HEM_COL_TEXT,
                 NK_TEXT_LEFT);
    nk_style_pop_font(ctx);
    spacer(ctx, S(8));

    /* actions */
    nk_layout_row_template_begin(ctx, S(30));
    nk_layout_row_template_push_static(ctx, S(150));
    nk_layout_row_template_push_static(ctx, S(170));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, S(150));
    nk_layout_row_template_end(ctx);
    if (hem_ui_button(ctx, "Open scene...", HEM_ICON_LOAD, HEM_BTN_PRIMARY, HEM_COL_ACCENT,
                      app->scale)) {
        app->request_open_dialog = 1;
    }
    if (hem_ui_button(ctx, "Continue to editor", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->scale)) {
        app->start_open = 0;
    }
    nk_spacing(ctx, 1);
    if (hem_ui_toggle(ctx, "Show at startup", &app->prefs.show_start, app->scale)) {
        hem_prefs_save(&app->prefs);
    }
    spacer(ctx, S(14));

    /* body: examples on the left, recent files and tips on the right */
    const float side_w = S(320);
    const float ex_w = colw - side_w - ctx->style.window.spacing.x;
    const int cols = ex_w >= S(3 * 230) ? 3 : 2;
    const int n_ex = (int)(sizeof k_examples / sizeof k_examples[0]);
    const float card_h = S(122), row_h = S(26);
    const float ex_h = row_h + gap + ceilf((float)n_ex / (float)cols) * (card_h + gap) + S(8);
    const int n_tips = (int)(sizeof k_tips / sizeof k_tips[0]);
    const int n_recent = app->prefs.n_recent > 0 ? app->prefs.n_recent : 1;
    const float side_h = 2 * (row_h + gap) + (float)n_recent * (S(60) + gap) + S(16) +
                         (float)n_tips * (S(22) + gap) + S(8);
    const float body_h = fmaxf(ex_h, side_h);

    nk_layout_row_template_begin(ctx, body_h);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, side_w);
    nk_layout_row_template_end(ctx);

    nk_style_push_vec2(ctx, &ctx->style.window.group_padding, nk_vec2(0, 0));
    if (nk_group_begin(ctx, "start_examples", NK_WINDOW_NO_SCROLLBAR)) {
        hem_ui_section(ctx, "Examples", app->scale);
        nk_layout_row_dynamic(ctx, card_h, cols);
        for (int i = 0; i < n_ex; ++i) {
            const StartExample *e = &k_examples[i];
            if (!example_available(app, e)) {
                continue;
            }
            if (hem_ui_card(ctx, e->kicker, e->file ? HEM_COL_TEXT : HEM_COL_ACCENT, e->title,
                            e->body, app->scale)) {
                open_example(app, e);
            }
        }
        if (!app->examples_dir[0]) {
            nk_layout_row_dynamic(ctx, S(18), 1);
            hem_ui_label(ctx, "The example scenes were not found next to the app.",
                         HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        }
        nk_group_end(ctx);
    }
    if (nk_group_begin(ctx, "start_side", NK_WINDOW_NO_SCROLLBAR)) {
        hem_ui_section(ctx, "Recent", app->scale);
        int shown = 0;
        for (int i = 0; i < app->prefs.n_recent && i < HEM_RECENT_MAX; ++i) {
            if (!app->recent_ok[i]) {
                continue;
            }
            const char *path = app->prefs.recent[i];
            const char *name = base_name(path);
            char folder[1024];
            snprintf(folder, sizeof folder, "%.*s", (int)(name - path), path);
            nk_layout_row_dynamic(ctx, S(60), 1);
            if (hem_ui_card(ctx, NULL, 0, name, folder, app->scale)) {
                request_load(app, path);
            }
            ++shown;
        }
        if (!shown) {
            nk_layout_row_dynamic(ctx, S(18), 1);
            hem_ui_label(ctx, "Scenes you open will appear here.", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        }
        spacer(ctx, S(8));
        hem_ui_section(ctx, "Tips", app->scale);
        for (int i = 0; i < n_tips; ++i) {
            nk_layout_row_dynamic(ctx, S(22), 1);
            hem_ui_label(ctx, k_tips[i], HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        }
        nk_group_end(ctx);
    }
    nk_style_pop_vec2(ctx);
    nk_end(ctx);
    nk_style_pop_vec2(ctx);
}
