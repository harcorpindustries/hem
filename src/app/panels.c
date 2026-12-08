/*
 * Panels: status HUD, scene browser, simulation control, slice settings,
 * probe oscilloscope, log and the viewport overlay.
 */
#include "app/agent.h"
#include "app/app.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "io/slice_image.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define S(x) ((x) * app->scale)

static const char *const k_comp_items[8] = {"Ex", "Ey", "Ez", "Hx", "Hy", "Hz", "|E|", "|H|"};
static const char *const k_cmap_items[4] = {"Auto", "Night vision", "Diverging", "Viridis"};
static const unsigned k_trace_colors[HEM_MAX_PLOT_PROBES] = {0x5BFF8F, 0xFFB000, 0x00D8FF,
                                                             0xFF5E9C, 0xC9D9CE, 0x9C7BFF};

static struct nk_rect nkr(HemRect r) {
    return nk_rect(r.x, r.y, r.w, r.h);
}

static const char *unit_for(int comp) {
    return (comp >= 3 && comp != HEM_SLICE_ABS_E) ? "A/m" : "V/m";
}

static unsigned state_color(HemSimState s) {
    switch (s) {
    case HEM_SIM_RUNNING:
        return HEM_COL_WARN;
    case HEM_SIM_UNSTABLE:
    case HEM_SIM_ERROR:
        return HEM_COL_ALERT;
    case HEM_SIM_EMPTY:
        return HEM_COL_TEXT_DIM;
    default:
        return HEM_COL_ACCENT;
    }
}

/* -------------------------------------------------------------- status bar */

/* Label (secondary colour) followed by a value in the monospace font, in one cell. */
static void stat_pair(struct nk_context *ctx, const char *label, const char *value, float scale) {
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *m = hem_theme_font_mono() ? hem_theme_font_mono() : f;
    const int nl = (int)strlen(label), nv = (int)strlen(value);
    const float lw = f->width(f->userdata, f->height, label, nl);
    const float vw = m->width(m->userdata, m->height, value, nv);
    nk_draw_text(cv, nk_rect(b.x, b.y + (b.h - f->height) * 0.5f, lw + 2, f->height), label, nl, f,
                 nk_rgba(0, 0, 0, 0), hem_nk(HEM_COL_TEXT_DIM, 255));
    nk_draw_text(
        cv, nk_rect(b.x + lw + 8.0f * scale, b.y + (b.h - m->height) * 0.5f, vw + 2, m->height),
        value, nv, m, nk_rgba(0, 0, 0, 0), hem_nk(HEM_COL_TITLE, 255));
}

static const char *state_title(HemSimState st) {
    switch (st) {
    case HEM_SIM_EMPTY:
        return "No scene";
    case HEM_SIM_READY:
        return "Ready";
    case HEM_SIM_RUNNING:
        return "Running";
    case HEM_SIM_PAUSED:
        return "Paused";
    case HEM_SIM_DONE:
        return "Complete";
    case HEM_SIM_UNSTABLE:
        return "Unstable";
    case HEM_SIM_ERROR:
        return "Error";
    }
    return "";
}

/* Shorten `text` in place with a trailing ellipsis until it is at most `width` pixels wide
 * (labels are not clipped to their widget). */
static void fit_text(const struct nk_user_font *f, char *text, size_t size, float width) {
    int n = (int)strlen(text);
    if (f->width(f->userdata, f->height, text, n) <= width) {
        return;
    }
    static const char ell[] = "\xe2\x80\xa6";
    while (n > 0) {
        --n;
        while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80) {
            --n; /* whole UTF-8 characters only */
        }
        char tmp[256];
        snprintf(tmp, sizeof tmp, "%.*s%s", n, text, ell);
        if (f->width(f->userdata, f->height, tmp, (int)strlen(tmp)) <= width) {
            snprintf(text, size, "%s", tmp);
            return;
        }
    }
    text[0] = '\0';
}

static void status_bar(App *app) {
    struct nk_context *ctx = &app->nk;
    HemSim *sim = &app->sim;
    if (!nk_begin(ctx, "status", nkr(app->r_status), NK_WINDOW_NO_SCROLLBAR)) {
        nk_end(ctx);
        return;
    }
    char buf[160], val[96];
    const float h = app->r_status.h - S(16);
    /* Fixed columns (logical px): brand, state, step, agent, clock always; time, speed and
     * memory while they fit; the GPU name takes what is left, or goes when under 80 px.
     * Spacing per column and the window padding as in hem_theme_apply. */
    const float avail = app->r_status.w / app->scale - 2 * 14 - 8;
    float used = 118 + 116 + 150 + 96 + 84 + 4 * 8;
    const int show_time = used + 130 + 8 <= avail;
    used += show_time ? 130 + 8 : 0;
    const int show_speed = used + 150 + 8 <= avail;
    used += show_speed ? 150 + 8 : 0;
    const int show_mem = used + 130 + 8 <= avail;
    used += show_mem ? 130 + 8 : 0;
    const float gpu_w = avail - used - 8;
    nk_layout_row_begin(ctx, NK_STATIC, h, 10);

    /* brand */
    nk_layout_row_push(ctx, S(118));
    {
        struct nk_rect b;
        if (nk_widget(&b, ctx) != NK_WIDGET_INVALID) {
            struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
            const struct nk_user_font *tf =
                hem_theme_font_title() ? hem_theme_font_title() : ctx->style.font;
            const struct nk_user_font *f = ctx->style.font;
            const float tw = tf->width(tf->userdata, tf->height, "HEM", 3);
            nk_draw_text(cv, nk_rect(b.x, b.y + (b.h - tf->height) * 0.5f, tw + 2, tf->height),
                         "HEM", 3, tf, nk_rgba(0, 0, 0, 0), hem_nk(HEM_COL_TITLE, 255));
            snprintf(buf, sizeof buf, "v%s", hem_version_string());
            const int n = (int)strlen(buf);
            nk_draw_text(cv,
                         nk_rect(b.x + tw + S(8), b.y + (b.h - f->height) * 0.5f, S(70), f->height),
                         buf, n, f, nk_rgba(0, 0, 0, 0), hem_nk(HEM_COL_TEXT_DIM, 255));
        }
    }
    nk_layout_row_push(ctx, S(116));
    hem_ui_tag(ctx, state_title(sim->state), state_color(sim->state), sim->state == HEM_SIM_RUNNING,
               app->scale);

    nk_layout_row_push(ctx, S(150));
    if (sim->has_setup) {
        snprintf(val, sizeof val, "%u / %u", hem_sim_step_index(sim), sim->setup.steps);
    } else {
        snprintf(val, sizeof val, "-");
    }
    stat_pair(ctx, "Step", val, app->scale);

    if (show_time) {
        nk_layout_row_push(ctx, S(130));
        snprintf(val, sizeof val, "%.4f ns", hem_sim_time(sim) * 1e9);
        stat_pair(ctx, "Time", val, app->scale);
    }
    if (show_speed) {
        nk_layout_row_push(ctx, S(150));
        snprintf(val, sizeof val, "%.1f Mcell/s", sim->rate_mcells);
        stat_pair(ctx, "Speed", val, app->scale);
    }
    if (show_mem) {
        nk_layout_row_push(ctx, S(130));
        snprintf(val, sizeof val, "%.1f MiB",
                 sim->has_setup ? (double)hem_fdtd_setup_gpu_bytes(&sim->setup) / 1048576.0 : 0.0);
        stat_pair(ctx, "Memory", val, app->scale);
    }

    /* AI agent link: opens the card that starts it and shows how to connect */
    nk_layout_row_push(ctx, S(96));
    {
        const int on = hem_agent_running(app);
        if (hem_ui_button(ctx, on ? "Agent on" : "Agent", HEM_ICON_NONE,
                          on ? HEM_BTN_PRIMARY : HEM_BTN_SECONDARY, HEM_COL_ACCENT, app->scale)) {
            app->agent_card = !app->agent_card;
        }
    }

    if (gpu_w >= 80) {
        nk_layout_row_push(ctx, S(gpu_w));
        snprintf(buf, sizeof buf, "%.96s \xc2\xb7 %s", app->gpu.adapter_name,
                 hem_gpu_backend_name(app->gpu.backend_type));
        fit_text(ctx->style.font, buf, sizeof buf, S(gpu_w) - S(4));
        hem_ui_label(ctx, buf, HEM_COL_TEXT_DIM, NK_TEXT_RIGHT);
    } else if (gpu_w > 0) {
        nk_layout_row_push(ctx, S(gpu_w));
        nk_spacing(ctx, 1);
    }

    nk_layout_row_push(ctx, S(84));
    time_t now = time(NULL);
    struct tm *utc = gmtime(&now);
    if (utc) {
        snprintf(buf, sizeof buf, "%02d:%02d:%02d UTC", utc->tm_hour, utc->tm_min, utc->tm_sec);
    } else {
        snprintf(buf, sizeof buf, "--:--:-- UTC");
    }
    hem_ui_mono(ctx, buf, HEM_COL_TEXT, NK_TEXT_RIGHT);
    nk_layout_row_end(ctx);
    nk_end(ctx);
}

/* -------------------------------------------------------------- scene panel */

static void kv(struct nk_context *ctx, const char *k, const char *v, float scale) {
    nk_layout_row_begin(ctx, NK_DYNAMIC, 15.0f * scale, 2);
    nk_layout_row_push(ctx, 0.40f);
    hem_ui_label(ctx, k, HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
    nk_layout_row_push(ctx, 0.60f);
    hem_ui_mono(ctx, v, HEM_COL_TITLE, NK_TEXT_RIGHT);
    nk_layout_row_end(ctx);
}

static void kvf(struct nk_context *ctx, const char *k, float scale, const char *fmt, ...) {
    char v[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(v, sizeof v, fmt, ap);
    va_end(ap);
    kv(ctx, k, v, scale);
}

static void selectable_row(App *app, int kind, int index, const char *text) {
    nk_bool sel = app->sel_kind == kind && app->sel_index == index;
    nk_layout_row_dynamic(&app->nk, S(22), 1);
    if (nk_selectable_label(&app->nk, text, NK_TEXT_LEFT, &sel)) {
        app->sel_kind = sel ? kind : 0;
        app->sel_index = index;
    }
}

/* ------------------------------------------------------------ property editors */

/* Editors write straight into the in-memory scene and mark it dirty; "Apply" rebuilds the
 * grid. Values are shown in display units (`unit` converts SI -> display). */

static void edit_row_label(App *app, const char *k) {
    struct nk_context *ctx = &app->nk;
    nk_layout_row_begin(ctx, NK_DYNAMIC, S(22), 2);
    nk_layout_row_push(ctx, 0.40f);
    hem_ui_label(ctx, k, HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
    nk_layout_row_push(ctx, 0.60f);
}

static void edit_num(App *app, const char *k, double *v, double unit, double lo, double hi,
                     double step) {
    struct nk_context *ctx = &app->nk;
    edit_row_label(app, k);
    double d = *v * unit;
    const double before = d;
    nk_property_double(ctx, "#", lo, &d, hi, step, (float)(step * 0.25));
    nk_layout_row_end(ctx);
    if (d != before) {
        *v = d / unit;
        app->scene_dirty = 1;
    }
}

static void edit_vec3(App *app, const char *k, double v[3], double unit, double lo, double hi,
                      double step) {
    struct nk_context *ctx = &app->nk;
    static const char *const axes[3] = {"#X ", "#Y ", "#Z "};
    nk_layout_row_dynamic(ctx, S(16), 1);
    hem_ui_label(ctx, k, HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
    nk_layout_row_dynamic(ctx, S(22), 3);
    for (int i = 0; i < 3; ++i) {
        double d = v[i] * unit;
        const double before = d;
        nk_property_double(ctx, axes[i], lo, &d, hi, step, (float)(step * 0.25));
        if (d != before) {
            v[i] = d / unit;
            app->scene_dirty = 1;
        }
    }
}

static int edit_combo(App *app, const char *k, int value, const char **items, int count) {
    struct nk_context *ctx = &app->nk;
    edit_row_label(app, k);
    const float w = nk_widget_width(ctx);
    const int nv = nk_combo(ctx, items, count, value, (int)S(22),
                            nk_vec2(w, S(24) * (float)(count < 8 ? count : 8) + S(14)));
    nk_layout_row_end(ctx);
    if (nv != value) {
        app->scene_dirty = 1;
    }
    return nv;
}

static void edit_waveform(App *app, HemWaveform *w) {
    static const char *waves[4] = {"Gaussian", "Mod. Gaussian", "Ricker", "CW"};
    w->type = (HemWaveformType)edit_combo(app, "Waveform", (int)w->type, waves, 4);
    edit_num(app, "Amplitude", &w->amplitude, 1.0, -1e9, 1e9, 0.1);
    if (w->type == HEM_WAVE_GAUSSIAN) {
        edit_num(app, "f max (GHz)", &w->f_max, 1e-9, 1e-3, 1e4, 0.1);
    } else {
        edit_num(app, "f0 (GHz)", &w->f0, 1e-9, 1e-3, 1e4, 0.1);
    }
    if (w->type == HEM_WAVE_MOD_GAUSSIAN) {
        edit_num(app, "Bandwidth (GHz)", &w->bandwidth, 1e-9, 1e-3, 1e4, 0.1);
    }
}

static void properties(App *app) {
    struct nk_context *ctx = &app->nk;
    HemScene *sc = &app->sim.scene;
    const float s = app->scale;
    if (!app->sim.has_scene || app->sel_kind == 0) {
        nk_layout_row_dynamic(ctx, S(16), 1);
        hem_ui_label(ctx, "Select an item above to edit it", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        return;
    }
    const double mm = 1e3;
    static const char *e_comps[3] = {"Ex", "Ey", "Ez"};
    static const char *all_comps[6] = {"Ex", "Ey", "Ez", "Hx", "Hy", "Hz"};
    static const char *axes[3] = {"X", "Y", "Z"};
    if (app->sel_kind == 5) {
        if (sc->steps > 0) {
            double st = (double)sc->steps;
            edit_num(app, "Steps", &st, 1.0, 10.0, 1e8, 100.0);
            sc->steps = (long)(st + 0.5);
        } else {
            edit_num(app, "Duration (ns)", &sc->duration, 1e9, 1e-3, 1e6, 0.1);
        }
        edit_num(app, "Courant", &sc->courant, 1.0, 0.05, 1.0, 0.01);
        nk_layout_row_dynamic(ctx, S(20), 1);
        nk_bool conf = sc->conformal;
        if (hem_ui_toggle(ctx, "Conformal PEC", &conf, app->scale)) {
            sc->conformal = conf;
            app->scene_dirty = 1;
        }
        edit_vec3(app, "Cell size (mm)", sc->cell, mm, 1e-3, 1e4, 0.1);
        edit_vec3(app, "Domain min (mm)", sc->domain_min, mm, -1e6, 1e6, 1.0);
        edit_vec3(app, "Domain max (mm)", sc->domain_max, mm, -1e6, 1e6, 1.0);
    } else if (app->sel_kind == 1 && app->sel_index < sc->n_materials) {
        HemMaterial *m = &sc->materials[app->sel_index];
        kv(ctx, "Name", m->name, s);
        if (app->sel_index < 2) {
            kv(ctx, "Type", m->pec ? "PEC (built-in)" : "Vacuum (built-in)", s);
        } else if (m->pec) {
            kv(ctx, "Type", "PEC", s);
        } else {
            kv(ctx, "Type", m->npoles ? "Dispersive" : "Dielectric", s);
            edit_num(app, m->npoles ? "\xce\xb5\xe2\x88\x9e" : "\xce\xb5r", &m->eps_r, 1.0, 1.0,
                     1e4, 0.1);
            edit_num(app, "\xce\xbcr", &m->mu_r, 1.0, 1.0, 1e4, 0.1);
            edit_num(app, "\xcf\x83 (S/m)", &m->sigma, 1.0, 0.0, 1e8, 0.001);
            edit_num(app, "\xcf\x83m (\xce\xa9/m)", &m->sigma_m, 1.0, 0.0, 1e8, 1.0);
            if (m->npoles) {
                kvf(ctx, "Poles", s, "%d (edit in JSON)", m->npoles);
            }
        }
    } else if (app->sel_kind == 2 && app->sel_index < sc->n_shapes) {
        HemShape *sh = &sc->shapes[app->sel_index];
        static const char *const types[6] = {"Box",        "Sphere",    "Cylinder",
                                             "Mesh (STL)", "Thin wire", "Sheet"};
        const char *names[HEM_MAX_MATERIALS];
        for (int i = 0; i < sc->n_materials; ++i) {
            names[i] = sc->materials[i].name;
        }
        kv(ctx, "Name", sh->name, s);
        kv(ctx, "Type", types[sh->type], s);
        sh->material = edit_combo(app, "Material", sh->material, names, sc->n_materials);
        if (sh->type == HEM_SHAPE_MESH) {
            const char *path = hem_mesh_path(sh->mesh);
            const char *base = path;
            for (const char *p = path; *p; ++p) {
                if (*p == '/' || *p == '\\') {
                    base = p + 1;
                }
            }
            kv(ctx, "File", base, s);
            kvf(ctx, "Triangles", s, "%u", hem_mesh_triangle_count(sh->mesh));
            edit_num(app, "Scale (to m)", &sh->scale, 1.0, 1e-9, 1e6, 0.0001);
            edit_vec3(app, "Offset (mm)", sh->translate, mm, -1e6, 1e6, 0.5);
            double mn[3], mx[3];
            hem_mesh_raw_bounds(sh->mesh, mn, mx);
            kvf(ctx, "Size (mm)", s, "%.1f x %.1f x %.1f", (mx[0] - mn[0]) * sh->scale * mm,
                (mx[1] - mn[1]) * sh->scale * mm, (mx[2] - mn[2]) * sh->scale * mm);
        } else if (sh->type == HEM_SHAPE_BOX) {
            edit_vec3(app, "Min (mm)", sh->min, mm, -1e6, 1e6, 0.5);
            edit_vec3(app, "Max (mm)", sh->max, mm, -1e6, 1e6, 0.5);
        } else if (sh->type == HEM_SHAPE_WIRE) {
            edit_vec3(app, "Start (mm)", sh->min, mm, -1e6, 1e6, 0.5);
            edit_vec3(app, "End (mm)", sh->max, mm, -1e6, 1e6, 0.5);
            edit_num(app, "Radius (mm)", &sh->radius, mm, 1e-6, 1e6, 0.01);
            nk_layout_row_dynamic(ctx, S(16), 1);
            hem_ui_label(ctx, "Along one axis; radius below half a cell", HEM_COL_TEXT_DIM,
                         NK_TEXT_LEFT);
        } else if (sh->type == HEM_SHAPE_SHEET) {
            edit_vec3(app, "Min (mm)", sh->min, mm, -1e6, 1e6, 0.5);
            edit_vec3(app, "Max (mm)", sh->max, mm, -1e6, 1e6, 0.5);
            edit_num(app, "Resistance (\xce\xa9/sq)", &sh->sheet_resistance, 1.0, 0.0, 1e9, 1.0);
            nk_layout_row_dynamic(ctx, S(16), 1);
            hem_ui_label(ctx, "Min = max on the normal axis; 0 \xce\xa9/sq uses the material",
                         HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        } else {
            edit_vec3(app, sh->type == HEM_SHAPE_SPHERE ? "Center (mm)" : "Base center (mm)",
                      sh->center, mm, -1e6, 1e6, 0.5);
            edit_num(app, "Radius (mm)", &sh->radius, mm, 1e-3, 1e6, 0.1);
            if (sh->type == HEM_SHAPE_CYLINDER) {
                edit_num(app, "Height (mm)", &sh->height, mm, 1e-3, 1e6, 0.5);
                sh->axis = edit_combo(app, "Axis", sh->axis, axes, 3);
            }
        }
    } else if (app->sel_kind == 3 && app->sel_index < sc->n_sources) {
        HemSource *src = &sc->sources[app->sel_index];
        kv(ctx, "Name", src->name, s);
        src->component =
            (HemComponent)edit_combo(app, "Component", (int)src->component % 3, e_comps, 3);
        edit_vec3(app, "Position (mm)", src->position, mm, -1e6, 1e6, 0.5);
        edit_waveform(app, &src->wave);
    } else if (app->sel_kind == 4 && app->sel_index < sc->n_probes) {
        HemProbe *p = &sc->probes[app->sel_index];
        kv(ctx, "Name", p->name, s);
        p->component = (HemComponent)edit_combo(app, "Component", (int)p->component, all_comps, 6);
        edit_vec3(app, "Position (mm)", p->position, mm, -1e6, 1e6, 0.5);
    }
}

static void scene_panel(App *app) {
    struct nk_context *ctx = &app->nk;
    HemSim *sim = &app->sim;
    if (!nk_begin(ctx, "scene", nkr(app->r_left), NK_WINDOW_BORDER)) {
        nk_end(ctx);
        return;
    }
    hem_ui_section(ctx, "Scene", app->scale);
    nk_layout_row_template_begin(ctx, S(24));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, S(68));
    nk_layout_row_template_push_static(ctx, S(28));
    nk_layout_row_template_end(ctx);
    nk_flags ev = nk_edit_string_zero_terminated(
        ctx, (nk_flags)NK_EDIT_FIELD | (nk_flags)NK_EDIT_SIG_ENTER, app->path_edit,
        (int)sizeof app->path_edit, nk_filter_default);
    if (ev & NK_EDIT_COMMITTED) {
        app->request_load = 1;
    }
    if (hem_ui_button(ctx, "Open", HEM_ICON_LOAD, HEM_BTN_SECONDARY, HEM_COL_ACCENT, app->scale)) {
        app->request_open_dialog = 1;
    }
    if (hem_ui_icon_button(ctx, HEM_ICON_HOME, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                           "Start screen: examples and recent files", app->scale)) {
        hem_start_show(app);
    }
#ifdef __APPLE__
#define MOD_KEY "Cmd"
#else
#define MOD_KEY "Ctrl"
#endif
    nk_layout_row_template_begin(ctx, S(24));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, S(28));
    nk_layout_row_template_push_static(ctx, S(28));
    nk_layout_row_template_end(ctx);
    if (hem_ui_button(ctx, "Reload", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->scale)) {
        app->request_reload = 1;
    }
    if (hem_ui_button(ctx, "Save", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT, app->scale)) {
        app->request_save = 1;
    }
    if (hem_ui_button(ctx, "Save as", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->scale)) {
        app->request_save_as = 1;
    }
    if (hem_ui_icon_button(ctx, HEM_ICON_UNDO, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                           "Undo (" MOD_KEY "+Z)", app->scale)) {
        app->request_undo = 1;
    }
    if (hem_ui_icon_button(ctx, HEM_ICON_REDO, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                           "Redo (" MOD_KEY "+Shift+Z)", app->scale)) {
        app->request_redo = 1;
    }
    nk_layout_row_dynamic(ctx, S(14), 1);
    hem_ui_label(ctx, "Type a path and press Enter, or drop a .json file", HEM_COL_TEXT_DIM,
                 NK_TEXT_LEFT);

    if (sim->error[0]) {
        nk_layout_row_dynamic(ctx, S(30), 1);
        nk_label_colored_wrap(ctx, sim->error, hem_nk(HEM_COL_ALERT, 255));
    }
    if (sim->has_scene) {
        const HemScene *sc = &sim->scene;
        nk_layout_row_dynamic(ctx, S(18), 1);
        hem_ui_label(ctx, sc->name, HEM_COL_TEXT, NK_TEXT_LEFT);
        char buf[160];
        selectable_row(app, 5, 0, "Grid and time");
        snprintf(buf, sizeof buf, "Materials  %d", sc->n_materials);
        if (nk_tree_push_hashed(ctx, NK_TREE_NODE, buf, NK_MAXIMIZED, "materials", 9, 0)) {
            for (int i = 0; i < sc->n_materials; ++i) {
                const HemMaterial *m = &sc->materials[i];
                if (m->pec) {
                    snprintf(buf, sizeof buf, "%s  \xc2\xb7  PEC", m->name);
                } else {
                    snprintf(buf, sizeof buf, "%s  \xc2\xb7  \xce\xb5r %.3g", m->name, m->eps_r);
                }
                selectable_row(app, 1, i, buf);
            }
            nk_tree_pop(ctx);
        }
        snprintf(buf, sizeof buf, "Objects  %d", sc->n_shapes);
        if (nk_tree_push_hashed(ctx, NK_TREE_NODE, buf, NK_MAXIMIZED, "objects", 7, 0)) {
            static const char *const types[6] = {"Box",  "Sphere",    "Cylinder",
                                                 "Mesh", "Thin wire", "Sheet"};
            for (int i = 0; i < sc->n_shapes; ++i) {
                const int mi = sc->shapes[i].material;
                snprintf(buf, sizeof buf, "%s  \xc2\xb7  %s, %s", sc->shapes[i].name,
                         types[(int)sc->shapes[i].type % 6],
                         mi >= 0 && mi < sc->n_materials ? sc->materials[mi].name : "?");
                selectable_row(app, 2, i, buf);
            }
            nk_tree_pop(ctx);
        }
        snprintf(buf, sizeof buf, "Sources  %d",
                 sc->n_sources + sc->n_ports + (sc->plane_wave.enabled ? 1 : 0));
        if (nk_tree_push_hashed(ctx, NK_TREE_NODE, buf, NK_MAXIMIZED, "sources", 7, 0)) {
            if (sc->plane_wave.enabled) {
                snprintf(buf, sizeof buf, "Plane wave %c%c, E%c",
                         sc->plane_wave.direction > 0 ? '+' : '-', "XYZ"[sc->plane_wave.axis],
                         "xyz"[sc->plane_wave.polarization]);
                nk_layout_row_dynamic(ctx, S(16), 1);
                hem_ui_label(ctx, buf, HEM_COL_WARN, NK_TEXT_LEFT);
            }
            for (int i = 0; i < sc->n_ports; ++i) {
                snprintf(buf, sizeof buf, "Port %s (%c, %.0f \xce\xa9)%s", sc->ports[i].name,
                         "XYZ"[sc->ports[i].axis], sc -> ports[i].impedance,
                         sc->ports[i].excite ? " *" : "");
                nk_layout_row_dynamic(ctx, S(16), 1);
                hem_ui_label(ctx, buf, HEM_COL_WARN, NK_TEXT_LEFT);
            }
            for (int i = 0; i < sc->n_sources; ++i) {
                snprintf(buf, sizeof buf, "%s  %s", sc->sources[i].name,
                         hem_component_name(sc->sources[i].component));
                selectable_row(app, 3, i, buf);
            }
            nk_tree_pop(ctx);
        }
        snprintf(buf, sizeof buf, "Probes  %d", sc->n_probes);
        if (nk_tree_push_hashed(ctx, NK_TREE_NODE, buf, NK_MAXIMIZED, "probes", 6, 0)) {
            for (int i = 0; i < sc->n_probes; ++i) {
                snprintf(buf, sizeof buf, "%s  %s", sc->probes[i].name,
                         hem_component_name(sc->probes[i].component));
                selectable_row(app, 4, i, buf);
            }
            nk_tree_pop(ctx);
        }
    }
    const int locked = sim->sweep_active; /* every port of a sweep runs the same scene */
    if (sim->has_scene && !locked) {
        enum { N_ADD = 9 };
        static const char *const add_items[N_ADD] = {"Box",       "Sphere",   "Cylinder",
                                                     "Thin wire", "Sheet",    "Source",
                                                     "Probe",     "Material", "Mesh (STL)..."};
        static const int add_kind[N_ADD] = {HEM_ADD_BOX,   HEM_ADD_SPHERE,   HEM_ADD_CYLINDER,
                                            HEM_ADD_WIRE,  HEM_ADD_SHEET,    HEM_ADD_SOURCE,
                                            HEM_ADD_PROBE, HEM_ADD_MATERIAL, -1};
        nk_layout_row_dynamic(ctx, S(24), 1);
        const float w = nk_widget_width(ctx);
        if (nk_combo_begin_symbol_label(ctx, "Add item", NK_SYMBOL_PLUS,
                                        nk_vec2(w, S(24) * (float)N_ADD + S(16)))) {
            nk_layout_row_dynamic(ctx, S(22), 1);
            for (int i = 0; i < N_ADD; ++i) {
                if (nk_combo_item_label(ctx, add_items[i], NK_TEXT_LEFT)) {
                    if (add_kind[i] < 0) {
                        app->request_add_mesh = 1;
                    } else {
                        app->request_add = add_kind[i] + 1;
                    }
                }
            }
            nk_combo_end(ctx);
        }
    }
    hem_ui_section(ctx, "Properties", app->scale);
    if (locked) {
        static const char msg[] = "Editing is paused while the S-parameter sweep runs. Cancel "
                                  "the sweep to edit now.";
        const float w = nk_window_get_content_region(ctx).w;
        nk_layout_row_dynamic(ctx, hem_ui_note_height(ctx, msg, w, app->scale), 1);
        hem_ui_note(ctx, msg, HEM_COL_WARN, app->scale);
        nk_end(ctx);
        return;
    }
    if (app->sim.has_scene && app->sel_kind >= 1 && app->sel_kind <= 4) {
        nk_layout_row_dynamic(ctx, S(24), 2);
        if (hem_ui_button(ctx, "Duplicate", HEM_ICON_PLUS, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          app->scale)) {
            app->request_duplicate = 1;
        }
        if (hem_ui_button(ctx, "Delete", HEM_ICON_MINUS, HEM_BTN_DANGER, HEM_COL_ACCENT,
                          app->scale)) {
            app->request_delete = 1;
        }
    }
    if (app->scene_dirty) {
        nk_layout_row_dynamic(ctx, S(20), 1);
        hem_ui_tag(ctx, "Edited, not applied yet", HEM_COL_WARN, 0, app->scale);
        nk_layout_row_dynamic(ctx, S(26), 2);
        if (hem_ui_button(ctx, "Apply", HEM_ICON_NONE, HEM_BTN_PRIMARY, HEM_COL_ACCENT,
                          app->scale)) {
            app->request_apply = 1;
        }
        if (hem_ui_button(ctx, "Revert", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          app->scale)) {
            app->request_revert = 1;
        }
    }
    properties(app);
    nk_end(ctx);
}

/* -------------------------------------------------------------- control panel */

static void oscilloscope(App *app, float height) {
    struct nk_context *ctx = &app->nk;
    HemSim *sim = &app->sim;
    nk_layout_row_dynamic(ctx, height, 1);
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) {
        return;
    }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    /* plot well and graticule 10 x 8 in the plot tones of DESIGN.md (no outline) */
    nk_fill_rect(cv, b, hem_theme_radius(HEM_UI_R_SM) * app->scale, hem_nk(0x0C0F0E, 255));
    for (int i = 1; i < 10; ++i) {
        float x = b.x + b.w * (float)i / 10.0f;
        nk_stroke_line(cv, x, b.y, x, b.y + b.h, 1.0f, hem_nk(0x1C2420, 255));
    }
    for (int i = 1; i < 8; ++i) {
        float y = b.y + b.h * (float)i / 8.0f;
        nk_stroke_line(cv, b.x, y, b.x + b.w, y, 1.0f, hem_nk(i == 4 ? 0x27312C : 0x1C2420, 255));
    }
    if (!sim->has_setup || !sim->setup.nprobe || sim->probe_upto < 2) {
        const struct nk_user_font *f = ctx->style.font;
        const char *msg = "No signal";
        float tw = f->width(f->userdata, f->height, msg, 9);
        nk_draw_text(
            cv, nk_rect(b.x + (b.w - tw) * 0.5f, b.y + b.h * 0.5f - f->height, tw + 2, f->height),
            msg, 9, f, nk_rgba(0, 0, 0, 0), hem_nk(HEM_COL_TEXT_DIM, 255));
        return;
    }
    const uint32_t np = sim->setup.nprobe;
    const uint32_t total = sim->setup.steps;
    const uint32_t have = sim->probe_upto;
    const int nplot = (int)(np < HEM_MAX_PLOT_PROBES ? np : HEM_MAX_PLOT_PROBES);
    /* per-trace normalisation so E and H probes share the screen */
    for (int p = 0; p < nplot; ++p) {
        if (app->plot_hidden[p]) {
            continue;
        }
        float peak = 0.0f;
        for (uint32_t n = 0; n < have; ++n) {
            float v = fabsf(sim->probe_hist[(size_t)n * np + (uint32_t)p]);
            if (v > peak && isfinite(v)) {
                peak = v;
            }
        }
        if (peak <= 0.0f) {
            continue;
        }
        const int cols = (int)b.w;
        const struct nk_color col = hem_nk(k_trace_colors[p], 230);
        float prev_y = 0.0f;
        for (int x = 0; x < cols; ++x) {
            uint32_t n0 = (uint32_t)((double)x / cols * total);
            uint32_t n1 = (uint32_t)((double)(x + 1) / cols * total);
            if (n0 >= have) {
                break;
            }
            if (n1 > have) {
                n1 = have;
            }
            if (n1 <= n0) {
                n1 = n0 + 1;
            }
            float lo = 1e30f, hi = -1e30f;
            for (uint32_t n = n0; n < n1; ++n) {
                float v = sim->probe_hist[(size_t)n * np + (uint32_t)p] / peak;
                if (app->plot_db) {
                    float a = fabsf(v);
                    v = a > 1e-6f ? 1.0f + 20.0f * log10f(a) / 60.0f : -1.0f;
                    v = v < -1.0f ? -1.0f : v * 2.0f - 1.0f;
                }
                lo = v < lo ? v : lo;
                hi = v > hi ? v : hi;
            }
            const float yc = b.y + b.h * 0.5f;
            const float amp = b.h * 0.45f;
            float ylo = yc - hi * amp, yhi = yc - lo * amp;
            float px = b.x + (float)x + 0.5f;
            if (x > 0) {
                nk_stroke_line(cv, px - 1.0f, prev_y, px, 0.5f * (ylo + yhi), 1.0f * app->scale,
                               col);
            }
            if (yhi - ylo > 1.0f) {
                nk_stroke_line(cv, px, ylo, px, yhi, 1.0f, col);
            }
            prev_y = 0.5f * (ylo + yhi);
        }
    }
    /* sweep cursor at the current step, and the replayed step while reviewing */
    float cx = b.x + b.w * (float)hem_sim_step_index(sim) / (float)total;
    nk_stroke_line(cv, cx, b.y, cx, b.y + b.h, 1.0f, hem_nk(HEM_COL_WARN, 140));
    const HemTimeline *tl = &app->tl;
    if (tl->reviewing && tl->count > 0) {
        const float rx = b.x + b.w * (float)tl->step[tl->cursor] / (float)total;
        nk_stroke_line(cv, rx, b.y, rx, b.y + b.h, 1.5f * app->scale, hem_nk(HEM_COL_TITLE, 220));
    }
}

/* Pre-run checks under the run controls: "Ready" with the grid resolution when all is
 * well, otherwise each issue with a dot in its level's colour and its fix as a button. */
static void checks_block(App *app) {
    struct nk_context *ctx = &app->nk;
    HemSim *sim = &app->sim;
    if (!sim->has_scene) {
        return;
    }
    if (app->checks_frame < 0 || app->frame - app->checks_frame >= 15) {
        hem_checks_run(&sim->scene, &app->checks);
        app->checks_frame = app->frame;
    }
    const HemCheckReport *r = &app->checks;
    int serious = 0;
    for (int i = 0; i < r->n; ++i) {
        serious += r->items[i].level != HEM_CHECK_INFO;
    }
    char buf[256];
    if (!serious) {
        nk_layout_row_template_begin(ctx, S(20));
        nk_layout_row_template_push_static(ctx, S(70));
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_end(ctx);
        hem_ui_tag(ctx, "Ready", HEM_COL_ACCENT, 0, app->scale);
        if (r->cells_per_wl > 0.0) {
            snprintf(buf, sizeof buf, "%.0f cells per wavelength at %.3g GHz", r->cells_per_wl,
                     r->f_hi * 1e-9);
            hem_ui_label(ctx, buf, HEM_COL_TEXT_DIM, NK_TEXT_RIGHT);
        } else {
            nk_spacing(ctx, 1);
        }
    }
    const float w = nk_window_get_content_region(ctx).w;
    for (int i = 0; i < r->n && i < 4; ++i) {
        const HemCheck *c = &r->items[i];
        const unsigned col = c->level == HEM_CHECK_ERROR  ? HEM_COL_ALERT
                             : c->level == HEM_CHECK_WARN ? HEM_COL_WARN
                                                          : HEM_COL_TEXT_DIM;
        /* the level in words as well as in colour */
        snprintf(buf, sizeof buf, "%s%s",
                 c->level == HEM_CHECK_ERROR  ? "Error: "
                 : c->level == HEM_CHECK_WARN ? "Warning: "
                                              : "",
                 c->text);
        nk_layout_row_dynamic(ctx, hem_ui_note_height(ctx, buf, w, app->scale), 1);
        hem_ui_note(ctx, buf, col, app->scale);
        if (c->fix != HEM_FIX_NONE) {
            nk_layout_row_template_begin(ctx, S(24));
            nk_layout_row_template_push_static(ctx, S(16));
            nk_layout_row_template_push_static(ctx, S(150));
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_end(ctx);
            nk_spacing(ctx, 1);
            if (hem_ui_button(ctx, c->fix_label, HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                              app->scale)) {
                app->request_fix = i + 1;
            }
            nk_spacing(ctx, 1);
        }
    }
}

static void control_panel(App *app) {
    struct nk_context *ctx = &app->nk;
    HemSim *sim = &app->sim;
    const float s = app->scale;
    if (!nk_begin(ctx, "control", nkr(app->r_right), NK_WINDOW_BORDER)) {
        nk_end(ctx);
        return;
    }
    char buf[160];
    hem_ui_section(ctx, "Simulation", s);
    nk_layout_row_template_begin(ctx, S(34));
    nk_layout_row_template_push_static(ctx, S(46));
    nk_layout_row_template_push_static(ctx, S(34));
    nk_layout_row_template_push_static(ctx, S(34));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
    const int running = sim->state == HEM_SIM_RUNNING;
    if (hem_ui_icon_button(ctx, running ? HEM_ICON_PAUSE : HEM_ICON_PLAY, HEM_BTN_PRIMARY,
                           running ? HEM_COL_WARN : HEM_COL_ACCENT,
                           running ? "Pause (Space)" : "Run (Space)", s)) {
        app->request_run = 1;
    }
    if (hem_ui_icon_button(ctx, HEM_ICON_STEP, HEM_BTN_SECONDARY, HEM_COL_ACCENT, "Step once (.)",
                           s)) {
        app->request_step = 1;
    }
    if (hem_ui_icon_button(ctx, HEM_ICON_RESET, HEM_BTN_DANGER, HEM_COL_ACCENT, "Reset fields (R)",
                           s)) {
        app->request_reset = 1;
    }
    if (sim->has_setup) {
        snprintf(buf, sizeof buf, "%.0f%%",
                 100.0 * (double)hem_sim_step_index(sim) / (double)sim->setup.steps);
        hem_ui_mono(ctx, buf, HEM_COL_TEXT, NK_TEXT_RIGHT);
        nk_layout_row_dynamic(ctx, S(4), 1);
        nk_size cur = hem_sim_step_index(sim);
        nk_progress(ctx, &cur, sim->setup.steps, nk_false);
    } else {
        nk_spacing(ctx, 1);
    }
    nk_layout_row_dynamic(ctx, S(20), 2);
    nk_bool autos = sim->auto_speed;
    if (hem_ui_toggle(ctx, "Auto speed", &autos, app->scale)) {
        sim->auto_speed = autos;
    }
    nk_property_int(ctx, "#Steps/frame", 1, &sim->steps_per_frame, 2000, 1, 0.5f);
    checks_block(app);

    if (sim->has_setup) {
        const HemFdtdSetup *g = &sim->setup;
        kvf(ctx, "Grid", s, "%u x %u x %u", g->nx, g->ny, g->nz);
        kvf(ctx, "Nodes", s, "%.3f M", (double)g->n * 1e-6);
        kvf(ctx, "Cell", s, "%.3g x %.3g x %.3g mm", g->dx * 1e3, g->dy * 1e3, g->dz * 1e3);
        kvf(ctx, "Time step", s, "%.4g ps", g->dt * 1e12);
        kvf(ctx, "PML", s, "%u / %u / %u cells", g->np[0], g->np[1], g->np[2]);
        nk_layout_row_dynamic(ctx, S(24), 2);
        if (hem_ui_button(ctx, "Fields .vti", HEM_ICON_EXPORT, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          s)) {
            app->request_export_fields = 1;
        }
        if (hem_ui_button(ctx, "Probes .csv", HEM_ICON_EXPORT, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          s)) {
            app->request_export_probes = 1;
        }
    }

    hem_ui_section(ctx, "Field view", s);
    nk_layout_row_template_begin(ctx, S(24));
    nk_layout_row_template_push_static(ctx, S(60));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
    hem_ui_label(ctx, "Plane", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
    {
        static const char *const axes[3] = {"YZ", "XZ", "XY"};
        const int a = hem_ui_segmented(ctx, axes, 3, app->view.axis, s);
        if (a != app->view.axis) {
            app->view.axis = a;
            hem_app_default_view(app);
        }
    }
    if (sim->has_setup) {
        const HemFdtdSetup *g = &sim->setup;
        const uint32_t nmax[3] = {g->nx, g->ny, g->nz};
        const double d[3] = {g->dx, g->dy, g->dz};
        nk_layout_row_template_begin(ctx, S(20));
        nk_layout_row_template_push_static(ctx, S(60));
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_push_static(ctx, S(96));
        nk_layout_row_template_end(ctx);
        hem_ui_label(ctx, "Slice", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        nk_slider_int(ctx, 0, &app->view.index, (int)nmax[app->view.axis] - 1, 1);
        snprintf(buf, sizeof buf, "%c=%.2f mm", "XYZ"[app->view.axis],
                 (g->origin[app->view.axis] + app->view.index * d[app->view.axis]) * 1e3);
        nk_label(ctx, buf, NK_TEXT_RIGHT);
    }
    nk_layout_row_dynamic(ctx, S(22), 2);
    app->view.component =
        nk_combo(ctx, k_comp_items, 8, app->view.component, (int)S(20), nk_vec2(S(150), S(200)));
    app->view.colormap =
        nk_combo(ctx, k_cmap_items, 4, app->view.colormap, (int)S(20), nk_vec2(S(170), S(120)));
    nk_layout_row_dynamic(ctx, S(20), 2);
    nk_bool ar = app->view.auto_range;
    if (hem_ui_toggle(ctx, "Auto range", &ar, app->scale)) {
        if (!ar) {
            app->view.range = app->slice.display_range;
        }
        app->view.auto_range = ar;
    }
    snprintf(buf, sizeof buf, "\xc2\xb1%.3e %s", (double)app->slice.display_range,
             unit_for(app->view.component));
    nk_label(ctx, buf, NK_TEXT_RIGHT);
    if (!app->view.auto_range) {
        nk_layout_row_dynamic(ctx, S(22), 2);
        if (hem_ui_button(ctx, "Range", HEM_ICON_MINUS, HEM_BTN_SECONDARY, HEM_COL_ACCENT, s)) {
            app->view.range *= 0.5f;
        }
        if (hem_ui_button(ctx, "Range", HEM_ICON_PLUS, HEM_BTN_SECONDARY, HEM_COL_ACCENT, s)) {
            app->view.range *= 2.0f;
        }
    }
    nk_layout_row_dynamic(ctx, S(20), 2);
    nk_bool lg = app->view.log_scale;
    if (hem_ui_toggle(ctx, "Log scale", &lg, app->scale)) {
        app->view.log_scale = lg;
    }
    if (app->view.log_scale) {
        nk_property_float(ctx, "#dB", 10.0f, &app->view.log_db, 120.0f, 5.0f, 0.5f);
    } else {
        nk_spacing(ctx, 1);
    }
    nk_layout_row_dynamic(ctx, S(20), 3);
    nk_bool mat = app->view.show_materials, pml = app->view.show_pml, fx = app->view.effects;
    if (hem_ui_toggle(ctx, "Materials", &mat, app->scale)) {
        app->view.show_materials = mat;
    }
    if (hem_ui_toggle(ctx, "PML", &pml, app->scale)) {
        app->view.show_pml = pml;
    }
    if (hem_ui_toggle(ctx, "Effects", &fx, app->scale)) {
        app->view.effects = fx;
    }

    hem_ui_section(ctx, "Probes", s);
    /* leave room below the plot for up to 4 legend rows + the log toggle + padding */
    const int legend_rows =
        sim->has_setup ? (int)(sim->setup.nprobe < HEM_MAX_PLOT_PROBES ? sim->setup.nprobe
                                                                       : HEM_MAX_PLOT_PROBES)
                       : 0;
    const int extra_row = sim->has_setup && sim->setup.nprobe > HEM_MAX_PLOT_PROBES;
    float remaining = app->r_right.h - (nk_widget_bounds(ctx).y - app->r_right.y) -
                      S(30.0f * (float)(legend_rows + extra_row) + 72.0f);
    if (remaining < S(64)) {
        remaining = S(64); /* small windows: the plot shrinks before the legend is clipped */
    }
    oscilloscope(app, remaining);
    if (sim->has_setup && sim->setup.nprobe) {
        const HemFdtdSetup *g = &sim->setup;
        const int nplot = (int)(g->nprobe < HEM_MAX_PLOT_PROBES ? g->nprobe : HEM_MAX_PLOT_PROBES);
        for (int p = 0; p < nplot; ++p) {
            nk_layout_row_template_begin(ctx, S(16));
            nk_layout_row_template_push_static(ctx, S(18));
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_push_static(ctx, S(110));
            nk_layout_row_template_end(ctx);
            struct nk_rect sw;
            if (nk_widget(&sw, ctx) != NK_WIDGET_INVALID) {
                const float q = S(8);
                struct nk_rect sq = nk_rect(sw.x + 2, sw.y + (sw.h - q) * 0.5f, q, q);
                nk_fill_rect(nk_window_get_canvas(ctx), sq, 0,
                             hem_nk(k_trace_colors[p], app->plot_hidden[p] ? 50 : 255));
                if (hem_ui_clicked(ctx, sw)) {
                    app->plot_hidden[p] = !app->plot_hidden[p];
                }
            }
            snprintf(buf, sizeof buf, "%s [%s]", g->probe_name[p],
                     hem_component_name(g->probe_comp[p]));
            nk_label(ctx, buf, NK_TEXT_LEFT);
            float last =
                sim->probe_upto
                    ? sim->probe_hist[(size_t)(sim->probe_upto - 1) * g->nprobe + (uint32_t)p]
                    : 0.0f;
            snprintf(buf, sizeof buf, "%+.3e", (double)last);
            hem_ui_label(ctx, buf, k_trace_colors[p], NK_TEXT_RIGHT);
        }
        if (g->nprobe > HEM_MAX_PLOT_PROBES) {
            nk_layout_row_dynamic(ctx, S(16), 1);
            snprintf(buf, sizeof buf, "%u more not plotted: export the probes to see all",
                     g->nprobe - HEM_MAX_PLOT_PROBES);
            hem_ui_label(ctx, buf, HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        }
        nk_layout_row_dynamic(ctx, S(20), 2);
        nk_bool db = app->plot_db;
        if (hem_ui_toggle(ctx, "Log scale (60 dB)", &db, app->scale)) {
            app->plot_db = db;
        }
    }
    nk_end(ctx);
}

/* -------------------------------------------------------------- log panel */

static void log_panel(App *app) {
    struct nk_context *ctx = &app->nk;
    if (!nk_begin(ctx, "log", nkr(app->r_log), NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {
        nk_end(ctx);
        return;
    }
    hem_ui_section(ctx, "Log", app->scale);
    nk_layout_row_dynamic(ctx, app->r_log.h - S(40), 1);
    static nk_uint scroll_x = 0, scroll_y = 0;
    const HemLogBuf *lb = &app->log;
    if (lb->serial != app->log_seen) {
        if (app->log_follow) {
            scroll_y = 0x7FFFFFFFu; /* follow the tail, unless the user scrolled back */
        }
        app->log_seen = lb->serial;
    }
    if (hem_theme_font_mono()) {
        nk_style_push_font(ctx, hem_theme_font_mono());
    }
    if (nk_group_scrolled_offset_begin(ctx, &scroll_x, &scroll_y, "log-lines", 0)) {
        char buf[64];
        for (unsigned i = 0; i < lb->count; ++i) {
            const HemLogLine *l = hem_logbuf_line(lb, i);
            nk_layout_row_template_begin(ctx, S(15));
            nk_layout_row_template_push_static(ctx, S(110));
            nk_layout_row_template_push_static(ctx, S(44));
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_end(ctx);
            int minutes = (int)(l->t / 60.0);
            snprintf(buf, sizeof buf, "[T+%02d:%06.3f]", minutes, l->t - 60.0 * minutes);
            hem_ui_label(ctx, buf, HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            unsigned c = l->level == HEM_LOG_FAIL   ? HEM_COL_ALERT
                         : l->level == HEM_LOG_WARN ? HEM_COL_WARN
                         : l->level == HEM_LOG_INFO ? HEM_COL_ACCENT
                                                    : HEM_COL_TEXT_DIM;
            hem_ui_label(ctx, hem_log_level_tag(l->level), c, NK_TEXT_LEFT);
            nk_label(ctx, l->text, NK_TEXT_LEFT);
        }
        nk_group_end(ctx);
        /* follow new lines only while the view is at (or near) the bottom */
        const float row = S(15) + ctx->style.window.spacing.y;
        const float content = (float)lb->count * row;
        const float view = app->r_log.h - S(40);
        app->log_follow = (float)scroll_y + view >= content - 2.0f * row;
    }
    if (hem_theme_font_mono()) {
        nk_style_pop_font(ctx);
    }
    nk_end(ctx);
}

/* -------------------------------------------------------------- viewport overlay */

static int project(const App *app, const double pos[3], HemComponent comp, float *sx, float *sy,
                   int *on_plane) {
    const HemFdtdSetup *g = &app->sim.setup;
    uint32_t ijk[3];
    hem_fdtd_node_for(g, comp, pos, ijk);
    int ua, va;
    if (app->view.axis == 0) {
        ua = 1;
        va = 2;
    } else if (app->view.axis == 1) {
        ua = 0;
        va = 2;
    } else {
        ua = 0;
        va = 1;
    }
    uint32_t w, h;
    hem_slice_dims(g, app->view.axis, &w, &h);
    const HemRect r = app->r_slice;
    *sx = r.x + ((float)ijk[ua] + 0.5f) / (float)w * r.w;
    *sy = r.y + r.h - ((float)ijk[va] + 0.5f) / (float)h * r.h;
    *on_plane = (int)ijk[app->view.axis] == app->view.index;
    return 1;
}

static void overlay_text(struct nk_command_buffer *cv, const struct nk_user_font *f, float x,
                         float y, const char *t, unsigned hex, unsigned char a) {
    int len = (int)strlen(t);
    float tw = f->width(f->userdata, f->height, t, len);
    nk_draw_text(cv, nk_rect(x, y, tw + 2, f->height), t, len, f, nk_rgba(0, 0, 0, 0),
                 hem_nk(hex, a));
}

static void viewport_overlay(App *app) {
    struct nk_context *ctx = &app->nk;
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    if (nk_begin(ctx, "viewport", nkr(app->r_view),
                 NK_WINDOW_BACKGROUND | NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_NO_INPUT)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        const struct nk_user_font *f = ctx->style.font;
        HemSim *sim = &app->sim;
        char buf[200];
        const HemRect v = app->r_view;
        nk_push_scissor(cv, nkr(v));
        if (sim->has_setup) {
            const HemRect r = app->r_slice;
            const HemFdtdSetup *g = &sim->setup;
            nk_stroke_rect(cv, nkr(r), 0, 1.0f, hem_nk(HEM_COL_ACCENT, 140));
            /* axis ticks along the slice edges, every 10 mm */
            int ua = app->view.axis == 0 ? 1 : 0, va = app->view.axis == 2 ? 1 : 2;
            const double d[3] = {g->dx, g->dy, g->dz};
            uint32_t w, h;
            hem_slice_dims(g, app->view.axis, &w, &h);
            const double len_u = (double)(w - 1) * d[ua], len_v = (double)(h - 1) * d[va];
            for (int t = 0; t <= 40; ++t) {
                double mm = t * 10.0;
                double fu = (mm * 1e-3) / len_u, fv = (mm * 1e-3) / len_v;
                if (fu <= 1.0) {
                    float x = r.x + (float)fu * r.w;
                    nk_stroke_line(cv, x, r.y + r.h, x, r.y + r.h + S(5), 1.0f,
                                   hem_nk(HEM_COL_ACCENT, 160));
                }
                if (fv <= 1.0) {
                    float y = r.y + r.h - (float)fv * r.h;
                    nk_stroke_line(cv, r.x - S(5), y, r.x, y, 1.0f, hem_nk(HEM_COL_ACCENT, 160));
                }
            }
            snprintf(buf, sizeof buf, "%c -> %.0f mm", "XYZ"[ua], len_u * 1e3);
            overlay_text(cv, f, r.x + S(6), r.y + r.h - f->height - S(4), buf, HEM_COL_TEXT_DIM,
                         255);
            snprintf(buf, sizeof buf, "%c ^ %.0f mm", "XYZ"[va], len_v * 1e3);
            overlay_text(cv, f, r.x + S(6), r.y + S(4), buf, HEM_COL_TEXT_DIM, 255);

            /* TFSF box: dashed amber outline where the plane cuts it */
            if (g->tfsf) {
                const int32_t idx2 = 2 * app->view.index;
                const int a = app->view.axis;
                if (idx2 >= g->tf_lo2[a] && idx2 <= g->tf_hi2[a]) {
                    uint32_t pw_, ph_;
                    hem_slice_dims(g, a, &pw_, &ph_);
                    const int32_t big = 0x3FFFFFF;
                    float u0 = g->tf_lo2[ua] < -big ? 0.0f : (float)g->tf_lo2[ua] * 0.5f;
                    float u1 = g->tf_hi2[ua] > big ? (float)(pw_ - 1) : (float)g->tf_hi2[ua] * 0.5f;
                    float v0 = g->tf_lo2[va] < -big ? 0.0f : (float)g->tf_lo2[va] * 0.5f;
                    float v1 = g->tf_hi2[va] > big ? (float)(ph_ - 1) : (float)g->tf_hi2[va] * 0.5f;
                    const float x0 = r.x + (u0 + 0.5f) / (float)pw_ * r.w;
                    const float x1 = r.x + (u1 + 0.5f) / (float)pw_ * r.w;
                    const float y0 = r.y + r.h - (v0 + 0.5f) / (float)ph_ * r.h;
                    const float y1 = r.y + r.h - (v1 + 0.5f) / (float)ph_ * r.h;
                    const struct nk_color bc = hem_nk(HEM_COL_WARN, 200);
                    const float dash = S(6);
                    for (float x = x0; x < x1; x += 2 * dash) {
                        float xe = fminf(x + dash, x1);
                        nk_stroke_line(cv, x, y0, xe, y0, 1.0f, bc);
                        nk_stroke_line(cv, x, y1, xe, y1, 1.0f, bc);
                    }
                    for (float y = y1; y < y0; y += 2 * dash) {
                        float ye = fminf(y + dash, y0);
                        nk_stroke_line(cv, x0, y, x0, ye, 1.0f, bc);
                        nk_stroke_line(cv, x1, y, x1, ye, 1.0f, bc);
                    }
                    overlay_text(cv, f, x0 + S(4), y1 + S(2), "TF/SF", HEM_COL_WARN, 200);
                }
            }

            /* sources: amber diamonds; probes: green reticles */
            for (int i = 0; i < sim->scene.n_sources; ++i) {
                float x, y;
                int on;
                project(app, sim->scene.sources[i].position, sim->scene.sources[i].component, &x,
                        &y, &on);
                const float q = S(6);
                const float pts[8] = {x, y - q, x + q, y, x, y + q, x - q, y};
                const int pulse = ((long)(hem_clock_seconds() * 3.0)) & 1;
                nk_stroke_polygon(cv, pts, 4, S(1.5f),
                                  hem_nk(HEM_COL_WARN, on ? (pulse ? 255 : 150) : 70));
                overlay_text(cv, f, x + q + S(3), y - f->height * 0.5f, sim->scene.sources[i].name,
                             HEM_COL_WARN, on ? 255 : 90);
            }
            for (int i = 0; i < sim->scene.n_probes; ++i) {
                float x, y;
                int on;
                project(app, sim->scene.probes[i].position, sim->scene.probes[i].component, &x, &y,
                        &on);
                const float q = S(6);
                const struct nk_color c = hem_nk(HEM_COL_ACCENT, on ? 255 : 80);
                nk_stroke_circle(cv, nk_rect(x - q, y - q, 2 * q, 2 * q), S(1.2f), c);
                nk_stroke_line(cv, x - q - S(4), y, x - q + S(2), y, S(1.2f), c);
                nk_stroke_line(cv, x + q - S(2), y, x + q + S(4), y, S(1.2f), c);
                nk_stroke_line(cv, x, y - q - S(4), x, y - q + S(2), S(1.2f), c);
                nk_stroke_line(cv, x, y + q - S(2), x, y + q + S(4), S(1.2f), c);
            }

            /* header line */
            snprintf(buf, sizeof buf,
                     "%s plane  \xc2\xb7  %c = %.2f mm  \xc2\xb7  %s  \xc2\xb7  \xc2\xb1%.2e %s",
                     app->view.axis == 0 ? "YZ" : (app->view.axis == 1 ? "XZ" : "XY"),
                     "xyz"[app->view.axis],
                     (g->origin[app->view.axis] + app->view.index * d[app->view.axis]) * 1e3,
                     k_comp_items[app->view.component], (double)app -> slice.display_range,
                     unit_for(app->view.component));
            /* header at the top left, beside the view tabs while it fits, else under them;
             * the dim hint line only when it fits too */
            const HemRect tabs = hem_results_tabs_rect(app);
            const float beside = tabs.x - S(12) - (v.x + S(14));
            const float head_w = f->width(f->userdata, f->height, buf, (int)strlen(buf));
            const int below = head_w > beside;
            const float hx = v.x + S(14), hy = below ? tabs.y + tabs.h + S(8) : v.y + S(10);
            const float room = below ? v.w - S(28) : beside;
            if (head_w <= room) {
                overlay_text(cv, f, hx, hy, buf, HEM_COL_TITLE, 255);
            } else { /* very narrow: drop the position and range */
                snprintf(buf, sizeof buf, "%s plane  \xc2\xb7  %s",
                         app->view.axis == 0 ? "YZ" : (app->view.axis == 1 ? "XZ" : "XY"),
                         k_comp_items[app->view.component]);
                overlay_text(cv, f, hx, hy, buf, HEM_COL_TITLE, 255);
            }
            snprintf(buf, sizeof buf,
                     "Zoom %.2fx   \xc2\xb7   scroll to zoom, right-drag to pan, [ ] slice, "
                     "1/2/3 plane, Space to run",
                     (double)app->zoom);
            if (f->width(f->userdata, f->height, buf, (int)strlen(buf)) > room) {
                snprintf(buf, sizeof buf, "Zoom %.2fx", (double)app->zoom);
            }
            overlay_text(cv, f, hx, hy + f->height + S(2), buf, HEM_COL_TEXT_DIM, 255);

            /* crosshair + readout */
            if (app->cursor_u >= 0) {
                const float mx = (float)app->mouse_x, my = (float)app->mouse_y;
                const struct nk_color ch = hem_nk(HEM_COL_ACCENT, 110);
                nk_stroke_line(cv, r.x, my, r.x + r.w, my, 1.0f, ch);
                nk_stroke_line(cv, mx, r.y, mx, r.y + r.h, 1.0f, ch);
                double pu = g->origin[ua] + app->cursor_u * d[ua];
                double pv = g->origin[va] + app->cursor_v * d[va];
                snprintf(buf, sizeof buf, "%c %7.2f mm  %c %7.2f mm  %s %+.3e %s", "XYZ"[ua],
                         pu * 1e3, "XYZ"[va], pv * 1e3, k_comp_items[app->view.component],
                         app -> slice.cursor_valid ? (double)app->slice.cursor_value : 0.0,
                         unit_for(app->view.component));
                const float bw = f->width(f->userdata, f->height, buf, (int)strlen(buf)) + S(12);
                float bx = mx + S(14), by = my + S(14);
                if (bx + bw > v.x + v.w) {
                    bx = mx - bw - S(14);
                }
                nk_fill_rect(cv, nk_rect(bx, by, bw, f->height + S(8)), 0, hem_nk(HEM_COL_BG, 225));
                nk_stroke_rect(cv, nk_rect(bx, by, bw, f->height + S(8)), 0, 1.0f,
                               hem_nk(HEM_COL_ACCENT, 200));
                overlay_text(cv, f, bx + S(6), by + S(4), buf, HEM_COL_ACCENT, 255);
            }

            /* colour bar: the slice's own colour map (src/io/slice_image.c matches
             * shaders/slice.wgsl), linear 0.6 gamma like the unlogged slice */
            const float cbw = S(180), cbh = S(8);
            const float cbx = v.x + v.w - cbw - S(20), cby = v.y + v.h - S(26);
            int cmap = app->view.colormap;
            if (cmap == HEM_CMAP_AUTO) {
                cmap = app->view.component >= HEM_SLICE_ABS_E ? HEM_CMAP_NIGHT : HEM_CMAP_DIVERGING;
            }
            const int signed_map = app->view.component < HEM_SLICE_ABS_E && cmap != HEM_CMAP_NIGHT;
            enum { RAMP = 48 };
            float ramp[RAMP];
            for (int i = 0; i < RAMP; ++i) {
                const float t = (float)i / (float)(RAMP - 1);
                ramp[i] = signed_map ? 2.0f * t - 1.0f : t;
            }
            HemSliceStyle st;
            memset(&st, 0, sizeof st);
            st.cmap = cmap == HEM_CMAP_NIGHT       ? HEM_IMAGE_CMAP_NIGHT
                      : cmap == HEM_CMAP_DIVERGING ? HEM_IMAGE_CMAP_DIVERGING
                                                   : HEM_IMAGE_CMAP_VIRIDIS;
            st.is_signed = signed_map;
            st.range = 1.0f;
            st.scale = 1;
            uint8_t *px = NULL;
            if (hem_slice_to_rgba(ramp, RAMP, 1, &st, &px) >= 0.0f && px) {
                for (int i = 0; i < RAMP; ++i) {
                    const uint8_t *c = px + 4 * i;
                    nk_fill_rect(cv, nk_rect(cbx + cbw * (float)i / RAMP, cby, cbw / RAMP + 1, cbh),
                                 0, nk_rgba(c[0], c[1], c[2], 255));
                }
            }
            free(px);
            nk_stroke_rect(cv, nk_rect(cbx, cby, cbw, cbh), 0, 1.0f, hem_nk(HEM_COL_BORDER, 255));
            if (app->view.log_scale) {
                snprintf(buf, sizeof buf, signed_map ? "\xc2\xb1%.0f dB" : "\xe2\x88\x92%.0f dB",
                         (double)app->view.log_db);
            } else if (signed_map) {
                snprintf(buf, sizeof buf, "-%.1e", (double)app->slice.display_range);
            } else {
                snprintf(buf, sizeof buf, "0");
            }
            overlay_text(cv, f, cbx, cby + cbh + S(2), buf, HEM_COL_TEXT_DIM, 255);
            snprintf(buf, sizeof buf, "+%.1e %s", (double)app->slice.display_range,
                     unit_for(app->view.component));
            overlay_text(cv, f, cbx + cbw - f->width(f->userdata, f->height, buf, (int)strlen(buf)),
                         cby + cbh + S(2), buf, HEM_COL_TEXT_DIM, 255);
        } else {
            overlay_text(cv, f, v.x + S(14), v.y + S(10), "No scene loaded", HEM_COL_TITLE, 255);
            overlay_text(cv, f, v.x + S(14), v.y + S(12) + f->height,
                         "Open a scene file, drop one on the window, or pick an example",
                         HEM_COL_TEXT_DIM, 255);
        }
    }
    nk_end(ctx);
    nk_style_pop_style_item(ctx);
}

/* 3D view: toolbar (top left) and a one-line hint (bottom left). */
static void view3d_overlay(App *app) {
    struct nk_context *ctx = &app->nk;
    const HemRect v = app->r_view;
    HemView3D *v3 = &app->v3d;
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(0, 0));
    /* beside the view tabs when both fit, else on a row of its own under them */
    const HemRect tabs = hem_results_tabs_rect(app);
    const float bar_y =
        v.x + S(14) + S(430) + S(12) <= tabs.x ? v.y + S(12) : tabs.y + tabs.h + S(8);
    if (nk_begin(ctx, "view3dbar", nk_rect(v.x + S(14), bar_y, S(430), S(26)),
                 NK_WINDOW_NO_SCROLLBAR)) {
        nk_layout_row_begin(ctx, NK_STATIC, S(26), 7);
        nk_layout_row_push(ctx, S(88));
        int xr = v3->xray;
        if (hem_ui_toggle(ctx, "X-ray", &xr, app->scale)) {
            v3->xray = xr;
        }
        nk_layout_row_push(ctx, S(84));
        int sl = v3->show_slice;
        if (hem_ui_toggle(ctx, "Slice", &sl, app->scale)) {
            v3->show_slice = sl;
        }
        nk_layout_row_push(ctx, S(64));
        if (hem_ui_button(ctx, "Fit", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          app->scale) &&
            app->sim.has_scene) {
            hem_view3d_reset_camera(v3, &app->sim.scene);
        }
        static const char *const axes[3] = {"X", "Y", "Z"};
        for (int a = 0; a < 3; ++a) {
            nk_layout_row_push(ctx, S(36));
            if (hem_ui_button(ctx, axes[a], HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                              app->scale)) {
                hem_view3d_look_along(v3, a);
            }
        }
        nk_layout_row_end(ctx);
    }
    nk_end(ctx);
    if (!app->tour.active) {
        if (nk_begin(ctx, "view3dhint", nk_rect(v.x + S(14), v.y + v.h - S(28), v.w - S(28), S(18)),
                     NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_NO_INPUT | NK_WINDOW_BACKGROUND)) {
            nk_layout_row_dynamic(ctx, S(18), 1);
            hem_ui_label(
                ctx, "Drag: orbit    Right-drag: pan    Scroll: zoom    Click: select    F: fit",
                HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        }
        nk_end(ctx);
    }
    nk_style_pop_vec2(ctx);
    nk_style_pop_style_item(ctx);
}

/* Tour caption: a card centred near the bottom of the viewport, fading in on change. */
static void tour_caption(App *app) {
    const HemTour *t = &app->tour;
    if (!t->active || !t->title[0]) {
        return;
    }
    struct nk_context *ctx = &app->nk;
    const HemRect v = app->r_view;
    const struct nk_user_font *tf = &app->ui.font_display->handle;
    const struct nk_user_font *f = &app->ui.font_lead->handle;
    const float pad = S(24);
    const float tw = tf->width(tf->userdata, tf->height, t->title, (int)strlen(t->title));
    const float sw = f->width(f->userdata, f->height, t->sub, (int)strlen(t->sub));
    const float w = fminf(v.w - S(48), fmaxf(tw, sw) + 2 * pad + S(6));
    const float h = tf->height + f->height + S(44);
    const struct nk_rect r = nk_rect(v.x + (v.w - w) * 0.5f, v.y + v.h - h - S(36), w, h);
    float a = (float)(t->t_caption / 0.35);
    a = a > 1.0f ? 1.0f : a;
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    if (nk_begin(ctx, "caption", r, NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_NO_INPUT)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        nk_fill_rect(cv, r, hem_theme_radius(HEM_UI_R_MD),
                     hem_nk(HEM_COL_PANEL, (nk_byte)(238 * a)));
        nk_fill_rect(cv, nk_rect(r.x, r.y + S(16), S(4), h - S(32)), 0,
                     hem_nk(HEM_COL_ACCENT, (nk_byte)(255 * a)));
        nk_draw_text(cv, nk_rect(r.x + pad + S(6), r.y + S(16), w - 2 * pad, tf->height), t->title,
                     (int)strlen(t->title), tf, nk_rgba(0, 0, 0, 0),
                     hem_nk(HEM_COL_TITLE, (nk_byte)(255 * a)));
        nk_draw_text(
            cv, nk_rect(r.x + pad + S(6), r.y + S(26) + tf->height, w - 2 * pad, f->height), t->sub,
            (int)strlen(t->sub), f, nk_rgba(0, 0, 0, 0), hem_nk(HEM_COL_TEXT, (nk_byte)(255 * a)));
    }
    nk_end(ctx);
    nk_style_pop_style_item(ctx);
}

/* "Save changes?" over a dimmed window. Answers go to app->confirm_choice. */
void hem_confirm_dialog(App *app) {
    struct nk_context *ctx = &app->nk;
    const struct nk_rect full = nk_rect(0, 0, (float)app->fb_w, (float)app->fb_h);
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(0, 0));
    if (nk_begin(ctx, "confirm", full, NK_WINDOW_NO_SCROLLBAR)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        nk_fill_rect(cv, full, 0, hem_nk(HEM_COL_BG, 170));
        const float w = S(460), h = S(164);
        const struct nk_rect card = nk_rect((full.w - w) * 0.5f, (full.h - h) * 0.45f, w, h);
        nk_fill_rect(cv, card, hem_theme_radius(HEM_UI_R_LG) * app->scale,
                     hem_nk(HEM_COL_PANEL, 255));
        const char *name = app->current_path;
        for (const char *p = app->current_path; *p; ++p) {
            if (*p == '/' || *p == '\\') {
                name = p + 1;
            }
        }
        const int reset = app->confirm_kind == HEM_CONFIRM_RESET;
        char title[160];
        if (reset) {
            snprintf(title, sizeof title, "Discard the run at step %u?",
                     hem_sim_step_index(&app->sim));
        } else if (name[0]) {
            snprintf(title, sizeof title, "Save changes to %.100s?", name);
        } else {
            snprintf(title, sizeof title, "Save changes to this scene?");
        }
        const struct nk_user_font *tf =
            hem_theme_font_title() ? hem_theme_font_title() : ctx->style.font;
        const struct nk_user_font *f = ctx->style.font;
        nk_draw_text(cv, nk_rect(card.x + S(24), card.y + S(24), w - S(48), tf->height), title,
                     (int)strlen(title), tf, nk_rgba(0, 0, 0, 0), hem_nk(HEM_COL_TITLE, 255));
        const char *body = !reset ? "Your edits are lost if you don't save them."
                           : app->scene_dirty
                               ? "Edits are applied; the fields restart from zero."
                               : "Fields, probe traces and recording restart from zero.";
        nk_draw_text(cv, nk_rect(card.x + S(24), card.y + S(58), w - S(48), f->height), body,
                     (int)strlen(body), f, nk_rgba(0, 0, 0, 0), hem_nk(HEM_COL_TEXT_DIM, 255));
        nk_layout_space_begin(ctx, NK_STATIC, full.h, 3);
        const float bh = S(30), by = card.y + h - S(24) - bh;
        float bx = card.x + w - S(24);
        const float bw[3] = {S(96), S(108), S(96)};
        if (reset) { /* Discard (danger) and Cancel */
            bx -= bw[1];
            nk_layout_space_push(ctx, nk_rect(bx, by, bw[1], bh));
            const char *go = app->pending == HEM_PENDING_RESET  ? "Reset"
                             : app->pending == HEM_PENDING_STEP ? "Apply"
                                                                : "Run again";
            if (hem_ui_button(ctx, go, HEM_ICON_NONE, HEM_BTN_DANGER, HEM_COL_ACCENT, app->scale)) {
                app->confirm_choice = 2;
            }
        } else {
            bx -= bw[0];
            nk_layout_space_push(ctx, nk_rect(bx, by, bw[0], bh));
            if (hem_ui_button(ctx, "Save", HEM_ICON_NONE, HEM_BTN_PRIMARY, HEM_COL_ACCENT,
                              app->scale)) {
                app->confirm_choice = 1;
            }
            bx -= S(8) + bw[1];
            nk_layout_space_push(ctx, nk_rect(bx, by, bw[1], bh));
            if (hem_ui_button(ctx, "Don't save", HEM_ICON_NONE, HEM_BTN_DANGER, HEM_COL_ACCENT,
                              app->scale)) {
                app->confirm_choice = 2;
            }
        }
        bx -= S(8) + bw[2];
        nk_layout_space_push(ctx, nk_rect(bx, by, bw[2], bh));
        if (hem_ui_button(ctx, "Cancel", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          app->scale)) {
            app->confirm_choice = 3;
        }
        nk_layout_space_end(ctx);
    }
    nk_end(ctx);
    nk_style_pop_vec2(ctx);
    nk_style_pop_style_item(ctx);
}

/* Timeline under the field view: play the recorded frames, scrub, or go back to live. */
static void timeline_bar(App *app) {
    HemTimeline *tl = &app->tl;
    HemSim *sim = &app->sim;
    if (tl->count < 2 || !sim->has_setup || tl->axis != app->view.axis ||
        tl->index != app->view.index) {
        return;
    }
    struct nk_context *ctx = &app->nk;
    const HemRect v = app->r_view;
    const float h = S(40);
    /* beside the colour bar (field view) while there is room, else above it */
    float right = app->view_mode == 0 ? S(230) : S(14);
    float y = v.y + v.h - h - (app->view_mode == 0 ? S(36) : S(40));
    if (app->view_mode == 0 && v.w - S(14) - right < S(320)) {
        right = S(14);
        y = v.y + v.h - h - S(48);
    }
    const struct nk_rect r = nk_rect(v.x + S(14), y, v.w - S(14) - right, h);
    if (r.w < S(220)) {
        return;
    }
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(S(8), S(6)));
    if (nk_begin(ctx, "timeline", r, NK_WINDOW_NO_SCROLLBAR)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        nk_fill_rect(cv, r, hem_theme_radius(HEM_UI_R_MD) * app->scale, hem_nk(HEM_COL_PANEL, 235));
        nk_layout_row_template_begin(ctx, S(28));
        nk_layout_row_template_push_static(ctx, S(28));
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_push_static(ctx, S(150));
        nk_layout_row_template_push_static(ctx, S(84));
        nk_layout_row_template_end(ctx);
        const int playing = tl->playing && tl->reviewing;
        if (hem_ui_icon_button(
                ctx, playing ? HEM_ICON_PAUSE : HEM_ICON_PLAY, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                playing ? "Pause playback" : "Play the recording (Left / Right step)",
                app->scale)) {
            if (playing) {
                tl->playing = 0;
            } else {
                if (!tl->reviewing || tl->cursor >= tl->count - 1) {
                    hem_timeline_seek(tl, 0);
                }
                tl->playing = 1;
                tl->play_acc = 0.0;
            }
        }
        int cur = tl->reviewing ? tl->cursor : tl->count - 1;
        const int before = cur;
        nk_slider_int(ctx, 0, &cur, tl->count - 1, 1);
        if (cur != before) {
            tl->playing = 0;
            hem_timeline_seek(tl, cur);
        }
        const uint32_t step = tl->reviewing ? tl->step[tl->cursor] : hem_sim_step_index(sim);
        char buf[64];
        snprintf(buf, sizeof buf, "%u  %.3f ns", step, step * sim->setup.dt * 1e9);
        hem_ui_mono(ctx, buf, tl->reviewing ? HEM_COL_WARN : HEM_COL_TEXT, NK_TEXT_RIGHT);
        if (tl->reviewing) {
            if (hem_ui_button(ctx, "Live", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                              app->scale)) {
                hem_timeline_live(tl);
            }
        } else {
            hem_ui_tag(ctx, "Live", HEM_COL_ACCENT, sim->state == HEM_SIM_RUNNING, app->scale);
        }
    }
    nk_end(ctx);
    nk_style_pop_vec2(ctx);
    nk_style_pop_style_item(ctx);
}

/* Agent link card: start or stop the link, and what a client needs to connect. */
static void agent_card(App *app) {
    if (!app->agent_card) {
        app->r_agent = (HemRect){0, 0, 0, 0};
        return;
    }
    struct nk_context *ctx = &app->nk;
    const int on = hem_agent_running(app);
    const float w = S(392);
    static const char intro_off[] =
        "Let an AI agent (any MCP client) open, edit and run the scene in this window. The "
        "link only takes connections from this computer, with a token.";
    static const char intro_on[] =
        "An agent connected to this link works on the scene in this window. Each change it "
        "makes is one undo step.";
    const char *intro = on ? intro_on : intro_off;
    const float note_h = hem_ui_note_height(ctx, intro, w - S(28), app->scale);
    const float h = S(14 + 22 + 8) + note_h + S(8) + (on ? S(3 * 22 + 8) : 0.0f) + S(30 + 14);
    const HemRect v = app->r_view;
    const HemRect tabs = hem_results_tabs_rect(app); /* the card goes under the view tabs */
    const HemRect r = {v.x + v.w - w - S(12),
                       app->start_open ? v.y + S(12) : tabs.y + tabs.h + S(8), w, h};
    app->r_agent = r;
    if (nk_begin(ctx, "agent", nkr(r), NK_WINDOW_NO_SCROLLBAR)) {
        hem_ui_section(ctx, "AI agent link", app->scale);
        nk_layout_row_dynamic(ctx, note_h, 1);
        hem_ui_note(ctx, intro, on ? HEM_COL_ACCENT : HEM_COL_TEXT_DIM, app->scale);
        if (on) {
            char buf[96];
            nk_layout_row_dynamic(ctx, S(4), 1);
            nk_layout_row_template_begin(ctx, S(22));
            nk_layout_row_template_push_static(ctx, S(74));
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_end(ctx);
            hem_ui_label(ctx, "Address", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            snprintf(buf, sizeof buf, "http://127.0.0.1:%d/mcp", hem_agent_port(app));
            hem_ui_mono(ctx, buf, HEM_COL_TEXT, NK_TEXT_LEFT);
            hem_ui_label(ctx, "Token", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            hem_ui_mono(ctx, hem_agent_token(app), HEM_COL_TEXT, NK_TEXT_LEFT);
            hem_ui_label(ctx, "Activity", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            const double idle = hem_agent_idle(app);
            if (idle < 2.0) {
                hem_ui_tag(ctx, "Agent working", HEM_COL_ACCENT, 1, app->scale);
            } else if (idle < 1e8) {
                snprintf(buf, sizeof buf, "%ld requests, last %.0f s ago", hem_agent_requests(app),
                         idle);
                hem_ui_label(ctx, buf, HEM_COL_TEXT, NK_TEXT_LEFT);
            } else {
                hem_ui_label(ctx, "Waiting for an agent to connect", HEM_COL_TEXT, NK_TEXT_LEFT);
            }
        }
        nk_layout_row_dynamic(ctx, S(8), 1);
        nk_layout_row_template_begin(ctx, S(30));
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_push_static(ctx, S(96));
        nk_layout_row_template_push_static(ctx, S(72));
        nk_layout_row_template_end(ctx);
        if (on) {
            if (hem_ui_button(ctx, "Copy client config", HEM_ICON_NONE, HEM_BTN_PRIMARY,
                              HEM_COL_ACCENT, app->scale)) {
                char cfg[512];
                hem_agent_config(app, cfg, sizeof cfg);
                glfwSetClipboardString(app->window, cfg);
                HEM_INFO("agent link: client configuration copied");
            }
            if (hem_ui_button(ctx, "Stop", HEM_ICON_NONE, HEM_BTN_DANGER, HEM_COL_ACCENT,
                              app->scale)) {
                app->request_agent = 2;
            }
        } else {
            if (hem_ui_button(ctx, "Start link", HEM_ICON_NONE, HEM_BTN_PRIMARY, HEM_COL_ACCENT,
                              app->scale)) {
                app->request_agent = 1;
            }
            nk_spacing(ctx, 1);
        }
        if (hem_ui_button(ctx, "Close", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                          app->scale)) {
            app->agent_card = 0;
        }
    }
    nk_end(ctx);
}

/* Notice: a short message near the bottom of the viewport for a few seconds; click to close. */
static void notice_toast(App *app) {
    if (!app->notice[0] || glfwGetTime() > app->notice_until) {
        return;
    }
    struct nk_context *ctx = &app->nk;
    const HemRect v = app->r_view;
    const struct nk_user_font *f = ctx->style.font;
    const float pad = S(12), dot = S(8);
    float w = f->width(f->userdata, f->height, app->notice, (int)strlen(app->notice)) + 2 * pad +
              dot + S(8);
    if (w > v.w - S(28)) {
        w = v.w - S(28);
    }
    const float h = f->height + S(16);
    const struct nk_rect r = nk_rect(v.x + (v.w - w) * 0.5f, v.y + v.h - h - S(96), w, h);
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(0, 0));
    if (nk_begin(ctx, "notice", r, NK_WINDOW_NO_SCROLLBAR)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        nk_fill_rect(cv, r, hem_theme_radius(HEM_UI_R_MD) * app->scale,
                     hem_nk(HEM_COL_HEADER, 245));
        nk_fill_rect(cv, nk_rect(r.x + pad, r.y + (h - dot) * 0.5f, dot, dot), dot * 0.5f,
                     hem_nk(app->notice_color, 255));
        nk_push_scissor(cv, r);
        nk_draw_text(cv,
                     nk_rect(r.x + pad + dot + S(8), r.y + (h - f->height) * 0.5f,
                             w - 2 * pad - dot - S(8), f->height),
                     app->notice, (int)strlen(app->notice), f, nk_rgba(0, 0, 0, 0),
                     hem_nk(HEM_COL_TITLE, 255));
        if (hem_ui_clicked(ctx, r)) {
            app->notice_until = 0.0;
        }
    }
    nk_end(ctx);
    nk_style_pop_vec2(ctx);
    nk_style_pop_style_item(ctx);
}

static void build_panels(App *app) {
    if (app->start_open) {
        status_bar(app);
        hem_start_screen(app);
        log_panel(app);
        agent_card(app);
        return;
    }
    if (app->view_mode == 0) {
        viewport_overlay(app);
        timeline_bar(app);
    } else if (app->view_mode == 3) {
        view3d_overlay(app);
        timeline_bar(app);
    } else {
        hem_results_view(app);
    }
    hem_results_tabs(app);
    status_bar(app);
    scene_panel(app);
    control_panel(app);
    log_panel(app);
    tour_caption(app);
    agent_card(app);
    notice_toast(app);
}

void hem_panels_build(App *app) {
    if (!app->confirm_open) {
        build_panels(app);
        return;
    }
    /* the panels are drawn but see no input while the dialog is up */
    struct nk_context *ctx = &app->nk;
    const struct nk_input saved = ctx->input;
    ctx->input.mouse.pos = ctx->input.mouse.prev = nk_vec2(-1e5f, -1e5f);
    ctx->input.mouse.delta = nk_vec2(0, 0);
    ctx->input.mouse.scroll_delta = nk_vec2(0, 0);
    for (int i = 0; i < NK_BUTTON_MAX; ++i) {
        ctx->input.mouse.buttons[i].down = 0;
        ctx->input.mouse.buttons[i].clicked = 0;
    }
    for (int i = 0; i < NK_KEY_MAX; ++i) {
        ctx->input.keyboard.keys[i].down = 0;
        ctx->input.keyboard.keys[i].clicked = 0;
    }
    ctx->input.keyboard.text_len = 0;
    build_panels(app);
    ctx->input = saved;
    hem_confirm_dialog(app);
}
