/*
 * Start screen: shown at launch (unless turned off) and from the Home button in the Scene
 * panel. It covers the three middle columns and offers the bundled examples as cards,
 * the recent scene files, Open, and a few tips. The log stays visible below it so load
 * errors are seen.
 */
#include "app/app.h"
#include "project/project.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "hem/hem.h"
#include "platform/paths.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S(x) ((x) * app->w->scale)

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
    {"nano_gold_sphere.json", "Nanophotonics", "Gold nanosphere",
     "A 100 nm gold sphere lit at visible frequencies, on 5 nm cells.", 0},
    {"electron_beam_cavity.json", "Charged particles", "Electron beam and cavity",
     "A bunched 20 keV electron beam crosses a metal cavity and rings it. The particles show "
     "on the slice and in 3D.",
     0},
    {"plasma_slab.json", "Charged particles", "Plasma slab",
     "A dipole pulse meets a slab of warm electron plasma, which reflects the low "
     "frequencies.",
     0},
};

static const char *k_tips[] = {
#ifdef __APPLE__
    "Cmd+K finds any command by name.",
#else
    "Ctrl+K finds any command by name.",
#endif
    "Drop a .json scene on the window to open it.",
    "Space runs or pauses, R resets, V toggles 3D.",
    "In 3D, click an object to edit it.",
    "Far field and S-parameters: tabs above the view.",
    "Alt or F10 opens the menus; F1 lists the shortcuts.",
    "Esc closes this screen; Help > Welcome screen reopens it.",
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
    if (!app->recent_info) {
        app->recent_info = (HemProjectInfo *)calloc(HEM_RECENT_MAX, sizeof(HemProjectInfo));
    }
    for (int i = 0; i < app->prefs.n_recent && i < HEM_RECENT_MAX; ++i) {
        app->recent_ok[i] = (unsigned char)hem_path_is_file(app->prefs.recent[i]);
        /* a project says what it is from its manifest alone: no chunk is read */
        char err[256];
        app->recent_project[i] =
            app->recent_ok[i] && app->recent_info && hem_project_is_file(app->prefs.recent[i]) &&
            hem_project_peek(app->prefs.recent[i], &app->recent_info[i], err, sizeof err) == 0;
    }
}

/* "Paused at step 400 of 1000", "Done", "Failed: ...", "New" (`info` of a project); the
 * colour that goes with the word (status colours always come with words). */
static const char *recent_state(const HemProjectInfo *info, char *buf, size_t n, unsigned *color) {
    *color = HEM_COL_TEXT_DIM;
    switch (info->state) {
    case HEM_PROJECT_DONE:
        *color = HEM_COL_TEXT;
        snprintf(buf, n, "Done");
        break;
    case HEM_PROJECT_FAILED:
        *color = HEM_COL_ALERT;
        snprintf(buf, n, "Failed%s%.80s", info->error[0] ? ": " : "", info->error);
        break;
    case HEM_PROJECT_PAUSED:
    case HEM_PROJECT_RUNNING:
        *color = HEM_COL_WARN;
        if (info->steps > 0) {
            snprintf(buf, n, "Paused at step %ld of %ld", info->step, info->steps);
        } else if (info->end_time > 0.0) {
            snprintf(buf, n, "Paused at %.0f %%", 100.0 * info->time / info->end_time);
        } else {
            snprintf(buf, n, "Paused");
        }
        break;
    default:
        snprintf(buf, n, "Not run");
        break;
    }
    return buf;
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

int hem_start_example_count(void) {
    return (int)(sizeof k_examples / sizeof k_examples[0]);
}

const char *hem_start_example_title(int i) {
    return i >= 0 && i < hem_start_example_count() ? k_examples[i].title : "";
}

int hem_start_example_available(const App *app, int i) {
    if (i < 0 || i >= hem_start_example_count()) {
        return 0;
    }
    return example_available(app, &k_examples[i]);
}

void hem_start_open_example(App *app, int i) {
    if (i < 0 || i >= hem_start_example_count()) {
        return;
    }
    if (!app->examples_dir[0]) {
        (void)hem_path_examples_dir(app->examples_dir, sizeof app->examples_dir);
    }
    open_example(app, &k_examples[i]);
}

/* Header: the mark, name and a short line on the left, the two actions on the right. */
static void start_header(App *app, float colw) {
    struct nk_context *ctx = app->w->nk;
    const struct nk_user_font *display = &app->w->ui.font_display->handle;
    const struct nk_user_font *f = ctx->style.font;
    const float h = S(HEM_UI_START_HEADER_H), bh = S(HEM_UI_BUTTON_LG_H), by = (h - bh) * 0.5f;
    const float w_open = S(HEM_UI_START_OPEN_W), w_cont = S(HEM_UI_START_CONT_W),
                gap = S(HEM_UI_GAP);
    /* the background's Pause button, while the background is shown (WCAG 2.2 2.2.2) */
    const float w_bg = hem_start_bg_button_width(app);
    const float w_bgg = w_bg > 0.0f ? w_bg + gap : 0.0f;
    nk_layout_space_begin(ctx, NK_STATIC, h, 4);
    /* the mark, the name and the version on one baseline */
    nk_layout_space_push(ctx, nk_rect(0, 0, colw - w_open - w_cont - 2 * gap - w_bgg, h));
    struct nk_rect b;
    if (nk_widget(&b, ctx) != NK_WIDGET_INVALID) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        const float mark = S(HEM_UI_START_MARK);
        hem_ui_draw_mark(cv, b.x, b.y + (b.h - mark) * 0.5f, mark, app->w->scale);
        const float x = b.x + mark + S(HEM_UI_S3);
        const float bottom = b.y + (b.h + display->height) * 0.5f;
        const float nw = hem_ui_text_bottom(cv, display, x, bottom, "HEM", HEM_COL_TITLE);
        char ver[64];
        snprintf(ver, sizeof ver, "%s", hem_version_string());
        const float vy = bottom - (display->height - f->height) * 0.2f;
        const float vw =
            hem_ui_text_bottom(cv, f, x + nw + S(HEM_UI_S3), vy, ver, HEM_COL_TEXT_DIM);
        hem_brand_near(&app->brand, HEM_BRAND_HEADER,
                       nk_rect(x, bottom - display->height, nw, display->height));
        hem_brand_near(&app->brand, HEM_BRAND_HEADER,
                       nk_rect(x + nw + S(HEM_UI_S3), vy - f->height, vw, f->height));
        /* by the company: a hairline, then the HARCORP wordmark at full white, centred on the
         * band. It grows with the window; when room is short the gaps shrink first, then the
         * wordmark down to its least height, and below that it is left out (brand_fit.h) */
        const float x0 = x + nw + S(HEM_UI_S3) + vw; /* the end of the version */
        const HemBrandFit fit = hem_brand_fit(
            hem_brand_header_h((float)app->w->fb_w / app->w->scale), HEM_UI_BRAND_MIN_H,
            app->brand.wordmark_aspect, b.x + b.w - x0, HEM_UI_BRAND_GAP + HEM_UI_BRAND_PAD + 1.0f,
            HEM_UI_BRAND_GAP_TIGHT + HEM_UI_BRAND_PAD_TIGHT + 1.0f, app->w->scale);
        if (fit.show) {
            const float bx = x0 + S(fit.tight ? HEM_UI_BRAND_GAP_TIGHT : HEM_UI_BRAND_GAP);
            const float cy = b.y + b.h * 0.5f;
            nk_stroke_line(cv, bx, cy - S(HEM_UI_START_RULE_H), bx, cy + S(HEM_UI_START_RULE_H),
                           HEM_UI_HAIRLINE_PX, hem_nk(HEM_COL_PRESSED, 255));
            hem_brand_draw_wordmark(
                ctx, &app->brand, &app->w->ui, HEM_BRAND_HEADER,
                bx + S(HEM_UI_NUDGE_SM) + S(fit.tight ? HEM_UI_BRAND_PAD_TIGHT : HEM_UI_BRAND_PAD),
                cy - fit.h * 0.5f, fit.h, nk_rect(x0, b.y, b.x + b.w - x0, b.h));
        }
    }
    if (w_bg > 0.0f) {
        nk_layout_space_push(ctx, nk_rect(colw - w_open - w_cont - gap - w_bgg, by, w_bg, bh));
        hem_brand_near(&app->brand, HEM_BRAND_HEADER, nk_widget_bounds(ctx));
        hem_start_bg_button(app);
    }
    nk_layout_space_push(ctx, nk_rect(colw - w_open - w_cont - gap, by, w_open, bh));
    hem_brand_near(&app->brand, HEM_BRAND_HEADER, nk_widget_bounds(ctx));
    if (hem_ui_button(ctx, "Open scene\xe2\x80\xa6", HEM_ICON_LOAD, HEM_BTN_PRIMARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        app->request_open_dialog = 1;
    }
    nk_layout_space_push(ctx, nk_rect(colw - w_cont, by, w_cont, bh));
    hem_brand_near(&app->brand, HEM_BRAND_HEADER, nk_widget_bounds(ctx));
    if (hem_ui_button(ctx, "Continue to editor", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        app->start_open = 0;
    }
    nk_layout_space_end(ctx);
}

/* Footer: version and GPU on the left; settings, help links and the copyright on the right. */
static void start_footer(App *app) {
    struct nk_context *ctx = app->w->nk;
    const struct nk_user_font *f = ctx->style.font;
    char info[256];
    snprintf(info, sizeof info, "HEM %s (%s)  \xc2\xb7  %.96s  \xc2\xb7  %s", hem_version_string(),
             hem_git_sha(), app->gpu.adapter_name, hem_gpu_backend_name(app->gpu.backend_type));
    static const char copy[] = "\xc2\xa9 2026 Harcorp Industries";
    const float w_toggle = S(HEM_UI_START_TOGGLE_W),
                w_keys = f->width(f->userdata, f->height, "Keyboard shortcuts", 18),
                w_docs = f->width(f->userdata, f->height, "Documentation", 13),
                w_copy = f->width(f->userdata, f->height, copy, (int)strlen(copy));
    nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, w_toggle);
    nk_layout_row_template_push_static(ctx, w_keys + S(HEM_UI_NUDGE));
    nk_layout_row_template_push_static(ctx, w_docs + S(HEM_UI_NUDGE));
    nk_layout_row_template_push_static(ctx, w_copy + S(HEM_UI_NUDGE));
    nk_layout_row_template_end(ctx);
    hem_ui_label_fit(ctx, info, HEM_COL_TEXT_DIM, app->w->scale);
    if (hem_ui_toggle(ctx, "Show at startup", &app->prefs.show_start, app->w->scale)) {
        hem_prefs_save(&app->prefs);
    }
    if (hem_ui_link(ctx, "Keyboard shortcuts", HEM_COL_TEXT, NK_TEXT_LEFT)) {
        hem_sheet_open(app, HEM_SHEET_SHORTCUTS);
    }
    if (hem_ui_link(ctx, "Documentation", HEM_COL_TEXT, NK_TEXT_LEFT)) {
        if (hem_open_url(HEM_DOCS_URL) != 0) {
            HEM_WARN("cannot open a browser; the documentation is at %s", HEM_DOCS_URL);
        }
    }
    if (hem_ui_link(ctx, copy, HEM_COL_TEXT_DIM, NK_TEXT_RIGHT)) { /* the company's site */
        if (hem_open_url(HEM_BRAND_URL) != 0) {
            HEM_WARN("cannot open a browser; Harcorp Industries is at %s", HEM_BRAND_URL);
        }
    }
}

void hem_start_screen(App *app) {
    struct nk_context *ctx = app->w->nk;
    const struct nk_rect R =
        nk_rect(app->w->r_left.x, app->w->r_left.y,
                app->w->r_right.x + app->w->r_right.w - app->w->r_left.x, app->w->r_left.h);
    const float colw = fminf(R.w - 2 * S(HEM_UI_START_MARGIN), S(HEM_UI_START_MAX_W));
    const float padx = fmaxf(S(HEM_UI_START_MARGIN), (R.w - colw) * 0.5f);
    const float pady = S(HEM_UI_S6);
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(padx, pady));
    if (!nk_begin(ctx, "start", R, NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {
        nk_end(ctx);
        nk_style_pop_vec2(ctx);
        return;
    }
    const struct nk_user_font *lead = &app->w->ui.font_lead->handle;
    const float gap = ctx->style.window.spacing.y;
    const float header_h = S(HEM_UI_START_HEADER_H), footer_h = S(HEM_UI_ROW);

    /* header: mark, name and version; Open and Continue on the right */
    start_header(app, colw);

    /* body between the header and the footer; it scrolls when the window is short */
    const float inner_h =
        fmaxf(S(HEM_UI_START_BODY_MIN_H), R.h - 2 * pady - header_h - footer_h - 2 * gap);
    nk_layout_row_dynamic(ctx, inner_h, 1);
    nk_style_push_vec2(ctx, &ctx->style.window.group_padding, nk_vec2(0, 0));
    if (!nk_group_begin(ctx, "start_body", 0)) {
        nk_style_pop_vec2(ctx);
        start_footer(app);
        nk_end(ctx);
        nk_style_pop_vec2(ctx);
        return;
    }
    spacer(ctx, S(HEM_UI_S1));
    nk_style_push_font(ctx, lead);
    nk_layout_row_dynamic(ctx, lead->height + S(HEM_UI_S1), 1);
    hem_ui_label(ctx, "Simulate antennas, scattering and circuits on your GPU.", HEM_COL_TEXT,
                 NK_TEXT_LEFT);
    nk_style_pop_font(ctx);
    spacer(ctx, S(HEM_UI_S2));

    /* examples on the left, recent files and tips on the right */
    const float side_w = S(HEM_UI_START_SIDE_W);
    const float body_w = nk_window_get_content_region(ctx).w;
    const float ex_w = body_w - side_w - ctx->style.window.spacing.x;
    const int cols = ex_w >= S(3 * HEM_UI_START_CARD_MIN_W) ? 3 : 2;
    const int n_ex = (int)(sizeof k_examples / sizeof k_examples[0]);
    const float card_h = S(HEM_UI_START_CARD_H), row_h = S(HEM_UI_ROW_TITLE);
    const float ex_h =
        row_h + gap + ceilf((float)n_ex / (float)cols) * (card_h + gap) + S(HEM_UI_S2);
    const int n_tips = (int)(sizeof k_tips / sizeof k_tips[0]);
    const int n_recent = app->prefs.n_recent > 0 ? app->prefs.n_recent : 1;
    /* a project with a run or a recording to go back to has a row of actions under its card */
    int n_actions = 0;
    for (int i = 0; i < app->prefs.n_recent && i < HEM_RECENT_MAX && app->recent_info; ++i) {
        n_actions += app->recent_project[i] &&
                     (app->recent_info[i].has_run || app->recent_info[i].has_recording);
    }
    const float side_h = 2 * (row_h + gap) + (float)n_recent * (S(HEM_UI_START_RECENT_H) + gap) +
                         (float)n_actions * (S(HEM_UI_ROW) + gap) + S(HEM_UI_S4) +
                         (float)n_tips * (S(HEM_UI_ROW) + gap) + S(HEM_UI_S2);
    nk_layout_row_template_begin(ctx, fmaxf(ex_h, side_h));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, side_w);
    nk_layout_row_template_end(ctx);

    if (nk_group_begin(ctx, "start_examples", NK_WINDOW_NO_SCROLLBAR)) {
        hem_ui_section(ctx, "Examples", app->w->scale);
        nk_layout_row_dynamic(ctx, card_h, cols);
        for (int i = 0; i < n_ex; ++i) {
            const StartExample *e = &k_examples[i];
            if (!example_available(app, e)) {
                continue;
            }
            if (hem_ui_card(ctx, e->kicker, e->file ? HEM_COL_TEXT : HEM_COL_ACCENT, e->title,
                            e->body, app->w->scale)) {
                open_example(app, e);
            }
        }
        if (!app->examples_dir[0]) {
            nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
            hem_ui_label(ctx, "The example scenes were not found next to the app.",
                         HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        }
        nk_group_end(ctx);
    }
    if (nk_group_begin(ctx, "start_side", NK_WINDOW_NO_SCROLLBAR)) {
        hem_ui_section(ctx, "Recent", app->w->scale);
        int shown = 0;
        for (int i = 0; i < app->prefs.n_recent && i < HEM_RECENT_MAX; ++i) {
            if (!app->recent_ok[i]) {
                continue;
            }
            const char *path = app->prefs.recent[i];
            const char *name = base_name(path);
            char folder[1024];
            snprintf(folder, sizeof folder, "%.*s", (int)(name - path), path);
            const HemProjectInfo *info =
                app->recent_project[i] && app->recent_info ? &app->recent_info[i] : NULL;
            char state[160] = "", body[1200] = "";
            unsigned state_color = HEM_COL_TEXT_DIM;
            if (info) {
                /* the project: its title, what its run did, and its file */
                recent_state(info, state, sizeof state, &state_color);
                snprintf(body, sizeof body, "%s \xc2\xb7 %s", name, folder);
            }
            nk_layout_row_dynamic(ctx, S(HEM_UI_START_RECENT_H), 1);
            if (hem_ui_card(ctx, info ? state : NULL, state_color,
                            info && info->title[0] ? info->title : name, info ? body : folder,
                            app->w->scale)) {
                app->load_mode = 0;
                request_load(app, path);
            }
            if (info && (info->has_run || info->has_recording)) {
                /* one click back into it: Resume (the run goes on), Replay (the recording
                 * plays), Open (as saved); each named for its project for screen readers */
                nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 3);
                char label[200];
                const char *who = info->title[0] ? info->title : name;
                const int can_resume = info->has_run && info->state != HEM_PROJECT_DONE &&
                                       info->state != HEM_PROJECT_FAILED;
                if (can_resume) {
                    snprintf(label, sizeof label, "Resume %s", who);
                    if (hem_ui_button_named(ctx, "Resume", label, HEM_BTN_PRIMARY, app->w->scale)) {
                        app->load_mode = 1;
                        request_load(app, path);
                    }
                } else {
                    nk_spacing(ctx, 1);
                }
                if (info->has_recording) {
                    snprintf(label, sizeof label, "Replay %s", who);
                    if (hem_ui_button_named(ctx, "Replay", label, HEM_BTN_SECONDARY,
                                            app->w->scale)) {
                        app->load_mode = 2;
                        request_load(app, path);
                    }
                } else {
                    nk_spacing(ctx, 1);
                }
                snprintf(label, sizeof label, "Open %s", who);
                if (hem_ui_button_named(ctx, "Open", label, HEM_BTN_SECONDARY, app->w->scale)) {
                    app->load_mode = 0;
                    request_load(app, path);
                }
            }
            ++shown;
        }
        if (!shown) {
            nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
            hem_ui_label(ctx, "Projects and scenes you open will appear here.", HEM_COL_TEXT_DIM,
                         NK_TEXT_LEFT);
        }
        spacer(ctx, S(HEM_UI_S2));
        hem_ui_section(ctx, "Tips", app->w->scale);
        for (int i = 0; i < n_tips; ++i) {
            nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
            hem_ui_label_fit(ctx, k_tips[i], HEM_COL_TEXT_DIM, app->w->scale);
        }
        nk_group_end(ctx);
    }
    nk_group_end(ctx); /* start_body */
    nk_style_pop_vec2(ctx);
    start_footer(app);
    nk_end(ctx);
    nk_style_pop_vec2(ctx);
}
