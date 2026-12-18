/*
 * Help > Validation report: the V&V report's cases (src/validation) with the standard each
 * follows and its latest result. "Run quick checks" runs the quick level on a worker thread and
 * writes the report (Markdown, HTML, JSON) to the settings folder; "Nightly reports" opens the
 * nightly workflow's page, where the full report is an artifact.
 */
#include "app/app.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "hem/hem.h"
#include "platform/activity.h"
#include "platform/paths.h"
#include "platform/thread.h"
#include "validation/vv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define S(x) ((x) * app->w->scale)

#define HEM_NIGHTLY_URL "https://github.com/harcorpindustries/hem/actions/workflows/validation.yml"

typedef struct VvSheet {
    int init;
    HemMutex lock;
    HemThread thread;
    int running;       /* a worker is running (guarded by lock) */
    int joinable;      /* a worker was started and not yet joined */
    int done, total;   /* progress (guarded) */
    char status[1400]; /* the last message (guarded) */
    int n;             /* cases */
    VvResult *res;     /* per case; status VV_SKIPPED until run (guarded) */
    int ran;           /* per run: results are present */
} VvSheet;

static VvSheet g_vv;

static void sheet_init(void) {
    if (g_vv.init) {
        return;
    }
    hem_mutex_init(&g_vv.lock);
    g_vv.n = vv_case_count();
    g_vv.res = (VvResult *)calloc((size_t)(g_vv.n > 0 ? g_vv.n : 1), sizeof(VvResult));
    for (int i = 0; g_vv.res && i < g_vv.n; ++i) {
        g_vv.res[i].status = VV_SKIPPED;
        snprintf(g_vv.res[i].message, sizeof g_vv.res[i].message, "not run");
    }
    snprintf(g_vv.status, sizeof g_vv.status,
             "The quick checks take about a minute on the CPU reference solvers. The full set "
             "runs nightly, or with hem-cli validate.");
    g_vv.init = 1;
}

static void worker(void *arg) {
    (void)arg;
    hem_activity_begin(); /* no App Nap or idle sleep while the checks run */
    const VvContext ctx = {.level = VV_QUICK};
    const VvCase **cases = (const VvCase **)calloc((size_t)g_vv.n + 1, sizeof *cases);
    VvResult *res = (VvResult *)calloc((size_t)g_vv.n + 1, sizeof *res);
    int n = 0, bad = 0;
    for (int i = 0; cases && res && i < g_vv.n; ++i) {
        const VvCase *c = vv_case_at(i);
        hem_mutex_lock(&g_vv.lock);
        g_vv.done = i;
        snprintf(g_vv.status, sizeof g_vv.status, "Running %s (%d of %d)...", c->id, i + 1, g_vv.n);
        hem_mutex_unlock(&g_vv.lock);
        VvResult *r = &res[i];
        vv_run_case(c, &ctx, r);
        cases[n++] = c;
        bad += r->status == VV_FAIL || r->status == VV_ERROR;
        hem_mutex_lock(&g_vv.lock);
        vv_result_free(&g_vv.res[i]);
        g_vv.res[i] = *r; /* the series move to the sheet's copy */
        memset(r, 0, sizeof *r);
        r->status = g_vv.res[i].status;
        hem_mutex_unlock(&g_vv.lock);
    }
    /* the report from the sheet's copies (held under the lock while it is written) */
    char dir[1024] = "", msg[1300] = "";
    if (cases && hem_path_config_dir(dir, sizeof dir - 16) == 0) {
        strcat(dir, "/validation");
        char date[32] = "";
        const time_t now = time(NULL);
        const struct tm *tm = gmtime(&now);
        if (tm) {
            if (strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%SZ", tm) == 0) {
                date[0] = '\0'; /* contents are unspecified when it does not fit */
            }
        }
        const VvReportInfo info = {.version = hem_version_string(),
                                   .git_sha = hem_git_sha(),
                                   .device = "CPU reference solver",
                                   .level = "quick",
                                   .date = date,
                                   .platform = "the HEM app"};
        char err[512] = "";
        hem_mutex_lock(&g_vv.lock);
        const int rc = vv_report_write(dir, cases, g_vv.res, n, &info, err, sizeof err);
        hem_mutex_unlock(&g_vv.lock);
        if (rc == 0) {
            snprintf(msg, sizeof msg,
                     "%d of %d cases failed or could not run. Report: %s/report.html", bad, n, dir);
        } else {
            snprintf(msg, sizeof msg,
                     "%d of %d cases failed or could not run; the report could "
                     "not be written: %s",
                     bad, n, err);
        }
    } else {
        snprintf(msg, sizeof msg, "%d of %d cases failed or could not run.", bad, n);
    }
    free(cases);
    free(res);
    hem_mutex_lock(&g_vv.lock);
    snprintf(g_vv.status, sizeof g_vv.status, "%s", msg);
    g_vv.done = g_vv.n;
    g_vv.running = 0;
    g_vv.ran = 1;
    hem_mutex_unlock(&g_vv.lock);
    hem_activity_end();
}

static void start_run(void) {
    if (g_vv.joinable) {
        hem_thread_join(g_vv.thread);
        g_vv.joinable = 0;
    }
    hem_mutex_lock(&g_vv.lock);
    g_vv.running = 1;
    g_vv.done = 0;
    g_vv.total = g_vv.n;
    hem_mutex_unlock(&g_vv.lock);
    if (hem_thread_start(&g_vv.thread, worker, NULL) == 0) {
        g_vv.joinable = 1;
    } else {
        hem_mutex_lock(&g_vv.lock);
        g_vv.running = 0;
        snprintf(g_vv.status, sizeof g_vv.status, "Could not start a worker thread.");
        hem_mutex_unlock(&g_vv.lock);
    }
}

void hem_validation_sheet_shutdown(void) {
    if (!g_vv.init) {
        return;
    }
    if (g_vv.joinable) {
        hem_thread_join(g_vv.thread);
        g_vv.joinable = 0;
    }
    for (int i = 0; g_vv.res && i < g_vv.n; ++i) {
        vv_result_free(&g_vv.res[i]);
    }
    free(g_vv.res);
    g_vv.res = NULL;
    hem_mutex_destroy(&g_vv.lock);
    g_vv.init = 0;
}

static unsigned status_color(VvStatus s) {
    switch (s) {
    case VV_PASS:
        return HEM_COL_ACCENT;
    case VV_FAIL:
    case VV_ERROR:
        return HEM_COL_ALERT;
    default:
        return HEM_COL_TEXT_DIM;
    }
}

static const char *status_text(const VvResult *r) {
    switch (r->status) {
    case VV_PASS:
        return "PASS";
    case VV_FAIL:
        return "FAIL";
    case VV_ERROR:
        return "ERROR";
    default:
        return strcmp(r->message, "not run") == 0 ? "not run" : "full set only";
    }
}

void hem_validation_sheet(App *app) {
    sheet_init();
    struct nk_context *ctx = app->w->nk;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const struct nk_user_font *mono = hem_theme_font_mono() ? hem_theme_font_mono() : f;
    /* the card, as every sheet's: a modal dialog named by its title for screen readers, and
     * the area the keyboard focus stays in */
    const struct nk_rect c = hem_sheet_card(app, S(HEM_UI_VALIDATION_W), S(HEM_UI_VALIDATION_H));
    float y = hem_sheet_title(app, c, "Validation report") + S(HEM_UI_S3);
    char line[1500];
    snprintf(line, sizeof line,
             "Cases follow the procedures of IEEE Std 1597.1-2022, ASME V&V 20-2009 (R2021), "
             "IAPWS-IF97, ISO 3382 and IEC 61260-1. Evidence, not a certification.");
    hem_ui_fit_text(f, line, sizeof line, c.w - 2 * S(HEM_UI_SHEET_PAD));
    hem_ui_text_bottom(cv, f, c.x + S(HEM_UI_SHEET_PAD), y + f->height, line, HEM_COL_TEXT_DIM);
    y += f->height + S(HEM_UI_S4);
    /* status and progress */
    hem_mutex_lock(&g_vv.lock);
    const int running = g_vv.running;
    snprintf(line, sizeof line, "%s", g_vv.status);
    hem_mutex_unlock(&g_vv.lock);
    hem_ui_fit_text(f, line, sizeof line, c.w - 2 * S(HEM_UI_SHEET_PAD));
    hem_ui_text_bottom(cv, f, c.x + S(HEM_UI_SHEET_PAD), y + f->height, line,
                       running ? HEM_COL_WARN : HEM_COL_TEXT);
    y += f->height + S(HEM_UI_S3);
    const float bh = S(HEM_UI_BUTTON_LG_H), by = c.y + c.h - S(HEM_UI_SHEET_PAD) - bh,
                bw = S(HEM_UI_VALIDATION_BUTTON_W);
    const float row = S(HEM_UI_VALIDATION_ROW);
    const struct nk_rect list =
        nk_rect(c.x + S(HEM_UI_SHEET_PAD), y, c.w - 2 * S(HEM_UI_SHEET_PAD), by - S(HEM_UI_S4) - y);
    nk_layout_space_begin(ctx, NK_STATIC, (float)app->w->fb_h, 4);
    nk_layout_space_push(ctx, list);
    nk_style_push_vec2(ctx, &ctx->style.window.group_padding, nk_vec2(0, 0));
    if (nk_group_begin(ctx, "validation_cases", 0)) {
        nk_layout_row_dynamic(ctx, row * (float)(g_vv.n > 0 ? g_vv.n : 1), 1);
        struct nk_rect b;
        if (nk_widget(&b, ctx) != NK_WIDGET_INVALID) {
            const float id_w = b.w * 0.30f, st_w = S(HEM_UI_VALIDATION_STATUS_W);
            hem_mutex_lock(&g_vv.lock);
            for (int i = 0; i < g_vv.n && g_vv.res; ++i) {
                const VvCase *k = vv_case_at(i);
                const VvStandard *std = vv_standard_find(k->standard);
                const VvResult *r = &g_vv.res[i];
                const float ry = b.y + row * (float)i + row * 0.5f;
                char text[640];
                snprintf(text, sizeof text, "%s", k->id);
                hem_ui_fit_text(mono, text, sizeof text, id_w - S(HEM_UI_S2));
                nk_draw_text(cv, nk_rect(b.x, ry - mono->height * 0.5f, id_w, mono->height), text,
                             (int)strlen(text), mono, hem_nk(HEM_COL_NONE, 0),
                             hem_nk(HEM_COL_TITLE, 255));
                snprintf(text, sizeof text, "%s", status_text(r));
                hem_ui_text_bottom(cv, f, b.x + id_w, ry + f->height * 0.5f, text,
                                   status_color(r->status));
                snprintf(text, sizeof text, "%s \xc2\xb7 %s", std ? std->edition : k->standard,
                         r->status == VV_SKIPPED ? k->title : r->message);
                hem_ui_fit_text(f, text, sizeof text, b.w - id_w - st_w);
                hem_ui_text_bottom(cv, f, b.x + id_w + st_w, ry + f->height * 0.5f, text,
                                   HEM_COL_TEXT_DIM);
            }
            hem_mutex_unlock(&g_vv.lock);
        }
        nk_group_end(ctx);
    }
    nk_style_pop_vec2(ctx);
    float bx = c.x + c.w - S(HEM_UI_SHEET_PAD) - S(HEM_UI_SHEET_BUTTON_W);
    nk_layout_space_push(ctx, nk_rect(bx, by, S(HEM_UI_SHEET_BUTTON_W), bh));
    if (hem_ui_button(ctx, "Close", HEM_ICON_NONE, HEM_BTN_SECONDARY, HEM_COL_ACCENT,
                      app->w->scale)) {
        app->sheet = HEM_SHEET_NONE;
    }
    bx -= bw + S(HEM_UI_S2);
    nk_layout_space_push(ctx, nk_rect(bx, by, bw, bh));
    if (hem_ui_button(ctx, running ? "Running..." : "Run quick checks", HEM_ICON_NONE,
                      HEM_BTN_PRIMARY, HEM_COL_ACCENT, app->w->scale) &&
        !running) {
        start_run();
    }
    nk_layout_space_push(ctx, nk_rect(c.x + S(HEM_UI_SHEET_PAD), by + (bh - f->height) * 0.5f,
                                      S(HEM_UI_VALIDATION_NOTE_W), f->height + S(HEM_UI_S1)));
    if (hem_ui_link(ctx, "Nightly reports (full set)", HEM_COL_ACCENT, NK_TEXT_LEFT)) {
        if (hem_open_url(HEM_NIGHTLY_URL) != 0) {
            HEM_WARN("cannot open a browser; the nightly reports are at %s", HEM_NIGHTLY_URL);
        }
    }
    nk_layout_space_end(ctx);
}
