/*
 * Results tools: probe signals and spectra, field slices as pictures and numbers, field values
 * at points, DFT monitors, far field / radar cross-section, S-parameters and file export.
 * Every tool works on a job, also while it runs (the values are those of the latest step).
 */
#include "mcp/internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fdtd/photons.h"
#include "io/image_png.h"
#include "io/slice_image.h"
#include "scene/checks.h"

#define PI 3.14159265358979323846

static const char *const k_axis_names[3] = {"x", "y", "z"};

static McpJob *run_job(McpCall *c, const cJSON *args, McpResult *r) {
    McpJob *job = mcp_job_acquire(c, args, r);
    if (job && !job->sv) {
        const int id = job->id;
        const int sweep = job->kind == MCP_JOB_SPARAMS;
        mcp_job_release(job);
        mcp_fail(r,
                 sweep ? "job %d is an S-parameter sweep: use sparams"
                       : "job %d has no solver yet (queued or failed): see job_status",
                 id);
        return NULL;
    }
    return job;
}

static size_t max_points(const cJSON *args, double def, McpResult *r, int *bad) {
    double v = def;
    *bad = mcp_arg_num(args, "max_points", &v, r) < 0;
    return v <= 0.0 ? 0u : (size_t)(v > 1e9 ? 1e9 : v);
}

/* ------------------------------------------------------------------ probes */

/* Local maxima of a spectrum, strongest first. */
static void spectrum_peaks(cJSON *o, const double *f, const double *m, int n, int want) {
    cJSON *arr = cJSON_AddArrayToObject(o, "peaks_hz");
    int used[16] = {0};
    int nused = 0;
    for (int k = 0; k < want && k < 16; ++k) {
        int best = -1;
        for (int i = 1; i + 1 < n; ++i) {
            if (m[i] < m[i - 1] || m[i] < m[i + 1]) {
                continue;
            }
            int taken = 0;
            for (int u = 0; u < nused; ++u) {
                taken |= used[u] == i;
            }
            if (!taken && (best < 0 || m[i] > m[best])) {
                best = i;
            }
        }
        if (best < 0 || m[best] <= 0.0) {
            break;
        }
        used[nused++] = best;
        cJSON_AddItemToArray(arr, cJSON_CreateNumber(f[best]));
    }
}

static int t_probes(McpCall *c, const cJSON *args, McpResult *r) {
    int bad;
    const size_t maxp = max_points(args, 1000, r, &bad);
    double f_min = 0.0, f_max = 0.0, nspec = 400.0;
    if (bad || mcp_arg_num(args, "f_min", &f_min, r) < 0 ||
        mcp_arg_num(args, "f_max", &f_max, r) < 0 ||
        mcp_arg_num(args, "spectrum_points", &nspec, r) < 0) {
        return -1;
    }
    if (nspec > 1e6) {
        return mcp_fail(r, "spectrum_points: at most 1000000");
    }
    McpJob *job = run_job(c, args, r);
    if (!job) {
        return -1;
    }
    const int np = job->info.n_probes;
    const long steps = hem_solver_steps_done(job->sv);
    const double dt = job->info.dt;
    cJSON_AddNumberToObject(r->data, "job", job->id);
    cJSON_AddNumberToObject(r->data, "steps", (double)steps);
    cJSON_AddNumberToObject(r->data, "dt_s", dt);
    if (np == 0 || steps == 0) {
        mcp_job_release(job);
        cJSON_AddArrayToObject(r->data, "probes");
        cJSON_AddStringToObject(r->data, "note",
                                np ? "no steps run yet" : "the scene has no probes");
        return 0;
    }
    float *v = (float *)malloc((size_t)steps * (size_t)np * sizeof(float));
    if (!v || hem_solver_read_probes(job->sv, v, (size_t)steps * (size_t)np) != 0) {
        free(v);
        const int rc = mcp_fail(r, "probe read failed: %s", hem_solver_error(job->sv));
        mcp_job_release(job);
        return rc;
    }
    /* copy what is needed so the job can run on while the spectra are computed */
    char(*names)[HEM_NAME_MAX] = (char(*)[HEM_NAME_MAX])calloc((size_t)np, HEM_NAME_MAX);
    int *comps = (int *)calloc((size_t)np, sizeof(int));
    if (!names || !comps) {
        free(names);
        free(comps);
        free(v);
        mcp_job_release(job);
        return mcp_fail(r, "out of memory");
    }
    for (int p = 0; p < np; ++p) {
        snprintf(names[p], HEM_NAME_MAX, "%s", hem_solver_probe_name(job->sv, p));
        comps[p] = p < job->scene.n_probes ? (int)job->scene.probes[p].component : -1;
    }
    if (f_max <= 0.0) {
        HemCheckReport rep;
        hem_checks_run(&job->scene, &rep);
        f_max = rep.f_hi > 0.0 ? 1.5 * rep.f_hi : 0.05 / dt;
    }
    const char *file = mcp_arg_str(args, "file");
    if (file) {
        char abs[MCP_PATH_MAX];
        if (mcp_out_path(c->srv, file, NULL, abs, sizeof abs, r) != 0 ||
            hem_solver_write_probes_csv(job->sv, abs) != 0) {
            free(v);
            free(names);
            free(comps);
            const int rc = r->is_error ? -1 : mcp_fail(r, "%s", hem_solver_error(job->sv));
            mcp_job_release(job);
            return rc;
        }
        mcp_add_file_link(r, abs, "text/csv", "probe signals, one row per step");
        cJSON_AddStringToObject(r->data, "file", abs);
    }
    mcp_job_release(job);

    const cJSON *want = cJSON_GetObjectItemCaseSensitive(args, "probes");
    const int spectrum = mcp_arg_bool(args, "spectrum", 1);
    const int ns = nspec < 2.0 ? 2 : (int)nspec;
    double *fr = (double *)malloc((size_t)ns * sizeof(double));
    double *mag = (double *)malloc((size_t)ns * sizeof(double));
    cJSON *arr = cJSON_AddArrayToObject(r->data, "probes");
    for (int p = 0; p < np && fr && mag; ++p) {
        int keep = !cJSON_IsArray(want);
        for (const cJSON *w = want && cJSON_IsArray(want) ? want->child : NULL; w; w = w->next) {
            keep |= cJSON_IsString(w) && strcmp(w->valuestring, names[p]) == 0;
        }
        if (!keep) {
            continue;
        }
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", names[p]);
        cJSON_AddStringToObject(o, "component",
                                comps[p] >= 0 ? hem_component_name((HemComponent)comps[p]) : "?");
        double peak = 0.0, rms = 0.0;
        long at = 0;
        for (long s = 0; s < steps; ++s) {
            const double x = (double)v[(size_t)s * np + p];
            if (fabs(x) > peak) {
                peak = fabs(x);
                at = s;
            }
            rms += x * x;
        }
        cJSON_AddNumberToObject(o, "peak", peak);
        cJSON_AddNumberToObject(o, "peak_time_s", (double)(at + 1) * dt);
        cJSON_AddNumberToObject(o, "rms", sqrt(rms / (double)steps));
        cJSON_AddNumberToObject(o, "final", (double)v[(size_t)(steps - 1) * np + p]);
        const size_t stride = mcp_add_series(o, "samples", v + p, (size_t)steps, (size_t)np, maxp);
        cJSON_AddNumberToObject(o, "sample_dt_s", dt * (double)stride);
        cJSON_AddNumberToObject(o, "first_sample_time_s", dt);
        if (spectrum) {
            /* |sum x(t) exp(-j 2 pi f t) dt| on a linear frequency grid */
            for (int k = 0; k < ns; ++k) {
                fr[k] = f_min + (f_max - f_min) * (double)k / (double)(ns - 1);
                const double w = 2.0 * PI * fr[k] * dt;
                double re = 0.0, im = 0.0;
                for (long s = 0; s < steps; ++s) {
                    const double x = (double)v[(size_t)s * np + p];
                    re += x * cos(w * (double)(s + 1));
                    im -= x * sin(w * (double)(s + 1));
                }
                mag[k] = sqrt(re * re + im * im) * dt;
            }
            cJSON *sp = cJSON_AddObjectToObject(o, "spectrum");
            cJSON_AddNumberToObject(sp, "f_min_hz", f_min);
            cJSON_AddNumberToObject(sp, "f_max_hz", f_max);
            spectrum_peaks(sp, fr, mag, ns, 6);
            float *mf = (float *)malloc((size_t)ns * sizeof(float));
            for (int k = 0; mf && k < ns; ++k) {
                mf[k] = (float)mag[k];
            }
            if (mf) {
                const size_t st = mcp_add_series(sp, "magnitude", mf, (size_t)ns, 1, maxp);
                cJSON_AddNumberToObject(sp, "df_hz",
                                        (f_max - f_min) / (double)(ns - 1) * (double)st);
                free(mf);
            }
        }
        cJSON_AddItemToArray(arr, o);
    }
    free(fr);
    free(mag);
    free(v);
    free(names);
    free(comps);
    return 0;
}

/* ------------------------------------------------------------------ field slices */

/* comp 0..5, 6 = |E|, 7 = |H|; -1 if unknown. */
static int quantity(const char *name) {
    if (!name || strcmp(name, "E") == 0 || strcmp(name, "|E|") == 0) {
        return 6;
    }
    if (strcmp(name, "H") == 0 || strcmp(name, "|H|") == 0) {
        return 7;
    }
    return hem_component_from_name(name);
}

static int axis_arg(const cJSON *args, int def, McpResult *r) {
    const char *a = mcp_arg_str(args, "axis");
    if (!a) {
        return def;
    }
    for (int i = 0; i < 3; ++i) {
        if (strcmp(a, k_axis_names[i]) == 0) {
            return i;
        }
    }
    return mcp_fail(r, "axis must be x, y or z");
}

static int style_arg(const cJSON *args, int is_signed, size_t w, size_t h, HemSliceStyle *st,
                     McpResult *r) {
    memset(st, 0, sizeof *st);
    st->is_signed = is_signed;
    const char *cm = mcp_arg_str(args, "colormap");
    const int cmap = cm ? hem_image_cmap_from_name(cm) : 0;
    if (cmap < 0) {
        return mcp_fail(r, "colormap must be auto, night, diverging, viridis or cividis");
    }
    st->cmap = (HemImageCmap)cmap;
    double range = 0.0, log_db = 0.0, scale = 0.0;
    if (mcp_arg_num(args, "range", &range, r) < 0 || mcp_arg_num(args, "log_db", &log_db, r) < 0 ||
        mcp_arg_num(args, "scale", &scale, r) < 0) {
        return -1;
    }
    st->range = (float)range;
    st->log_db = (float)log_db;
    if (scale < 1.0) {
        /* about 512 pixels on the long side */
        const size_t m = w > h ? w : h;
        scale = m >= 512 ? 1.0 : floor(512.0 / (double)m);
    }
    st->scale = (int)scale;
    return 0;
}

/* Statistics, image and numbers of a w x h plane. */
static int emit_plane(McpCall *c, const cJSON *args, McpResult *r, const float *val, size_t w,
                      size_t h, int is_signed, const double origin_uv[2], const double cell_uv[2],
                      const char *default_png) {
    double mn = INFINITY, mx = -INFINITY, amax = 0.0, sum = 0.0;
    size_t at = 0, nan = 0;
    for (size_t i = 0; i < w * h; ++i) {
        const double x = (double)val[i];
        if (!isfinite(x)) {
            ++nan;
            continue;
        }
        mn = fmin(mn, x);
        mx = fmax(mx, x);
        sum += fabs(x);
        if (fabs(x) > amax) {
            amax = fabs(x);
            at = i;
        }
    }
    cJSON *st = cJSON_AddObjectToObject(r->data, "stats");
    cJSON_AddNumberToObject(st, "min", isfinite(mn) ? mn : 0.0);
    cJSON_AddNumberToObject(st, "max", isfinite(mx) ? mx : 0.0);
    cJSON_AddNumberToObject(st, "max_abs", amax);
    cJSON_AddNumberToObject(st, "mean_abs", w * h > nan ? sum / (double)(w * h - nan) : 0.0);
    const double pu = origin_uv[0] + cell_uv[0] * (double)(at % w);
    const double pv = origin_uv[1] + cell_uv[1] * (double)(at / w);
    const double puv[2] = {pu, pv};
    cJSON_AddItemToObject(st, "max_abs_at_uv_m", cJSON_CreateDoubleArray(puv, 2));
    if (nan) {
        cJSON_AddNumberToObject(st, "non_finite", (double)nan);
        cJSON_AddStringToObject(st, "warning",
                                "the run diverged (non-finite values): lower courant or check "
                                "materials");
    }
    cJSON *g = cJSON_AddObjectToObject(r->data, "plane");
    cJSON_AddNumberToObject(g, "width", (double)w);
    cJSON_AddNumberToObject(g, "height", (double)h);
    cJSON_AddItemToObject(g, "origin_uv_m", cJSON_CreateDoubleArray(origin_uv, 2));
    cJSON_AddItemToObject(g, "cell_uv_m", cJSON_CreateDoubleArray(cell_uv, 2));

    if (mcp_arg_bool(args, "values", 0)) {
        int bad;
        const size_t maxp = max_points(args, 4096, r, &bad);
        if (bad) {
            return -1;
        }
        size_t step = 1;
        while (maxp && (w / step) * (h / step) > maxp) {
            ++step;
        }
        cJSON *rows = cJSON_AddArrayToObject(g, "values");
        for (size_t v = 0; v < h; v += step) {
            cJSON *row = cJSON_CreateArray();
            for (size_t u = 0; u < w; u += step) {
                const double x = (double)val[u + w * v];
                cJSON_AddItemToArray(row, isfinite(x) ? cJSON_CreateNumber(x) : cJSON_CreateNull());
            }
            cJSON_AddItemToArray(rows, row);
        }
        cJSON_AddNumberToObject(g, "values_stride", (double)step);
    }

    const int want_image = mcp_arg_bool(args, "image", 1);
    const char *file = mcp_arg_str(args, "file");
    if (want_image || file) {
        HemSliceStyle sty;
        if (style_arg(args, is_signed, w, h, &sty, r) != 0) {
            return -1;
        }
        uint8_t *rgba = NULL;
        const float range = hem_slice_to_rgba(val, (int)w, (int)h, &sty, &rgba);
        if (range < 0.0f) {
            return mcp_fail(r, "image too large (lower scale)");
        }
        const uint32_t W = (uint32_t)w * (uint32_t)sty.scale, H = (uint32_t)h * (uint32_t)sty.scale;
        cJSON *im = cJSON_AddObjectToObject(r->data, "image");
        cJSON_AddNumberToObject(im, "full_scale", range);
        cJSON_AddNumberToObject(im, "pixels_per_node", sty.scale);
        cJSON_AddStringToObject(im, "orientation", "u to the right, v up");
        if (file) {
            char abs[MCP_PATH_MAX];
            if (mcp_out_path(c->srv, file, default_png, abs, sizeof abs, r) != 0) {
                free(rgba);
                return -1;
            }
            if (hem_write_png_rgba8(abs, W, H, rgba, W * 4u) != 0) {
                free(rgba);
                return mcp_fail(r, "cannot write %s", abs);
            }
            cJSON_AddStringToObject(im, "file", abs);
            mcp_add_file_link(r, abs, "image/png", "field picture");
        }
        if (want_image) {
            size_t size = 0;
            uint8_t *png = hem_encode_png_rgba8(W, H, rgba, W * 4u, &size);
            if (png) {
                mcp_add_png(r, png, size);
                free(png);
            }
        }
        free(rgba);
    }
    return 0;
}

static int t_field_slice(McpCall *c, const cJSON *args, McpResult *r) {
    const int q = quantity(mcp_arg_str(args, "component"));
    if (q < 0) {
        return mcp_fail(r, "component must be Ex, Ey, Ez, Hx, Hy, Hz, E or H");
    }
    const int axis = axis_arg(args, 2, r);
    double pos = 0.0, idx = -1.0;
    int has_pos = 0, has_idx = 0;
    if (axis < 0 || (has_pos = mcp_arg_num(args, "position", &pos, r)) < 0 ||
        (has_idx = mcp_arg_num(args, "index", &idx, r)) < 0) {
        return -1;
    }
    McpJob *job = run_job(c, args, r);
    if (!job) {
        return -1;
    }
    const HemSolverInfo *in = &job->info;
    int index;
    if (has_idx) {
        index = (int)idx;
    } else if (has_pos) {
        index = (int)lround((pos - in->origin[axis]) / in->cell[axis]);
    } else {
        /* the middle of the domain */
        const double mid = 0.5 * (job->scene.domain_min[axis] + job->scene.domain_max[axis]);
        index = (int)lround((mid - in->origin[axis]) / in->cell[axis]);
    }
    if (index < 0 || index >= in->nodes[axis]) {
        const int n = in->nodes[axis];
        mcp_job_release(job);
        return mcp_fail(r, "the plane is outside the grid (index %d of 0..%d)", index, n - 1);
    }
    const int ua = axis == 0 ? 1 : 0, va = axis == 2 ? 1 : 2;
    const size_t w = (size_t)in->nodes[ua], h = (size_t)in->nodes[va];
    float *val = (float *)malloc(w * h * sizeof(float) * (q >= 6 ? 2u : 1u));
    int rc = val ? 0 : -1;
    if (q < 6) {
        rc = val ? hem_solver_read_slice(job->sv, (HemComponent)q, axis, index, val, w * h) : -1;
    } else {
        float *tmp = val ? val + w * h : NULL;
        for (size_t i = 0; val && i < w * h; ++i) {
            val[i] = 0.0f;
        }
        for (int k = 0; rc == 0 && k < 3; ++k) {
            rc = hem_solver_read_slice(job->sv, (HemComponent)((q - 6) * 3 + k), axis, index, tmp,
                                       w * h);
            for (size_t i = 0; rc == 0 && i < w * h; ++i) {
                val[i] += tmp[i] * tmp[i];
            }
        }
        for (size_t i = 0; rc == 0 && i < w * h; ++i) {
            val[i] = sqrtf(val[i]);
        }
    }
    if (rc != 0) {
        free(val);
        rc = mcp_fail(r, "field read failed: %s", hem_solver_error(job->sv));
        mcp_job_release(job);
        return rc;
    }
    const long step = hem_solver_steps_done(job->sv);
    const double plane_pos = in->origin[axis] + in->cell[axis] * (double)index;
    const double origin_uv[2] = {in->origin[ua], in->origin[va]};
    const double cell_uv[2] = {in->cell[ua], in->cell[va]};
    cJSON_AddNumberToObject(r->data, "job", job->id);
    cJSON_AddNumberToObject(r->data, "step", (double)step);
    cJSON_AddNumberToObject(r->data, "time_s", (double)step * in->dt);
    mcp_job_release(job);

    static const char *const qn[8] = {"Ex", "Ey", "Ez", "Hx", "Hy", "Hz", "|E|", "|H|"};
    cJSON_AddStringToObject(r->data, "component", qn[q]);
    cJSON_AddStringToObject(r->data, "unit", q < 3 || q == 6 ? "V/m" : "A/m");
    cJSON_AddStringToObject(r->data, "axis", k_axis_names[axis]);
    cJSON_AddNumberToObject(r->data, "index", index);
    cJSON_AddNumberToObject(r->data, "position_m", plane_pos);
    cJSON_AddStringToObject(r->data, "u_axis", k_axis_names[ua]);
    cJSON_AddStringToObject(r->data, "v_axis", k_axis_names[va]);
    cJSON_AddStringToObject(r->data, "note",
                            "the plane covers the whole grid including the absorbing layers "
                            "around the domain");
    char png[64];
    snprintf(png, sizeof png, "slice_%s_%s%d.png", q < 6 ? qn[q] : (q == 6 ? "E" : "H"),
             k_axis_names[axis], index);
    rc = emit_plane(c, args, r, val, w, h, q < 6, origin_uv, cell_uv, png);
    free(val);
    return rc;
}

static int t_field_at(McpCall *c, const cJSON *args, McpResult *r) {
    const cJSON *pts = cJSON_GetObjectItemCaseSensitive(args, "points");
    if (!cJSON_IsArray(pts) || cJSON_GetArraySize(pts) == 0) {
        return mcp_fail(r, "points must be a list of [x, y, z]");
    }
    McpJob *job = run_job(c, args, r);
    if (!job) {
        return -1;
    }
    const HemSolverInfo *in = &job->info;
    const size_t plane = (size_t)in->nodes[0] * (size_t)in->nodes[1];
    float *buf = (float *)malloc(plane * sizeof(float));
    int cached_comp = -1, cached_k = -1, rc = buf ? 0 : -1;
    cJSON *arr = cJSON_AddArrayToObject(r->data, "values");
    for (const cJSON *p = pts->child; p && rc == 0; p = p->next) {
        double xyz[3];
        if (!cJSON_IsArray(p) || cJSON_GetArraySize(p) != 3) {
            rc = mcp_fail(r, "each point must be [x, y, z]");
            break;
        }
        for (int a = 0; a < 3; ++a) {
            xyz[a] = cJSON_GetArrayItem(p, a)->valuedouble;
        }
        cJSON *o = cJSON_CreateObject();
        cJSON_AddItemToObject(o, "point", cJSON_CreateDoubleArray(xyz, 3));
        double e2 = 0.0, h2 = 0.0;
        for (int comp = 0; comp < 6 && rc == 0; ++comp) {
            /* nearest node of this component (staggered by half a cell) */
            int ijk[3];
            double node[3];
            hem_solver_node_position(job->sv, (HemComponent)comp, 0, 0, 0, node);
            int inside = 1;
            for (int a = 0; a < 3; ++a) {
                ijk[a] = (int)lround((xyz[a] - node[a]) / in->cell[a]);
                inside &= ijk[a] >= 0 && ijk[a] < in->nodes[a];
            }
            if (!inside) {
                cJSON_AddNullToObject(o, hem_component_name((HemComponent)comp));
                continue;
            }
            if (comp != cached_comp || ijk[2] != cached_k) {
                rc = hem_solver_read_slice(job->sv, (HemComponent)comp, 2, ijk[2], buf, plane);
                cached_comp = comp;
                cached_k = ijk[2];
            }
            const double v = (double)buf[(size_t)ijk[0] + (size_t)in->nodes[0] * ijk[1]];
            cJSON_AddNumberToObject(o, hem_component_name((HemComponent)comp), v);
            if (comp < 3) {
                e2 += v * v;
            } else {
                h2 += v * v;
            }
        }
        cJSON_AddNumberToObject(o, "|E|", sqrt(e2));
        cJSON_AddNumberToObject(o, "|H|", sqrt(h2));
        cJSON_AddItemToArray(arr, o);
    }
    if (rc != 0 && !r->is_error) {
        mcp_fail(r, "field read failed: %s", hem_solver_error(job->sv));
    }
    const long step = hem_solver_steps_done(job->sv);
    cJSON_AddNumberToObject(r->data, "step", (double)step);
    cJSON_AddNumberToObject(r->data, "time_s", (double)step * in->dt);
    cJSON_AddStringToObject(r->data, "note", "values at the nearest Yee node of each component");
    mcp_job_release(job);
    free(buf);
    return rc == 0 ? 0 : -1;
}

/* ------------------------------------------------------------------ monitors */

static int find_monitor(McpJob *job, const cJSON *args, McpResult *r) {
    const char *name = mcp_arg_str(args, "monitor");
    for (int i = 0; i < job->info.n_monitors; ++i) {
        HemMonitorInfo mi;
        if (hem_solver_monitor_info(job->sv, i, &mi) == 0 &&
            (!name || strcmp(mi.name, name) == 0)) {
            return i;
        }
    }
    if (job->info.n_monitors == 0) {
        return mcp_fail(r, "the scene has no DFT monitors (add one with item_add list monitors)");
    }
    return mcp_fail(r, "no monitor named '%s'", name ? name : "");
}

static int t_monitor(McpCall *c, const cJSON *args, McpResult *r) {
    double freq = 0.0, fi = -1.0;
    int has_f = 0, has_i = 0;
    if ((has_f = mcp_arg_num(args, "frequency", &freq, r)) < 0 ||
        (has_i = mcp_arg_num(args, "freq_index", &fi, r)) < 0) {
        return -1;
    }
    const char *comp = mcp_arg_str(args, "component");
    int ci = 3; /* |E| */
    if (comp && strcmp(comp, "E") != 0 && strcmp(comp, "|E|") != 0) {
        ci = hem_component_from_name(comp);
        if (ci < 0 || ci > 2) {
            return mcp_fail(r, "component must be Ex, Ey, Ez or E");
        }
    }
    const char *part = mcp_arg_str(args, "part");
    int pi = 0; /* 0 magnitude, 1 real, 2 imaginary, 3 phase (deg) */
    if (part) {
        static const char *const parts[4] = {"magnitude", "real", "imag", "phase"};
        pi = -1;
        for (int i = 0; i < 4; ++i) {
            if (strcmp(part, parts[i]) == 0) {
                pi = i;
            }
        }
        if (pi < 0 || (pi > 0 && ci == 3)) {
            return mcp_fail(r, "part must be magnitude, real, imag or phase (phase and parts "
                               "need a single component)");
        }
    }
    McpJob *job = run_job(c, args, r);
    if (!job) {
        return -1;
    }
    const int m = find_monitor(job, args, r);
    HemMonitorInfo mi;
    if (m < 0 || hem_solver_monitor_info(job->sv, m, &mi) != 0) {
        mcp_job_release(job);
        return -1;
    }
    int f = 0;
    if (has_i) {
        f = (int)(fi < -1.0 ? -1.0 : (fi > 1e6 ? 1e6 : fi));
    } else if (has_f) {
        for (int i = 1; i < mi.nfreq; ++i) {
            if (fabs(mi.freq[i] - freq) < fabs(mi.freq[f] - freq)) {
                f = i;
            }
        }
    }
    if (f < 0 || f >= mi.nfreq) {
        mcp_job_release(job);
        return mcp_fail(r, "freq_index must be 0..%d", mi.nfreq - 1);
    }
    const size_t w = (size_t)mi.width, h = (size_t)mi.height, n = w * h;
    float *raw = (float *)malloc(6u * n * sizeof(float));
    float *val = (float *)malloc(n * sizeof(float));
    if (!raw || !val || hem_solver_read_monitor(job->sv, m, f, raw, 6u * n) != 0) {
        free(raw);
        free(val);
        const int rc = mcp_fail(r, "monitor read failed: %s", hem_solver_error(job->sv));
        mcp_job_release(job);
        return rc;
    }
    const long step = hem_solver_steps_done(job->sv);
    const int job_id = job->id;
    const HemSolverInfo info = job->info;
    mcp_job_release(job);
    for (size_t i = 0; i < n; ++i) {
        if (ci == 3) {
            double s = 0.0;
            for (int k = 0; k < 3; ++k) {
                const double re = raw[(size_t)(k * 2) * n + i],
                             im = raw[(size_t)(k * 2 + 1) * n + i];
                s += re * re + im * im;
            }
            val[i] = (float)sqrt(s);
        } else {
            const double re = raw[(size_t)(ci * 2) * n + i], im = raw[(size_t)(ci * 2 + 1) * n + i];
            val[i] = (float)(pi == 0   ? sqrt(re * re + im * im)
                             : pi == 1 ? re
                             : pi == 2 ? im
                                       : atan2(im, re) * 180.0 / PI);
        }
    }
    free(raw);
    const int ua = mi.axis == 0 ? 1 : 0, va = mi.axis == 2 ? 1 : 2;
    const double origin_uv[2] = {mi.origin[ua], mi.origin[va]};
    const double cell_uv[2] = {info.cell[ua], info.cell[va]};
    cJSON_AddNumberToObject(r->data, "job", job_id);
    cJSON_AddStringToObject(r->data, "monitor", mi.name);
    cJSON_AddNumberToObject(r->data, "frequency_hz", mi.freq[f]);
    cJSON_AddNumberToObject(r->data, "freq_index", f);
    cJSON *fl = cJSON_AddArrayToObject(r->data, "frequencies_hz");
    for (int i = 0; i < mi.nfreq; ++i) {
        cJSON_AddItemToArray(fl, cJSON_CreateNumber(mi.freq[i]));
    }
    cJSON_AddStringToObject(r->data, "normal", k_axis_names[mi.axis]);
    cJSON_AddNumberToObject(r->data, "position_m", mi.position);
    cJSON_AddStringToObject(r->data, "u_axis", k_axis_names[ua]);
    cJSON_AddStringToObject(r->data, "v_axis", k_axis_names[va]);
    cJSON_AddNumberToObject(r->data, "steps_accumulated", (double)step);
    cJSON_AddStringToObject(r->data, "quantity",
                            ci == 3 ? "|E| (complex amplitude, V/m*s)"
                                    : (pi == 3 ? "phase, degrees" : "V/m*s"));
    char png[96];
    snprintf(png, sizeof png, "monitor_%s_%d.png", mi.name, f);
    const int rc = emit_plane(c, args, r, val, w, h, ci != 3 && (pi == 1 || pi == 2 || pi == 3),
                              origin_uv, cell_uv, png);
    free(val);
    return rc;
}

/* ------------------------------------------------------------------ photon detectors */

static int t_photons(McpCall *c, const cJSON *args, McpResult *r) {
    double n_arg = 0.0, seed_arg = -1.0, bins_d = 50.0, max_hits_d = 1000.0;
    int has_n = 0, has_seed = 0;
    if ((has_n = mcp_arg_num(args, "photons", &n_arg, r)) < 0 ||
        (has_seed = mcp_arg_num(args, "seed", &seed_arg, r)) < 0 ||
        mcp_arg_num(args, "bins", &bins_d, r) < 0 ||
        mcp_arg_num(args, "max_hits", &max_hits_d, r) < 0) {
        return -1;
    }
    if (has_n && !(n_arg >= 1.0 && n_arg <= HEM_MAX_PHOTONS)) {
        return mcp_fail(r, "photons must be 1 to %d", HEM_MAX_PHOTONS);
    }
    if (has_seed && !(seed_arg >= 0.0 && seed_arg <= 4294967295.0)) {
        return mcp_fail(r, "seed must be 0 to 4294967295");
    }
    const int bins = (int)(bins_d < 2.0 ? 2.0 : (bins_d > 1000.0 ? 1000.0 : bins_d));
    McpJob *job = run_job(c, args, r);
    if (!job) {
        return -1;
    }
    const char *name = mcp_arg_str(args, "detector");
    int d = -1;
    HemDetectorInfo di;
    memset(&di, 0, sizeof di);
    for (int i = 0; i < job->info.n_detectors && d < 0; ++i) {
        if (hem_solver_detector_info(job->sv, i, &di) == 0 &&
            (!name || strcmp(di.name, name) == 0)) {
            d = i;
        }
    }
    if (d < 0) {
        const int none = job->info.n_detectors == 0;
        mcp_job_release(job);
        return none ? mcp_fail(r, "the scene has no photon detector (item_add list monitors with "
                                  "type photon_detector)")
                    : mcp_fail(r, "no photon detector named '%s'", name ? name : "");
    }
    const long n = has_n ? (long)n_arg : di.photons;
    const unsigned int seed = has_seed ? (unsigned int)seed_arg : di.seed;
    const size_t w = (size_t)di.width, h = (size_t)di.height;
    double *flux = (double *)malloc(w * h * sizeof(double));
    double *hits = (double *)malloc((2 * (size_t)n + 2) * sizeof(double)); /* n may be 0 */
    int rc = 0;
    if (!flux || !hits) {
        rc = mcp_fail(r, "out of memory");
    } else if (hem_solver_read_detector_flux(job->sv, d, flux, w * h) != 0 ||
               hem_solver_detector_hits(job->sv, d, n, seed, hits, 2 * (size_t)n) != 0) {
        rc = mcp_fail(r, "%s", hem_solver_error(job->sv));
    }
    const long step = hem_solver_steps_done(job->sv);
    const int job_id = job->id;
    mcp_job_release(job);
    if (rc != 0) {
        free(flux);
        free(hits);
        return -1;
    }
    const int ua = di.axis == 0 ? 1 : 0, va = di.axis == 2 ? 1 : 2;
    const double photon_j = HEM_PLANCK * di.frequency;
    cJSON_AddNumberToObject(r->data, "job", job_id);
    cJSON_AddStringToObject(r->data, "detector", di.name);
    cJSON_AddNumberToObject(r->data, "frequency_hz", di.frequency);
    cJSON_AddStringToObject(r->data, "normal", k_axis_names[di.axis]);
    cJSON_AddNumberToObject(r->data, "position_m", di.position);
    cJSON_AddStringToObject(r->data, "u_axis", k_axis_names[ua]);
    cJSON_AddStringToObject(r->data, "v_axis", k_axis_names[va]);
    const double org[2] = {di.origin[ua], di.origin[va]};
    const double size[2] = {di.cell[0] * (double)w, di.cell[1] * (double)h};
    cJSON_AddItemToObject(r->data, "origin_uv_m", cJSON_CreateDoubleArray(org, 2));
    cJSON_AddItemToObject(r->data, "size_uv_m", cJSON_CreateDoubleArray(size, 2));
    cJSON_AddNumberToObject(r->data, "steps_accumulated", (double)step);
    cJSON_AddNumberToObject(r->data, "energy_per_hz_j", di.energy_per_hz);
    cJSON_AddNumberToObject(r->data, "photon_energy_j", photon_j);
    cJSON_AddNumberToObject(r->data, "photons_per_hz", di.photons_per_hz);
    cJSON_AddNumberToObject(r->data, "photons", (double)n);
    cJSON_AddNumberToObject(r->data, "seed", (double)seed);
    cJSON_AddStringToObject(r->data, "model",
                            "semi-classical: each photon lands with probability proportional to "
                            "the energy flux |Re(E x H*) . n| of the simulated wave at this "
                            "frequency; quantum states of light are not modelled");

    /* hits in cell units for the histogram and the picture */
    double *hc = (double *)malloc((2 * (size_t)n + 2) * sizeof(double));
    double *count = (double *)malloc((size_t)bins * sizeof(double));
    double *expect = (double *)malloc((size_t)bins * sizeof(double));
    if (!hc || !count || !expect) {
        free(hc);
        free(count);
        free(expect);
        free(flux);
        free(hits);
        return mcp_fail(r, "out of memory");
    }
    for (long k = 0; k < n; ++k) {
        hc[2 * k] = (hits[2 * k] - org[0]) / di.cell[0];
        hc[2 * k + 1] = (hits[2 * k + 1] - org[1]) / di.cell[1];
    }
    hem_photon_histogram(hc, n, (int)w, bins, count);
    hem_photon_expected(flux, (int)w, (int)h, bins, n, expect);
    double chi2 = 0.0;
    int dof = -1;
    cJSON *hist = cJSON_AddObjectToObject(r->data, "histogram");
    cJSON_AddStringToObject(hist, "axis", k_axis_names[ua]);
    cJSON *centres = cJSON_AddArrayToObject(hist, "centres_m");
    cJSON *counts = cJSON_AddArrayToObject(hist, "counts");
    cJSON *expected = cJSON_AddArrayToObject(hist, "expected");
    for (int b = 0; b < bins; ++b) {
        cJSON_AddItemToArray(centres, cJSON_CreateNumber(org[0] + size[0] * (b + 0.5) / bins));
        cJSON_AddItemToArray(counts, cJSON_CreateNumber(count[b]));
        cJSON_AddItemToArray(expected, cJSON_CreateNumber(expect[b]));
        if (expect[b] >= 5.0) {
            chi2 += (count[b] - expect[b]) * (count[b] - expect[b]) / expect[b];
            ++dof;
        }
    }
    cJSON_AddNumberToObject(hist, "chi_square", chi2);
    cJSON_AddNumberToObject(hist, "degrees_of_freedom", dof > 0 ? dof : 0);
    cJSON_AddStringToObject(hist, "note",
                            "counts of the sampled photons along u against the counts the flux "
                            "predicts; chi_square near degrees_of_freedom means they agree");
    free(count);
    free(expect);

    /* hits a page at a time (max_hits per page, at most page_size; follow hits_next_cursor
     * with the same seed): nothing is left out; the file option writes all of them at once */
    long long from = 0;
    if (mcp_cursor(args, "hits_cursor", &from, r) != 0) {
        free(hits);
        free(flux);
        return -1;
    }
    const double page = (double)c->srv->limits.page_size;
    const double per = max_hits_d >= 1.0 ? (max_hits_d < page ? max_hits_d : page) : 1000.0;
    from = from < (long long)n ? from : (long long)n;
    long long to = from + (long long)per;
    to = to < (long long)n ? to : (long long)n;
    cJSON *arr = cJSON_AddArrayToObject(r->data, "hits_uv_m");
    for (long long k = from; k < to; ++k) {
        cJSON_AddItemToArray(arr, cJSON_CreateDoubleArray(&hits[2 * k], 2));
    }
    cJSON_AddNumberToObject(r->data, "hits_offset", (double)from);
    cJSON_AddNumberToObject(r->data, "hits_total", (double)n);
    mcp_next_cursor(r->data, "hits_next_cursor", to, (long long)n);

    const char *file = mcp_arg_str(args, "file");
    if (file) {
        char abs[MCP_PATH_MAX];
        if (mcp_out_path(c->srv, file, "photons.csv", abs, sizeof abs, r) != 0) {
            rc = -1;
        } else if (hem_photon_write_csv(abs, di.name, di.axis, di.frequency, di.energy_per_hz, hits,
                                        n) != 0) {
            rc = mcp_fail(r, "cannot write %s", abs);
        } else {
            cJSON_AddStringToObject(r->data, "file", abs);
            mcp_add_file_link(r, abs, "text/csv", "photon detection events");
        }
    }
    free(hits);
    free(flux);

    if (rc == 0 && mcp_arg_bool(args, "image", 1)) {
        /* where the photons landed: counts on a grid of `bins` columns, same aspect as the
         * detector, colour-mapped */
        const double aspect = size[1] / size[0];
        const int bv = mcp_clamp_int(floor((double)bins * aspect + 0.5), 1, 512);
        float *grid = (float *)calloc((size_t)bins * (size_t)bv, sizeof(float));
        if (grid) {
            for (long k = 0; k < n; ++k) {
                const int iu = mcp_clamp_int(floor(hc[2 * k] / (double)w * bins), 0, bins - 1);
                const int iv = mcp_clamp_int(floor(hc[2 * k + 1] / (double)h * bv), 0, bv - 1);
                grid[iu + (size_t)bins * iv] += 1.0f;
            }
            HemSliceStyle sty;
            if (style_arg(args, 0, (size_t)bins, (size_t)bv, &sty, r) == 0) {
                if (sty.cmap == HEM_IMAGE_CMAP_AUTO) {
                    sty.cmap = HEM_IMAGE_CMAP_VIRIDIS;
                }
                uint8_t *rgba = NULL;
                if (hem_slice_to_rgba(grid, bins, bv, &sty, &rgba) >= 0.0f) {
                    const uint32_t W = (uint32_t)bins * (uint32_t)sty.scale;
                    const uint32_t H = (uint32_t)bv * (uint32_t)sty.scale;
                    size_t sz = 0;
                    uint8_t *png = hem_encode_png_rgba8(W, H, rgba, W * 4u, &sz);
                    if (png) {
                        mcp_add_png(r, png, sz);
                        free(png);
                    }
                    cJSON *im = cJSON_AddObjectToObject(r->data, "image");
                    cJSON_AddStringToObject(im, "shows", "photons per bin (u to the right, v up)");
                    cJSON_AddNumberToObject(im, "bins_u", bins);
                    cJSON_AddNumberToObject(im, "bins_v", bv);
                }
                free(rgba);
            } else {
                rc = -1;
            }
            free(grid);
        }
    }
    free(hc);
    return rc;
}

/* ------------------------------------------------------------------ far field */

static void direction_angles(const double d[3], double *theta, double *phi) {
    *theta = acos(fmax(-1.0, fmin(1.0, d[2])));
    *phi = atan2(d[1], d[0]);
    if (*phi < 0.0) {
        *phi += 2.0 * PI;
    }
}

static int t_far_field(McpCall *c, const cJSON *args, McpResult *r) {
    double freq = 0.0, fi = 0.0, step_deg = 2.0;
    int has_f = 0, has_i = 0;
    if ((has_f = mcp_arg_num(args, "frequency", &freq, r)) < 0 ||
        (has_i = mcp_arg_num(args, "freq_index", &fi, r)) < 0 ||
        mcp_arg_num(args, "step_deg", &step_deg, r) < 0) {
        return -1;
    }
    if (!(step_deg >= 0.01)) {
        return mcp_fail(r, "step_deg must be at least 0.01");
    }
    McpJob *job = run_job(c, args, r);
    if (!job) {
        return -1;
    }
    if (!job->info.far_field) {
        mcp_job_release(job);
        return mcp_fail(r, "the scene has no far_field box (scene_patch {far_field: {box, "
                           "frequencies}}, with a plane_wave)");
    }
    int f = has_i ? (int)(fi < -1.0 ? -1.0 : (fi > 1e6 ? 1e6 : fi)) : 0;
    if (has_f && !has_i) {
        for (int i = 1; i < job->info.far_field_nfreq; ++i) {
            if (fabs(hem_solver_far_field_freq(job->sv, i) - freq) <
                fabs(hem_solver_far_field_freq(job->sv, f) - freq)) {
                f = i;
            }
        }
    }
    if (f < 0 || f >= job->info.far_field_nfreq) {
        const int n = job->info.far_field_nfreq;
        mcp_job_release(job);
        return mcp_fail(r, "freq_index must be 0..%d", n - 1);
    }
    cJSON_AddNumberToObject(r->data, "job", job->id);
    cJSON_AddNumberToObject(r->data, "frequency_hz", hem_solver_far_field_freq(job->sv, f));
    cJSON_AddNumberToObject(r->data, "freq_index", f);
    cJSON_AddNumberToObject(r->data, "steps_accumulated", (double)hem_solver_steps_done(job->sv));

    /* every direction in one batch (hem_solver_rcs_many): the points asked for, in order, then
     * the backscatter, towards where the plane wave comes from */
    const cJSON *dirs = cJSON_GetObjectItemCaseSensitive(args, "directions");
    const int list = cJSON_IsArray(dirs);
    const cJSON *cuts = cJSON_GetObjectItemCaseSensitive(args, "phi_cuts_deg");
    double phis[16] = {0.0, 90.0};
    int nphi = 2;
    if (cJSON_IsArray(cuts)) {
        nphi = 0;
        for (const cJSON *p = cuts->child; p && nphi < 16; p = p->next) {
            if (cJSON_IsNumber(p)) {
                phis[nphi++] = p->valuedouble;
            }
        }
    }
    const int nth = (int)floor(180.0 / step_deg) + 1;
    const size_t npts = list ? (size_t)cJSON_GetArraySize(dirs) : (size_t)nphi * (size_t)nth;
    const HemPlaneWave *pw = &job->scene.plane_wave;
    const size_t nall = npts + (pw->enabled ? 1u : 0u);
    /* per direction: theta and phi in degrees, then in radians, then the three RCS values */
    double *buf = (double *)malloc((nall + 1) * 7 * sizeof(double));
    if (!buf) {
        mcp_job_release(job);
        return mcp_fail(r, "out of memory");
    }
    double *th = buf, *ph = th + nall + 1, *thr = ph + nall + 1, *phr = thr + nall + 1,
           *out = phr + nall + 1;
    int rc = 0;
    const cJSON *d = list ? dirs->child : NULL;
    for (size_t k = 0; k < npts && rc == 0; ++k) {
        if (list) {
            const cJSON *t = cJSON_GetArrayItem(d, 0), *p = cJSON_GetArrayItem(d, 1);
            if (!cJSON_IsNumber(t) || !cJSON_IsNumber(p)) {
                rc = mcp_fail(r, "directions must be [[theta_deg, phi_deg], ...]");
                break;
            }
            th[k] = t->valuedouble;
            ph[k] = p->valuedouble;
            d = d->next;
        } else {
            ph[k] = phis[k / (size_t)nth];
            th[k] = fmin(180.0, (double)(k % (size_t)nth) * step_deg);
        }
        thr[k] = th[k] * PI / 180.0;
        phr[k] = ph[k] * PI / 180.0;
    }
    if (pw->enabled) {
        double v[3] = {0, 0, 0};
        v[pw->axis] = -(double)pw->direction;
        direction_angles(v, &thr[npts], &phr[npts]);
    }
    const int batch = rc == 0 ? hem_solver_rcs_many(job->sv, f, nall, thr, phr, out) : -1;
    if (rc == 0 && batch != 0) {
        rc = mcp_fail(r, "%s", hem_solver_error(job->sv));
    }
    if (rc == 0 && pw->enabled) {
        const double *o = out + 3 * npts;
        cJSON *b = cJSON_AddObjectToObject(r->data, "backscatter");
        cJSON_AddNumberToObject(b, "theta_deg", thr[npts] * 180.0 / PI);
        cJSON_AddNumberToObject(b, "phi_deg", phr[npts] * 180.0 / PI);
        cJSON_AddNumberToObject(b, "rcs_m2", o[0]);
        cJSON_AddNumberToObject(b, "rcs_dbsm", 10.0 * log10(fmax(o[0], 1e-30)));
    }
    cJSON *arr = cJSON_AddArrayToObject(r->data, "points");
    double best = -1.0, best_th = 0.0, best_ph = 0.0;
    for (size_t k = 0; rc == 0 && k < npts; ++k) {
        const double *o = out + 3 * k;
        const double row[6] = {th[k], ph[k], o[0], 10.0 * log10(fmax(o[0], 1e-30)), o[1], o[2]};
        cJSON_AddItemToArray(arr, cJSON_CreateDoubleArray(row, 6));
        if (o[0] > best) {
            best = o[0];
            best_th = th[k];
            best_ph = ph[k];
        }
    }
    free(buf);
    cJSON_AddStringToObject(r->data, "columns",
                            "theta_deg, phi_deg, rcs_m2, rcs_dbsm, rcs_theta_m2, rcs_phi_m2");
    if (best >= 0.0) {
        cJSON *mx = cJSON_AddObjectToObject(r->data, "max");
        cJSON_AddNumberToObject(mx, "theta_deg", best_th);
        cJSON_AddNumberToObject(mx, "phi_deg", best_ph);
        cJSON_AddNumberToObject(mx, "rcs_m2", best);
        cJSON_AddNumberToObject(mx, "rcs_dbsm", 10.0 * log10(fmax(best, 1e-30)));
    }
    const char *file = mcp_arg_str(args, "file");
    if (rc == 0 && file) {
        char abs[MCP_PATH_MAX];
        if (mcp_out_path(c->srv, file, NULL, abs, sizeof abs, r) != 0) {
            rc = -1;
        } else if (hem_solver_write_far_field_csv(job->sv, abs) != 0) {
            rc = mcp_fail(r, "%s", hem_solver_error(job->sv));
        } else {
            cJSON_AddStringToObject(r->data, "file", abs);
            mcp_add_file_link(r, abs, "text/csv", "RCS cuts at phi 0 and 90 deg, every frequency");
        }
    }
    mcp_job_release(job);
    return rc;
}

/* ------------------------------------------------------------------ S-parameters */

static int t_sparams(McpCall *c, const cJSON *args, McpResult *r) {
    int bad;
    const size_t maxp = max_points(args, 0, r, &bad);
    if (bad) {
        return -1;
    }
    McpJob *job = mcp_job_acquire(c, args, r);
    if (!job) {
        return -1;
    }
    if (!job->sp) {
        const int id = job->id, state = job->state;
        mcp_job_release(job);
        return mcp_fail(r, "job %d has no S-parameters (%s): run sparams_run", id,
                        mcp_job_state_name(state));
    }
    const HemSParamResult *sp = job->sp;
    const int np = hem_sparams_port_count(sp), nf = hem_sparams_freq_count(sp);
    cJSON_AddNumberToObject(r->data, "job", job->id);
    cJSON_AddNumberToObject(r->data, "ports", np);
    cJSON *names = cJSON_AddArrayToObject(r->data, "port_names");
    cJSON *z = cJSON_AddArrayToObject(r->data, "port_impedance_ohm");
    for (int p = 0; p < np; ++p) {
        cJSON_AddItemToArray(
            names, cJSON_CreateString(p < job->scene.n_ports ? job->scene.ports[p].name : "?"));
        cJSON_AddItemToArray(z, cJSON_CreateNumber(hem_sparams_port_impedance(sp, p)));
    }
    float *fr = (float *)malloc((size_t)nf * sizeof(float));
    float *db = (float *)malloc((size_t)nf * sizeof(float));
    float *ph = (float *)malloc((size_t)nf * sizeof(float));
    for (int k = 0; fr && k < nf; ++k) {
        fr[k] = (float)hem_sparams_freq(sp, k);
    }
    if (fr) {
        mcp_add_series(r->data, "frequencies_hz", fr, (size_t)nf, 1, maxp);
    }
    cJSON *mat = cJSON_AddObjectToObject(r->data, "s");
    for (int i = 0; fr && db && ph && i < np; ++i) {
        for (int j = 0; j < np; ++j) {
            double best = INFINITY, best_f = 0.0;
            for (int k = 0; k < nf; ++k) {
                double v[2];
                hem_sparams_get(sp, k, i, j, v);
                const double m = sqrt(v[0] * v[0] + v[1] * v[1]);
                db[k] = (float)(20.0 * log10(fmax(m, 1e-15)));
                ph[k] = (float)(atan2(v[1], v[0]) * 180.0 / PI);
                if (db[k] < best) {
                    best = db[k];
                    best_f = hem_sparams_freq(sp, k);
                }
            }
            char key[32];
            snprintf(key, sizeof key, "S%d%d", i + 1, j + 1);
            cJSON *o = cJSON_AddObjectToObject(mat, key);
            mcp_add_series(o, "db", db, (size_t)nf, 1, maxp);
            mcp_add_series(o, "phase_deg", ph, (size_t)nf, 1, maxp);
            cJSON_AddNumberToObject(o, "min_db", best);
            cJSON_AddNumberToObject(o, "min_at_hz", best_f);
        }
    }
    free(fr);
    free(db);
    free(ph);
    mcp_job_release(job);
    return 0;
}

/* ------------------------------------------------------------------ ports */

static int t_ports(McpCall *c, const cJSON *args, McpResult *r) {
    int bad;
    const size_t maxp = max_points(args, 1000, r, &bad);
    if (bad) {
        return -1;
    }
    McpJob *job = run_job(c, args, r);
    if (!job) {
        return -1;
    }
    const int np = job->info.n_ports;
    const long steps = hem_solver_steps_done(job->sv);
    const double dt = job->info.dt;
    cJSON_AddNumberToObject(r->data, "job", job->id);
    cJSON_AddNumberToObject(r->data, "steps", (double)steps);
    cJSON_AddNumberToObject(r->data, "dt_s", dt);
    cJSON *arr = cJSON_AddArrayToObject(r->data, "ports");
    if (np == 0 || steps == 0) {
        mcp_job_release(job);
        cJSON_AddStringToObject(r->data, "note",
                                np ? "no steps run yet" : "the scene has no ports");
        return 0;
    }
    const size_t n = (size_t)steps * (size_t)np;
    float *v = (float *)malloc(n * sizeof(float));
    if (!v || hem_solver_read_port_voltages(job->sv, v, n) != 0) {
        free(v);
        const int rc = mcp_fail(r, "port read failed: %s", hem_solver_error(job->sv));
        mcp_job_release(job);
        return rc;
    }
    for (int p = 0; p < np; ++p) {
        cJSON *o = cJSON_CreateObject();
        const HemPort *pt = p < job->scene.n_ports ? &job->scene.ports[p] : NULL;
        cJSON_AddStringToObject(o, "name", pt ? pt->name : "?");
        if (pt) {
            cJSON_AddNumberToObject(o, "impedance_ohm", pt->impedance);
            cJSON_AddBoolToObject(o, "driven", pt->excite);
        }
        double peak = 0.0;
        long at = 0;
        for (long k = 0; k < steps; ++k) {
            const double x = fabs((double)v[(size_t)k * np + p]);
            if (x > peak) {
                peak = x;
                at = k;
            }
        }
        cJSON_AddNumberToObject(o, "peak_v", peak);
        cJSON_AddNumberToObject(o, "peak_time_s", (double)(at + 1) * dt);
        const size_t stride = mcp_add_series(o, "voltage", v + p, (size_t)steps, (size_t)np, maxp);
        cJSON_AddNumberToObject(o, "sample_dt_s", dt * (double)stride);
        cJSON_AddItemToArray(arr, o);
    }
    mcp_job_release(job);
    free(v);
    cJSON_AddStringToObject(r->data, "note",
                            "voltage is the line integral of E along the port axis; sparams_run "
                            "gives S-parameters");
    return 0;
}

/* ------------------------------------------------------------------ material map */

static int t_material_slice(McpCall *c, const cJSON *args, McpResult *r) {
    const char *cn = mcp_arg_str(args, "component");
    const int comp = cn ? hem_component_from_name(cn) : HEM_EZ;
    if (comp < 0 || comp > 2) {
        return mcp_fail(r, "component must be Ex, Ey or Ez (the nodes whose material is shown)");
    }
    const int axis = axis_arg(args, 2, r);
    double pos = 0.0, idx = -1.0;
    int has_pos = 0, has_idx = 0;
    if (axis < 0 || (has_pos = mcp_arg_num(args, "position", &pos, r)) < 0 ||
        (has_idx = mcp_arg_num(args, "index", &idx, r)) < 0) {
        return -1;
    }
    McpJob *job = run_job(c, args, r);
    if (!job) {
        return -1;
    }
    const HemSolverInfo *in = &job->info;
    int index = has_idx ? (int)idx
                        : (int)lround(((has_pos ? pos
                                                : 0.5 * (job->scene.domain_min[axis] +
                                                         job->scene.domain_max[axis])) -
                                       in->origin[axis]) /
                                      in->cell[axis]);
    if (index < 0 || index >= in->nodes[axis]) {
        mcp_job_release(job);
        return mcp_fail(r, "the plane is outside the grid");
    }
    const int ua = axis == 0 ? 1 : 0, va = axis == 2 ? 1 : 2;
    const size_t w = (size_t)in->nodes[ua], h = (size_t)in->nodes[va];
    int *mat = (int *)malloc(w * h * sizeof(int));
    float *val = (float *)malloc(w * h * sizeof(float));
    if (!mat || !val ||
        hem_solver_read_material_slice(job->sv, (HemComponent)comp, axis, index, mat, w * h) != 0) {
        free(mat);
        free(val);
        const int rc = mcp_fail(r, "%s", hem_solver_error(job->sv));
        mcp_job_release(job);
        return rc;
    }
    const int nm = job->scene.n_materials;
    int top = 1;
    cJSON *legend = cJSON_AddArrayToObject(r->data, "materials");
    long *count = (long *)calloc(256, sizeof(long));
    for (size_t i = 0; i < w * h; ++i) {
        val[i] = (float)mat[i];
        top = mat[i] > top ? mat[i] : top;
        if (count && mat[i] >= 0 && mat[i] < 256) {
            count[mat[i]]++;
        }
    }
    for (int m = 0; count && m < 256; ++m) {
        if (count[m] == 0) {
            continue;
        }
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "index", m);
        cJSON_AddStringToObject(o, "name", m < nm ? job->scene.materials[m].name : "(internal)");
        cJSON_AddNumberToObject(o, "nodes", (double)count[m]);
        cJSON_AddItemToArray(legend, o);
    }
    free(count);
    const double origin_uv[2] = {in->origin[ua], in->origin[va]};
    const double cell_uv[2] = {in->cell[ua], in->cell[va]};
    cJSON_AddNumberToObject(r->data, "job", job->id);
    cJSON_AddStringToObject(r->data, "component", hem_component_name((HemComponent)comp));
    cJSON_AddStringToObject(r->data, "axis", k_axis_names[axis]);
    cJSON_AddNumberToObject(r->data, "index", index);
    cJSON_AddNumberToObject(r->data, "position_m", in->origin[axis] + in->cell[axis] * index);
    cJSON_AddStringToObject(r->data, "u_axis", k_axis_names[ua]);
    cJSON_AddStringToObject(r->data, "v_axis", k_axis_names[va]);
    mcp_job_release(job);
    free(mat);
    /* categorical picture: viridis over the material indices */
    cJSON *style = cJSON_Duplicate(args, 1);
    if (!cJSON_GetObjectItemCaseSensitive(style, "colormap")) {
        cJSON_AddStringToObject(style, "colormap", "viridis");
    }
    if (!cJSON_GetObjectItemCaseSensitive(style, "range")) {
        cJSON_AddNumberToObject(style, "range", top);
    }
    char png[64];
    snprintf(png, sizeof png, "materials_%s%d.png", k_axis_names[axis], index);
    const int rc = emit_plane(c, style, r, val, w, h, 0, origin_uv, cell_uv, png);
    cJSON_Delete(style);
    free(val);
    return rc;
}

/* ------------------------------------------------------------------ 3D field values */

static int t_field_box(McpCall *c, const cJSON *args, McpResult *r) {
    const int q = quantity(mcp_arg_str(args, "component"));
    if (q < 0) {
        return mcp_fail(r, "component must be Ex, Ey, Ez, Hx, Hy, Hz, E or H");
    }
    double lo[3] = {-1e300, -1e300, -1e300}, hi[3] = {1e300, 1e300, 1e300}, stride_d = 1.0;
    if (mcp_arg_vec3(args, "min", lo, r) < 0 || mcp_arg_vec3(args, "max", hi, r) < 0 ||
        mcp_arg_num(args, "stride", &stride_d, r) < 0) {
        return -1;
    }
    int bad;
    const size_t maxp = max_points(args, 20000, r, &bad);
    if (bad) {
        return -1;
    }
    McpJob *job = run_job(c, args, r);
    if (!job) {
        return -1;
    }
    const HemSolverInfo *in = &job->info;
    int i0[3], i1[3];
    for (int a = 0; a < 3; ++a) {
        const double f0 = (lo[a] - in->origin[a]) / in->cell[a];
        const double f1 = (hi[a] - in->origin[a]) / in->cell[a];
        i0[a] = f0 < 0.0 ? 0 : (f0 > in->nodes[a] - 1 ? in->nodes[a] - 1 : (int)ceil(f0 - 1e-9));
        i1[a] = f1 < 0.0 ? 0 : (f1 > in->nodes[a] - 1 ? in->nodes[a] - 1 : (int)floor(f1 + 1e-9));
        if (i1[a] < i0[a]) {
            mcp_job_release(job);
            return mcp_fail(r, "the box does not contain a grid node on the %s axis",
                            k_axis_names[a]);
        }
    }
    int st = stride_d < 1.0 ? 1 : (int)(stride_d > 1e6 ? 1e6 : stride_d);
    for (;;) {
        size_t cnt = 1;
        for (int a = 0; a < 3; ++a) {
            cnt *= (size_t)((i1[a] - i0[a]) / st + 1);
        }
        if (maxp == 0 || cnt <= maxp) {
            break;
        }
        ++st;
    }
    const size_t n = (size_t)in->nodes[0] * in->nodes[1] * in->nodes[2];
    float *f = (float *)malloc(n * sizeof(float) * (q >= 6 ? 2u : 1u));
    int rc = f ? 0 : -1;
    if (q < 6) {
        rc = f ? hem_solver_read_field(job->sv, (HemComponent)q, f, n) : -1;
    } else {
        float *tmp = f ? f + n : NULL;
        for (size_t i = 0; f && i < n; ++i) {
            f[i] = 0.0f;
        }
        for (int k = 0; rc == 0 && k < 3; ++k) {
            rc = hem_solver_read_field(job->sv, (HemComponent)((q - 6) * 3 + k), tmp, n);
            for (size_t i = 0; rc == 0 && i < n; ++i) {
                f[i] += tmp[i] * tmp[i];
            }
        }
        for (size_t i = 0; rc == 0 && i < n; ++i) {
            f[i] = sqrtf(f[i]);
        }
    }
    if (rc != 0) {
        free(f);
        rc = mcp_fail(r, "field read failed: %s", hem_solver_error(job->sv));
        mcp_job_release(job);
        return rc;
    }
    int dims[3];
    double origin[3], step[3];
    for (int a = 0; a < 3; ++a) {
        dims[a] = (i1[a] - i0[a]) / st + 1;
        step[a] = in->cell[a] * st;
    }
    double node0[3];
    hem_solver_node_position(job->sv, q < 6 ? (HemComponent)q : HEM_EX, i0[0], i0[1], i0[2], node0);
    memcpy(origin, node0, sizeof origin);
    const long steps_done = hem_solver_steps_done(job->sv);
    cJSON_AddNumberToObject(r->data, "job", job->id);
    cJSON_AddNumberToObject(r->data, "step", (double)steps_done);
    cJSON_AddNumberToObject(r->data, "time_s", (double)steps_done * in->dt);
    const int nx = in->nodes[0], ny = in->nodes[1];
    mcp_job_release(job);
    static const char *const qn[8] = {"Ex", "Ey", "Ez", "Hx", "Hy", "Hz", "|E|", "|H|"};
    cJSON_AddStringToObject(r->data, "component", qn[q]);
    cJSON_AddItemToObject(r->data, "dims", cJSON_CreateIntArray(dims, 3));
    cJSON_AddItemToObject(r->data, "origin_m", cJSON_CreateDoubleArray(origin, 3));
    cJSON_AddItemToObject(r->data, "step_m", cJSON_CreateDoubleArray(step, 3));
    cJSON_AddNumberToObject(r->data, "stride_nodes", st);
    cJSON_AddStringToObject(r->data, "layout", "values[i + dims[0] * (j + dims[1] * k)]");
    cJSON *vals = cJSON_AddArrayToObject(r->data, "values");
    double peak = 0.0;
    for (int k = i0[2]; k <= i1[2]; k += st) {
        for (int j = i0[1]; j <= i1[1]; j += st) {
            for (int i = i0[0]; i <= i1[0]; i += st) {
                const double x = (double)f[(size_t)i + (size_t)nx * ((size_t)j + (size_t)ny * k)];
                peak = fmax(peak, fabs(x));
                cJSON_AddItemToArray(vals,
                                     isfinite(x) ? cJSON_CreateNumber(x) : cJSON_CreateNull());
            }
        }
    }
    cJSON_AddNumberToObject(r->data, "max_abs", peak);
    free(f);
    return 0;
}

/* ------------------------------------------------------------------ export */

static int t_export(McpCall *c, const cJSON *args, McpResult *r) {
    const char *kind = mcp_arg_str(args, "kind");
    static const char *const kinds[] = {"probes_csv",  "far_field_csv", "fields_vti",
                                        "monitor_vti", "touchstone",    "sparams_csv"};
    int k = -1;
    for (int i = 0; kind && i < 6; ++i) {
        if (strcmp(kind, kinds[i]) == 0) {
            k = i;
        }
    }
    if (k < 0) {
        return mcp_fail(r, "kind must be probes_csv, far_field_csv, fields_vti, monitor_vti, "
                           "touchstone or sparams_csv");
    }
    McpJob *job = mcp_job_acquire(c, args, r);
    if (!job) {
        return -1;
    }
    char def[96], abs[MCP_PATH_MAX];
    int rc = 0;
    if (k >= 4) {
        if (!job->sp) {
            mcp_job_release(job);
            return mcp_fail(r, "job has no S-parameters: run sparams_run");
        }
        const int np = hem_sparams_port_count(job->sp);
        if (k == 4) {
            snprintf(def, sizeof def, "job%d.s%dp", job->id, np);
        } else {
            snprintf(def, sizeof def, "job%d_sparams.csv", job->id);
        }
        if (mcp_out_path(c->srv, mcp_arg_str(args, "path"), def, abs, sizeof abs, r) != 0) {
            mcp_job_release(job);
            return -1;
        }
        rc = k == 4 ? hem_sparams_write_touchstone(job->sp, abs)
                    : hem_sparams_write_csv(job->sp, abs);
        mcp_job_release(job);
        if (rc != 0) {
            return mcp_fail(r, "cannot write %s", abs);
        }
    } else {
        if (!job->sv) {
            mcp_job_release(job);
            return mcp_fail(r, "job has no solver results");
        }
        int m = 0;
        if (k == 3) {
            m = find_monitor(job, args, r);
            if (m < 0) {
                mcp_job_release(job);
                return -1;
            }
        }
        static const char *const ext[4] = {"probes.csv", "farfield.csv", "fields.vti",
                                           "monitor.vti"};
        snprintf(def, sizeof def, "job%d_%s", job->id, ext[k]);
        if (k == 3) {
            snprintf(def, sizeof def, "job%d_monitor%d.vti", job->id, m);
        }
        if (mcp_out_path(c->srv, mcp_arg_str(args, "path"), def, abs, sizeof abs, r) != 0) {
            mcp_job_release(job);
            return -1;
        }
        switch (k) {
        case 0:
            rc = hem_solver_write_probes_csv(job->sv, abs);
            break;
        case 1:
            rc = hem_solver_write_far_field_csv(job->sv, abs);
            break;
        case 2:
            rc = hem_solver_write_fields_vti(job->sv, abs);
            break;
        default:
            rc = hem_solver_write_monitor_vti(job->sv, m, abs);
            break;
        }
        if (rc != 0) {
            rc = mcp_fail(r, "%s", hem_solver_error(job->sv));
        }
        mcp_job_release(job);
        if (rc != 0) {
            return -1;
        }
    }
    cJSON_AddStringToObject(r->data, "file", abs);
    cJSON_AddStringToObject(r->data, "kind", kind);
    static const char *const about[6] = {
        "probe signals, one row per step",
        "RCS cuts at phi 0 and 90 deg",
        "E and H on the whole grid (VTK ImageData, opens in ParaView)",
        "complex E of a DFT monitor (VTK ImageData)",
        "Touchstone S-parameters",
        "S-parameters: |S|, dB and phase"};
    mcp_add_file_link(r, abs, NULL, about[k]);
    return 0;
}

/* ------------------------------------------------------------------ table */

#define JOB "'job':{'type':'integer','description':'Job id (default: the most recent job)'}"
#define IMAGE_PROPS                                                                                \
    "'image':{'type':'boolean','description':'Return a PNG picture (default true)'},"              \
    "'values':{'type':'boolean','description':'Return the numbers, thinned to max_points'},"       \
    "'max_points':{'type':'integer','description':'Most numbers to return (default 4096; 0 = "     \
    "all)'},"                                                                                      \
    "'colormap':{'type':'string','enum':['auto','night','diverging','viridis','cividis']},"        \
    "'log_db':{'type':'number','description':'Logarithmic scale with this dynamic range in dB'},"  \
    "'range':{'type':'number','description':'Full-scale value (default: the largest on the "       \
    "plane)'},"                                                                                    \
    "'scale':{'type':'integer','description':'Pixels per grid node (default: about 512 px)'},"     \
    "'file':{'type':'string','description':'Also save the PNG here'}"

const McpTool mcp_tools_results[] = {
    {"probes", "Probe signals",
     "Time signals of the probes (peak, rms, samples thinned to max_points) and their "
     "spectra (magnitude of the Fourier transform with the strongest peaks, e.g. resonances). "
     "file writes every sample as CSV.",
     "{'type':'object','properties':{" JOB ",'probes':{'type':'array','items':{'type':'string'},"
     "'description':'Probe names (default all)'},"
     "'max_points':{'type':'integer','description':'Most samples per series (default 1000; 0 = "
     "all)'},"
     "'spectrum':{'type':'boolean','description':'Include spectra (default true)'},"
     "'f_min':{'type':'number'},'f_max':{'type':'number','description':'Spectrum range, Hz "
     "(default up to 1.5 x the highest excited frequency)'},"
     "'spectrum_points':{'type':'integer','description':'Frequencies in the spectrum (default "
     "400)'},"
     "'file':{'type':'string'}}}",
     MCP_READ_ONLY, t_probes},
    {"field_slice", "Field slice",
     "A plane through the grid at the current step, as a colour picture (diverging colours "
     "for signed components, green for magnitudes) with statistics and optionally the numbers. "
     "Shows how waves propagate, scatter and resonate.",
     "{'type':'object','properties':{" JOB ","
     "'component':{'type':'string','enum':['E','H','Ex','Ey','Ez','Hx','Hy','Hz'],'description':"
     "'Default E (magnitude)'},"
     "'axis':{'type':'string','enum':['x','y','z'],'description':'Plane normal (default z)'},"
     "'position':{'type':'number','description':'Plane coordinate in metres (default: domain "
     "middle)'},"
     "'index':{'type':'integer','description':'Plane node index instead of position'}," IMAGE_PROPS
     "}}",
     MCP_READ_ONLY, t_field_slice},
    {"field_at", "Field at points",
     "E and H components and magnitudes at points (nearest grid node) at the current step.",
     "{'type':'object','properties':{" JOB ",'points':{'type':'array','items':{'type':'array',"
     "'items':{'type':'number'}},'description':'[[x,y,z], ...] in metres'}},"
     "'required':['points']}",
     MCP_READ_ONLY, t_field_at},
    {"monitor", "DFT monitor",
     "A frequency-domain field plane from a DFT monitor (accumulated over the run): magnitude, "
     "real or imaginary part or phase of one component, or |E|, as a picture and numbers.",
     "{'type':'object','properties':{" JOB ",'monitor':{'type':'string','description':'Monitor "
     "name (default the first)'},'frequency':{'type':'number','description':'Hz (nearest "
     "monitor frequency)'},'freq_index':{'type':'integer'},"
     "'component':{'type':'string','enum':['E','Ex','Ey','Ez']},"
     "'part':{'type':'string','enum':['magnitude','real','imag','phase']}," IMAGE_PROPS "}}",
     MCP_READ_ONLY, t_monitor},
    {"photons", "Photon detector",
     "Light as particles: detection events on a photon detector (a monitor of type "
     "photon_detector), each drawn with probability proportional to the energy flux of the "
     "simulated wave at the detector's frequency. Returns the events, a histogram along u "
     "against the counts the flux predicts (with chi-square), the energy and number of photons "
     "per hertz that crossed the detector, and a picture of where the photons landed. "
     "photons and seed override the scene's; file writes all events as CSV.",
     "{'type':'object','properties':{" JOB ",'detector':{'type':'string','description':"
     "'Detector name (default the first)'},'photons':{'type':'integer','description':'Events "
     "to draw (default: from the scene)'},'seed':{'type':'integer','description':'Sampling seed "
     "(default: from the scene)'},'bins':{'type':'integer','description':'Histogram bins along u "
     "(default 50)'},'hits_cursor':{'type':'string','description':'hits_next_cursor of the last "
     "page (keep the same seed)'},'max_hits':{'type':'integer','description':'Events listed per "
     "page "
     "(default 1000, at most the page_size limit; follow hits_next_cursor; file "
     "writes all)'},'image':{'type':'boolean','description':'Return a PNG of the "
     "hits (default true)'},'colormap':{'type':'string','enum':['auto','night','diverging',"
     "'viridis','cividis']},'scale':{'type':'integer','description':'Pixels per bin'},"
     "'file':{'type':'string','description':'Write every event as CSV'}}}",
     MCP_READ_ONLY | MCP_FILES, t_photons},
    {"far_field", "Far field / RCS",
     "Bistatic radar cross-section from the far-field box for the plane-wave excitation: "
     "backscatter, cuts over theta at given phi (default phi 0 and 90 deg) or a list of "
     "directions, and the maximum; each point also has the theta- and phi-polarised parts. "
     "file writes CSV cuts for every frequency.",
     "{'type':'object','properties':{" JOB ",'frequency':{'type':'number'},"
     "'freq_index':{'type':'integer'},"
     "'phi_cuts_deg':{'type':'array','items':{'type':'number'}},"
     "'step_deg':{'type':'number','description':'Theta step of the cuts (default 2)'},"
     "'directions':{'type':'array','items':{'type':'array','items':{'type':'number'}},"
     "'description':'[[theta_deg, phi_deg], ...] instead of cuts'},"
     "'file':{'type':'string'}}}",
     MCP_READ_ONLY, t_far_field},
    {"ports", "Port signals",
     "Voltage over time at each lumped port of a run (line integral of E along the port), "
     "with the peak.",
     "{'type':'object','properties':{" JOB ",'max_points':{'type':'integer','description':"
     "'Most samples per port (default 1000; 0 = all)'}}}",
     MCP_READ_ONLY, t_ports},
    {"material_slice", "Material map",
     "How the scene was discretised: the material of every grid node on a plane (a picture "
     "plus a legend with node counts), to check that objects landed where intended.",
     "{'type':'object','properties':{" JOB ",'component':{'type':'string','enum':['Ex','Ey',"
     "'Ez'],'description':'Nodes of this E component (default Ez)'},"
     "'axis':{'type':'string','enum':['x','y','z']},'position':{'type':'number'},"
     "'index':{'type':'integer'}," IMAGE_PROPS "}}",
     MCP_READ_ONLY, t_material_slice},
    {"field_box", "Field in a box",
     "Field values on every grid node (or every stride-th) inside a box, at the current step, "
     "as a flat array with its dimensions, origin and spacing. Thinned to max_points by "
     "raising the stride (0 = no limit).",
     "{'type':'object','properties':{" JOB ",'component':{'type':'string','enum':['E','H','Ex',"
     "'Ey','Ez','Hx','Hy','Hz']},'min':{'description':'[x,y,z] m (default: grid start)'},"
     "'max':{'description':'[x,y,z] m (default: grid end)'},'stride':{'type':'integer'},"
     "'max_points':{'type':'integer','description':'Default 20000; 0 = all'}}}",
     MCP_READ_ONLY, t_field_box},
    {"sparams", "S-parameters",
     "S-matrix of an S-parameter job: dB and phase of every Sij over frequency, with the "
     "minimum of each (for Sii the best match).",
     "{'type':'object','properties':{" JOB ",'max_points':{'type':'integer','description':"
     "'Most frequencies returned (default all)'}}}",
     MCP_READ_ONLY, t_sparams},
    {"export", "Export results",
     "Write results to a file: probes_csv, far_field_csv, fields_vti (E and H on the whole "
     "grid, the volume data, for ParaView), monitor_vti, touchstone (.sNp) or sparams_csv. "
     "Relative paths go to the output folder.",
     "{'type':'object','properties':{" JOB ",'kind':{'type':'string','enum':['probes_csv',"
     "'far_field_csv','fields_vti','monitor_vti','touchstone','sparams_csv']},"
     "'path':{'type':'string'},'monitor':{'type':'string'}},'required':['kind']}",
     MCP_FILES | MCP_DESTRUCTIVE, t_export},
};
const int mcp_tools_results_count = (int)(sizeof mcp_tools_results / sizeof mcp_tools_results[0]);
