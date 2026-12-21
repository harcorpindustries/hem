/*
 * Sheets: modal cards over the dimmed window, in the style of the "Save changes?" dialog.
 * Keyboard shortcuts, About HEM, the command palette, and a path prompt used for Open and
 * Save as when the system has no file dialog (Linux without zenity or kdialog).
 */
#include "app/a11y_ui.h"
#include "app/app.h"
#include "app/keys.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "fdtd/fdtd_tune.h"
#include "hem/hem.h"
#include "io/text_safe.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define S(x) ((x) * app->w->scale)

/* MOD and the platform's shortcut labels: app/keys.h */

void hem_sheet_open(App *app, HemSheet sheet) {
    hem_menu_close(app);
    app->sheet = (int)sheet;
    app->sheet_focus = 1;
    if (sheet == HEM_SHEET_OPEN_PATH) {
        app->sheet_path[0] = '\0';
    } else if (sheet == HEM_SHEET_SAVE_PATH) {
        snprintf(app->sheet_path, sizeof app->sheet_path, "%s", app->current_path);
    } else if (sheet == HEM_SHEET_PALETTE) {
        app->palette_query[0] = '\0';
        app->palette_hot = -1;
        app->palette_run = 0;
        app->palette_scroll = 0.0f;
    }
}

typedef struct Shortcut {
    const char *keys, *what;
} Shortcut;

static const Shortcut k_general[] = {
    {MOD "N", "New scene"},
    {MOD "O", "Open a scene"},
    {MOD "S", "Save"},
    {MOD "Shift+S", "Save as"},
    {MOD "Z", "Undo"},
    {KEY_REDO, "Redo"},
    {MOD "D", "Duplicate the selection"},
    {"Delete", "Delete the selection"},
    {MOD "Enter", "Apply edits"},
    {"Alt, F10", "Open the menus"},
    {"Shift+F10", "Context menu (also right click)"},
    {"F2", "Rename the selection"},
    {MOD "K", "Find a command"},
    {MOD ",", "Settings"},
    {MOD "=  -  0", "Larger, smaller, actual interface size"},
    {"Tab, Shift+Tab", "Move the focus over controls"},
    {"F1", "This list"},
    {"Esc", "Close a menu, dialog or the welcome screen"},
    {MOD "1  2  3", "Show or hide Scene, Simulation, Log"},
    {MOD "Shift+F", "Focus on the working area"},
    {KEY_FULLSCREEN, "Full screen"},
    {KEY_QUIT, LABEL_QUIT " (asks about unsaved changes)"},
};

static const Shortcut k_view[] = {
    {"Space", "Run or pause"},
    {".", "Step once"},
    {"R", "Reset the fields"},
    {"1  2  3", "Plane YZ, XZ, XY"},
    {"[  ]", "Previous, next slice"},
    {"V", "Slice or 3D view"},
    {"B", "3D volume: off, cloud, isosurface, both"},
    {"F", "Fit the view (3D: frame all)"},
    {"Alt+1  3  7", "3D: from the front, right, top"},
    {MOD "Alt+1  3  7", "3D: from the back, left, bottom"},
    {"Alt+5", "3D: perspective or orthographic"},
    {"Home", "3D: frame all"},
    {"Shift+F", "3D: frame the selection"},
    {"Alt+G", "3D: the ground grid"},
    {"Keypad 1 3 7 5 .", "3D views, as with Alt"},
    {"Drag the gizmo", "Orbit; click a circle: look from it"},
    {"H  I", "Hide, isolate the selected object"},
    {"Left  Right", "Step through the recording"},
    {"I  O", "Loop in, out (Shift: clear)"},
    {"M", "Add a marker (Shift: remove)"},
    {"Up  Down", "Previous, next marker"},
    {"Wheel, pinch", "Zoom about the pointer"},
    {MOD "Scroll", "Zoom (trackpads too)"},
    {"Two fingers", "Pan the slice, orbit the 3D view"},
    {"Drag", "Pan the slice, orbit the 3D view"},
    {"Shift+drag", "Pan (also Option or right-drag)"},
    {"Shift+2 fingers", "Pan the 3D view"},
    {"Click (3D)", "Select an object"},
    {"Scroll timeline", "Step through the recording"},
    {"Drag a gap", "Resize the panels beside it"},
    {"Double-click", "A gap: back to the default size"},
    {"Scroll a list", "Scroll a panel, list or menu"},
};

/* The card drawn this frame: a click on the backdrop outside it may close the sheet. */
static struct nk_rect g_card;

/* Dim the window and draw a card of w x h; returns the card. */
struct nk_rect hem_sheet_card(App *app, float w, float h) {
    struct nk_command_buffer *cv = nk_window_get_canvas(app->w->nk);
    const struct nk_rect full = nk_rect(0, 0, (float)app->w->fb_w, (float)app->w->fb_h);
    nk_fill_rect(cv, full, 0, hem_nk(HEM_COL_SCRIM, HEM_A_SCRIM));
    w = w > full.w - S(HEM_UI_S8) ? full.w - S(HEM_UI_S8) : w;
    h = h > full.h - S(HEM_UI_S8) ? full.h - S(HEM_UI_S8) : h;
    const struct nk_rect c = nk_rect((full.w - w) * 0.5f, (full.h - h) * 0.45f, w, h);
    /* a floating layer: glass over the scrim with the drop shadow, no outline; its text keeps
     * to label and label-2, and anything else sits on a solid patch (DESIGN.md, "Glass") */
    hem_ui_glass(cv, c, hem_theme_radius(HEM_UI_R_LG) * app->w->scale, HEM_GLASS_SHADOW);
    hem_ui_glass_text(1);
    hem_ui_audit_overlay(c, HEM_UI_OVERLAY_MODAL);
    hem_a11y_ui_pane(app->w->nk, HEM_A11Y_DIALOG, NULL); /* a modal dialog for screen readers */
    g_card = c;
    return c;
}

float hem_sheet_title(App *app, struct nk_rect c, const char *title) {
    struct nk_context *ctx = app->w->nk;
    hem_a11y_ui_pane(ctx, HEM_A11Y_DIALOG, title); /* the dialog is named by its title */
    const struct nk_user_font *tf =
        hem_theme_font_title() ? hem_theme_font_title() : ctx->style.font;
    nk_draw_text(nk_window_get_canvas(ctx),
                 nk_rect(c.x + S(HEM_UI_SHEET_PAD), c.y + S(HEM_UI_SHEET_PAD),
                         c.w - 2 * S(HEM_UI_SHEET_PAD), tf->height),
                 title, (int)strlen(title), tf, hem_nk(HEM_COL_NONE, 0),
                 hem_nk(HEM_COL_TITLE, 255));
    return c.y + S(HEM_UI_SHEET_PAD) + tf->height;
}

/* Key chips and descriptions, `n` rows from (x, y) in a column `w` wide; returns the bottom. */
static float shortcut_column(App *app, float x, float y, float w, const Shortcut *k, int n) {
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *m = hem_theme_font_mono() ? hem_theme_font_mono() : f;
    const float row = S(HEM_UI_SHEET_ROW), key_w = S(HEM_UI_SHORTCUTS_KEY_W);
    for (int i = 0; i < n; ++i) {
        const float cy = y + row * 0.5f;
        const int kn = (int)strlen(k[i].keys);
        const float kw = m->width(m->userdata, m->height, k[i].keys, kn);
        const struct nk_rect chip =
            nk_rect(x, cy - S(HEM_UI_KEY_CHIP_Y), kw + S(HEM_UI_S4), S(HEM_UI_S5));
        nk_fill_rect(cv, chip, hem_theme_radius(HEM_UI_R_SM) * app->w->scale,
                     hem_nk(HEM_COL_HEADER, 255));
        nk_draw_text(cv, nk_rect(chip.x + S(HEM_UI_S2), cy - m->height * 0.5f, kw + 2, m->height),
                     k[i].keys, kn, m, hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TITLE, 255));
        char what[128];
        snprintf(what, sizeof what, "%s", k[i].what);
        hem_ui_fit_text(f, what, sizeof what, w - key_w - S(HEM_UI_S2));
        nk_draw_text(
            cv, nk_rect(x + key_w + S(HEM_UI_S2), cy - f->height * 0.5f, w - key_w, f->height),
            what, (int)strlen(what), f, hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TEXT, 255));
        y += row;
    }
    return y;
}

static void shortcuts_sheet(App *app) {
    struct nk_context *ctx = app->w->nk;
    const int ng = (int)(sizeof k_general / sizeof k_general[0]);
    const int nv = (int)(sizeof k_view / sizeof k_view[0]);
    const int rows = ng > nv ? ng : nv;
    const struct nk_rect c = hem_sheet_card(
        app, S(HEM_UI_SHORTCUTS_W),
        S(HEM_UI_SHEET_ROW) * (float)rows + S(HEM_UI_SHEET_PAD + HEM_UI_SHEET_ROW + HEM_UI_S5 +
                                              HEM_UI_S4 + HEM_UI_BUTTON_LG_H + HEM_UI_SHEET_PAD));
    const float top = hem_sheet_title(app, c, "Keyboard shortcuts") + S(HEM_UI_S5);
    /* the list scrolls when the window is too short for it */
    const float bh = S(HEM_UI_BUTTON_LG_H), by = c.y + c.h - S(HEM_UI_SHEET_PAD) - bh,
                bw = S(HEM_UI_SHEET_BUTTON_W);
    const struct nk_rect list = nk_rect(c.x + S(HEM_UI_SHEET_PAD), top,
                                        c.w - 2 * S(HEM_UI_SHEET_PAD), by - S(HEM_UI_S4) - top);
    nk_layout_space_begin(ctx, NK_STATIC, (float)app->w->fb_h, 2);
    nk_layout_space_push(ctx, list);
    nk_style_push_vec2(ctx, &ctx->style.window.group_padding, nk_vec2(0, 0));
    if (app->sheet_scroll != 0) { /* Up / Down / Page Up / Page Down scroll the list */
        nk_uint sx = 0, sy = 0;
        nk_group_get_scroll(ctx, "shortcut_list", &sx, &sy);
        const float y = (float)sy + S(HEM_UI_SHEET_ROW) * (float)app->sheet_scroll;
        nk_group_set_scroll(ctx, "shortcut_list", sx, (nk_uint)(y > 0.0f ? y : 0.0f));
        app->sheet_scroll = 0;
    }
    if (nk_group_begin(ctx, "shortcut_list", 0)) {
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_TITLE) * (float)rows, 1);
        struct nk_rect b;
        if (nk_widget(&b, ctx) != NK_WIDGET_INVALID) {
            const float colw = (b.w - S(HEM_UI_S6)) * 0.5f;
            Shortcut general[sizeof k_general / sizeof k_general[0]];
            memcpy(general, k_general, sizeof general);
            for (int i = 0; i < ng && app->native_menu; ++i) {
                if (strcmp(general[i].keys, "Alt, F10") == 0) { /* macOS: the system bar */
                    general[i].keys = "Ctrl+F2";
                    general[i].what = "Go to the menu bar";
                }
            }
            shortcut_column(app, b.x, b.y, colw, general, ng);
            shortcut_column(app, b.x + colw + S(HEM_UI_S6), b.y, colw, k_view, nv);
        }
        nk_group_end(ctx);
    }
    nk_style_pop_vec2(ctx);
    nk_layout_space_push(ctx, nk_rect(c.x + c.w - S(HEM_UI_S6) - bw, by, bw, bh));
    if (hem_ui_button(ctx, "Close", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        app->sheet = HEM_SHEET_NONE;
    }
    nk_layout_space_end(ctx);
}

static void about_sheet(App *app) {
    struct nk_context *ctx = app->w->nk;
    const struct nk_rect c = hem_sheet_card(app, S(HEM_UI_ABOUT_W), S(HEM_UI_ABOUT_H));
    const float pad = S(HEM_UI_S6), lx = c.x + pad, aw = c.w - 2.0f * pad; /* the content's edge */
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *display = &app->w->ui.font_display->handle;
    const float mark = S(HEM_UI_S10);
    hem_ui_draw_mark(cv, lx, c.y + pad, mark, app->w->scale);
    const float tx = lx + mark + S(HEM_UI_S4);
    nk_draw_text(cv,
                 nk_rect(tx, c.y + pad + (mark - display->height) * 0.5f, S(HEM_UI_ABOUT_NAME_W),
                         display->height),
                 "HEM", 3, display, hem_nk(HEM_COL_NONE, 0), hem_nk(HEM_COL_TITLE, 255));
    char buf[256];
    float y = c.y + pad + mark + S(HEM_UI_S5);
    const float lh = f->height + S(HEM_UI_S2);
    snprintf(buf, sizeof buf, "Version %s (%s)", hem_version_string(), hem_git_sha());
    hem_ui_text_bottom(cv, f, lx, y + f->height, buf, HEM_COL_TEXT);
    y += lh;
    hem_ui_text_bottom(cv, f, lx, y + f->height, "Holonomic Estimation Machine", HEM_COL_TEXT_DIM);
    y += lh;
    char adapter[124];
    hem_utf8_copy(adapter, sizeof adapter, app->gpu.adapter_name); /* whole characters only */
    snprintf(buf, sizeof buf, "%s \xc2\xb7 %s", adapter,
             hem_gpu_backend_name(app->gpu.backend_type));
    hem_ui_fit_text(f, buf, sizeof buf, aw);
    const float gw = hem_ui_text_bottom(cv, f, lx, y + f->height, buf, HEM_COL_TEXT_DIM);
    hem_brand_near(&app->brand, HEM_BRAND_ABOUT, nk_rect(lx, y, gw, f->height));
    y += lh + S(HEM_UI_S3);
    /* the company: the HARCORP wordmark (clear space at least half its height around it), the
     * credit, its site and the copyright. It keeps its size, or shrinks to its least height
     * if the card is narrower than it (brand_fit.h) */
    y += S(HEM_UI_S4); /* space, not a rule, keeps the company apart */
    const HemBrandFit fit =
        hem_brand_fit(HEM_UI_BRAND_ABOUT_H, HEM_UI_BRAND_MIN_H, app->brand.wordmark_aspect, aw,
                      0.0f, 0.0f, app->w->scale);
    if (fit.show) {
        hem_brand_draw_wordmark(ctx, &app->brand, &app->w->ui, HEM_BRAND_ABOUT, lx, y, fit.h,
                                nk_rect(lx, c.y, aw, c.h));
        y += fit.h + S(HEM_UI_S3);
    }
    float tw = hem_ui_text_bottom(cv, f, lx, y + f->height, HEM_BRAND_CREDIT, HEM_COL_TEXT);
    hem_brand_near(&app->brand, HEM_BRAND_ABOUT, nk_rect(lx, y, tw, f->height));
    y += lh;
    tw = hem_ui_text_bottom(cv, f, lx, y + f->height,
                            "\xc2\xa9 2026 Harcorp Industries. All rights reserved.",
                            HEM_COL_TEXT_DIM);
    hem_brand_near(&app->brand, HEM_BRAND_ABOUT, nk_rect(lx, y, tw, f->height));
    y += lh;
    /* one layout space for the link and the button: a second one would start below the
     * first, which is the window's height, and put Close off the screen */
    const float bh = S(HEM_UI_BUTTON_LG_H), by = c.y + c.h - pad - bh,
                bw = S(HEM_UI_SHEET_BUTTON_W);
    nk_layout_space_begin(ctx, NK_STATIC, (float)app->w->fb_h, 2);
    nk_layout_space_push(ctx, nk_rect(lx, y, S(HEM_UI_ABOUT_LINK_W), f->height + S(HEM_UI_S1)));
    if (hem_ui_link(ctx, "harcorp.ai", HEM_COL_ACCENT, NK_TEXT_LEFT)) {
        if (hem_open_url(HEM_BRAND_URL) != 0) {
            HEM_WARN("cannot open a browser; Harcorp Industries is at %s", HEM_BRAND_URL);
        }
    }
    nk_layout_space_push(ctx, nk_rect(c.x + c.w - pad - bw, by, bw, bh));
    if (hem_ui_button(ctx, "Close", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        app->sheet = HEM_SHEET_NONE;
    }
    nk_layout_space_end(ctx);
}

/* File > New project (DESIGN.md "One tool, not a bundle", rule A.6): "What are you making?"
 * One row per kind of project (an empty scene, then each template with the capabilities it
 * turns on, in words), Create and Cancel. The answer sets the capabilities, which the
 * Capabilities page changes at any time later. */
static void new_project_sheet(App *app) {
    struct nk_context *ctx = app->w->nk;
    const int n = 1 + hem_project_template_count();
    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *sf = hem_theme_font_small() ? hem_theme_font_small() : f;
    const float row = S(HEM_UI_ROW) + sf->height;
    const struct nk_rect c =
        hem_sheet_card(app, S(HEM_UI_PATH_W),
                       S(HEM_UI_SHEET_PAD) * 3 + S(HEM_UI_ROW_TITLE) + row * (float)n +
                           S(HEM_UI_BUTTON_LG_H) + S(HEM_UI_S6));
    const float top = hem_sheet_title(app, c, "What are you making?");
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const float ring_r = hem_theme_radius(HEM_UI_R_SM) * app->w->scale;
    float y = top + S(HEM_UI_S3);
    if (app->new_choice < 0 || app->new_choice >= n) {
        app->new_choice = 0;
    }
    for (int i = 0; i < n; ++i) {
        const HemProjectTemplate *t = i ? hem_project_template_at(i - 1) : NULL;
        char title[96], line[256];
        snprintf(title, sizeof title, "%s", t ? t->title : "Empty scene");
        if (t) { /* what it turns on, by the capabilities' names */
            size_t len = 0;
            line[0] = '\0';
            for (int k = 1; k < hem_capability_count(); ++k) {
                const char *id = hem_capability_at(k)->id;
                const size_t m = strlen(id);
                int on = 0;
                for (const char *at = strstr(t->capabilities, id); at; at = strstr(at + 1, id)) {
                    on |= (at == t->capabilities || at[-1] == ' ') && (at[m] == ' ' || !at[m]);
                }
                if (on && len + 40 < sizeof line) {
                    len += (size_t)snprintf(line + len, sizeof line - len, "%s%s", len ? ", " : "",
                                            hem_capability_at(k)->title);
                }
            }
        } else {
            snprintf(line, sizeof line, "The capabilities follow what you add");
        }
        const struct nk_rect r = nk_rect(c.x + S(HEM_UI_S4), y, c.w - S(HEM_UI_S8), row);
        const int chosen = i == app->new_choice;
        if (chosen) {
            nk_fill_rect(cv, r, ring_r, hem_nk(HEM_COL_PRESSED, 255));
        }
        hem_ui_fit_text(f, title, sizeof title, r.w - S(HEM_UI_S4));
        hem_ui_fit_text(sf, line, sizeof line, r.w - S(HEM_UI_S4));
        hem_ui_text_bottom(cv, f, r.x + S(HEM_UI_S2), r.y + S(HEM_UI_S1) + f->height, title,
                           chosen ? HEM_COL_TITLE : HEM_COL_TEXT);
        hem_ui_text_bottom(cv, sf, r.x + S(HEM_UI_S2), r.y + r.h - S(HEM_UI_S1), line,
                           chosen ? HEM_COL_TEXT : HEM_COL_TEXT_DIM);
        int pick = hem_ui_clicked(ctx, r) || hem_ui_focus_widget(ctx, r, ring_r, app->w->scale);
        HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_RADIO, title, r);
        if (ak) {
            snprintf(ak->description, sizeof ak->description, "%s", line);
            ak->toggled = (signed char)chosen;
            ak->selected = (unsigned char)chosen;
            ak->actions |= HEM_A11Y_ACT_CLICK;
            pick |= hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
        }
        if (pick) {
            app->new_choice = i;
        }
        y += row;
    }
    const float bh = S(HEM_UI_BUTTON_LG_H), by = c.y + c.h - S(HEM_UI_SHEET_PAD) - bh,
                bw = S(HEM_UI_SHEET_BUTTON_W);
    int hit = -1;
    nk_layout_space_begin(ctx, NK_STATIC, (float)app->w->fb_h, 2);
    nk_layout_space_push(ctx, nk_rect(c.x + c.w - S(HEM_UI_S6) - bw, by, bw, bh));
    if (hem_ui_button(ctx, "Create", HEM_ICON_NONE, HEM_BTN_PRIMARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        hit = 0;
    }
    nk_layout_space_push(ctx,
                         nk_rect(c.x + c.w - S(HEM_UI_S6) - 2 * bw - S(HEM_UI_S2), by, bw, bh));
    if (hem_ui_button(ctx, "Cancel", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        hit = 1;
    }
    nk_layout_space_end(ctx);
    if (hit == 0) {
        const HemProjectTemplate *t =
            app->new_choice > 0 ? hem_project_template_at(app->new_choice - 1) : NULL;
        snprintf(app->new_template, sizeof app->new_template, "%s", t ? t->id : "");
        app->sheet = HEM_SHEET_NONE;
        app->request_new = 1; /* asks to save the open scene first, as New scene does */
    } else if (hit == 1) {
        app->sheet = HEM_SHEET_NONE;
    }
}

static void path_sheet(App *app) {
    struct nk_context *ctx = app->w->nk;
    const int open = app->sheet == HEM_SHEET_OPEN_PATH;
    const struct nk_rect c = hem_sheet_card(app, S(HEM_UI_PATH_W), S(HEM_UI_PATH_H));
    const float top = hem_sheet_title(app, c, open ? "Open scene" : "Save scene as");
    const struct nk_user_font *f = ctx->style.font;
    hem_ui_text_bottom(nk_window_get_canvas(ctx), f, c.x + S(HEM_UI_SHEET_PAD),
                       top + S(HEM_UI_S3) + f->height,
                       open ? "There is no file dialog on this system. Type the path of a "
                              ".json scene."
                            : "There is no file dialog on this system. Type the path to save "
                              "to.",
                       HEM_COL_TEXT_DIM);
    /* one layout space for the field and the buttons (a second one would start below it) */
    nk_layout_space_begin(ctx, NK_STATIC, (float)app->w->fb_h, 3);
    nk_layout_space_push(ctx, nk_rect(c.x + S(HEM_UI_SHEET_PAD),
                                      top + S(HEM_UI_S3) + f->height + S(HEM_UI_S4),
                                      c.w - 2 * S(HEM_UI_SHEET_PAD), S(HEM_UI_SHEET_ROW)));
    if (app->sheet_focus > 0) {
        /* on its first frame the field has the cursor, and the ring (it is the first stop) */
        nk_edit_focus(ctx, 0);
        hem_ui_focus_set(&app->w->modal_focus, 1);
    } else if (app->sheet_focus < 0) {
        nk_edit_unfocus(ctx); /* Tab left the field (key_input in main_app.c) */
    }
    app->sheet_focus = 0;
    hem_ui_focus_edit(ctx); /* in the Tab order: Space or Enter puts the cursor back in it */
    const nk_flags ev =
        hem_ui_edit(ctx, (nk_flags)NK_EDIT_FIELD | (nk_flags)NK_EDIT_SIG_ENTER, app->sheet_path,
                    (int)sizeof app->sheet_path, open ? "Scene file to open" : "Save as", 1);
    const float bh = S(HEM_UI_BUTTON_LG_H), by = c.y + c.h - S(HEM_UI_SHEET_PAD) - bh,
                bw = S(HEM_UI_SHEET_BUTTON_W);
    int hit = -1;
    nk_layout_space_push(ctx, nk_rect(c.x + c.w - S(HEM_UI_S6) - bw, by, bw, bh));
    if (hem_ui_button(ctx, open ? "Open" : "Save", HEM_ICON_NONE, HEM_BTN_PRIMARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        hit = 0;
    }
    nk_layout_space_push(ctx,
                         nk_rect(c.x + c.w - S(HEM_UI_S6) - 2 * bw - S(HEM_UI_S2), by, bw, bh));
    if (hem_ui_button(ctx, "Cancel", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        hit = 1;
    }
    nk_layout_space_end(ctx);
    if ((hit == 0 || (ev & NK_EDIT_COMMITTED)) && app->sheet_path[0]) {
        if (open) {
            snprintf(app->path_edit, sizeof app->path_edit, "%s", app->sheet_path);
            app->request_load_direct = 1;
        } else {
            app->request_save_path = 1;
        }
        app->sheet = HEM_SHEET_NONE;
    } else if (hit == 1) {
        app->sheet = HEM_SHEET_NONE;
    }
}

/* ------------------------------------------------------------ command palette */

#define PALETTE_MAX 512

/* Every word of `query` (space separated, any case) is somewhere in `text`. */
static int matches(const char *text, const char *query) {
    char word[96];
    const char *q = query;
    while (*q) {
        while (*q == ' ') {
            ++q;
        }
        size_t n = 0;
        while (q[n] && q[n] != ' ' && n + 1 < sizeof word) {
            word[n] = (char)tolower((unsigned char)q[n]);
            ++n;
        }
        word[n] = '\0';
        q += n;
        while (*q && *q != ' ') {
            ++q;
        }
        if (n == 0) {
            continue;
        }
        int found = 0;
        for (const char *t = text; *t && !found; ++t) {
            size_t k = 0;
            while (k < n && t[k] && tolower((unsigned char)t[k]) == word[k]) {
                ++k;
            }
            found = k == n;
        }
        if (!found) {
            return 0;
        }
    }
    return 1;
}

/* Start of the last part of a "A › B › C" path (the command's own name). */
static const char *last_part(const char *path) {
    const char *name = path;
    for (const char *p = path; (p = strstr(p, "\xe2\x80\xba ")) != NULL; p += 4) {
        name = p + 4;
    }
    return name;
}

/* A row that can be chosen: a command that can run, or one of a capability that is off (it
 * turns the capability on, then runs if it can). */
static int can_pick(const HemCommand *c) {
    return c->enabled || c->off[0];
}

static void palette_sheet(App *app) {
    struct nk_context *ctx = app->w->nk;
    static HemCommand all[PALETTE_MAX];
    static int shown[PALETTE_MAX];
    static char last_query[96] = "\x01";
    /* every command, those of capabilities that are off as well: they are listed dimmed with
     * "Turn on X to use this", and choosing one turns X on and runs it (DESIGN.md "One tool,
     * not a bundle", rule A.5); they come after the ones that can run */
    const int n_all = hem_menu_commands_all(app, all, PALETTE_MAX);
    int n = 0;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < n_all; ++i) {
            if ((all[i].off[0] != 0) == pass && matches(all[i].path, app->palette_query)) {
                shown[n++] = i;
            }
        }
    }
    if (strcmp(last_query, app->palette_query) != 0) {
        /* a new search: the first match that can run is highlighted, at the top */
        snprintf(last_query, sizeof last_query, "%s", app->palette_query);
        app->palette_hot = -1;
        for (int i = 0; i < n && app->palette_hot < 0; ++i) {
            if (can_pick(&all[shown[i]])) {
                app->palette_hot = i;
            }
        }
        app->palette_scroll = 0.0f;
    }
    if (app->palette_hot >= n) {
        app->palette_hot = n - 1;
    }
    app->palette_count = n;
    if (app->palette_run == 2 || app->palette_run == 3) {
        /* the arrow keys: the next match that can run, below (2) or above (3) */
        const int dir = app->palette_run == 2 ? 1 : -1;
        for (int i = app->palette_hot + dir; i >= 0 && i < n; i += dir) {
            if (can_pick(&all[shown[i]])) {
                app->palette_hot = i;
                break;
            }
        }
    }

    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *m = hem_theme_font_mono() ? hem_theme_font_mono() : f;
    const float row = S(HEM_UI_S8), field_h = S(HEM_UI_SHEET_ROW),
                hint_h = f->height + S(HEM_UI_S5);
    const struct nk_rect c = hem_sheet_card(app, S(HEM_UI_PALETTE_W),
                                            S(HEM_UI_SHEET_PAD) + field_h + S(HEM_UI_S4) +
                                                row * 10 + hint_h + S(HEM_UI_S4));
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    nk_layout_space_begin(ctx, NK_STATIC, (float)app->w->fb_h, 1);
    /* the search field: everything typed goes to it */
    nk_layout_space_push(ctx, nk_rect(c.x + S(HEM_UI_SHEET_PAD), c.y + S(HEM_UI_SHEET_PAD),
                                      c.w - 2 * S(HEM_UI_SHEET_PAD), field_h));
    nk_edit_focus(ctx, 0);
    hem_ui_edit(ctx, NK_EDIT_FIELD, app->palette_query, (int)sizeof app->palette_query,
                "Find a command", 0);
    nk_layout_space_end(ctx);
    if (!app->palette_query[0]) {
        hem_ui_text_bottom(cv, f, c.x + S(HEM_UI_SHEET_PAD + HEM_UI_FIELD_TEXT_X),
                           c.y + S(HEM_UI_SHEET_PAD) + (field_h + f->height) * 0.5f,
                           "Type to find a command", HEM_COL_TEXT_DIM);
    }

    /* the matches, scrolled to keep the highlighted one in view */
    const float ly = c.y + S(HEM_UI_SHEET_PAD) + field_h + S(HEM_UI_S4);
    const struct nk_rect list =
        nk_rect(c.x + S(HEM_UI_S4), ly, c.w - S(HEM_UI_S8), c.y + c.h - S(HEM_UI_S4) - hint_h - ly);
    const float content = row * (float)n;
    const float max_scroll = content > list.h ? content - list.h : 0.0f;
    const struct nk_input *in = &ctx->input;
    const int over = nk_input_is_mouse_hovering_rect(in, list);
    if (over && app->w->scroll_px_y != 0.0) {
        app->palette_scroll -= (float)app->w->scroll_px_y;
    }
    if (app->palette_hot >= 0 && app->palette_run != 0) { /* moved or run by the keys */
        const float hy = row * (float)app->palette_hot;
        if (hy < app->palette_scroll) {
            app->palette_scroll = hy;
        } else if (hy + row > app->palette_scroll + list.h) {
            app->palette_scroll = hy + row - list.h;
        }
    }
    app->palette_scroll = app->palette_scroll < 0.0f         ? 0.0f
                          : app->palette_scroll > max_scroll ? max_scroll
                                                             : app->palette_scroll;
    int run = app->palette_run == 1 ? app->palette_hot : -1;
    app->palette_run = 0;
    nk_push_scissor(cv, list);
    if (n == 0) {
        hem_ui_text_bottom(cv, f, list.x + S(HEM_UI_S3), list.y + (row + f->height) * 0.5f,
                           "No command matches", HEM_COL_TEXT_DIM);
    }
    const int moved = in->mouse.delta.x != 0.0f || in->mouse.delta.y != 0.0f;
    for (int i = 0; i < n; ++i) {
        const float y = list.y + row * (float)i - app->palette_scroll;
        if (y + row < list.y || y > list.y + list.h) {
            continue;
        }
        const HemCommand *cmd = &all[shown[i]];
        const struct nk_rect r = nk_rect(list.x, y, list.w, row);
        const int hover = over && nk_input_is_mouse_hovering_rect(in, r);
        const int pick = can_pick(cmd);
        char hint[96] = "";
        if (cmd->off[0]) {
            const HemCapability *cap = hem_capability_find(cmd->off);
            snprintf(hint, sizeof hint, "Turn on %s to use this", cap ? cap->title : cmd->off);
        }
        {
            /* each row for screen readers and agents: what it is, and what choosing it does */
            HemA11yNode *nd = hem_a11y_ui_add(ctx, HEM_A11Y_BUTTON, cmd->path, r);
            if (nd && hint[0]) {
                snprintf(nd->description, sizeof nd->description, "%s", hint);
            }
        }
        if (hover && moved && pick) {
            app->palette_hot = i;
        }
        if (i == app->palette_hot && pick) {
            nk_fill_rect(cv, r, hem_theme_radius(HEM_UI_R_SM) * app->w->scale,
                         hem_nk(HEM_COL_PRESSED, 255));
        }
        if (hover && pick && hem_ui_clicked(ctx, r)) {
            run = i;
        }
        /* a dot for a setting that is on, the path with the command's own name brighter,
         * and its shortcut on the right */
        const float cy = y + row * 0.5f, by = cy + f->height * 0.5f;
        if (cmd->checked) { /* a setting that is on: a white check mark */
            const float cx = r.x + S(HEM_UI_S2);
            const float pts[6] = {cx,
                                  cy,
                                  cx + S(HEM_UI_CHECK_ELBOW),
                                  cy + S(HEM_UI_CHECK_ELBOW),
                                  cx + S(HEM_UI_CHECK_W),
                                  cy - S(HEM_UI_S1)};
            nk_stroke_polyline(cv, pts, 3, S(HEM_UI_STROKE_EMPH), hem_nk(HEM_COL_PRIMARY, 255));
        }
        float right = r.x + r.w - S(HEM_UI_S3);
        /* label-3 is below 4.5:1 on a fill: on the chosen row dim text steps up to label-2 */
        const int hot = i == app->palette_hot && pick;
        const unsigned dim = hot ? HEM_COL_TEXT : HEM_COL_TEXT_DIM;
        if (hint[0]) { /* in place of the shortcut, which does nothing while it is off */
            const float hw = f->width(f->userdata, f->height, hint, (int)strlen(hint));
            hem_ui_text_bottom(cv, f, right - hw, by, hint, dim);
            right -= hw + S(HEM_UI_S6);
        } else if (cmd->key[0]) {
            const int kn = (int)strlen(cmd->key);
            const float kw = m->width(m->userdata, m->height, cmd->key, kn);
            hem_ui_text_bottom(cv, m, right - kw, cy + m->height * 0.5f, cmd->key, dim);
            right -= kw + S(HEM_UI_S6);
        }
        char text[160];
        snprintf(text, sizeof text, "%s", cmd->path);
        const float tx = r.x + S(HEM_UI_PALETTE_TEXT_X);
        hem_ui_fit_text(f, text, sizeof text, right - tx);
        const char *name = last_part(text);
        const unsigned name_col = !cmd->enabled || cmd->off[0] ? HEM_COL_TEXT_DIM
                                  : i == app->palette_hot      ? HEM_COL_TITLE
                                                               : HEM_COL_TEXT;
        if (name != text) {
            char head[160];
            snprintf(head, sizeof head, "%.*s", (int)(name - text), text);
            const float hw = hem_ui_text_bottom(cv, f, tx, by, head, dim);
            hem_ui_text_bottom(cv, f, tx + hw, by, name, name_col);
        } else {
            hem_ui_text_bottom(cv, f, tx, by, text, name_col);
        }
    }
    nk_push_scissor(cv, nk_rect(0, 0, (float)app->w->fb_w, (float)app->w->fb_h));
    hem_ui_text_bottom(cv, f, c.x + S(HEM_UI_SHEET_PAD), c.y + c.h - S(HEM_UI_S4),
                       "\xe2\x86\x91 \xe2\x86\x93 to choose, Enter to run, Esc to close",
                       HEM_COL_TEXT_DIM);
    if (run >= 0 && run < n && can_pick(&all[shown[run]])) {
        const HemCommand cmd = all[shown[run]];
        app->sheet = HEM_SHEET_NONE; /* the command may open a sheet of its own */
        hem_ui_cancel_press();
        if (cmd.off[0]) {
            hem_menu_run_off(app, &cmd); /* turns its capability on, then runs it */
        } else {
            hem_menu_run(app, &cmd);
        }
    }
}

/* ------------------------------------------------------------ settings */

static const char *const k_settings_tabs[] = {"General",  "Appearance", "Navigation", "Simulation",
                                              "Projects", "Display",    "Device"};
/* the page of each tab (Appearance and Projects came after the others were numbered) */
#define PAGE_APPEARANCE 10
#define PAGE_PROJECTS   11
static const int k_settings_page[] = {0, PAGE_APPEARANCE, 1, 2, PAGE_PROJECTS, 3, 4};
#define N_SETTINGS_TABS ((int)(sizeof k_settings_tabs / sizeof k_settings_tabs[0]))

static void settings_note(App *app, const char *text) {
    struct nk_context *ctx = app->w->nk;
    const float w = nk_window_get_content_region(ctx).w;
    nk_layout_row_dynamic(ctx, hem_ui_note_height(ctx, text, w, app->w->scale), 1);
    hem_ui_note(ctx, text, HEM_COL_TEXT_DIM, app->w->scale);
}

static void settings_toggle(App *app, const char *label, int *value, int save) {
    struct nk_context *ctx = app->w->nk;
    nk_layout_row_dynamic(ctx, S(HEM_UI_ROW), 1);
    if (hem_ui_toggle(ctx, label, value, app->w->scale) && save) {
        hem_prefs_save(&app->prefs);
    }
}

/* a display setting that follows the system's unless the user chooses (HEM_PREF_*) */
static void settings_mode(App *app, const char *label, int *mode) {
    struct nk_context *ctx = app->w->nk;
    static const char *const modes[3] = {"Follow the system", "On", "Off"};
    nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
    nk_layout_row_template_push_static(ctx, S(HEM_UI_SETTINGS_LABEL_W));
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
    hem_ui_label(ctx, label, HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
    const float w = nk_widget_width(ctx);
    const int cur = *mode >= HEM_PREF_SYSTEM && *mode <= HEM_PREF_OFF ? *mode : HEM_PREF_SYSTEM;
    const int next = hem_ui_combo(ctx, modes, 3, cur, (int)S(HEM_UI_ROW),
                                  nk_vec2(w, S(HEM_UI_LIST_ROW) * 3 + S(HEM_UI_S3)));
    if (next != cur) {
        *mode = next;
        hem_prefs_save(&app->prefs);
        hem_app_update_display(app);
    }
}

static void settings_page(App *app, int tab) {
    struct nk_context *ctx = app->w->nk;
    HemSim *sim = &app->sim;
    switch (tab) {
    case 0:
        settings_toggle(app, "Show the welcome screen at startup", &app->prefs.show_start, 1);
        settings_note(app, "Help > Welcome screen opens it at any time.");
        settings_toggle(app, "Screen reader support", &app->prefs.screen_reader, 1);
        settings_note(app, "Tells screen readers (VoiceOver, Narrator, NVDA, Orca) what is on "
                           "the screen. A change takes effect when HEM starts again.");
        break;
    case 1:
        settings_toggle(app, "Trackpad scroll zooms", &app->prefs.scroll_zoom, 1);
        settings_note(app, "Off: two fingers pan the slice and orbit the 3D view, and a pinch "
                           "zooms. On: two fingers zoom, like a mouse wheel. A mouse wheel "
                           "always zooms.");
        break;
    case 2: {
        settings_toggle(app, "Auto speed", &sim->auto_speed, 0);
        settings_note(app, "Auto speed runs as many steps per frame as keep the window smooth.");
        if (!sim->auto_speed) {
            static const int spf[] = {1, 2, 5, 10, 20, 50, 100, 200, 500, 1000};
            static const char *const labels[] = {"1",  "2",   "5",   "10",  "20",
                                                 "50", "100", "200", "500", "1000"};
            int cur = 0;
            for (int i = 0; i < 10; ++i) {
                if (spf[i] == sim->steps_per_frame) {
                    cur = i;
                }
            }
            nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
            nk_layout_row_template_push_static(ctx, S(HEM_UI_SETTINGS_LABEL_W));
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_end(ctx);
            hem_ui_label(ctx, "Steps per frame", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            const float w = nk_widget_width(ctx);
            cur = hem_ui_combo(ctx, (const char **)labels, 10, cur, (int)S(HEM_UI_ROW),
                               nk_vec2(w, S(HEM_UI_LIST_ROW) * 8 + S(HEM_UI_S3)));
            sim->steps_per_frame = spf[cur];
        }
        break;
    }
    case 3: {
        settings_toggle(app, "Smooth field", &app->w->view.smooth, 0);
        settings_toggle(app, "Show materials", &app->w->view.show_materials, 0);
        settings_toggle(app, "Show the absorbing boundary (PML)", &app->w->view.show_pml, 0);
        settings_toggle(app, "Scanlines and vignette", &app->w->view.effects, 0);
        settings_toggle(app, "Log scale", &app->w->view.log_scale, 0);
        static const char *const cmaps[HEM_CMAP_COUNT] = {"Auto", "Night vision", "Diverging",
                                                          "Viridis", "Cividis"};
        nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
        nk_layout_row_template_push_static(ctx, S(HEM_UI_SETTINGS_LABEL_W));
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_end(ctx);
        hem_ui_label(ctx, "Colour map", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        const float w = nk_widget_width(ctx);
        app->w->view.colormap =
            hem_ui_combo(ctx, (const char **)cmaps, HEM_CMAP_COUNT, app->w->view.colormap,
                         (int)S(HEM_UI_ROW), nk_vec2(w, S(HEM_UI_LIST_ROW) * 4 + S(HEM_UI_S3)));
        settings_note(app, "The Display menu and the Simulation panel's Display section have "
                           "these too.");
        settings_note(app, "Glass, contrast and motion are under Appearance.");
        break;
    }
    case PAGE_APPEARANCE: {
        {
            /* text and controls together, 75 % to 200 % of the system's own size in 5 % steps
             * (WCAG 2.2 1.4.4 asks for 200 %); the layout follows the handle live, the fonts are
             * baked again once it rests (follow_display_scale) */
            nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
            nk_layout_row_template_push_static(ctx, S(HEM_UI_SETTINGS_LABEL_W));
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_push_static(ctx, S(HEM_UI_SETTINGS_VALUE_W));
            nk_layout_row_template_end(ctx);
            hem_ui_label(ctx, "Interface size", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            int v = hem_ui_size_clamp(app->prefs.ui_size);
            const int was = v;
            HemA11yNode *ak =
                hem_a11y_ui_add(ctx, HEM_A11Y_SLIDER, "Interface size", nk_widget_bounds(ctx));
            if (ak) {
                ak->has_num = 1;
                ak->num = v;
                ak->num_min = HEM_UI_SIZE_MIN;
                ak->num_max = HEM_UI_SIZE_MAX;
                ak->num_step = HEM_UI_SIZE_STEP;
                snprintf(ak->value, sizeof ak->value, "%d %%", v);
                ak->actions |=
                    HEM_A11Y_ACT_INCREMENT | HEM_A11Y_ACT_DECREMENT | HEM_A11Y_ACT_SET_VALUE;
                HemA11yAction act;
                if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_INCREMENT, NULL)) {
                    v += HEM_UI_SIZE_STEP;
                } else if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_DECREMENT, NULL)) {
                    v -= HEM_UI_SIZE_STEP;
                } else if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_SET_VALUE, &act) && act.has_num) {
                    v = (int)(act.num + 0.5);
                }
            }
            /* the slider ends at the largest size the screen takes, and shows the size in
             * effect */
            const int most = app->w->scale_info.max_pct >= HEM_UI_SIZE_MIN
                                 ? app->w->scale_info.max_pct
                                 : HEM_UI_SIZE_MAX;
            if (ak) {
                ak->num_max = most;
            }
            v = v > most ? most : v;
            {
                const struct nk_rect sb = nk_widget_bounds(ctx);
                app->w->r_size_slider = (HemRect){sb.x, sb.y, sb.w, sb.h};
            }
            nk_slider_int(ctx, HEM_UI_SIZE_MIN, &v, most, HEM_UI_SIZE_STEP);
            v = hem_ui_size_clamp(v);
            char pct[16];
            snprintf(pct, sizeof pct, "%d %%",
                     app->w->scale_info.capped ? hem_app_ui_size_now(app) : v);
            hem_ui_mono(ctx, pct, HEM_COL_TITLE, NK_TEXT_LEFT); /* clear of the scrollbar */
            if (v != was) {
                hem_app_set_ui_size(app, v);
            }
            settings_toggle(app, "Comfortable for this screen", &app->prefs.ui_comfortable, 1);
            if (app->w->scale_info.capped || most < HEM_UI_SIZE_MAX) {
                char held[200];
                snprintf(held, sizeof held,
                         "%d %% is the largest that fits this screen: the layout needs 960 x 540 "
                         "points.",
                         app->w->scale_info.capped ? hem_app_ui_size_now(app) : most);
                settings_note(app, held);
            }
            settings_note(app, "100 % is the size the system gives apps. Comfortable for this "
                               "screen first sizes text for reading at arm's length from the "
                               "screen's physical size. " MOD "= and " MOD "- change the size "
                               "in 5 % steps anywhere, " MOD "0 goes back to 100 %.");
        }
        {
            /* Glass: Auto follows the system's Reduce Transparency (the same setting) */
            static const char *const glass[3] = {"Auto", "On", "Off"};
            int *rt = &app->prefs.reduce_transparency;
            const int cur = *rt == HEM_PREF_ON ? 2 : (*rt == HEM_PREF_OFF ? 1 : 0);
            nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
            nk_layout_row_template_push_static(ctx, S(HEM_UI_SETTINGS_LABEL_W));
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_end(ctx);
            hem_ui_label(ctx, "Glass", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            const float w = nk_widget_width(ctx);
            {
                const struct nk_rect gb = nk_widget_bounds(ctx);
                app->w->r_glass_combo = (HemRect){gb.x, gb.y, gb.w, gb.h};
            }
            const int next = hem_ui_combo(ctx, glass, 3, cur, (int)S(HEM_UI_ROW),
                                          nk_vec2(w, S(HEM_UI_LIST_ROW) * 3 + S(HEM_UI_S3)));
            if (next != cur) {
                *rt = next == 0 ? HEM_PREF_SYSTEM : (next == 1 ? HEM_PREF_OFF : HEM_PREF_ON);
                hem_prefs_save(&app->prefs);
                hem_app_update_display(app);
            }
        }
        {
            /* how transparent: a bias inside the contrast-safe range, never past 4.5:1 */
            nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
            nk_layout_row_template_push_static(ctx, S(HEM_UI_SETTINGS_LABEL_W));
            nk_layout_row_template_push_static(ctx, S(HEM_UI_SETTINGS_KEY_W));
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_push_static(ctx, S(HEM_UI_SETTINGS_ACTION_W));
            nk_layout_row_template_end(ctx);
            hem_ui_label(ctx, "Glass transparency", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            hem_ui_label(ctx, "More solid", HEM_COL_TEXT_DIM, NK_TEXT_RIGHT);
            int v = (int)(app->prefs.glass_transparency * 20.0f + 0.5f);
            const int was = v;
            HemA11yNode *ak =
                hem_a11y_ui_add(ctx, HEM_A11Y_SLIDER, "Glass transparency", nk_widget_bounds(ctx));
            if (ak) {
                ak->has_num = 1;
                ak->num = v;
                ak->num_min = 0;
                ak->num_max = 20;
                ak->num_step = 1.0;
                snprintf(ak->value, sizeof ak->value, "%d %%", v * 5);
                ak->actions |=
                    HEM_A11Y_ACT_INCREMENT | HEM_A11Y_ACT_DECREMENT | HEM_A11Y_ACT_SET_VALUE;
                HemA11yAction act;
                if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_INCREMENT, NULL)) {
                    v = v < 20 ? v + 1 : 20;
                } else if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_DECREMENT, NULL)) {
                    v = v > 0 ? v - 1 : 0;
                } else if (hem_a11y_ui_take(ak, HEM_A11Y_ACT_SET_VALUE, &act) && act.has_num) {
                    v = (int)(act.num + 0.5);
                    v = v < 0 ? 0 : (v > 20 ? 20 : v);
                }
            }
            nk_slider_int(ctx, 0, &v, 20, 1);
            hem_ui_label(ctx, "Most transparent", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            if (v != was) {
                app->prefs.glass_transparency = (float)v / 20.0f;
                hem_prefs_save(&app->prefs);
                hem_app_update_display(app);
            }
        }
        settings_mode(app, "Increase contrast", &app->prefs.increase_contrast);
        settings_mode(app, "Reduce motion", &app->prefs.reduce_motion);
        settings_toggle(app, "Refraction bend", &app->prefs.refraction_bend, 1);
        settings_toggle(app, "Moving welcome background", &app->prefs.welcome_motion, 1);
        settings_note(app, "Glass and Increase contrast draw menus, sheets and the panels over "
                           "the view solid when they ask for it; Auto and Follow the system use "
                           "the system's setting of the same name. However transparent, glass "
                           "keeps text at 4.5:1 over what is behind it. The bend shows only "
                           "over a still background, and not under Reduce motion. The welcome "
                           "screen's background holds still under Reduce motion, while HEM is "
                           "in the background, or when this is off.");
        {
            /* a preview: glass over a sample gradient (an illustration, not data) */
            nk_layout_row_dynamic(ctx, S(HEM_UI_PREVIEW_H), 1);
            struct nk_rect pb;
            if (nk_widget(&pb, ctx) != NK_WIDGET_INVALID) {
                struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
                const struct nk_color c0 = hem_nk(HEM_COL_VIRIDIS_LO, 255),
                                      c1 = hem_nk(HEM_COL_VIRIDIS_MID, 255);
                const struct nk_color c2 = hem_nk(HEM_COL_VIRIDIS_HI, 255);
                nk_fill_rect_multi_color(cv, nk_rect(pb.x, pb.y, pb.w * 0.5f, pb.h), c0, c1, c1,
                                         c0);
                nk_fill_rect_multi_color(cv, nk_rect(pb.x + pb.w * 0.5f, pb.y, pb.w * 0.5f, pb.h),
                                         c1, c2, c2, c1);
                const struct nk_rect gc = nk_rect(pb.x + S(HEM_UI_S6), pb.y + S(HEM_UI_S3),
                                                  pb.w - 2 * S(HEM_UI_S6), pb.h - S(HEM_UI_S6));
                hem_ui_glass(cv, gc, hem_theme_radius(HEM_UI_R_MD) * app->w->scale, 0);
                const struct nk_user_font *f = ctx->style.font;
                hem_ui_text_bottom(cv, f, gc.x + S(HEM_UI_S4), gc.y + S(HEM_UI_S2) + f->height,
                                   "Preview", HEM_COL_TITLE);
                hem_ui_text_bottom(cv, f, gc.x + S(HEM_UI_S4),
                                   gc.y + S(HEM_UI_PREVIEW_TEXT_Y) + 2.0f * f->height,
                                   "Glass keeps label and label-2 text at 4.5:1", HEM_COL_TEXT);
                hem_a11y_ui_add(ctx, HEM_A11Y_IMAGE, "Preview of glass over a gradient", pb);
            }
        }
        break;
    }
    case PAGE_PROJECTS: {
        /* what File > Save keeps: the parameters of op.project.save (MCP project_save) */
        {
            static const char *const every[6] = {"Off",
                                                 "Every minute",
                                                 "Every 2 minutes",
                                                 "Every 5 minutes",
                                                 "Every 10 minutes",
                                                 "Every 15 minutes"};
            static const int minutes[6] = {0, 1, 2, 5, 10, 15};
            int cur = 3;
            for (int i = 0; i < 6; ++i) {
                cur = minutes[i] == app->prefs.autosave_minutes ? i : cur;
            }
            nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
            nk_layout_row_template_push_static(ctx, S(HEM_UI_SETTINGS_LABEL_W));
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_end(ctx);
            hem_ui_label(ctx, "Autosave", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            const float aw = nk_widget_width(ctx);
            const int next = hem_ui_combo(ctx, every, 6, cur, (int)S(HEM_UI_ROW),
                                          nk_vec2(aw, S(HEM_UI_LIST_ROW) * 6 + S(HEM_UI_S3)));
            if (next != cur) {
                app->prefs.autosave_minutes = minutes[next];
                hem_prefs_save(&app->prefs);
            }
            settings_note(app, "Autosave keeps a copy of your work, its run included, apart from "
                               "your files. If HEM closes without saving, the next start offers "
                               "to recover it.");
        }
        {
            static const char *const how[2] = {"Embed in the project", "Refer to their files"};
            nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
            nk_layout_row_template_push_static(ctx, S(HEM_UI_SETTINGS_LABEL_W));
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_end(ctx);
            hem_ui_label(ctx, "Mesh files", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            const float mw = nk_widget_width(ctx);
            const int cur = app->prefs.reference_meshes ? 1 : 0;
            const int next = hem_ui_combo(ctx, how, 2, cur, (int)S(HEM_UI_ROW),
                                          nk_vec2(mw, S(HEM_UI_LIST_ROW) * 2 + S(HEM_UI_S3)));
            if (next != cur) {
                app->prefs.reference_meshes = next;
                hem_prefs_save(&app->prefs);
            }
            settings_note(app, "Embedded, a project opens on any machine; referred to, it stays "
                               "small but needs the mesh files where they were.");
        }
        settings_toggle(app, "Keep the run when saving", &app->prefs.save_run, 1);
        settings_note(app, "A project saved with its run opens paused where it stopped and goes "
                           "on bit for bit, as if it had never stopped.");
        settings_toggle(app, "Keep the recording when saving", &app->prefs.save_recording, 1);
        settings_note(app, "The timeline's frames and every probe, so a finished run replays "
                           "and scrubs without running again.");
        {
            /* the undo history's memory budget (MCP app_control history budget_bytes) */
            static const char *const sizes[7] = {"16 MiB",  "64 MiB", "128 MiB", "256 MiB",
                                                 "512 MiB", "1 GiB",  "4 GiB"};
            static const long long mib[7] = {16, 64, 128, 256, 512, 1024, 4096};
            int cur = 3;
            for (int i = 0; i < 7; ++i) {
                cur = mib[i] << 20 == app->prefs.history_bytes ? i : cur;
            }
            nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
            nk_layout_row_template_push_static(ctx, S(HEM_UI_SETTINGS_LABEL_W));
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_end(ctx);
            hem_ui_label(ctx, "Undo memory", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
            const float uw = nk_widget_width(ctx);
            const int next = hem_ui_combo(ctx, sizes, 7, cur, (int)S(HEM_UI_ROW),
                                          nk_vec2(uw, S(HEM_UI_LIST_ROW) * 7 + S(HEM_UI_S3)));
            if (next != cur) {
                app->prefs.history_bytes = mib[next] << 20;
                hem_history_set_budget(&app->hist, (size_t)app->prefs.history_bytes);
                hem_prefs_save(&app->prefs);
            }
            settings_note(app, "Undo keeps every step it can within this memory; past it the "
                               "oldest steps can no longer be undone.");
        }
        settings_toggle(app, "Keep the undo history when saving", &app->prefs.save_history, 1);
        settings_note(app, "The project then reopens with its undo steps. Off by default, so "
                           "a project you share holds none of your past edits.");
        static const char *const prec[2] = {"Exact (lossless)", "Within an error bound"};
        const int bounded = app->prefs.rec_error_e > 0.0 || app->prefs.rec_error_h > 0.0;
        nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
        nk_layout_row_template_push_static(ctx, S(HEM_UI_SETTINGS_LABEL_W));
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_end(ctx);
        hem_ui_label(ctx, "Recording", HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
        const float pw = nk_widget_width(ctx);
        const int nb = hem_ui_combo(ctx, prec, 2, bounded, (int)S(HEM_UI_ROW),
                                    nk_vec2(pw, S(HEM_UI_LIST_ROW) * 2 + S(HEM_UI_S3)));
        if (nb != bounded) {
            app->prefs.rec_error_e = nb ? 1e-3 : 0.0;
            app->prefs.rec_error_h = nb ? 1e-6 : 0.0;
            hem_prefs_save(&app->prefs);
        }
        if (nb) {
            const char *labels[2] = {"Electric field within", "Magnetic field within"};
            double *v[2] = {&app->prefs.rec_error_e, &app->prefs.rec_error_h};
            const char *units[2] = {"V/m", "A/m"};
            const char *ids[2] = {"rec_error_e", "rec_error_h"};
            for (int k = 0; k < 2; ++k) {
                nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
                nk_layout_row_template_push_static(ctx, S(HEM_UI_SETTINGS_LABEL_W));
                nk_layout_row_template_push_dynamic(ctx);
                nk_layout_row_template_end(ctx);
                hem_ui_label(ctx, labels[k], HEM_COL_TEXT_DIM, NK_TEXT_LEFT);
                if (hem_ui_quantity(ctx, ids[k], v[k], units[k], 1e-30, 1e30)) {
                    hem_prefs_save(&app->prefs);
                }
            }
        }
        settings_note(app, "Exact keeps every value as it was. An error bound makes a recording "
                           "smaller: every value of it stays within the bound, which is saved "
                           "with it and shown wherever it is replayed or exported. The run "
                           "itself and the probes are always exact.");
        break;
    }
    default: {
        char buf[200];
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
        hem_ui_kv(ctx, "GPU", app->gpu.adapter_name, HEM_COL_TITLE);
        nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
        snprintf(buf, sizeof buf, "%s", hem_gpu_backend_name(app->gpu.backend_type));
        hem_ui_kv(ctx, "Graphics API", buf, HEM_COL_TITLE);
        settings_note(app, "HEM picks the GPU when it starts. The simulation runs on it "
                           "through compute shaders; without a usable GPU it runs on the CPU.");
        if (app->gpu.device) {
            /* the tuned workgroup shape (fdtd_tune.h), read again every two seconds: a run
             * may tune while the sheet is open */
            static HemTuneStatus st;
            static time_t read_at;
            static int have;
            char err[160];
            int forget = 0;
            if (!have || time(NULL) - read_at >= 2) {
                have = hem_fdtd_tune_command(&app->gpu, HEM_TUNE_SHOW, &st, NULL, err,
                                             sizeof err) == 0;
                read_at = time(NULL);
            }
            if (have) {
                snprintf(buf, sizeof buf, "%u x %u x %u (%s)", st.wg[0], st.wg[1], st.wg[2],
                         st.from);
                nk_layout_row_dynamic(ctx, S(HEM_UI_ROW_KV), 1);
                hem_ui_kv(ctx, "Field workgroups", buf, HEM_COL_TITLE);
                nk_layout_row_template_begin(ctx, S(HEM_UI_ROW));
                nk_layout_row_template_push_static(ctx, S(HEM_UI_SHEET_BUTTON_W));
                nk_layout_row_template_end(ctx);
                forget = hem_ui_button(ctx, "Tune again", HEM_ICON_NONE, HEM_BTN_SECONDARY,
                                       HEM_COL_ACCENT, app->w->scale);
            }
            settings_note(app, "HEM times the workgroup sizes of the field updates once on each "
                               "GPU, in the background, and keeps the fastest; runs started "
                               "meanwhile use the built-in size. Every size gives the same "
                               "results. Tune again times them now.");
            if (forget) {
                (void)hem_fdtd_tune_command(&app->gpu, HEM_TUNE_FORGET, &st, NULL, err, sizeof err);
                hem_fdtd_tune_background_start(&app->gpu);
                read_at = 0;
            }
        }
        break;
    }
    }
}

static void settings_sheet(App *app) {
    struct nk_context *ctx = app->w->nk;
    const struct nk_rect c = hem_sheet_card(app, S(HEM_UI_SETTINGS_W), S(HEM_UI_SETTINGS_H));
    const float top = hem_sheet_title(app, c, "Settings") + S(HEM_UI_S5);
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const float bh = S(HEM_UI_BUTTON_LG_H), by = c.y + c.h - S(HEM_UI_SHEET_PAD) - bh,
                bw = S(HEM_UI_SHEET_BUTTON_W);
    const float list_w = S(HEM_UI_SETTINGS_TABS_W), row = S(HEM_UI_S8);
    /* the categories on the left, the selected one's settings on the right */
    for (int i = 0; i < N_SETTINGS_TABS; ++i) {
        const struct nk_rect r = nk_rect(c.x + S(HEM_UI_S4), top + row * (float)i, list_w, row);
        const int sel = app->settings_tab == i;
        const int hover = nk_input_is_mouse_hovering_rect(&ctx->input, r);
        /* the active tab is white with black text: a fill change of 17:1, not a colour alone */
        if (sel || hover) {
            nk_fill_rect(cv, r, hem_theme_radius(HEM_UI_R_SM) * app->w->scale,
                         hem_nk(sel ? HEM_COL_PRIMARY : HEM_COL_HOVER, 255));
        }
        hem_ui_text_bottom(cv, f, r.x + S(HEM_UI_S3), r.y + (row + f->height) * 0.5f,
                           k_settings_tabs[i],
                           sel ? HEM_COL_ON_PRIMARY : (hover ? HEM_COL_TITLE : HEM_COL_TEXT));
        int pick =
            hem_ui_clicked(ctx, r) || hem_ui_focus_widget(ctx, r, S(HEM_UI_R_ICON), app->w->scale);
        HemA11yNode *ak = hem_a11y_ui_control(ctx, HEM_A11Y_TAB, k_settings_tabs[i], r);
        if (ak) {
            ak->selected = (unsigned char)sel;
            ak->actions |= HEM_A11Y_ACT_CLICK;
            pick |= hem_a11y_ui_take(ak, HEM_A11Y_ACT_CLICK, NULL);
        }
        if (pick) {
            app->settings_tab = i;
        }
    }
    nk_layout_space_begin(ctx, NK_STATIC, (float)app->w->fb_h, 2);
    nk_layout_space_push(ctx, nk_rect(c.x + S(HEM_UI_S4) + list_w + S(HEM_UI_S6), top,
                                      c.w - list_w - S(HEM_UI_S4 + 2 * HEM_UI_SHEET_PAD),
                                      by - S(HEM_UI_S4) - top));
    nk_style_push_vec2(ctx, &ctx->style.window.group_padding, nk_vec2(0, 0));
    if (nk_group_begin(ctx, "settings_page", 0)) {
        settings_page(app,
                      k_settings_page[((app->settings_tab % N_SETTINGS_TABS) + N_SETTINGS_TABS) %
                                      N_SETTINGS_TABS]);
        nk_group_end(ctx);
    }
    nk_style_pop_vec2(ctx);
    nk_layout_space_push(ctx, nk_rect(c.x + c.w - S(HEM_UI_S6) - bw, by, bw, bh));
    if (hem_ui_button(ctx, "Close", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        app->sheet = HEM_SHEET_NONE;
    }
    nk_layout_space_end(ctx);
}

int hem_sheet_light_dismiss(HemSheet sheet) {
    /* About, the shortcuts and the command palette only show things (the palette's search is
     * typed again in a moment); Settings applies its edits as they are made but is a working
     * card, the validation report may be running, and the path prompt holds a typed path */
    return sheet == HEM_SHEET_ABOUT || sheet == HEM_SHEET_SHORTCUTS || sheet == HEM_SHEET_PALETTE;
}

/* A click on the dimmed backdrop, pressed and released outside the card, closes a sheet that
 * holds nothing to lose. A press that began before the sheet was drawn (the menu item that
 * opened it) or inside the card (a drag out of it) does not. */
static void backdrop_click(App *app, HemSheet shown) {
    static int armed;
    static long last_frame = -2;
    const struct nk_input *in = &app->w->nk->input;
    if (app->frame != last_frame + 1) {
        armed = 0; /* the sheet was not up on the frame before */
    }
    last_frame = app->frame;
    const int outside = !nk_input_is_mouse_hovering_rect(in, g_card);
    if (nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT)) {
        armed = outside && hem_sheet_light_dismiss(shown);
    } else if (nk_input_is_mouse_released(in, NK_BUTTON_LEFT)) {
        if (armed && outside && app->sheet == (int)shown) {
            app->sheet = HEM_SHEET_NONE;
        }
        armed = 0;
    }
}

void hem_sheet_frame(App *app) {
    if (app->sheet == HEM_SHEET_NONE) {
        return;
    }
    struct nk_context *ctx = app->w->nk;
    const struct nk_rect full = nk_rect(0, 0, (float)app->w->fb_w, (float)app->w->fb_h);
    const HemSheet shown = (HemSheet)app->sheet;
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_hide());
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(0, 0));
    if (nk_begin(ctx, "sheet", full, NK_WINDOW_NO_SCROLLBAR)) {
        nk_window_set_focus(ctx, "sheet");
        /* a sheet is modal: it always takes the input. Nuklear makes a window read-only when
         * another window was above it as it began (a notice that came up after it, as the
         * Interface size slider's does); the flag stayed after the sheet was brought back to
         * the top, and every control in the sheet stopped answering */
        struct nk_window *sw = ctx->current;
        sw->flags &= ~(nk_flags)NK_WINDOW_ROM;
        if (sw->layout) {
            sw->layout->flags &= ~(nk_flags)NK_WINDOW_ROM;
        }
        switch (shown) {
        case HEM_SHEET_SHORTCUTS:
            shortcuts_sheet(app);
            break;
        case HEM_SHEET_ABOUT:
            about_sheet(app);
            break;
        case HEM_SHEET_OPEN_PATH:
        case HEM_SHEET_SAVE_PATH:
            path_sheet(app);
            break;
        case HEM_SHEET_PALETTE:
            palette_sheet(app);
            break;
        case HEM_SHEET_SETTINGS:
            settings_sheet(app);
            break;
        case HEM_SHEET_NEW_PROJECT:
            new_project_sheet(app);
            break;
        case HEM_SHEET_VALIDATION:
            hem_validation_sheet(app);
            break;
        case HEM_SHEET_NONE:
            break;
        }
        backdrop_click(app, shown);
    }
    hem_ui_glass_text(0);
    nk_end(ctx);
    nk_style_pop_vec2(ctx);
    nk_style_pop_style_item(ctx);
}
