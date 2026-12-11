/*
 * MCP tools of the acoustics module: set it up through the document operator, and read its
 * results from an open world (world_open / world_run): a report, probe series and spectra a
 * page at a time, maps, room acoustics (ISO 3382-1 per band) and auralisation to WAV.
 * Options themselves are edited like every other option (prop_set, world_schema).
 */
#include "mcp/internal.h"

#include "acoustics/acoustics.h"
#include "acoustics/acoustics_room.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCENE_P  "'scene':{'type':'string','description':'Scene id (default: the most recent)'}"
#define WORLD_P  "'world':{'type':'integer','description':'World id (default: the most recent)'}"
#define MODULE_P "'module':{'type':'string','description':'Acoustics module (default: the first)'}"
#define PAGE_P                                                                                     \
    "'cursor':{'type':'string','description':'next_cursor of the last page'},'limit':{'type':"     \
    "'integer','minimum':1,'description':'Values per page (default and most: the server page "     \
    "size)'}"

static const double k_pi = 3.14159265358979323846;

int mcp_acoustics_files(McpServer *srv, HemScene *s, McpResult *r) {
    for (int i = 0; s->world && i < s->world->n_physics; ++i) {
        HemPhysicsSpec *p = &s->world->physics[i];
        if (strcmp(p->kind, "acoustics") != 0 || !p->config) {
            continue;
        }
        cJSON *cfg = cJSON_Parse(p->config);
        int changed = 0, rc = 0;
        cJSON *src;
        cJSON_ArrayForEach(src, cJSON_GetObjectItemCaseSensitive(cfg, "sources")) {
            const cJSON *sig = cJSON_GetObjectItemCaseSensitive(src, "signal");
            const cJSON *file = cJSON_GetObjectItemCaseSensitive(src, "file");
            if (rc != 0 || !cJSON_IsString(sig) || strcmp(sig->valuestring, "wav") != 0 ||
                !cJSON_IsString(file) || !file->valuestring[0]) {
                continue;
            }
            char path[MCP_PATH_MAX];
            if (mcp_path(srv, file->valuestring, path, sizeof path, r) != 0) {
                rc = -1;
                break;
            }
            cJSON_ReplaceItemInObjectCaseSensitive(src, "file", cJSON_CreateString(path));
            changed = 1;
        }
        if (rc == 0 && changed) {
            char *text = cJSON_PrintUnformatted(cfg);
            if (!text) {
                rc = mcp_fail(r, "out of memory");
            } else {
                free(p->config);
                p->config = text;
            }
        }
        cJSON_Delete(cfg);
        if (rc != 0) {
            return -1;
        }
    }
    return 0;
}

static int t_acoustics_setup(McpCall *c, const cJSON *args, McpResult *r) {
    cJSON *params = cJSON_Duplicate(args, 1);
    cJSON_DeleteItemFromObjectCaseSensitive(params, "scene");
    cJSON *calls = cJSON_CreateArray();
    cJSON *one = cJSON_CreateObject();
    cJSON_AddStringToObject(one, "op", "acoustics.setup");
    cJSON_AddItemToObject(one, "params", params);
    cJSON_AddItemToArray(calls, one);
    const int rc = mcp_run_ops(c, mcp_arg_str(args, "scene"), calls, "acoustics", r);
    cJSON_Delete(calls);
    return rc;
}

/* The acoustics module of an open world named by args.module (the first when absent). */
static void *module_of(HemWorld *w, const cJSON *args, const char **name, McpResult *r) {
    const char *want = mcp_arg_str(args, "module");
    for (int m = 0; m < hem_world_module_count(w); ++m) {
        const char *nm = NULL;
        void *st = ac_world_module(w, m, &nm);
        if (st && (!want || strcmp(want, nm) == 0)) {
            *name = nm;
            return st;
        }
    }
    if (want) {
        mcp_fail(r, "no acoustics module '%s' in this world", want);
    } else {
        mcp_fail(r, "this world has no acoustics module (acoustics_setup adds one)");
    }
    return NULL;
}

static double finite_or(double v, double alt) {
    return isfinite(v) ? v : alt;
}

static void add_num(cJSON *o, const char *key, double v) {
    if (isfinite(v)) {
        cJSON_AddNumberToObject(o, key, v);
    } else {
        cJSON_AddNullToObject(o, key);
    }
}

static int t_acoustics_report(McpCall *c, const cJSON *args, McpResult *r) {
    void *h = NULL;
    HemWorld *w = mcp_world_lock(c, args, r, &h);
    if (!w) {
        return -1;
    }
    int rc = -1;
    cJSON *arr = cJSON_AddArrayToObject(r->data, "modules");
    cJSON_AddNumberToObject(r->data, "world", mcp_world_id(h));
    cJSON_AddNumberToObject(r->data, "time", hem_world_time(w));
    const char *want = mcp_arg_str(args, "module");
    for (int m = 0; m < hem_world_module_count(w); ++m) {
        const char *name = NULL;
        void *st = ac_world_module(w, m, &name);
        AcReport rep;
        memset(&rep, 0, sizeof rep);
        if (!st || (want && strcmp(want, name) != 0) || ac_module_report(st, &rep) != 0) {
            continue;
        }
        const AcConfig *cfg = ac_module_config(st);
        const AcModel *mod = ac_module_model(st);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", name);
        cJSON_AddStringToObject(o, "device", rep.on_gpu ? "gpu" : "cpu");
        cJSON_AddNumberToObject(o, "cells", rep.active);
        cJSON_AddNumberToObject(o, "time", rep.time);
        cJSON_AddNumberToObject(o, "time_step", rep.dt);
        cJSON_AddNumberToObject(o, "steps", (double)rep.steps);
        cJSON_AddNumberToObject(o, "sample_rate", 1.0 / rep.dt);
        cJSON *p = cJSON_AddObjectToObject(o, "pressure");
        add_num(p, "min", rep.p_min);
        add_num(p, "max", rep.p_max);
        cJSON *sp = cJSON_AddObjectToObject(o, "sound_speed");
        add_num(sp, "min", rep.c_min);
        add_num(sp, "max", rep.c_max);
        cJSON *t = cJSON_AddObjectToObject(o, "temperature");
        add_num(t, "min", rep.temperature_min);
        add_num(t, "max", rep.temperature_max);
        cJSON *e = cJSON_AddObjectToObject(o, "energy");
        cJSON_AddNumberToObject(e, "stored", rep.energy_stored);
        cJSON_AddNumberToObject(e, "put_in", rep.energy_in);
        cJSON_AddNumberToObject(e, "lost", rep.energy_lost);
        cJSON *probes = cJSON_AddArrayToObject(o, "probes");
        for (int i = 0; cfg && i < cfg->nprobe; ++i) {
            cJSON *pr = cJSON_CreateObject();
            size_t cnt = 0;
            ac_module_probe_series(st, i, &cnt, NULL);
            cJSON_AddStringToObject(pr, "name", cfg->probe[i].name);
            cJSON_AddItemToObject(pr, "position", cJSON_CreateDoubleArray(cfg->probe[i].pos, 3));
            cJSON_AddNumberToObject(pr, "samples", (double)cnt);
            cJSON_AddBoolToObject(pr, "velocity", cfg->probe[i].velocity);
            cJSON_AddItemToArray(probes, pr);
        }
        cJSON *mons = cJSON_AddArrayToObject(o, "monitors");
        for (int i = 0; cfg && i < cfg->nmon; ++i) {
            cJSON *mo = cJSON_CreateObject();
            cJSON_AddStringToObject(mo, "name", cfg->mon[i].name);
            cJSON_AddStringToObject(mo, "kind", cfg->mon[i].dft ? "dft" : "spl");
            cJSON_AddStringToObject(mo, "extent", cfg->mon[i].volume ? "volume" : "plane");
            if (cfg->mon[i].dft) {
                cJSON_AddItemToObject(mo, "frequencies",
                                      cJSON_CreateDoubleArray(cfg->mon[i].freq, cfg->mon[i].nfreq));
            }
            cJSON_AddItemToArray(mons, mo);
        }
        cJSON *srcs = cJSON_AddArrayToObject(o, "sources");
        for (int i = 0; cfg && i < cfg->nsrc; ++i) {
            static const char *const k_kinds[] = {"monopole", "dipole", "piston", "plane",
                                                  "pressure"};
            cJSON *so = cJSON_CreateObject();
            cJSON_AddStringToObject(so, "name", cfg->src[i].name);
            cJSON_AddStringToObject(so, "kind", k_kinds[cfg->src[i].kind]);
            cJSON_AddItemToObject(so, "position", cJSON_CreateDoubleArray(cfg->src[i].pos, 3));
            cJSON_AddItemToArray(srcs, so);
        }
        if (mod) {
            const double n3[3] = {(double)mod->n[0], (double)mod->n[1], (double)mod->n[2]};
            cJSON *g = cJSON_AddObjectToObject(o, "grid");
            cJSON_AddItemToObject(g, "cells", cJSON_CreateDoubleArray(n3, 3));
            cJSON_AddItemToObject(g, "cell", cJSON_CreateDoubleArray(mod->h, 3));
            cJSON_AddNumberToObject(g, "relaxation_processes", mod->npole);
            cJSON_AddBoolToObject(g, "cpml", mod->has_cpml);
            /* the highest frequency the grid resolves with 10 cells per wavelength */
            const double hmax = fmax(mod->h[0], fmax(mod->h[1], mod->h[2]));
            cJSON_AddNumberToObject(g, "f_max_10_cells", finite_or(rep.c_min / (10.0 * hmax), 0.0));
        }
        cJSON_AddItemToArray(arr, o);
        rc = 0;
    }
    if (rc != 0 && want) {
        mcp_fail(r, "no acoustics module '%s' in this world", want);
    } else if (rc != 0) {
        mcp_fail(r, "this world has no acoustics module (acoustics_setup adds one)");
    }
    mcp_world_unlock(c->srv, h);
    return rc;
}

/* The probe named by args.probe (the first when absent). */
static int probe_of(void *st, const cJSON *args, McpResult *r) {
    const char *name = mcp_arg_str(args, "probe");
    const AcConfig *cfg = ac_module_config(st);
    if (!cfg || cfg->nprobe == 0) {
        return mcp_fail(r, "the module has no probes (add one to its 'probes')");
    }
    const int i = name ? ac_module_probe_find(st, name) : 0;
    if (i < 0) {
        return mcp_fail(r, "no probe '%s'", name);
    }
    return i;
}

static int page_bounds(McpCall *c, const cJSON *args, long long total, long long *from,
                       long long *to, McpResult *r) {
    long long cursor = 0;
    double limit = (double)c->srv->limits.page_size;
    if (mcp_cursor(args, "cursor", &cursor, r) != 0 || mcp_arg_num(args, "limit", &limit, r) < 0) {
        return -1;
    }
    const double page = (double)c->srv->limits.page_size;
    limit = limit < 1.0 ? 1.0 : (limit > page ? page : limit);
    *from = cursor < total ? cursor : total;
    *to = *from + (long long)limit;
    *to = *to < total ? *to : total;
    return 0;
}

static int t_acoustics_probe(McpCall *c, const cJSON *args, McpResult *r) {
    void *h = NULL;
    HemWorld *w = mcp_world_lock(c, args, r, &h);
    if (!w) {
        return -1;
    }
    const char *name = NULL;
    void *st = module_of(w, args, &name, r);
    int rc = st ? 0 : -1;
    const int pi = rc == 0 ? probe_of(st, args, r) : -1;
    rc = pi < 0 ? -1 : rc;
    const char *what = mcp_arg_str(args, "quantity");
    what = what ? what : "pressure";
    size_t n = 0;
    double dt = 0.0;
    const double *s = rc == 0 ? ac_module_probe_series(st, pi, &n, &dt) : NULL;
    double every = 1.0;
    if (rc == 0 && mcp_arg_num(args, "every", &every, r) < 0) {
        rc = -1;
    }
    const long long stride = every < 1.0 ? 1 : (long long)every;
    if (rc == 0) {
        cJSON_AddStringToObject(r->data, "module", name);
        cJSON_AddStringToObject(r->data, "probe", ac_module_config(st)->probe[pi].name);
        cJSON_AddNumberToObject(r->data, "time_step", dt);
        cJSON_AddNumberToObject(r->data, "samples", (double)n);
    }
    if (rc == 0 && (strcmp(what, "pressure") == 0 || strcmp(what, "velocity") == 0)) {
        const int vel = strcmp(what, "velocity") == 0;
        size_t nv = 0;
        const double *v = vel ? ac_module_probe_velocity(st, pi, &nv) : NULL;
        if (vel && !v) {
            rc = mcp_fail(r, "probe '%s' does not record velocity (set its 'velocity')",
                          ac_module_config(st)->probe[pi].name);
        } else {
            const long long total = ((long long)n + stride - 1) / stride;
            long long from = 0, to = 0;
            rc = page_bounds(c, args, total, &from, &to, r);
            if (rc == 0) {
                cJSON_AddStringToObject(r->data, "unit", vel ? "m/s" : "Pa");
                cJSON_AddStringToObject(r->data, "time_of_value",
                                        "time of value i = (offset + i) * every * time_step + "
                                        "time_step");
                cJSON_AddNumberToObject(r->data, "every", (double)stride);
                cJSON *vals = cJSON_AddArrayToObject(r->data, "values");
                for (long long i = from; i < to; ++i) {
                    const size_t k = (size_t)(i * stride);
                    if (vel) {
                        cJSON_AddItemToArray(vals, cJSON_CreateDoubleArray(v + 3 * k, 3));
                    } else {
                        cJSON_AddItemToArray(vals, cJSON_CreateNumber(s[k]));
                    }
                }
                cJSON_AddNumberToObject(r->data, "offset", (double)from);
                cJSON_AddNumberToObject(r->data, "total", (double)total);
                mcp_next_cursor(r->data, "next_cursor", to, total);
            }
        }
    } else if (rc == 0 && strcmp(what, "spectrum") == 0) {
        /* |P(f)| (dB re 20 uPa / Hz) and phase from f_min to f_max in `points` steps */
        double f_lo = 0.0, f_hi = 0.5 / dt, pts = 200.0;
        if (mcp_arg_num(args, "f_min", &f_lo, r) < 0 || mcp_arg_num(args, "f_max", &f_hi, r) < 0 ||
            mcp_arg_num(args, "points", &pts, r) < 0) {
            rc = -1;
        }
        const long long total = rc == 0 ? (long long)fmax(2.0, fmin(pts, 1e6)) : 0;
        long long from = 0, to = 0;
        if (rc == 0 && !(f_hi > f_lo)) {
            rc = mcp_fail(r, "f_max must be above f_min");
        }
        if (rc == 0) {
            rc = page_bounds(c, args, total, &from, &to, r);
        }
        if (rc == 0) {
            cJSON *f = cJSON_AddArrayToObject(r->data, "frequency");
            cJSON *mag = cJSON_AddArrayToObject(r->data, "level_db");
            cJSON *ph = cJSON_AddArrayToObject(r->data, "phase_deg");
            for (long long i = from; i < to; ++i) {
                const double fr = f_lo + (f_hi - f_lo) * (double)i / (double)(total - 1);
                double re = 0.0, im = 0.0;
                for (size_t k = 0; k < n; ++k) {
                    const double a = -2.0 * k_pi * fr * (double)(k + 1) * dt;
                    re += s[k] * cos(a);
                    im += s[k] * sin(a);
                }
                re *= dt;
                im *= dt;
                const double m = sqrt(re * re + im * im);
                cJSON_AddItemToArray(f, cJSON_CreateNumber(fr));
                cJSON_AddItemToArray(
                    mag, cJSON_CreateNumber(m > 0.0 ? 20.0 * log10(m / AC_P_REF) : -400.0));
                cJSON_AddItemToArray(ph, cJSON_CreateNumber(atan2(im, re) * 180.0 / k_pi));
            }
            cJSON_AddStringToObject(r->data, "unit", "dB re 20 uPa/Hz (|integral p e^-iwt dt|)");
            cJSON_AddNumberToObject(r->data, "offset", (double)from);
            cJSON_AddNumberToObject(r->data, "total", (double)total);
            mcp_next_cursor(r->data, "next_cursor", to, total);
        }
    } else if (rc == 0) {
        rc = mcp_fail(r, "quantity must be pressure, velocity or spectrum");
    }
    mcp_world_unlock(c->srv, h);
    return rc;
}

static int t_acoustics_map(McpCall *c, const cJSON *args, McpResult *r) {
    void *h = NULL;
    HemWorld *w = mcp_world_lock(c, args, r, &h);
    if (!w) {
        return -1;
    }
    const char *name = NULL;
    void *st = module_of(w, args, &name, r);
    int rc = st ? 0 : -1;
    const AcConfig *cfg = st ? ac_module_config(st) : NULL;
    const char *mon = mcp_arg_str(args, "monitor");
    int mi = -1;
    for (int i = 0; rc == 0 && i < cfg->nmon; ++i) {
        if (!mon || strcmp(cfg->mon[i].name, mon) == 0) {
            mi = i;
            break;
        }
    }
    if (rc == 0 && mi < 0) {
        rc = mon ? mcp_fail(r, "no monitor '%s'", mon)
                 : mcp_fail(r, "the module has no monitors (add one to its 'monitors')");
    }
    double fidx = 0.0;
    if (rc == 0 && mcp_arg_num(args, "frequency_index", &fidx, r) < 0) {
        rc = -1;
    }
    double *vals = NULL;
    size_t cnt = 0;
    uint32_t dims[3] = {0, 0, 0};
    if (rc == 0 && ac_module_monitor(st, mi, &vals, &cnt, dims) != 0) {
        rc = mcp_fail(r, "the map could not be read");
    }
    if (rc == 0) {
        const AcMonitorDef *d = &cfg->mon[mi];
        const int fi = (int)fidx;
        if (d->dft && (fi < 0 || fi >= d->nfreq)) {
            rc = mcp_fail(r, "frequency_index must be 0 .. %d", d->nfreq - 1);
        }
        const long long total = (long long)dims[0] * dims[1] * dims[2];
        long long from = 0, to = 0;
        if (rc == 0) {
            rc = page_bounds(c, args, total, &from, &to, r);
        }
        if (rc == 0) {
            cJSON_AddStringToObject(r->data, "module", name);
            cJSON_AddStringToObject(r->data, "monitor", d->name);
            cJSON_AddStringToObject(r->data, "kind", d->dft ? "dft" : "spl");
            const double d3[3] = {(double)dims[0], (double)dims[1], (double)dims[2]};
            cJSON_AddItemToObject(r->data, "dims", cJSON_CreateDoubleArray(d3, 3));
            cJSON_AddStringToObject(r->data, "layout",
                                    d->volume ? "x fastest, then y, then z"
                                              : "the plane's first in-plane axis fastest (y for "
                                                "an x plane, z for y, x for z)");
            cJSON *v = cJSON_AddArrayToObject(r->data, "values");
            if (d->dft) {
                cJSON_AddNumberToObject(r->data, "frequency", d->freq[fi]);
                cJSON_AddStringToObject(r->data, "unit", "dB re 20 uPa/Hz; phase in degrees");
                cJSON *ph = cJSON_AddArrayToObject(r->data, "phase");
                for (long long i = from; i < to; ++i) {
                    const double re = vals[2 * ((size_t)i * (size_t)d->nfreq + (size_t)fi)];
                    const double im = vals[2 * ((size_t)i * (size_t)d->nfreq + (size_t)fi) + 1];
                    const double m = sqrt(re * re + im * im);
                    cJSON_AddItemToArray(
                        v, cJSON_CreateNumber(m > 0.0 ? 20.0 * log10(m / AC_P_REF) : -400.0));
                    cJSON_AddItemToArray(ph, cJSON_CreateNumber(atan2(im, re) * 180.0 / k_pi));
                }
            } else {
                cJSON_AddStringToObject(r->data, "unit", "dB re 20 uPa (Leq)");
                for (long long i = from; i < to; ++i) {
                    cJSON_AddItemToArray(v, cJSON_CreateNumber(vals[i]));
                }
            }
            cJSON_AddNumberToObject(r->data, "offset", (double)from);
            cJSON_AddNumberToObject(r->data, "total", (double)total);
            mcp_next_cursor(r->data, "next_cursor", to, total);
        }
    }
    free(vals);
    mcp_world_unlock(c->srv, h);
    return rc;
}

static void metrics_json(cJSON *o, const AcRoomMetrics *m) {
    add_num(o, "edt", m->edt);
    add_num(o, "t20", m->t20);
    add_num(o, "t30", m->t30);
    add_num(o, "rt60", isfinite(m->t30) ? m->t30 : m->t20);
    add_num(o, "c50", m->c50);
    add_num(o, "c80", m->c80);
    add_num(o, "d50", m->d50);
    add_num(o, "centre_time", m->ts);
    add_num(o, "decay_range_db", m->range);
    add_num(o, "onset", m->onset);
}

static int t_acoustics_room(McpCall *c, const cJSON *args, McpResult *r) {
    void *h = NULL;
    HemWorld *w = mcp_world_lock(c, args, r, &h);
    if (!w) {
        return -1;
    }
    const char *name = NULL;
    void *st = module_of(w, args, &name, r);
    int rc = st ? 0 : -1;
    const int pi = rc == 0 ? probe_of(st, args, r) : -1;
    rc = pi < 0 ? -1 : rc;
    double frac = 1.0;
    if (rc == 0 && mcp_arg_num(args, "fraction", &frac, r) < 0) {
        rc = -1;
    }
    if (rc == 0) {
        size_t n = 0;
        double dt = 0.0;
        const double *s = ac_module_probe_series(st, pi, &n, &dt);
        cJSON_AddStringToObject(r->data, "module", name);
        cJSON_AddStringToObject(r->data, "probe", ac_module_config(st)->probe[pi].name);
        AcRoomMetrics bb;
        if (ac_room_metrics(s, n, dt, 0.0, 1, &bb) != 0) {
            rc = mcp_fail(r, "the probe has no response yet (run the world first)");
        } else {
            metrics_json(cJSON_AddObjectToObject(r->data, "broadband"), &bb);
            const cJSON *bands = cJSON_GetObjectItemCaseSensitive(args, "bands");
            static const double k_oct[] = {63, 125, 250, 500, 1000, 2000, 4000, 8000};
            cJSON *arr = cJSON_AddArrayToObject(r->data, "bands");
            const int nb = cJSON_IsArray(bands) ? cJSON_GetArraySize(bands) : 8;
            for (int b = 0; b < nb && b < 64; ++b) {
                const cJSON *bv = cJSON_IsArray(bands) ? cJSON_GetArrayItem(bands, b) : NULL;
                const double fc = bv ? (cJSON_IsNumber(bv) ? bv->valuedouble : 0.0) : k_oct[b];
                AcRoomMetrics m;
                if (!(fc > 0.0) || ac_room_metrics(s, n, dt, fc, (int)frac, &m) != 0) {
                    continue; /* above the Nyquist frequency of the time step */
                }
                cJSON *o = cJSON_CreateObject();
                cJSON_AddNumberToObject(o, "centre", fc);
                cJSON_AddNumberToObject(o, "midband", m.midband);
                cJSON_AddNumberToObject(o, "lo", m.lo);
                cJSON_AddNumberToObject(o, "hi", m.hi);
                metrics_json(o, &m);
                cJSON_AddItemToArray(arr, o);
            }
            /* the classical predictions, when the room's size and absorption are given */
            double V = 0.0, S = 0.0, alpha = 0.0;
            if (mcp_arg_num(args, "volume", &V, r) < 0 || mcp_arg_num(args, "surface", &S, r) < 0 ||
                mcp_arg_num(args, "absorption", &alpha, r) < 0) {
                rc = -1;
            } else if (V > 0.0 && S > 0.0 && alpha > 0.0) {
                AcReport rep;
                memset(&rep, 0, sizeof rep);
                ac_module_report(st, &rep);
                cJSON *pr = cJSON_AddObjectToObject(r->data, "prediction");
                cJSON_AddNumberToObject(pr, "sabine", ac_sabine(V, S, alpha, rep.c_min, 0.0));
                cJSON_AddNumberToObject(pr, "eyring", ac_eyring(V, S, alpha, rep.c_min, 0.0));
            }
        }
    }
    mcp_world_unlock(c->srv, h);
    return rc;
}

static int t_acoustics_auralise(McpCall *c, const cJSON *args, McpResult *r) {
    void *h = NULL;
    HemWorld *w = mcp_world_lock(c, args, r, &h);
    if (!w) {
        return -1;
    }
    const char *name = NULL;
    void *st = module_of(w, args, &name, r);
    int rc = st ? 0 : -1;
    const int pi = rc == 0 ? probe_of(st, args, r) : -1;
    rc = pi < 0 ? -1 : rc;
    double rate = 48000.0, full_scale = 0.0;
    char out[MCP_PATH_MAX], dry_path[MCP_PATH_MAX];
    if (rc == 0 && (mcp_arg_num(args, "rate", &rate, r) < 0 ||
                    mcp_arg_num(args, "full_scale", &full_scale, r) < 0)) {
        rc = -1;
    }
    if (rc == 0 && (!(rate >= 8000.0) || rate > 384000.0)) {
        rc = mcp_fail(r, "rate must be 8000 .. 384000 Hz");
    }
    if (rc == 0 &&
        mcp_out_path(c->srv, mcp_arg_str(args, "path"), "listener.wav", out, sizeof out, r) != 0) {
        rc = -1;
    }
    const char *dry = mcp_arg_str(args, "dry");
    if (rc == 0 && dry && mcp_path(c->srv, dry, dry_path, sizeof dry_path, r) != 0) {
        rc = -1;
    }
    float *dry_s = NULL;
    size_t dry_n = 0;
    double dry_rate = 0.0;
    char err[512] = "";
    if (rc == 0 && dry &&
        ac_wav_read(dry_path, 0, &dry_s, &dry_n, &dry_rate, err, sizeof err) != 0) {
        rc = mcp_fail(r, "%s", err);
    }
    double *y = NULL;
    size_t ny = 0;
    if (rc == 0) {
        size_t n = 0;
        double dt = 0.0;
        const double *s = ac_module_probe_series(st, pi, &n, &dt);
        if (n == 0) {
            rc = mcp_fail(r, "the probe has no samples yet (run the world first)");
        } else if (ac_auralise(s, n, dt, rate, dry_s, dry_n, dry_rate, &y, &ny, err, sizeof err) !=
                   0) {
            rc = mcp_fail(r, "%s", err);
        }
    }
    if (rc == 0) {
        double peak = 0.0;
        for (size_t i = 0; i < ny; ++i) {
            peak = fmax(peak, fabs(y[i]));
        }
        /* full_scale: the value of 1.0 in the file (calibrated); 0: the peak at -1 dBFS */
        const double scale =
            full_scale > 0.0 ? 1.0 / full_scale : (peak > 0.0 ? 0.891 / peak : 1.0);
        float *f = (float *)malloc((ny ? ny : 1) * sizeof(float));
        if (!f) {
            rc = mcp_fail(r, "out of memory");
        } else {
            for (size_t i = 0; i < ny; ++i) {
                f[i] = (float)(y[i] * scale);
            }
            if (ac_wav_write(out, f, ny, 1, rate, mcp_arg_bool(args, "pcm16", 0), err,
                             sizeof err) != 0) {
                rc = mcp_fail(r, "%s", err);
            } else {
                cJSON_AddStringToObject(r->data, "path", out);
                cJSON_AddNumberToObject(r->data, "samples", (double)ny);
                cJSON_AddNumberToObject(r->data, "rate", rate);
                cJSON_AddNumberToObject(r->data, "seconds", (double)ny / rate);
                cJSON_AddNumberToObject(r->data, "full_scale", 1.0 / scale);
                cJSON_AddBoolToObject(r->data, "convolved", dry_s != NULL);
                mcp_add_file_link(r, out, "audio/wav", "the listener's sound");
            }
            free(f);
        }
    }
    free(y);
    free(dry_s);
    mcp_world_unlock(c->srv, h);
    return rc;
}

const McpTool mcp_tools_acoustics[] = {
    {"acoustics_setup", "Set up acoustics",
     "Give an object (its region follows its bounds; 'cell' when new) or an existing region an "
     "acoustics module in one undoable step: options (module.acoustics: background "
     "('environment', a material, 'none'), temperature_source, air_absorption, humidity, "
     "courant, device, boundaries [{where, type: rigid|soft|impedance|absorption|cpml|"
     "symmetry|periodic, ...}], sources [{kind: monopole|dipole|piston|plane|pressure, "
     "position|entity, signal, frequency, flow|force|velocity|pressure, ...}], probes [{name, "
     "position, velocity}], monitors [{name, kind: dft|spl, extent, axis, position, "
     "frequencies}]; null removes one), and with temperature_from a coupling of another "
     "module's temperature (heat.T) so the speed of sound follows c(T). world_schema id "
     "module.acoustics has every key with units and ranges; world_open then runs it.",
     "{'type':'object','properties':{" SCENE_P ",'entity':{'type':'string','description':"
     "'Object to fill with sound (a room, an enclosure)'},'region':{'type':'string',"
     "'description':'Existing region (or the object region name)'},'name':{'type':'string',"
     "'description':'Module name (default acoustics)'},'cell':{'description':'Cell size, m "
     "(number or [x,y,z])'},'options':{'type':'object','description':'module.acoustics "
     "options'},'temperature_from':{'type':'string','description':'module.field in K, e.g. "
     "heat.T'}}}",
     MCP_DESTRUCTIVE, t_acoustics_setup},
    {"acoustics_report", "Acoustics report",
     "For each acoustics module of an open world (or the one named): device, cells, time, "
     "time step and sample rate, pressure and sound-speed ranges, temperatures, the energy "
     "budget (stored, put in by sources, lost to walls and absorption), its probes (samples "
     "recorded), monitors and sources, and the grid with the highest frequency it resolves "
     "at 10 cells per wavelength.",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P "}}", MCP_READ_ONLY | MCP_IDEMPOTENT,
     t_acoustics_report},
    {"acoustics_probe", "Acoustics probe",
     "A probe's recording a page at a time (follow next_cursor): quantity pressure (Pa, every "
     "step: an impulse response when the source is an impulse), velocity (m/s, 3 components, "
     "when the probe records it) or spectrum (level in dB re 20 uPa/Hz and phase of the "
     "Fourier transform from f_min to f_max at `points` frequencies). every: keep every n-th "
     "sample.",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P ",'probe':{'type':'string'},"
     "'quantity':{'type':'string','enum':['pressure','velocity','spectrum']},'every':{'type':"
     "'integer','minimum':1},'f_min':{'type':'number'},'f_max':{'type':'number'},'points':{"
     "'type':'integer','minimum':2}," PAGE_P "}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_acoustics_probe},
    {"acoustics_map", "Acoustics map",
     "A monitor's map a page at a time: spl maps give the equivalent level Leq (dB re 20 uPa) "
     "per cell over the monitor's time window; dft maps give the level (dB re 20 uPa/Hz) and "
     "phase of the pressure at one of their frequencies (frequency_index). SPL of the whole "
     "region is also the field module.spl (world_field).",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P ",'monitor':{'type':'string'},"
     "'frequency_index':{'type':'integer','minimum':0}," PAGE_P "}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_acoustics_map},
    {"acoustics_room", "Room acoustics",
     "Room acoustics of a probe's impulse response (ISO 3382-1): onset, EDT, T20, T30 (RT60), "
     "C50, C80, D50 and centre time, broadband and per octave (fraction 1) or third-octave "
     "(fraction 3) band (bands: centre frequencies; default 63 Hz to 8 kHz up to the time "
     "step's Nyquist frequency). With volume (m^3), surface (m^2) and absorption (mean "
     "random-incidence coefficient) it adds Sabine's and Eyring's reverberation times.",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P ",'probe':{'type':'string'},"
     "'fraction':{'type':'integer','enum':[1,3]},'bands':{'type':'array','items':{'type':"
     "'number'}},'volume':{'type':'number'},'surface':{'type':'number'},'absorption':{'type':"
     "'number'}}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_acoustics_room},
    {"acoustics_auralise", "Auralise",
     "Write what a listener hears as a WAV file: the probe's pressure resampled to `rate` "
     "(band-limited), or, with `dry` (a WAV recording), the recording convolved with the "
     "probe's response (run the world with an impulse source for that). full_scale: the "
     "pressure that is 1.0 in the file (calibrated); without it the peak is at -1 dBFS. "
     "pcm16: 16-bit PCM instead of 32-bit float. Paths are relative to the output folder.",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P ",'probe':{'type':'string'},"
     "'path':{'type':'string'},'rate':{'type':'number'},'dry':{'type':'string'},"
     "'full_scale':{'type':'number'},'pcm16':{'type':'boolean'}}}",
     MCP_FILES, t_acoustics_auralise},
};

const int mcp_tools_acoustics_count =
    (int)(sizeof mcp_tools_acoustics / sizeof mcp_tools_acoustics[0]);
