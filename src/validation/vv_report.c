/*
 * The V&V report: Markdown, a self-contained HTML page with SVG plots (no scripts, no external
 * files) and JSON. Per case: the standard and reference, computed against reference, error,
 * tolerance and its source, pass or fail, the convergence studies with their plots, and the
 * FSV confidence histograms; a summary table per standard.
 */
#include "validation/vv.h"

#include <cJSON.h>

#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

/* ------------------------------------------------------------------ text buffer */

typedef struct Buf {
    char *s;
    size_t n, cap;
    int failed;
} Buf;

static void bprintf(Buf *b, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

static void bprintf(Buf *b, const char *fmt, ...) {
    if (b->failed) {
        return;
    }
    for (;;) {
        const size_t room = b->cap - b->n;
        va_list ap;
        va_start(ap, fmt);
        const int k = room ? vsnprintf(b->s + b->n, room, fmt, ap) : -1;
        va_end(ap);
        if (k >= 0 && (size_t)k < room) {
            b->n += (size_t)k;
            return;
        }
        size_t cap = b->cap ? b->cap * 2 : 65536;
        while (k >= 0 && cap < b->n + (size_t)k + 1) {
            cap *= 2;
        }
        char *s = (char *)realloc(b->s, cap);
        if (!s) {
            b->failed = 1;
            return;
        }
        b->s = s;
        b->cap = cap;
    }
}

/* Text for HTML (escaped) or Markdown table cells ('|' escaped, newlines removed). */
static void besc_html(Buf *b, const char *t) {
    for (const char *p = t ? t : ""; *p; ++p) {
        switch (*p) {
        case '<':
            bprintf(b, "&lt;");
            break;
        case '>':
            bprintf(b, "&gt;");
            break;
        case '&':
            bprintf(b, "&amp;");
            break;
        case '"':
            bprintf(b, "&quot;");
            break;
        default:
            bprintf(b, "%c", *p);
        }
    }
}

static void besc_md(Buf *b, const char *t) {
    for (const char *p = t ? t : ""; *p; ++p) {
        if (*p == '|') {
            bprintf(b, "\\|");
        } else if (*p == '\n') {
            bprintf(b, " ");
        } else {
            bprintf(b, "%c", *p);
        }
    }
}

static int write_file(const char *dir, const char *name, const Buf *b, char *err, size_t n) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) {
        snprintf(err, n, "cannot write %s: %s", path, strerror(errno));
        return -1;
    }
    const size_t w = b->n ? fwrite(b->s, 1, b->n, f) : 0;
    const int bad = fclose(f) != 0 || w != b->n;
    if (bad) {
        snprintf(err, n, "cannot write %s", path);
        return -1;
    }
    return 0;
}

static int make_one_dir(const char *dir) {
#ifdef _WIN32
    const int rc = _mkdir(dir);
#else
    const int rc = mkdir(dir, 0755);
#endif
    return rc == 0 || errno == EEXIST ? 0 : -1;
}

/* Creates dir and its missing parents. */
static int make_dir(const char *dir) {
    char path[1024];
    const int len = snprintf(path, sizeof path, "%s", dir);
    if (len <= 0 || (size_t)len >= sizeof path) {
        errno = ENAMETOOLONG;
        return -1;
    }
    for (char *p = path + 1; *p; ++p) {
        if ((*p == '/' || *p == '\\') && p[-1] != ':') {
            const char keep = *p;
            *p = '\0';
            if (make_one_dir(path) != 0) {
                return -1;
            }
            *p = keep;
        }
    }
    return make_one_dir(path);
}

/* ------------------------------------------------------------------ names */

static const char *status_name(VvStatus s) {
    switch (s) {
    case VV_PASS:
        return "PASS";
    case VV_FAIL:
        return "FAIL";
    case VV_ERROR:
        return "ERROR";
    default:
        return "SKIPPED";
    }
}

static const char *kind_name(VvErrKind k) {
    switch (k) {
    case VV_ERR_REL:
        return "relative";
    case VV_ERR_ABS:
        return "absolute";
    case VV_ERR_DB:
        return "dB";
    case VV_ERR_UPPER:
        return "upper limit";
    case VV_ERR_LOWER:
        return "lower limit";
    default:
        return "range";
    }
}

static const char *convergence_name(int c) {
    return c > 0 ? "monotonic" : (c < 0 ? "oscillatory" : "not resolved / divergent");
}

/* The tolerance as text: "<= 0.5 %", "in [-0.4, 5.3]". */
static void tol_text(const VvCheck *c, char *out, size_t n) {
    switch (c->kind) {
    case VV_ERR_REL:
        snprintf(out, n, "<= %.3g %%", c->tol * 100.0);
        break;
    case VV_ERR_DB:
        snprintf(out, n, "<= %.3g dB", c->tol);
        break;
    case VV_ERR_UPPER:
        snprintf(out, n, "<= %.6g %s", c->tol, c->unit);
        break;
    case VV_ERR_LOWER:
        snprintf(out, n, ">= %.6g %s", c->tol, c->unit);
        break;
    case VV_ERR_RANGE:
        snprintf(out, n, "in [%.6g, %.6g] %s", c->tol_lo, c->tol, c->unit);
        break;
    default:
        snprintf(out, n, "<= %.3g %s", c->tol, c->unit);
    }
}

static void err_text(const VvCheck *c, char *out, size_t n) {
    switch (c->kind) {
    case VV_ERR_REL:
        snprintf(out, n, "%.3g %%", c->error * 100.0);
        break;
    case VV_ERR_DB:
        snprintf(out, n, "%.3g dB", c->error);
        break;
    case VV_ERR_ABS:
        snprintf(out, n, "%.3g %s", c->error, c->unit);
        break;
    default:
        snprintf(out, n, "-");
    }
}

static void num(char *out, size_t n, double v) {
    if (isnan(v)) {
        snprintf(out, n, "-");
    } else {
        snprintf(out, n, "%.8g", v);
    }
}

/* ------------------------------------------------------------------ SVG plots */

#define PW 560
#define PH 300
#define ML 70
#define MR 16
#define MT 28
#define MB 44

static double nice_step(double span) {
    const double raw = span / 5.0;
    const double mag = pow(10.0, floor(log10(raw)));
    const double f = raw / mag;
    return (f < 1.5 ? 1.0 : f < 3.0 ? 2.0 : f < 7.0 ? 5.0 : 10.0) * mag;
}

typedef struct Axis {
    double lo, hi;
    int log;
} Axis;

static double ax_map(const Axis *a, double v, double p0, double p1) {
    if (a->log && !(v > 0.0)) {
        return p0; /* not on a log axis: callers skip such points */
    }
    const double t = a->log ? (log10(v) - log10(a->lo)) / (log10(a->hi) - log10(a->lo))
                            : (v - a->lo) / (a->hi - a->lo);
    return p0 + t * (p1 - p0);
}

static void axis_fit(Axis *a, double lo, double hi) {
    if (!(hi > lo)) {
        const double d = fabs(lo) > 0.0 ? 0.05 * fabs(lo) : 1.0;
        lo -= d;
        hi += d;
    }
    if (a->log) {
        a->lo = pow(10.0, floor(log10(lo)));
        a->hi = pow(10.0, ceil(log10(hi)));
        if (!(a->hi > a->lo)) {
            a->hi = a->lo * 10.0;
        }
        return;
    }
    const double st = nice_step(hi - lo);
    a->lo = floor(lo / st) * st;
    a->hi = ceil(hi / st) * st;
}

static void svg_axes(Buf *b, const Axis *ax, const Axis *ay, const char *title, const char *xl,
                     const char *yl) {
    const double x0 = ML, x1 = PW - MR, y0 = PH - MB, y1 = MT;
    bprintf(b,
            "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 %d %d\" class=\"plot\" "
            "role=\"img\">",
            PW, PH);
    bprintf(b, "<title>");
    besc_html(b, title);
    bprintf(b, "</title><rect x=\"%g\" y=\"%g\" width=\"%g\" height=\"%g\" class=\"frame\"/>", x0,
            y1, x1 - x0, y0 - y1);
    const Axis *axes[2] = {ax, ay};
    for (int k = 0; k < 2; ++k) {
        const Axis *a = axes[k];
        double ticks[64];
        int nt = 0;
        /* integer tick counts (CERT FLP30-C): each tick is computed from its index, so
         * rounding cannot add or drop a tick the way an accumulating float counter can */
        if (a->log) {
            const double decades = a->lo > 0.0 ? floor(log10(a->hi * 1.0001 / a->lo)) : -1.0;
            const int n = decades < 0.0 ? 0 : (decades > 63.0 ? 64 : (int)decades + 1);
            for (int i = 0; i < n; ++i) {
                ticks[nt++] = a->lo * pow(10.0, (double)i);
            }
        } else {
            const double st = nice_step(a->hi - a->lo);
            const double steps = st > 0.0 ? floor((a->hi - a->lo) / st + 1e-9) : -1.0;
            const int n = steps < 0.0 ? 0 : (steps > 63.0 ? 64 : (int)steps + 1);
            for (int i = 0; i < n; ++i) {
                const double v = a->lo + (double)i * st;
                ticks[nt++] = fabs(v) < 1e-12 * st ? 0.0 : v;
            }
        }
        for (int i = 0; i < nt; ++i) {
            if (k == 0) {
                const double px = ax_map(a, ticks[i], x0, x1);
                bprintf(b,
                        "<line x1=\"%.1f\" y1=\"%g\" x2=\"%.1f\" y2=\"%g\" class=\"grid\"/>"
                        "<text x=\"%.1f\" y=\"%g\" class=\"tick\" "
                        "text-anchor=\"middle\">%.4g</text>",
                        px, y0, px, y1, px, y0 + 14, ticks[i]);
            } else {
                const double py = ax_map(a, ticks[i], y0, y1);
                bprintf(b,
                        "<line x1=\"%g\" y1=\"%.1f\" x2=\"%g\" y2=\"%.1f\" class=\"grid\"/>"
                        "<text x=\"%g\" y=\"%.1f\" class=\"tick\" "
                        "text-anchor=\"end\">%.4g</text>",
                        x0, py, x1, py, x0 - 4, py + 4, ticks[i]);
            }
        }
    }
    bprintf(b, "<text x=\"%g\" y=\"%d\" class=\"lbl\" text-anchor=\"middle\">", 0.5 * (x0 + x1),
            PH - 8);
    besc_html(b, xl);
    bprintf(b,
            "</text><text x=\"14\" y=\"%g\" class=\"lbl\" text-anchor=\"middle\" "
            "transform=\"rotate(-90 14 %g)\">",
            0.5 * (y0 + y1), 0.5 * (y0 + y1));
    besc_html(b, yl);
    bprintf(b, "</text><text x=\"%g\" y=\"18\" class=\"ttl\">", x0);
    besc_html(b, title);
    bprintf(b, "</text>");
}

static void svg_line(Buf *b, const Axis *ax, const Axis *ay, const double *x, const double *y,
                     int n, const char *cls, int markers) {
    const double x0 = ML, x1 = PW - MR, y0 = PH - MB, y1 = MT;
    bprintf(b, "<polyline class=\"%s\" points=\"", cls);
    for (int i = 0; i < n; ++i) {
        if (!isfinite(y[i]) || (ay->log && !(y[i] > 0.0)) || (ax->log && !(x[i] > 0.0))) {
            continue;
        }
        bprintf(b, "%.1f,%.1f ", ax_map(ax, x[i], x0, x1), ax_map(ay, y[i], y0, y1));
    }
    bprintf(b, "\"/>");
    for (int i = 0; markers && i < n; ++i) {
        if (!isfinite(y[i]) || (ay->log && !(y[i] > 0.0)) || (ax->log && !(x[i] > 0.0))) {
            continue;
        }
        bprintf(b, "<circle class=\"%s\" cx=\"%.1f\" cy=\"%.1f\" r=\"3\"/>", cls,
                ax_map(ax, x[i], x0, x1), ax_map(ay, y[i], y0, y1));
    }
}

static void svg_legend(Buf *b, const char *a, const char *cls_a, const char *c, const char *cls_c) {
    bprintf(b,
            "<g class=\"legend\"><line x1=\"%d\" y1=\"%d\" x2=\"%d\" y2=\"%d\" class=\"%s\"/>"
            "<text x=\"%d\" y=\"%d\">",
            PW - 200, MT + 12, PW - 180, MT + 12, cls_a, PW - 176, MT + 16);
    besc_html(b, a);
    bprintf(b, "</text>");
    if (c) {
        bprintf(b,
                "<line x1=\"%d\" y1=\"%d\" x2=\"%d\" y2=\"%d\" class=\"%s\"/>"
                "<text x=\"%d\" y=\"%d\">",
                PW - 200, MT + 28, PW - 180, MT + 28, cls_c, PW - 176, MT + 32);
        besc_html(b, c);
        bprintf(b, "</text>");
    }
    bprintf(b, "</g>");
}

static void plot_series(Buf *b, const VvSeries *s) {
    double xlo = INFINITY, xhi = -INFINITY, ylo = INFINITY, yhi = -INFINITY;
    for (int i = 0; i < s->n; ++i) {
        xlo = fmin(xlo, s->x[i]);
        xhi = fmax(xhi, s->x[i]);
        if (isfinite(s->computed[i])) {
            ylo = fmin(ylo, s->computed[i]);
            yhi = fmax(yhi, s->computed[i]);
        }
        if (s->reference && isfinite(s->reference[i])) {
            ylo = fmin(ylo, s->reference[i]);
            yhi = fmax(yhi, s->reference[i]);
        }
    }
    if (!isfinite(xlo) || !isfinite(ylo)) {
        return;
    }
    Axis ax = {.log = s->log_x && xlo > 0.0}, ay = {.log = 0};
    axis_fit(&ax, xlo, xhi);
    axis_fit(&ay, ylo, yhi);
    svg_axes(b, &ax, &ay, s->name, s->x_label, s->y_label);
    if (s->reference) {
        svg_line(b, &ax, &ay, s->x, s->reference, s->n, "ref", 0);
    }
    svg_line(b, &ax, &ay, s->x, s->computed, s->n, "hem", s->n <= 40);
    svg_legend(b, "HEM", "hem", s->reference ? "reference" : NULL, "ref");
    bprintf(b, "</svg>");
}

/* Error against the exact (or extrapolated) value on each grid, log-log, with a line of the
 * formal order through the finest point. */
static void plot_study(Buf *b, const VvStudy *st) {
    const double ref = isfinite(st->exact) ? st->exact : st->gci.phi_ext;
    if (!isfinite(ref)) {
        return;
    }
    double x[VV_MAX_GRIDS], e[VV_MAX_GRIDS], line[VV_MAX_GRIDS];
    double xlo = INFINITY, xhi = -INFINITY, elo = INFINITY, ehi = -INFINITY;
    for (int i = 0; i < st->n; ++i) {
        x[i] = st->h[i] * st->h_scale;
        e[i] = fabs(st->phi[i] - ref);
        xlo = fmin(xlo, x[i]);
        xhi = fmax(xhi, x[i]);
        if (e[i] > 0.0) {
            elo = fmin(elo, e[i]);
            ehi = fmax(ehi, e[i]);
        }
    }
    if (!isfinite(elo) || !(xlo > 0.0)) {
        return;
    }
    const double p = st->formal_order > 0.0 ? st->formal_order : st->gci.p;
    for (int i = 0; i < st->n; ++i) {
        line[i] = isfinite(p) && e[0] > 0.0 ? e[0] * pow(x[i] / x[0], p) : NAN;
        if (isfinite(line[i]) && line[i] > 0.0) {
            elo = fmin(elo, line[i]);
            ehi = fmax(ehi, line[i]);
        }
    }
    Axis ax = {.log = 1}, ay = {.log = 1};
    axis_fit(&ax, xlo, xhi);
    axis_fit(&ay, elo, ehi);
    char title[200];
    snprintf(title, sizeof title, "%s: |error| vs %s (%s)", st->quantity, st->h_label,
             isfinite(st->exact) ? "exact" : "extrapolated");
    svg_axes(b, &ax, &ay, title, st->h_label, "|phi - reference|");
    svg_line(b, &ax, &ay, x, line, st->n, "ref", 0);
    svg_line(b, &ax, &ay, x, e, st->n, "hem", 1);
    char order[64];
    snprintf(order, sizeof order, "order %.3g", p);
    svg_legend(b, "HEM", "hem", order, "ref");
    bprintf(b, "</svg>");
}

/* The FSV confidence histograms: ADM, FDM and GDM side by side over the six categories. */
static void plot_fsv(Buf *b, const VvSeries *s) {
    const VvFsv *f = &s->fsv_result;
    static const char *const cls[3] = {"adm", "fdm", "gdm"};
    static const char *const short_names[VV_FSV_CATS] = {"Exc", "VG", "Good", "Fair", "Poor", "VP"};
    const double x0 = ML, x1 = PW - MR, y0 = PH - MB, y1 = MT;
    Axis ax = {.lo = 0, .hi = VV_FSV_CATS, .log = 0}, ay = {.lo = 0, .hi = 1, .log = 0};
    char title[200];
    snprintf(title, sizeof title, "FSV confidence histogram: %s", s->name);
    bprintf(b,
            "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 %d %d\" class=\"plot\" "
            "role=\"img\"><title>",
            PW, PH);
    besc_html(b, title);
    bprintf(b, "</title><rect x=\"%g\" y=\"%g\" width=\"%g\" height=\"%g\" class=\"frame\"/>", x0,
            y1, x1 - x0, y0 - y1);
    for (int t = 0; t <= 4; ++t) {
        const double py = ax_map(&ay, t * 0.25, y0, y1);
        bprintf(b,
                "<line x1=\"%g\" y1=\"%.1f\" x2=\"%g\" y2=\"%.1f\" class=\"grid\"/>"
                "<text x=\"%g\" y=\"%.1f\" class=\"tick\" text-anchor=\"end\">%d%%</text>",
                x0, py, x1, py, x0 - 4, py + 4, t * 25);
    }
    const double cw = (x1 - x0) / VV_FSV_CATS;
    for (int c = 0; c < VV_FSV_CATS; ++c) {
        for (int m = 0; m < 3; ++m) {
            const double v = f->hist[m][c];
            const double bx = x0 + c * cw + 8 + m * (cw - 16) / 3.0;
            const double top = ax_map(&ay, v, y0, y1);
            bprintf(b, "<rect class=\"%s\" x=\"%.1f\" y=\"%.1f\" width=\"%.1f\" height=\"%.1f\"/>",
                    cls[m], bx, top, (cw - 16) / 3.0 - 2, y0 - top);
        }
        bprintf(b, "<text x=\"%.1f\" y=\"%g\" class=\"tick\" text-anchor=\"middle\">%s</text>",
                x0 + (c + 0.5) * cw, y0 + 14, short_names[c]);
    }
    (void)ax;
    bprintf(b, "<text x=\"%g\" y=\"18\" class=\"ttl\">", x0);
    besc_html(b, title);
    bprintf(b, "</text><g class=\"legend\">");
    for (int m = 0; m < 3; ++m) {
        bprintf(b,
                "<rect class=\"%s\" x=\"%d\" y=\"%d\" width=\"10\" height=\"10\"/>"
                "<text x=\"%d\" y=\"%d\">%s</text>",
                cls[m], PW - 160 + 50 * m, MT + 6, PW - 146 + 50 * m, MT + 15,
                m == 0   ? "ADM"
                : m == 1 ? "FDM"
                         : "GDM");
    }
    bprintf(b, "</g></svg>");
}

/* ------------------------------------------------------------------ JSON */

static void json_num(cJSON *o, const char *k, double v) {
    if (isfinite(v)) {
        cJSON_AddNumberToObject(o, k, v);
    } else {
        cJSON_AddNullToObject(o, k);
    }
}

static cJSON *fsv_json(const VvFsv *f) {
    cJSON *o = cJSON_CreateObject();
    static const char *const names[3] = {"adm", "fdm", "gdm"};
    for (int m = 0; m < 3; ++m) {
        cJSON *g = cJSON_AddObjectToObject(o, names[m]);
        json_num(g, "mean", m == 0 ? f->adm : m == 1 ? f->fdm : f->gdm);
        cJSON_AddStringToObject(g, "mean_category",
                                vv_fsv_category_name(vv_fsv_category(m == 0   ? f->adm
                                                                     : m == 1 ? f->fdm
                                                                              : f->gdm)));
        cJSON_AddNumberToObject(g, "grade", f->grade[m]);
        cJSON_AddStringToObject(g, "grade_category", vv_fsv_category_name(f->grade[m] - 1));
        cJSON_AddNumberToObject(g, "spread", f->spread[m]);
        cJSON_AddStringToObject(g, "spread_reading", vv_fsv_spread_name(f->spread[m]));
        cJSON *h = cJSON_AddArrayToObject(g, "histogram");
        for (int c = 0; c < VV_FSV_CATS; ++c) {
            cJSON_AddItemToArray(h, cJSON_CreateNumber(f->hist[m][c]));
        }
    }
    cJSON_AddNumberToObject(o, "breakpoint", f->breakpoint);
    return o;
}

cJSON *vv_case_json(const VvCase *c) {
    cJSON *o = cJSON_CreateObject();
    const VvStandard *st = vv_standard_find(c->standard);
    cJSON_AddStringToObject(o, "id", c->id);
    cJSON_AddStringToObject(o, "title", c->title);
    cJSON_AddStringToObject(o, "domain", c->domain);
    cJSON_AddStringToObject(o, "standard", st ? st->edition : c->standard);
    cJSON_AddStringToObject(o, "clause", c->clause);
    cJSON_AddStringToObject(o, "reference", c->reference);
    cJSON_AddStringToObject(o, "quantity", c->quantity);
    cJSON_AddStringToObject(o, "tolerance", c->tolerance);
    cJSON_AddStringToObject(o, "grids", c->grids);
    cJSON_AddStringToObject(o, "ctest", c->ctest);
    cJSON_AddBoolToObject(o, "quick", c->quick);
    cJSON_AddBoolToObject(o, "gpu", c->gpu);
    return o;
}

cJSON *vv_result_json(const VvCase *c, const VvResult *r, int with_series) {
    cJSON *o = vv_case_json(c);
    cJSON_AddStringToObject(o, "status", status_name(r->status));
    cJSON_AddStringToObject(o, "message", r->message);
    cJSON_AddStringToObject(o, "device", r->device);
    cJSON_AddNumberToObject(o, "elapsed_s", r->elapsed);
    cJSON_AddStringToObject(o, "notes", r->notes);
    cJSON *checks = cJSON_AddArrayToObject(o, "checks");
    for (int i = 0; i < r->n_checks; ++i) {
        const VvCheck *k = &r->checks[i];
        cJSON *j = cJSON_CreateObject();
        cJSON_AddStringToObject(j, "quantity", k->quantity);
        cJSON_AddStringToObject(j, "unit", k->unit);
        json_num(j, "computed", k->computed);
        json_num(j, "reference", k->reference);
        cJSON_AddStringToObject(j, "error_kind", kind_name(k->kind));
        json_num(j, "error", k->error);
        json_num(j, "tolerance", k->tol);
        if (k->kind == VV_ERR_RANGE) {
            json_num(j, "tolerance_low", k->tol_lo);
        }
        cJSON_AddStringToObject(j, "tolerance_source", k->tol_source);
        cJSON_AddBoolToObject(j, "pass", k->pass);
        cJSON_AddItemToArray(checks, j);
    }
    cJSON *series = cJSON_AddArrayToObject(o, "series");
    for (int i = 0; i < r->n_series; ++i) {
        const VvSeries *s = &r->series[i];
        cJSON *j = cJSON_CreateObject();
        cJSON_AddStringToObject(j, "name", s->name);
        cJSON_AddStringToObject(j, "x_label", s->x_label);
        cJSON_AddStringToObject(j, "y_label", s->y_label);
        cJSON_AddNumberToObject(j, "points", s->n);
        if (s->n > 0 && s->reference) {
            json_num(j, "l2_relative", vv_l2_rel(s->computed, s->reference, s->n));
            json_num(j, "max_abs", vv_max_abs(s->computed, s->reference, s->n));
        }
        if (s->fsv && s->fsv_result.ok) {
            cJSON_AddItemToObject(j, "fsv", fsv_json(&s->fsv_result));
        }
        if (with_series) {
            cJSON_AddItemToObject(j, "x", cJSON_CreateDoubleArray(s->x, s->n));
            cJSON_AddItemToObject(j, "computed", cJSON_CreateDoubleArray(s->computed, s->n));
            if (s->reference) {
                cJSON_AddItemToObject(j, "reference", cJSON_CreateDoubleArray(s->reference, s->n));
            }
        }
        cJSON_AddItemToArray(series, j);
    }
    cJSON *studies = cJSON_AddArrayToObject(o, "studies");
    for (int i = 0; i < r->n_studies; ++i) {
        const VvStudy *s = &r->studies[i];
        cJSON *j = cJSON_CreateObject();
        cJSON_AddStringToObject(j, "quantity", s->quantity);
        cJSON_AddStringToObject(j, "unit", s->unit);
        cJSON_AddStringToObject(j, "h_label", s->h_label);
        cJSON_AddItemToObject(j, "h", cJSON_CreateDoubleArray(s->h, s->n));
        cJSON_AddItemToObject(j, "phi", cJSON_CreateDoubleArray(s->phi, s->n));
        json_num(j, "exact", s->exact);
        json_num(j, "formal_order", s->formal_order);
        json_num(j, "min_order", s->min_order);
        cJSON_AddStringToObject(j, "order_source", s->order_source);
        cJSON_AddBoolToObject(j, "pass", s->pass);
        cJSON *g = cJSON_AddObjectToObject(j, "gci");
        cJSON_AddStringToObject(g, "convergence", convergence_name(s->gci.convergence));
        json_num(g, "r21", s->gci.r21);
        json_num(g, "r32", s->gci.r32);
        json_num(g, "observed_order", s->gci.p);
        json_num(g, "order_vs_exact", s->gci.p_exact);
        json_num(g, "extrapolated", s->gci.phi_ext);
        json_num(g, "ea21", s->gci.ea21);
        json_num(g, "eext21", s->gci.eext21);
        json_num(g, "gci_fine", s->gci.gci21);
        json_num(g, "gci_medium", s->gci.gci32);
        json_num(g, "asymptotic_ratio", s->gci.asymptotic);
        cJSON_AddItemToArray(studies, j);
    }
    cJSON *vals = cJSON_AddArrayToObject(o, "validation");
    for (int i = 0; i < r->n_vals; ++i) {
        const VvValidation *v = &r->vals[i];
        cJSON *j = cJSON_CreateObject();
        cJSON_AddStringToObject(j, "quantity", v->quantity);
        cJSON_AddStringToObject(j, "unit", v->unit);
        json_num(j, "S", v->S);
        json_num(j, "D", v->D);
        json_num(j, "E", v->E);
        json_num(j, "u_num", v->u_num);
        json_num(j, "u_input", v->u_input);
        json_num(j, "u_D", v->u_D);
        json_num(j, "u_val", v->u_val);
        json_num(j, "k", v->k);
        json_num(j, "U_val", v->U_val);
        cJSON_AddStringToObject(j, "u_num_source", v->u_num_source);
        cJSON_AddItemToArray(vals, j);
    }
    return o;
}

/* ------------------------------------------------------------------ Markdown */

static void md_case(Buf *b, const VvCase *c, const VvResult *r) {
    const VvStandard *st = vv_standard_find(c->standard);
    char t1[64], t2[64], t3[64], t4[64];
    bprintf(b, "\n### `%s` %s: **%s**\n\n", c->id, c->title, status_name(r->status));
    bprintf(b, "- Follows the procedure of: %s, %s\n", st ? st->edition : c->standard, c->clause);
    bprintf(b, "- Reference: %s\n- Quantity: %s\n- Tolerance: %s\n- Grids: %s\n", c->reference,
            c->quantity, c->tolerance, c->grids);
    bprintf(b, "- Authoritative ctest: `%s`; device: %s; %.2f s\n", c->ctest, r->device,
            r->elapsed);
    if (r->status == VV_ERROR || r->status == VV_SKIPPED) {
        bprintf(b, "- %s\n", r->message);
    }
    if (r->notes[0]) {
        bprintf(b, "- Notes: %s\n", r->notes);
    }
    if (r->n_checks) {
        bprintf(b, "\n| quantity | computed | reference | error | tolerance | tolerance from | "
                   "result |\n|---|---|---|---|---|---|---|\n");
        for (int i = 0; i < r->n_checks; ++i) {
            const VvCheck *k = &r->checks[i];
            num(t1, sizeof t1, k->computed);
            num(t2, sizeof t2, k->reference);
            err_text(k, t3, sizeof t3);
            tol_text(k, t4, sizeof t4);
            bprintf(b, "| ");
            besc_md(b, k->quantity);
            bprintf(b, " | %s %s | %s | %s | %s | ", t1, k->unit, t2, t3, t4);
            besc_md(b, k->tol_source);
            bprintf(b, " | %s |\n", k->pass ? "pass" : "**FAIL**");
        }
    }
    for (int i = 0; i < r->n_series; ++i) {
        const VvSeries *s = &r->series[i];
        if (!s->fsv || !s->fsv_result.ok) {
            continue;
        }
        const VvFsv *f = &s->fsv_result;
        bprintf(b, "\nFSV, %s: GDM %.3f (%s), ADM %.3f, FDM %.3f; GRADE %d (%s), SPREAD %d (%s)\n",
                s->name, f->gdm, vv_fsv_category_name(vv_fsv_category(f->gdm)), f->adm, f->fdm,
                f->grade[2], vv_fsv_category_name(f->grade[2] - 1), f->spread[2],
                vv_fsv_spread_name(f->spread[2]));
    }
    for (int i = 0; i < r->n_studies; ++i) {
        const VvStudy *s = &r->studies[i];
        const VvGci *g = &s->gci;
        bprintf(b, "\nGrid study, %s (%s):\n\n| %s | value |\n|---|---|\n", s->quantity, s->unit,
                s->h_label);
        for (int k = 0; k < s->n; ++k) {
            bprintf(b, "| %.6g | %.10g |\n", s->h[k] * s->h_scale, s->phi[k]);
        }
        num(t1, sizeof t1, g->p);
        num(t2, sizeof t2, g->p_exact);
        num(t3, sizeof t3, g->phi_ext);
        bprintf(b,
                "\nObserved order %s (against the exact value %s; formal %.3g), %s; "
                "extrapolated %s; GCI fine %.3g %%, medium %.3g %%; asymptotic ratio %.3g",
                t1, t2, s->formal_order, convergence_name(g->convergence), t3, g->gci21 * 100.0,
                g->gci32 * 100.0, g->asymptotic);
        if (s->min_order > 0.0) {
            bprintf(b, "; order >= %.3g required (%s): %s", s->min_order, s->order_source,
                    s->pass ? "pass" : "**FAIL**");
        }
        bprintf(b, "\n");
    }
    for (int i = 0; i < r->n_vals; ++i) {
        const VvValidation *v = &r->vals[i];
        bprintf(b,
                "\nValidation comparison (ASME V&V 20), %s: S = %.8g, D = %.8g, E = S - D = "
                "%.4g %s, u_val = %.3g %s (u_num %.3g, u_input %.3g, u_D %.3g; u_num from %s); "
                "|E| %s u_val; U_val = %.3g %s (k = %g); |E| %s U_val\n",
                v->quantity, v->S, v->D, v->E, v->unit, v->u_val, v->unit, v->u_num, v->u_input,
                v->u_D, v->u_num_source, fabs(v->E) <= v->u_val ? "<=" : ">", v->U_val, v->unit,
                v->k, fabs(v->E) <= v->U_val ? "<=" : ">");
    }
}

/* Cases grouped by standard (in the standards table's order). */
static void md_summary(Buf *b, const VvCase *const *cases, const VvResult *res, int n) {
    for (int s = 0; s < vv_standard_count(); ++s) {
        const VvStandard *st = vv_standard_at(s);
        int any = 0;
        for (int i = 0; i < n; ++i) {
            any += strcmp(cases[i]->standard, st->key) == 0;
        }
        if (!any) {
            continue;
        }
        bprintf(b,
                "\n### %s\n\n| case | status | checks passed | FSV GDM (grade/spread) | "
                "observed order | GCI fine |\n|---|---|---|---|---|---|\n",
                st->edition);
        for (int i = 0; i < n; ++i) {
            if (strcmp(cases[i]->standard, st->key) != 0) {
                continue;
            }
            const VvResult *r = &res[i];
            int ok = 0;
            for (int k = 0; k < r->n_checks; ++k) {
                ok += r->checks[k].pass;
            }
            char fsv[96] = "-", ord[64] = "-", gci[64] = "-";
            for (int k = 0; k < r->n_series; ++k) {
                if (r->series[k].fsv && r->series[k].fsv_result.ok) {
                    const VvFsv *f = &r->series[k].fsv_result;
                    snprintf(fsv, sizeof fsv, "%.3f (%d/%d)", f->gdm, f->grade[2], f->spread[2]);
                    break;
                }
            }
            if (r->n_studies) {
                const VvGci *g = &r->studies[0].gci;
                const double p = isfinite(g->p_exact) ? g->p_exact : g->p;
                if (isfinite(p)) {
                    snprintf(ord, sizeof ord, "%.2f", p);
                }
                if (isfinite(g->gci21)) {
                    snprintf(gci, sizeof gci, "%.3g %%", g->gci21 * 100.0);
                }
            }
            bprintf(b, "| `%s` | %s | %d/%d | %s | %s | %s |\n", cases[i]->id,
                    status_name(r->status), ok, r->n_checks, fsv, ord, gci);
        }
    }
}

static void report_counts(const VvResult *res, int n, int counts[4]) {
    counts[0] = counts[1] = counts[2] = counts[3] = 0;
    for (int i = 0; i < n; ++i) {
        counts[res[i].status]++;
    }
}

static const char *k_disclaimer =
    "This report follows the procedures of the standards listed; it is evidence produced by "
    "HEM's own test cases, not a certification. No body certifies simulation software against "
    "these standards. The ctest suite stays the authoritative pass/fail.";

static void md_report(Buf *b, const VvCase *const *cases, const VvResult *res, int n,
                      const VvReportInfo *info) {
    int counts[4];
    report_counts(res, n, counts);
    bprintf(b, "# HEM validation report\n\n");
    bprintf(b, "HEM %s (%s), %s level, %s, %s, %s.\n\n", info->version, info->git_sha, info->level,
            info->device, info->platform, info->date);
    bprintf(b, "%s\n\n", k_disclaimer);
    bprintf(b, "**%d passed, %d failed, %d could not run, %d skipped** (of %d cases).\n", counts[0],
            counts[1], counts[2], counts[3], n);
    bprintf(b, "\n## Summary by standard\n");
    md_summary(b, cases, res, n);
    bprintf(b, "\n## Standards and editions\n\n| standard | edition | why this edition "
               "|\n|---|---|---|\n");
    for (int s = 0; s < vv_standard_count(); ++s) {
        const VvStandard *st = vv_standard_at(s);
        bprintf(b, "| %s | %s | ", st->title, st->edition);
        besc_md(b, st->why);
        bprintf(b, " |\n");
    }
    bprintf(b, "\n## Cases\n");
    for (int i = 0; i < n; ++i) {
        md_case(b, cases[i], &res[i]);
    }
}

/* ------------------------------------------------------------------ HTML */

static const char *k_css =
    ":root{--bg:#fbfbfa;--fg:#1d1f22;--muted:#5d6470;--line:#d9dce1;--card:#ffffff;"
    "--hem:#1f6fd1;--ref:#d2691e;--pass:#1b7f3b;--fail:#b3261e;--adm:#6c8ebf;--fdm:#c58b3a;"
    "--gdm:#4a9a6a}"
    "@media (prefers-color-scheme:dark){:root{--bg:#16181c;--fg:#e6e8eb;--muted:#9aa1ab;"
    "--line:#30343b;--card:#1d2026;--hem:#6aa7ff;--ref:#ff9f5a;--pass:#5ccf82;--fail:#ff7a70;"
    "--adm:#8fb1e6;--fdm:#e3ad5e;--gdm:#78c896}}"
    "body{background:var(--bg);color:var(--fg);font:15px/1.5 system-ui,-apple-system,Segoe UI,"
    "sans-serif;margin:0;padding:24px 16px}main{max-width:1100px;margin:0 auto}"
    "h1{font-size:26px;margin:0 0 4px}h2{margin-top:36px;border-bottom:1px solid var(--line);"
    "padding-bottom:4px}h3{margin:0 0 8px}.muted{color:var(--muted)}"
    "table{border-collapse:collapse;width:100%;margin:8px 0;font-size:13.5px;display:block;"
    "overflow-x:auto}th,td{border:1px solid var(--line);padding:4px 8px;text-align:left;"
    "vertical-align:top}th{background:var(--card)}"
    ".case{background:var(--card);border:1px solid var(--line);border-radius:8px;padding:16px;"
    "margin:16px 0}.PASS,.pass{color:var(--pass);font-weight:600}.FAIL,.fail,.ERROR{color:"
    "var(--fail);font-weight:600}.SKIPPED{color:var(--muted)}"
    ".plots{display:flex;flex-wrap:wrap;gap:12px}.plot{width:100%;max-width:560px;height:auto;"
    "background:var(--card)}.plot .frame{fill:none;stroke:var(--line)}.plot .grid{stroke:"
    "var(--line);stroke-width:.5}.plot text{fill:var(--fg);font-size:11px}.plot .ttl{font-size:"
    "12px;font-weight:600}.plot polyline{fill:none;stroke-width:1.8}.plot polyline.hem{stroke:"
    "var(--hem)}.plot polyline.ref{stroke:var(--ref);stroke-dasharray:5 3}.plot circle.hem{fill:"
    "var(--hem)}.plot .legend line.hem{stroke:var(--hem);stroke-width:2}.plot .legend line.ref{"
    "stroke:var(--ref);stroke-width:2;stroke-dasharray:5 3}.plot rect.adm{fill:var(--adm)}"
    ".plot rect.fdm{fill:var(--fdm)}.plot rect.gdm{fill:var(--gdm)}"
    "dl{display:grid;grid-template-columns:max-content 1fr;gap:2px 12px;margin:8px 0}"
    "dt{color:var(--muted)}dd{margin:0}";

static void html_text(Buf *b, const char *tag, const char *t) {
    bprintf(b, "<%s>", tag);
    besc_html(b, t);
    bprintf(b, "</%s>", tag);
}

static void html_case(Buf *b, const VvCase *c, const VvResult *r) {
    const VvStandard *st = vv_standard_find(c->standard);
    char t1[64], t2[64], t3[64], t4[64];
    bprintf(b, "<section class=\"case\" id=\"%s\"><h3><code>%s</code> ", c->id, c->id);
    besc_html(b, c->title);
    bprintf(b, " <span class=\"%s\">%s</span></h3><dl>", status_name(r->status),
            status_name(r->status));
    bprintf(b, "<dt>Follows the procedure of</dt><dd>");
    besc_html(b, st ? st->edition : c->standard);
    bprintf(b, ", ");
    besc_html(b, c->clause);
    bprintf(b, "</dd><dt>Reference</dt>");
    html_text(b, "dd", c->reference);
    bprintf(b, "<dt>Quantity</dt>");
    html_text(b, "dd", c->quantity);
    bprintf(b, "<dt>Tolerance</dt>");
    html_text(b, "dd", c->tolerance);
    bprintf(b, "<dt>Grids</dt>");
    html_text(b, "dd", c->grids);
    bprintf(b, "<dt>Authoritative ctest</dt><dd><code>");
    besc_html(b, c->ctest);
    bprintf(b, "</code> (device %s, %.2f s)</dd>", r->device, r->elapsed);
    if (r->status == VV_ERROR || r->status == VV_SKIPPED) {
        bprintf(b, "<dt>Message</dt>");
        html_text(b, "dd", r->message);
    }
    if (r->notes[0]) {
        bprintf(b, "<dt>Notes</dt>");
        html_text(b, "dd", r->notes);
    }
    bprintf(b, "</dl>");
    if (r->n_checks) {
        bprintf(b, "<table><tr><th>quantity</th><th>computed</th><th>reference</th><th>error</th>"
                   "<th>tolerance</th><th>tolerance from</th><th>result</th></tr>");
        for (int i = 0; i < r->n_checks; ++i) {
            const VvCheck *k = &r->checks[i];
            num(t1, sizeof t1, k->computed);
            num(t2, sizeof t2, k->reference);
            err_text(k, t3, sizeof t3);
            tol_text(k, t4, sizeof t4);
            bprintf(b, "<tr>");
            html_text(b, "td", k->quantity);
            bprintf(b, "<td>%s ", t1);
            besc_html(b, k->unit);
            bprintf(b, "</td><td>%s</td><td>%s</td><td>", t2, t3);
            besc_html(b, t4);
            bprintf(b, "</td>");
            html_text(b, "td", k->tol_source);
            bprintf(b, "<td class=\"%s\">%s</td></tr>", k->pass ? "pass" : "fail",
                    k->pass ? "pass" : "FAIL");
        }
        bprintf(b, "</table>");
    }
    for (int i = 0; i < r->n_series; ++i) {
        const VvSeries *s = &r->series[i];
        if (s->fsv && s->fsv_result.ok) {
            const VvFsv *f = &s->fsv_result;
            bprintf(b, "<p>FSV, ");
            besc_html(b, s->name);
            bprintf(b, ": GDM %.3f (%s), ADM %.3f, FDM %.3f; GRADE %d (%s), SPREAD %d (%s)</p>",
                    f->gdm, vv_fsv_category_name(vv_fsv_category(f->gdm)), f->adm, f->fdm,
                    f->grade[2], vv_fsv_category_name(f->grade[2] - 1), f->spread[2],
                    vv_fsv_spread_name(f->spread[2]));
        }
    }
    for (int i = 0; i < r->n_studies; ++i) {
        const VvStudy *s = &r->studies[i];
        const VvGci *g = &s->gci;
        bprintf(b, "<p>Grid study, ");
        besc_html(b, s->quantity);
        num(t1, sizeof t1, g->p);
        num(t2, sizeof t2, g->p_exact);
        num(t3, sizeof t3, g->phi_ext);
        bprintf(b,
                ": observed order %s (against the exact value %s; formal %.3g), %s; "
                "extrapolated %s; GCI fine %.3g %%, medium %.3g %%, asymptotic ratio %.3g",
                t1, t2, s->formal_order, convergence_name(g->convergence), t3, g->gci21 * 100.0,
                g->gci32 * 100.0, g->asymptotic);
        if (s->min_order > 0.0) {
            bprintf(b, "; order &ge; %.3g required (", s->min_order);
            besc_html(b, s->order_source);
            bprintf(b, "): <span class=\"%s\">%s</span>", s->pass ? "pass" : "fail",
                    s->pass ? "pass" : "FAIL");
        }
        bprintf(b, "</p><table><tr><th>");
        besc_html(b, s->h_label);
        bprintf(b, "</th>");
        for (int k = 0; k < s->n; ++k) {
            bprintf(b, "<td>%.6g</td>", s->h[k] * s->h_scale);
        }
        bprintf(b, "</tr><tr><th>");
        besc_html(b, s->quantity);
        bprintf(b, "</th>");
        for (int k = 0; k < s->n; ++k) {
            bprintf(b, "<td>%.10g</td>", s->phi[k]);
        }
        bprintf(b, "</tr></table>");
    }
    for (int i = 0; i < r->n_vals; ++i) {
        const VvValidation *v = &r->vals[i];
        bprintf(b, "<p>Validation comparison (ASME V&amp;V 20), ");
        besc_html(b, v->quantity);
        bprintf(b, ": S = %.8g, D = %.8g, <b>E = %.4g ", v->S, v->D, v->E);
        besc_html(b, v->unit);
        bprintf(b,
                "</b>, <b>u<sub>val</sub> = %.3g</b> (u<sub>num</sub> %.3g, u<sub>input</sub> "
                "%.3g, u<sub>D</sub> %.3g; u<sub>num</sub> from ",
                v->u_val, v->u_num, v->u_input, v->u_D);
        besc_html(b, v->u_num_source);
        bprintf(b,
                "); |E| %s u<sub>val</sub>; <b>U<sub>val</sub> = %.3g</b> (k = %g); |E| %s "
                "U<sub>val</sub></p>",
                fabs(v->E) <= v->u_val ? "&le;" : "&gt;", v->U_val, v->k,
                fabs(v->E) <= v->U_val ? "&le;" : "&gt;");
    }
    bprintf(b, "<div class=\"plots\">");
    for (int i = 0; i < r->n_series; ++i) {
        plot_series(b, &r->series[i]);
        if (r->series[i].fsv && r->series[i].fsv_result.ok) {
            plot_fsv(b, &r->series[i]);
        }
    }
    for (int i = 0; i < r->n_studies; ++i) {
        plot_study(b, &r->studies[i]);
    }
    bprintf(b, "</div></section>");
}

static void html_report(Buf *b, const VvCase *const *cases, const VvResult *res, int n,
                        const VvReportInfo *info) {
    int counts[4];
    report_counts(res, n, counts);
    bprintf(b,
            "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\"><meta "
            "name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>HEM "
            "validation report</title><style>%s</style></head><body><main>",
            k_css);
    bprintf(b, "<h1>HEM validation report</h1><p class=\"muted\">HEM ");
    besc_html(b, info->version);
    bprintf(b, " (");
    besc_html(b, info->git_sha);
    bprintf(b, "), %s level, ", info->level);
    besc_html(b, info->device);
    bprintf(b, ", ");
    besc_html(b, info->platform);
    bprintf(b, ", ");
    besc_html(b, info->date);
    bprintf(b, "</p><p>");
    besc_html(b, k_disclaimer);
    bprintf(b,
            "</p><p><b>%d passed, %d failed, %d could not run, %d skipped</b> (of %d cases)."
            "</p>",
            counts[0], counts[1], counts[2], counts[3], n);
    bprintf(b, "<h2>Summary by standard</h2>");
    for (int s = 0; s < vv_standard_count(); ++s) {
        const VvStandard *st = vv_standard_at(s);
        int any = 0;
        for (int i = 0; i < n; ++i) {
            any += strcmp(cases[i]->standard, st->key) == 0;
        }
        if (!any) {
            continue;
        }
        bprintf(b, "<h3>");
        besc_html(b, st->edition);
        bprintf(b, "</h3><table><tr><th>case</th><th>status</th><th>checks passed</th><th>FSV "
                   "GDM (grade/spread)</th><th>observed order</th><th>GCI fine</th></tr>");
        for (int i = 0; i < n; ++i) {
            if (strcmp(cases[i]->standard, st->key) != 0) {
                continue;
            }
            const VvResult *r = &res[i];
            int ok = 0;
            for (int k = 0; k < r->n_checks; ++k) {
                ok += r->checks[k].pass;
            }
            char fsv[96] = "-", ord[64] = "-", gci[64] = "-";
            for (int k = 0; k < r->n_series; ++k) {
                if (r->series[k].fsv && r->series[k].fsv_result.ok) {
                    const VvFsv *f = &r->series[k].fsv_result;
                    snprintf(fsv, sizeof fsv, "%.3f (%d/%d)", f->gdm, f->grade[2], f->spread[2]);
                    break;
                }
            }
            if (r->n_studies) {
                const VvGci *g = &r->studies[0].gci;
                const double p = isfinite(g->p_exact) ? g->p_exact : g->p;
                if (isfinite(p)) {
                    snprintf(ord, sizeof ord, "%.2f", p);
                }
                if (isfinite(g->gci21)) {
                    snprintf(gci, sizeof gci, "%.3g %%", g->gci21 * 100.0);
                }
            }
            bprintf(b,
                    "<tr><td><a href=\"#%s\"><code>%s</code></a></td><td class=\"%s\">%s</td>"
                    "<td>%d/%d</td><td>%s</td><td>%s</td><td>%s</td></tr>",
                    cases[i]->id, cases[i]->id, status_name(r->status), status_name(r->status), ok,
                    r->n_checks, fsv, ord, gci);
        }
        bprintf(b, "</table>");
    }
    bprintf(b, "<h2>Standards and editions</h2><table><tr><th>standard</th><th>edition</th>"
               "<th>why this edition</th></tr>");
    for (int s = 0; s < vv_standard_count(); ++s) {
        const VvStandard *st = vv_standard_at(s);
        bprintf(b, "<tr>");
        html_text(b, "td", st->title);
        html_text(b, "td", st->edition);
        html_text(b, "td", st->why);
        bprintf(b, "</tr>");
    }
    bprintf(b, "</table><h2>Cases</h2>");
    for (int i = 0; i < n; ++i) {
        html_case(b, cases[i], &res[i]);
    }
    bprintf(b, "</main></body></html>\n");
}

/* ------------------------------------------------------------------ the report */

int vv_report_write(const char *dir, const VvCase *const *cases, const VvResult *results, int n,
                    const VvReportInfo *info, char *err, size_t err_size) {
    if (make_dir(dir) != 0) {
        snprintf(err, err_size, "cannot create %s: %s", dir, strerror(errno));
        return -1;
    }
    int rc = 0;
    Buf md = {0}, html = {0}, js = {0};
    md_report(&md, cases, results, n, info);
    html_report(&html, cases, results, n, info);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "version", info->version);
    cJSON_AddStringToObject(root, "git_sha", info->git_sha);
    cJSON_AddStringToObject(root, "level", info->level);
    cJSON_AddStringToObject(root, "device", info->device);
    cJSON_AddStringToObject(root, "platform", info->platform);
    cJSON_AddStringToObject(root, "date", info->date);
    cJSON_AddStringToObject(root, "disclaimer", k_disclaimer);
    int counts[4];
    report_counts(results, n, counts);
    cJSON *sum = cJSON_AddObjectToObject(root, "summary");
    cJSON_AddNumberToObject(sum, "cases", n);
    cJSON_AddNumberToObject(sum, "passed", counts[0]);
    cJSON_AddNumberToObject(sum, "failed", counts[1]);
    cJSON_AddNumberToObject(sum, "errors", counts[2]);
    cJSON_AddNumberToObject(sum, "skipped", counts[3]);
    cJSON *stds = cJSON_AddArrayToObject(root, "standards");
    for (int s = 0; s < vv_standard_count(); ++s) {
        const VvStandard *st = vv_standard_at(s);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "key", st->key);
        cJSON_AddStringToObject(o, "edition", st->edition);
        cJSON_AddStringToObject(o, "title", st->title);
        cJSON_AddStringToObject(o, "publisher", st->body);
        cJSON_AddStringToObject(o, "why", st->why);
        cJSON_AddItemToArray(stds, o);
    }
    cJSON *arr = cJSON_AddArrayToObject(root, "cases");
    for (int i = 0; i < n; ++i) {
        cJSON_AddItemToArray(arr, vv_result_json(cases[i], &results[i], 1));
    }
    char *text = cJSON_Print(root);
    cJSON_Delete(root);
    if (text) {
        bprintf(&js, "%s\n", text);
        cJSON_free(text);
    } else {
        js.failed = 1;
    }
    if (md.failed || html.failed || js.failed) {
        snprintf(err, err_size, "out of memory writing the report");
        rc = -1;
    }
    if (rc == 0) {
        rc = write_file(dir, "report.md", &md, err, err_size);
    }
    if (rc == 0) {
        rc = write_file(dir, "report.html", &html, err, err_size);
    }
    if (rc == 0) {
        rc = write_file(dir, "report.json", &js, err, err_size);
    }
    free(md.s);
    free(html.s);
    free(js.s);
    return rc;
}
