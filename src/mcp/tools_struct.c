/*
 * MCP tools of the structures module: set it up through the document operator, and read its
 * results from an open world (world_open / world_run): a report (displacement, stress, energy,
 * solver iterations, natural frequencies), probe series a page at a time, any quantity on a
 * plane through the region a page at a time, and the modes of a modal analysis (with the one
 * the fields show). Options themselves are edited like every other option (prop_set,
 * world_schema).
 */
#include "mcp/internal.h"

#include "struct/struct.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCENE_P  "'scene':{'type':'string','description':'Scene id (default: the most recent)'}"
#define WORLD_P  "'world':{'type':'integer','description':'World id (default: the most recent)'}"
#define MODULE_P "'module':{'type':'string','description':'Structures module (default: the first)'}"
#define PAGE_P                                                                                     \
    "'cursor':{'type':'string','description':'next_cursor of the last page'},'limit':{'type':"     \
    "'integer','minimum':1,'description':'Values per page (default and most: the server page "     \
    "size)'}"

static const char *const k_analysis[] = {"dynamic", "static", "modal"};

static int t_struct_setup(McpCall *c, const cJSON *args, McpResult *r) {
    cJSON *params = cJSON_Duplicate(args, 1);
    cJSON_DeleteItemFromObjectCaseSensitive(params, "scene");
    cJSON *calls = cJSON_CreateArray();
    cJSON *one = cJSON_CreateObject();
    cJSON_AddStringToObject(one, "op", "struct.setup");
    cJSON_AddItemToObject(one, "params", params);
    cJSON_AddItemToArray(calls, one);
    const int rc = mcp_run_ops(c, mcp_arg_str(args, "scene"), calls, "structures", r);
    cJSON_Delete(calls);
    return rc;
}

/* The structures module of an open world named by args.module (the first when absent). */
static void *module_of(HemWorld *w, const cJSON *args, const char **name, McpResult *r) {
    const char *want = mcp_arg_str(args, "module");
    for (int m = 0; m < hem_world_module_count(w); ++m) {
        const char *nm = NULL;
        void *st = sm_world_module(w, m, &nm);
        if (st && (!want || strcmp(want, nm) == 0)) {
            *name = nm;
            return st;
        }
    }
    if (want) {
        mcp_fail(r, "no structures module '%s' in this world", want);
    } else {
        mcp_fail(r, "this world has no structures module (struct_setup adds one)");
    }
    return NULL;
}

static void add_num(cJSON *o, const char *key, double v) {
    if (isfinite(v)) {
        cJSON_AddNumberToObject(o, key, v);
    } else {
        cJSON_AddNullToObject(o, key);
    }
}

/* The largest value of a one-component field of module `name` (0 when it has none). */
static double field_max(HemWorld *w, const char *name, const char *field) {
    char fname[160];
    snprintf(fname, sizeof fname, "%s.%s", name, field);
    const int fi = hem_world_find_field(w, fname);
    HemFieldInfo info;
    memset(&info, 0, sizeof info);
    if (fi < 0 || hem_world_field_info(w, fi, &info) != 0) {
        return 0.0;
    }
    const float *d = hem_world_field_data(w, fi);
    double big = 0.0;
    for (size_t i = 0; d && i < info.values; ++i) {
        big = fmax(big, (double)d[i]);
    }
    return big;
}

static cJSON *modes_json(const SmModes *md) {
    cJSON *arr = cJSON_CreateArray();
    for (int i = 0; md && i < md->count; ++i) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "mode", i + 1);
        add_num(o, "frequency", md->freq[i]);
        cJSON_AddItemToObject(o, "participation",
                              cJSON_CreateDoubleArray(md->participation + 3 * i, 3));
        cJSON_AddItemToObject(o, "effective_mass",
                              cJSON_CreateDoubleArray(md->effective_mass + 3 * i, 3));
        double frac[3];
        for (int k = 0; k < 3; ++k) {
            frac[k] =
                md->total_mass[k] > 0.0 ? md->effective_mass[3 * i + k] / md->total_mass[k] : 0.0;
        }
        cJSON_AddItemToObject(o, "mass_fraction", cJSON_CreateDoubleArray(frac, 3));
        cJSON_AddItemToArray(arr, o);
    }
    return arr;
}

static cJSON *module_report(HemWorld *w, void *st, const char *name) {
    SmReport rep;
    memset(&rep, 0, sizeof rep);
    if (sm_module_report(st, &rep) != 0) {
        return NULL;
    }
    const SmConfig *cfg = sm_module_config(st);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "name", name);
    cJSON_AddStringToObject(o, "analysis", k_analysis[rep.analysis]);
    cJSON_AddStringToObject(o, "device", rep.on_gpu ? "gpu" : "cpu");
    cJSON_AddBoolToObject(o, "on_gpu", rep.on_gpu);
    cJSON_AddNumberToObject(o, "solid_cells", rep.active);
    add_num(o, "u_max", rep.u_max);
    add_num(o, "vm_max", rep.vm_max);
    add_num(o, "yield_ratio_max", field_max(w, name, "yield_ratio"));
    if (rep.analysis == SM_DYNAMIC) {
        cJSON_AddNumberToObject(o, "time", rep.time);
        cJSON_AddNumberToObject(o, "time_step", rep.dt);
        cJSON_AddNumberToObject(o, "steps", (double)rep.steps);
        add_num(o, "v_max", rep.v_max);
        cJSON_AddNumberToObject(o, "cp_max", rep.cp_max);
        cJSON_AddNumberToObject(o, "cs_min", rep.cs_min);
        cJSON_AddNumberToObject(o, "sources", rep.nsrc);
        cJSON_AddNumberToObject(o, "samples", (double)rep.samples);
    } else {
        cJSON_AddNumberToObject(o, "solves", (double)rep.steps);
        cJSON *cg = cJSON_AddObjectToObject(o, "solver");
        cJSON_AddNumberToObject(cg, "iterations", rep.iterations);
        add_num(cg, "residual", rep.residual);
        if (cfg) {
            cJSON_AddNumberToObject(cg, "tolerance", cfg->tolerance);
        }
    }
    if (rep.analysis != SM_MODAL) {
        cJSON *e = cJSON_AddObjectToObject(o, "energy");
        cJSON_AddNumberToObject(e, "stored", rep.energy_stored);
        cJSON_AddNumberToObject(e, "put_in", rep.energy_in);
        cJSON_AddNumberToObject(e, "lost", rep.energy_lost);
    }
    if (rep.analysis == SM_MODAL) {
        const SmModes *md = sm_module_modes(st);
        cJSON *mo = cJSON_AddObjectToObject(o, "modal");
        cJSON_AddItemToObject(mo, "modes", modes_json(md));
        if (md) {
            cJSON_AddItemToObject(mo, "total_mass", cJSON_CreateDoubleArray(md->total_mass, 3));
            cJSON_AddNumberToObject(mo, "subspace_iterations", md->iterations);
            cJSON_AddBoolToObject(mo, "converged", md->converged);
            cJSON_AddNumberToObject(mo, "cg_iterations", (double)md->cg_iterations);
            cJSON_AddStringToObject(mo, "linear_solver", md->direct ? "banded_cholesky" : "pcg");
        }
        if (cfg) {
            cJSON_AddNumberToObject(mo, "mode_shown", cfg->mode_shown);
        }
    }
    cJSON *probes = cJSON_AddArrayToObject(o, "probes");
    for (int i = 0; cfg && i < cfg->nprobe; ++i) {
        cJSON *pr = cJSON_CreateObject();
        cJSON_AddStringToObject(pr, "name", cfg->probe[i].name);
        cJSON_AddItemToObject(pr, "position", cJSON_CreateDoubleArray(cfg->probe[i].pos, 3));
        cJSON_AddItemToArray(probes, pr);
    }
    return o;
}

static int t_struct_report(McpCall *c, const cJSON *args, McpResult *r) {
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
        void *st = sm_world_module(w, m, &name);
        if (!st || (want && strcmp(want, name) != 0)) {
            continue;
        }
        cJSON *o = module_report(w, st, name);
        if (o) {
            cJSON_AddItemToArray(arr, o);
            rc = 0;
        }
    }
    if (rc != 0 && want) {
        mcp_fail(r, "no structures module '%s' in this world (or it has not run yet)", want);
    } else if (rc != 0) {
        mcp_fail(r, "this world has no structures module that has run (struct_setup adds one, "
                    "world_run runs it)");
    }
    mcp_world_unlock(c->srv, h);
    return rc;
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

/* A probe's velocity and displacement a page at a time. */
static int t_struct_series(McpCall *c, const cJSON *args, McpResult *r) {
    void *h = NULL;
    HemWorld *w = mcp_world_lock(c, args, r, &h);
    if (!w) {
        return -1;
    }
    const char *name = NULL;
    void *st = module_of(w, args, &name, r);
    int rc = st ? 0 : -1;
    const SmConfig *cfg = st ? sm_module_config(st) : NULL;
    const char *probe = mcp_arg_str(args, "probe");
    const char *qty = mcp_arg_str(args, "quantity");
    qty = qty ? qty : "both";
    const int first = strcmp(qty, "displacement") == 0 ? 3 : 0;
    const int width = strcmp(qty, "both") == 0 ? 6 : 3;
    if (rc == 0 && strcmp(qty, "both") != 0 && strcmp(qty, "velocity") != 0 &&
        strcmp(qty, "displacement") != 0) {
        rc = mcp_fail(r, "quantity is velocity, displacement or both, not '%s'", qty);
    }
    if (rc == 0 && cfg->analysis != SM_DYNAMIC) {
        rc = mcp_fail(r, "probes record in the dynamic analysis; this module's is %s",
                      k_analysis[cfg->analysis]);
    }
    if (rc == 0 && cfg->nprobe == 0) {
        rc = mcp_fail(r, "the module has no probes (add one to its 'probes')");
    }
    const int k = rc == 0 ? (probe ? sm_module_probe_find(st, probe) : 0) : -1;
    if (rc == 0 && k < 0) {
        rc = mcp_fail(r, "no probe '%s'", probe);
    }
    size_t n = 0;
    double dt = 0.0;
    const double *vals = rc == 0 ? sm_module_probe_series(st, k, &n, &dt) : NULL;
    double every = 1.0;
    if (rc == 0 && mcp_arg_num(args, "every", &every, r) < 0) {
        rc = -1;
    }
    const long long step = every < 1.0 ? 1 : (long long)every;
    const long long total = rc == 0 ? ((long long)n + step - 1) / step : 0;
    long long from = 0, to = 0;
    if (rc == 0) {
        rc = page_bounds(c, args, total, &from, &to, r);
    }
    if (rc == 0) {
        cJSON_AddStringToObject(r->data, "module", name);
        cJSON_AddStringToObject(r->data, "probe", cfg->probe[k].name);
        cJSON_AddStringToObject(r->data, "quantity", qty);
        cJSON_AddStringToObject(r->data, "columns",
                                width == 6   ? "time (s), vx, vy, vz (m/s), ux, uy, uz (m)"
                                : first == 0 ? "time (s), vx, vy, vz (m/s)"
                                             : "time (s), ux, uy, uz (m)");
        cJSON_AddNumberToObject(r->data, "time_step", dt);
        cJSON_AddNumberToObject(r->data, "every", (double)step);
        cJSON *rows = cJSON_AddArrayToObject(r->data, "rows");
        for (long long i = from; vals && i < to; ++i) {
            const size_t s = (size_t)(i * step);
            double row[7];
            row[0] = (double)(s + 1) * dt;
            for (int j = 0; j < width; ++j) {
                row[1 + j] = vals[6 * s + (size_t)(first + j)];
            }
            cJSON_AddItemToArray(rows, cJSON_CreateDoubleArray(row, 1 + width));
        }
        cJSON_AddNumberToObject(r->data, "offset", (double)from);
        cJSON_AddNumberToObject(r->data, "total", (double)total);
        mcp_next_cursor(r->data, "next_cursor", to, total);
    }
    mcp_world_unlock(c->srv, h);
    return rc;
}

/* A quantity: the module's field and which component (-1: the magnitude of a vector). */
typedef struct SliceQty {
    const char *name, *field;
    int comp;
} SliceQty;

static const SliceQty k_qty[] = {
    {"u", "u", -1},
    {"ux", "u", 0},
    {"uy", "u", 1},
    {"uz", "u", 2},
    {"v", "v", -1},
    {"vx", "v", 0},
    {"vy", "v", 1},
    {"vz", "v", 2},
    {"sxx", "stress", 0},
    {"syy", "stress", 1},
    {"szz", "stress", 2},
    {"syz", "stress", 3},
    {"sxz", "stress", 4},
    {"sxy", "stress", 5},
    {"von_mises", "von_mises", 0},
    {"yield_ratio", "yield_ratio", 0},
};

/* One quantity on a plane of cells, a page of values at a time. */
static int t_struct_slice(McpCall *c, const cJSON *args, McpResult *r) {
    void *h = NULL;
    HemWorld *w = mcp_world_lock(c, args, r, &h);
    if (!w) {
        return -1;
    }
    const char *name = NULL;
    void *st = module_of(w, args, &name, r);
    int rc = st ? 0 : -1;
    const char *qname = mcp_arg_str(args, "quantity");
    qname = qname ? qname : "von_mises";
    const SliceQty *q = NULL;
    for (size_t i = 0; i < sizeof k_qty / sizeof k_qty[0]; ++i) {
        if (strcmp(k_qty[i].name, qname) == 0) {
            q = &k_qty[i];
        }
    }
    if (rc == 0 && !q) {
        rc = mcp_fail(r,
                      "no quantity '%s': u, ux, uy, uz (m), v, vx, vy, vz (m/s), sxx, syy, szz, "
                      "syz, sxz, sxy, von_mises (Pa) or yield_ratio",
                      qname);
    }
    const char *ax = mcp_arg_str(args, "axis");
    const int axis = ax && strcmp(ax, "x") == 0 ? 0 : ax && strcmp(ax, "y") == 0 ? 1 : 2;
    double pos = 0.0;
    int have_pos = rc == 0 ? mcp_arg_num(args, "position", &pos, r) : 0;
    if (have_pos < 0) {
        rc = -1;
    }
    char fname[160];
    snprintf(fname, sizeof fname, "%s.%s", name ? name : "", q ? q->field : "");
    const int fi = rc == 0 ? hem_world_find_field(w, fname) : -1;
    HemFieldInfo info;
    memset(&info, 0, sizeof info);
    if (rc == 0 && (fi < 0 || hem_world_field_info(w, fi, &info) != 0)) {
        rc = mcp_fail(r, "the module has no field %s", fname);
    }
    const HemGridSpec *g = rc == 0 ? hem_world_region_grid(w, info.region) : NULL;
    const float *d = rc == 0 ? hem_world_field_data(w, fi) : NULL;
    if (rc == 0 && (!g || !d)) {
        rc = mcp_fail(r, "the module's fields are not ready (world_run first)");
    }
    long layer = 0;
    if (rc == 0) {
        const double f = have_pos ? floor((pos - g->origin[axis]) / g->cell[axis])
                                  : floor(0.5 * (double)g->n[axis]);
        layer = f < 0.0 ? 0 : f > (double)g->n[axis] - 1.0 ? (long)g->n[axis] - 1 : (long)f;
    }
    const int a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
    const long long total = rc == 0 ? (long long)g->n[a1] * (long long)g->n[a2] : 0;
    long long from = 0, to = 0;
    if (rc == 0) {
        rc = page_bounds(c, args, total, &from, &to, r);
    }
    if (rc == 0) {
        const size_t nc = (size_t)g->n[0] * g->n[1] * g->n[2];
        cJSON_AddStringToObject(r->data, "module", name);
        cJSON_AddStringToObject(r->data, "quantity", qname);
        cJSON_AddStringToObject(r->data, "unit", info.unit);
        cJSON_AddStringToObject(r->data, "axis", axis == 0 ? "x" : axis == 1 ? "y" : "z");
        cJSON_AddNumberToObject(r->data, "position",
                                g->origin[axis] + ((double)layer + 0.5) * g->cell[axis]);
        const double dims[2] = {(double)g->n[a1], (double)g->n[a2]};
        cJSON_AddItemToObject(r->data, "dims", cJSON_CreateDoubleArray(dims, 2));
        cJSON_AddStringToObject(r->data, "order",
                                "value i is at (i mod dims[0], i div dims[0]) along the plane's "
                                "two axes, the first after the normal (x: y then z; y: z then x; "
                                "z: x then y)");
        double lo = INFINITY, hi = -INFINITY;
        cJSON *vals = cJSON_AddArrayToObject(r->data, "values");
        for (long long i = from; i < to; ++i) {
            size_t idx[3];
            idx[axis] = (size_t)layer;
            idx[a1] = (size_t)(i % (long long)g->n[a1]);
            idx[a2] = (size_t)(i / (long long)g->n[a1]);
            const size_t p = idx[0] + (size_t)g->n[0] * (idx[1] + (size_t)g->n[1] * idx[2]);
            double v;
            if (q->comp < 0) {
                const double x = d[p], y = d[nc + p], z = d[2 * nc + p];
                v = sqrt(x * x + y * y + z * z);
            } else {
                v = d[(size_t)q->comp * nc + p];
            }
            lo = fmin(lo, v);
            hi = fmax(hi, v);
            cJSON_AddItemToArray(vals, cJSON_CreateNumber(v));
        }
        add_num(r->data, "page_min", lo);
        add_num(r->data, "page_max", hi);
        cJSON_AddNumberToObject(r->data, "offset", (double)from);
        cJSON_AddNumberToObject(r->data, "total", (double)total);
        mcp_next_cursor(r->data, "next_cursor", to, total);
    }
    mcp_world_unlock(c->srv, h);
    return rc;
}

/* The modes of a modal analysis; with `show`, that mode into the fields now and into the
 * scene's mode_shown (one undo step), so the next world built from the scene shows it too. */
static int t_struct_modes(McpCall *c, const cJSON *args, McpResult *r) {
    void *h = NULL;
    HemWorld *w = mcp_world_lock(c, args, r, &h);
    if (!w) {
        return -1;
    }
    const char *name = NULL;
    void *st = module_of(w, args, &name, r);
    int rc = st ? 0 : -1;
    const SmConfig *cfg = st ? sm_module_config(st) : NULL;
    if (rc == 0 && cfg->analysis != SM_MODAL) {
        rc = mcp_fail(r, "the module's analysis is %s, not modal (set analysis: modal)",
                      k_analysis[cfg->analysis]);
    }
    const SmModes *md = rc == 0 ? sm_module_modes(st) : NULL;
    if (rc == 0 && !md) {
        rc = mcp_fail(r, "no modes yet (world_run solves them)");
    }
    double show = 0.0;
    const int have_show = rc == 0 ? mcp_arg_num(args, "show", &show, r) : 0;
    if (have_show < 0) {
        rc = -1;
    }
    if (rc == 0 && have_show > 0 &&
        (show != floor(show) || show < 1.0 || show > (double)md->count)) {
        rc = mcp_fail(r, "show: a mode from 1 to %d", md->count);
    }
    if (rc == 0 && have_show > 0 && sm_module_show_mode(st, (int)show) != 0) {
        rc = mcp_fail(r, "could not show mode %d", (int)show);
    }
    cJSON *list = NULL;
    char module[HEM_NAME_MAX] = "", scene[64] = "";
    int shown = 0;
    if (rc == 0) {
        list = modes_json(md);
        shown = cfg->mode_shown;
        snprintf(module, sizeof module, "%s", name);
        const char *sid = mcp_world_scene(h);
        snprintf(scene, sizeof scene, "%s", sid ? sid : "");
        cJSON *tot = cJSON_CreateDoubleArray(md->total_mass, 3);
        cJSON_AddItemToObject(r->data, "total_mass", tot);
        cJSON_AddBoolToObject(r->data, "converged", md->converged);
    }
    mcp_world_unlock(c->srv, h);
    if (rc == 0 && have_show > 0) {
        /* the document: one undo step, checked against the option */
        const char *want_scene = mcp_arg_str(args, "scene");
        char path[192];
        snprintf(path, sizeof path, "physics/%s/mode_shown", module);
        cJSON *calls = cJSON_CreateArray();
        cJSON *one = cJSON_CreateObject();
        cJSON_AddStringToObject(one, "op", "property.set");
        cJSON *params = cJSON_AddObjectToObject(one, "params");
        cJSON_AddStringToObject(params, "path", path);
        cJSON_AddNumberToObject(params, "value", (double)shown);
        cJSON_AddItemToArray(calls, one);
        rc = mcp_run_ops(c, want_scene ? want_scene : scene, calls, "mode shown", r);
        cJSON_Delete(calls);
    }
    if (rc == 0) {
        cJSON_AddStringToObject(r->data, "module", module);
        cJSON_AddNumberToObject(r->data, "mode_shown", shown);
        cJSON_AddItemToObject(r->data, "modes", list);
    } else {
        cJSON_Delete(list);
    }
    return rc;
}

const McpTool mcp_tools_struct[] = {
    {"struct_setup", "Set up structures",
     "Give an object (its region follows its bounds; 'cell' when new) or an existing region a "
     "structures module in one undoable step: options (module.struct: analysis "
     "dynamic|static|modal, background (a material with a mechanical group, or 'none'), "
     "device auto|cpu|gpu, courant, attenuation, boundaries [{where: xmin..zmax|all|object, "
     "entity, type: free|fixed|symmetry|cpml, cells}], sources [{kind: "
     "force|explosion|moment_tensor|transducer|plane, position, signal, frequency, ...}], "
     "probes [{name, position}], loads [{kind: force|pressure|traction, where, entity, "
     "position, direction, amount}], gravity none|environment|standard, temperature_source, "
     "reference_temperature, tolerance, modes, mode_shown, mode_scale; null removes one), and "
     "with temperature_from another module's temperature (heat.T) coupled in for thermal "
     "stress. world_schema id module.struct has every key with units and ranges; world_open "
     "then runs it.",
     "{'type':'object','properties':{" SCENE_P ",'entity':{'type':'string','description':"
     "'Object to give structures (a bracket, a beam, the ground)'},'region':{'type':'string',"
     "'description':'Existing region (or the object region name)'},'name':{'type':'string',"
     "'description':'Module name (default struct)'},'cell':{'description':'Cell size, m (a "
     "number: the cells are cubes)'},'options':{'type':'object','description':'module.struct "
     "options'},'temperature_from':{'type':'string','description':'A temperature field to "
     "couple in, e.g. heat.T'}}}",
     MCP_DESTRUCTIVE, t_struct_setup},
    {"struct_report", "Structures report",
     "For each structures module of an open world (or the one named): analysis, device, solid "
     "cells, the largest displacement (u_max, m), von Mises stress (vm_max, Pa) and yield "
     "ratio; dynamic: time, time step, steps, fastest P and slowest S speed, the energy budget "
     "(stored, put in, lost); static: solves, conjugate-gradient iterations and residual, the "
     "energy budget; modal: each mode's frequency, participation factors, effective masses and "
     "mass fractions along x, y, z, the solver's iterations; probes.",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P "}}", MCP_READ_ONLY | MCP_IDEMPOTENT,
     t_struct_report},
    {"struct_series", "Structures series",
     "A probe's recording (dynamic analysis) a page at a time (follow next_cursor), one row per "
     "step with its time: velocity (m/s), displacement (m) or both (default). every: keep every "
     "n-th sample.",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P ",'probe':{'type':'string'},"
     "'quantity':{'type':'string','enum':['both','velocity','displacement']},'every':{'type':"
     "'integer','minimum':1}," PAGE_P "}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_struct_series},
    {"struct_slice", "Structures slice",
     "One quantity on a plane of cells a page at a time: u (displacement magnitude), ux, uy, uz "
     "(m), v, vx, vy, vz (m/s), sxx, syy, szz, syz, sxz, sxy, von_mises (Pa, the default) or "
     "yield_ratio; axis x|y|z and position (m; default the middle). The whole field is also "
     "world_field_read.",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P ",'quantity':{'type':'string'},"
     "'axis':{'type':'string','enum':['x','y','z']},'position':{'type':'number'}," PAGE_P "}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_struct_slice},
    {"struct_modes", "Structures modes",
     "The natural frequencies of a modal analysis with each mode's participation factors, "
     "effective masses and mass fractions; show: put that mode's shape in the fields now and "
     "set the scene's mode_shown (one undo step) so later worlds show it too.",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P ",'show':{'type':'integer',"
     "'minimum':1,'description':'Mode to show (1: the lowest)'}," SCENE_P "}}",
     MCP_DESTRUCTIVE, t_struct_modes},
};

const int mcp_tools_struct_count = (int)(sizeof mcp_tools_struct / sizeof mcp_tools_struct[0]);
