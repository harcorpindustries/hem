/*
 * MCP tools of the fluid module: set it up through the document operator, and read its results
 * from an open world (world_open / world_run): a report (forces with drag, lift and Strouhal
 * number, flow rates, the mass, energy and heat budgets, stability), probe and force series a
 * page at a time, and any quantity on a plane through the region a page at a time. Options
 * themselves are edited like every other option (prop_set, world_schema).
 */
#include "mcp/internal.h"

#include "fluid/fluid.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCENE_P  "'scene':{'type':'string','description':'Scene id (default: the most recent)'}"
#define WORLD_P  "'world':{'type':'integer','description':'World id (default: the most recent)'}"
#define MODULE_P "'module':{'type':'string','description':'Fluid module (default: the first)'}"
#define PAGE_P                                                                                     \
    "'cursor':{'type':'string','description':'next_cursor of the last page'},'limit':{'type':"     \
    "'integer','minimum':1,'description':'Values per page (default and most: the server page "     \
    "size)'}"

static int t_fluid_setup(McpCall *c, const cJSON *args, McpResult *r) {
    cJSON *params = cJSON_Duplicate(args, 1);
    cJSON_DeleteItemFromObjectCaseSensitive(params, "scene");
    cJSON *calls = cJSON_CreateArray();
    cJSON *one = cJSON_CreateObject();
    cJSON_AddStringToObject(one, "op", "fluid.setup");
    cJSON_AddItemToObject(one, "params", params);
    cJSON_AddItemToArray(calls, one);
    const int rc = mcp_run_ops(c, mcp_arg_str(args, "scene"), calls, "fluid", r);
    cJSON_Delete(calls);
    return rc;
}

/* The fluid module of an open world named by args.module (the first when absent). */
static void *module_of(HemWorld *w, const cJSON *args, const char **name, McpResult *r) {
    const char *want = mcp_arg_str(args, "module");
    for (int m = 0; m < hem_world_module_count(w); ++m) {
        const char *nm = NULL;
        void *st = fl_world_module(w, m, &nm);
        if (st && (!want || strcmp(want, nm) == 0)) {
            *name = nm;
            return st;
        }
    }
    if (want) {
        mcp_fail(r, "no fluid module '%s' in this world", want);
    } else {
        mcp_fail(r, "this world has no fluid module (fluid_setup adds one)");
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

static const char *const k_lattice[] = {"d3q19", "d3q27"};
static const char *const k_collision[] = {"bgk", "trt", "regularized"};
static const char *const k_turbulence[] = {"none", "smagorinsky", "wale"};
static const char *const k_thermal[] = {"none", "boussinesq", "passive"};

static cJSON *module_report(void *st, const char *name) {
    FlReport rep;
    memset(&rep, 0, sizeof rep);
    if (fl_module_report(st, &rep) != 0) {
        return NULL;
    }
    const FlConfig *cfg = fl_module_config(st);
    const FlModel *mod = fl_module_model(st);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "name", name);
    cJSON_AddStringToObject(o, "device", rep.on_gpu ? "gpu" : "cpu");
    cJSON_AddNumberToObject(o, "fluid_cells", rep.active);
    cJSON_AddNumberToObject(o, "time", rep.time);
    cJSON_AddNumberToObject(o, "time_step", rep.dt);
    cJSON_AddNumberToObject(o, "steps", (double)rep.steps);
    cJSON *lat = cJSON_AddObjectToObject(o, "lattice");
    if (cfg) {
        cJSON_AddStringToObject(lat, "velocities", k_lattice[cfg->lattice]);
        cJSON_AddStringToObject(lat, "collision", k_collision[cfg->collision]);
        cJSON_AddStringToObject(lat, "turbulence", k_turbulence[cfg->turbulence]);
        cJSON_AddStringToObject(lat, "thermal", k_thermal[cfg->thermal]);
    }
    cJSON_AddNumberToObject(lat, "cell", rep.dx);
    cJSON_AddNumberToObject(lat, "relaxation_time", rep.tau);
    if (mod) {
        const double n3[3] = {(double)mod->n[0], (double)mod->n[1], (double)mod->n[2]};
        cJSON_AddItemToObject(lat, "cells", cJSON_CreateDoubleArray(n3, 3));
    }
    if (cfg && cfg->solver == FL_SOLVER_PROJECTION) {
        cJSON *pr = cJSON_AddObjectToObject(o, "projection");
        cJSON_AddNumberToObject(pr, "pressure_iterations", rep.pressure_iterations);
        cJSON_AddNumberToObject(pr, "pressure_residual", rep.pressure_residual);
        cJSON_AddNumberToObject(pr, "divergence", rep.divergence);
    }
    if (rep.compressible) {
        static const char *const k_recon[] = {"muscl", "weno5", "first_order"};
        static const char *const k_lim[] = {"van_leer", "minmod", "mc"};
        static const char *const k_riem[] = {"hllc", "hll", "rusanov"};
        cJSON *cp = cJSON_AddObjectToObject(o, "compressible");
        if (cfg) {
            cJSON_AddStringToObject(cp, "equations",
                                    cfg->equations == FL_EQ_EULER ? "euler" : "navier_stokes");
            cJSON_AddStringToObject(cp, "reconstruction", k_recon[cfg->reconstruction]);
            cJSON_AddStringToObject(cp, "limiter", k_lim[cfg->limiter]);
            cJSON_AddStringToObject(cp, "riemann", k_riem[cfg->riemann]);
            cJSON_AddStringToObject(cp, "time_integration",
                                    cfg->time_scheme == FL_RK_SSP2 ? "ssp_rk2" : "ssp_rk3");
        }
        cJSON_AddNumberToObject(cp, "gamma", rep.gamma);
        cJSON_AddNumberToObject(cp, "sound_speed_m_s", rep.sound_speed);
        add_num(cp, "mach_max", rep.mach_max);
        add_num(cp, "density_min_kg_m3", rep.rho_min);
        add_num(cp, "density_max_kg_m3", rep.rho_max);
        cJSON_AddNumberToObject(cp, "total_energy_j", rep.energy_total);
        cJSON_AddItemToObject(cp, "momentum_kg_m_s", cJSON_CreateDoubleArray(rep.momentum, 3));
    }
    cJSON_AddItemToObject(o, "momentum_kg_m_s", cJSON_CreateDoubleArray(rep.momentum, 3));
    if (rep.external) {
        /* a coupled force density (the drag of particles): its integral now */
        cJSON_AddItemToObject(o, "coupled_force_n", cJSON_CreateDoubleArray(rep.external_force, 3));
    }
    cJSON_AddStringToObject(o, "solver",
                            !cfg                                    ? "lbm"
                            : cfg->solver == FL_SOLVER_PROJECTION   ? "projection"
                            : cfg->solver == FL_SOLVER_COMPRESSIBLE ? "compressible"
                                                                    : "lbm");
    cJSON *fl = cJSON_AddObjectToObject(o, "fluid");
    cJSON_AddNumberToObject(fl, "density", rep.rho0);
    cJSON_AddNumberToObject(fl, "kinematic_viscosity", rep.nu);
    cJSON_AddNumberToObject(fl, "reference_pressure", rep.p0);
    cJSON *flow = cJSON_AddObjectToObject(o, "flow");
    cJSON_AddNumberToObject(flow, "velocity_scale", rep.velocity_scale);
    cJSON_AddNumberToObject(flow, "length_scale", rep.length_scale);
    cJSON_AddNumberToObject(flow, "reynolds", rep.reynolds);
    add_num(flow, "speed_max", rep.u_max);
    add_num(flow, "mach_max", rep.mach_max);
    add_num(flow, "pressure_min", rep.p_min);
    add_num(flow, "pressure_max", rep.p_max);
    if (cfg && cfg->thermal != FL_THERMAL_NONE) {
        cJSON *t = cJSON_AddObjectToObject(o, "heat");
        add_num(t, "temperature_min", rep.t_min);
        add_num(t, "temperature_max", rep.t_max);
        add_num(t, "temperature_mean", rep.t_mean);
        cJSON_AddNumberToObject(t, "into_bodies_w", rep.heat_to_walls);
        cJSON_AddNumberToObject(t, "into_bodies_j", rep.heat_to_walls_total);
        cJSON_AddNumberToObject(t, "thermal_energy_j", rep.thermal_energy);
    }
    cJSON *mass = cJSON_AddObjectToObject(o, "mass");
    cJSON_AddNumberToObject(mass, "now", rep.mass);
    cJSON_AddNumberToObject(mass, "initial", rep.mass_initial);
    cJSON_AddNumberToObject(mass, "net_inflow", rep.mass_inflow);
    cJSON *e = cJSON_AddObjectToObject(o, "energy");
    cJSON_AddNumberToObject(e, "kinetic", rep.kinetic_energy);
    cJSON_AddNumberToObject(e, "compression", rep.compression_energy);
    cJSON_AddNumberToObject(e, "put_in", rep.energy_in);
    cJSON_AddNumberToObject(e, "dissipated", rep.dissipated);
    cJSON_AddNumberToObject(e, "power_in", rep.power_in);
    cJSON_AddNumberToObject(e, "dissipation", rep.dissipation);
    cJSON *forces = cJSON_AddArrayToObject(o, "forces");
    for (int i = 0; i < rep.nforce; ++i) {
        const FlForceReport *f = &rep.force[i];
        cJSON *fo = cJSON_CreateObject();
        cJSON_AddStringToObject(fo, "name", f->name);
        cJSON_AddItemToObject(fo, "force", cJSON_CreateDoubleArray(f->force, 3));
        cJSON_AddItemToObject(fo, "mean", cJSON_CreateDoubleArray(f->mean, 3));
        add_num(fo, "cd", f->cd);
        add_num(fo, "cl", f->cl);
        add_num(fo, "cd_now", f->cd_now);
        add_num(fo, "cl_now", f->cl_now);
        add_num(fo, "strouhal", f->strouhal > 0.0 ? f->strouhal : NAN);
        cJSON_AddNumberToObject(fo, "reference_area", f->area);
        cJSON_AddNumberToObject(fo, "reference_length", f->length);
        cJSON_AddNumberToObject(fo, "reference_velocity", f->velocity);
        cJSON_AddItemToArray(forces, fo);
    }
    cJSON *planes = cJSON_AddArrayToObject(o, "planes");
    for (int i = 0; i < rep.nplane; ++i) {
        const FlPlaneReport *p = &rep.plane[i];
        cJSON *po = cJSON_CreateObject();
        cJSON_AddStringToObject(po, "name", p->name);
        cJSON_AddNumberToObject(po, "flow_m3_s", p->flow);
        cJSON_AddNumberToObject(po, "mass_flow_kg_s", p->mass_flow);
        cJSON_AddNumberToObject(po, "mean_velocity", p->mean_velocity);
        cJSON_AddNumberToObject(po, "mean_pressure", p->mean_pressure);
        cJSON_AddNumberToObject(po, "area", p->area);
        cJSON_AddItemToArray(planes, po);
    }
    cJSON *probes = cJSON_AddArrayToObject(o, "probes");
    for (int i = 0; cfg && i < cfg->nprobe; ++i) {
        cJSON *pr = cJSON_CreateObject();
        cJSON_AddStringToObject(pr, "name", cfg->probe[i].name);
        cJSON_AddItemToObject(pr, "position", cJSON_CreateDoubleArray(cfg->probe[i].pos, 3));
        cJSON_AddItemToArray(probes, pr);
    }
    cJSON *scalars = cJSON_AddArrayToObject(o, "scalars");
    for (int i = 0; cfg && i < cfg->nscalar; ++i) {
        cJSON *so = cJSON_CreateObject();
        cJSON_AddStringToObject(so, "name", cfg->scalar[i].name);
        cJSON_AddStringToObject(so, "unit", cfg->scalar[i].unit);
        cJSON_AddNumberToObject(so, "diffusivity", cfg->scalar[i].diffusivity);
        cJSON_AddItemToArray(scalars, so);
    }
    cJSON_AddNumberToObject(o, "samples", (double)rep.samples);
    return o;
}

static int t_fluid_report(McpCall *c, const cJSON *args, McpResult *r) {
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
        void *st = fl_world_module(w, m, &name);
        if (!st || (want && strcmp(want, name) != 0)) {
            continue;
        }
        cJSON *o = module_report(st, name);
        if (o) {
            cJSON_AddItemToArray(arr, o);
            rc = 0;
        }
    }
    if (rc != 0 && want) {
        mcp_fail(r, "no fluid module '%s' in this world", want);
    } else if (rc != 0) {
        mcp_fail(r, "this world has no fluid module (fluid_setup adds one)");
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

/* A probe's or a force's series a page at a time. */
static int t_fluid_series(McpCall *c, const cJSON *args, McpResult *r) {
    void *h = NULL;
    HemWorld *w = mcp_world_lock(c, args, r, &h);
    if (!w) {
        return -1;
    }
    const char *name = NULL;
    void *st = module_of(w, args, &name, r);
    int rc = st ? 0 : -1;
    const char *probe = mcp_arg_str(args, "probe"), *force = mcp_arg_str(args, "force");
    const FlConfig *cfg = st ? fl_module_config(st) : NULL;
    size_t n = 0, nt = 0;
    const double *vals = NULL;
    size_t stride = 0;
    int width = 0;
    const char *what = NULL;
    if (rc == 0 && force) {
        const int k = fl_module_force_find(st, force);
        vals = k >= 0 ? fl_module_force_series(st, k, &n) : NULL;
        if (!vals && k < 0) {
            rc = mcp_fail(r, "no force '%s' (add one to the module's 'forces')", force);
        }
        stride = 3u * (size_t)cfg->nforce;
        width = 3;
        what = force;
    } else if (rc == 0) {
        if (!cfg || cfg->nprobe == 0) {
            rc = mcp_fail(r, "the module has no probes (add one to its 'probes')");
        } else {
            const int k = probe ? fl_module_probe_find(st, probe) : 0;
            vals = k >= 0 ? fl_module_probe_series(st, k, &n) : NULL;
            if (k < 0) {
                rc = mcp_fail(r, "no probe '%s'", probe);
            }
            what = k >= 0 ? cfg->probe[k].name : probe;
        }
        stride = 4u * (size_t)(cfg ? cfg->nprobe : 0);
        width = 4;
    }
    const double *t = rc == 0 ? fl_module_sample_times(st, &nt) : NULL;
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
        cJSON_AddStringToObject(r->data, force ? "force" : "probe", what ? what : "");
        cJSON_AddStringToObject(r->data, "columns",
                                force ? "time (s), Fx, Fy, Fz (N)"
                                      : "time (s), ux, uy, uz (m/s), p (Pa, gauge)");
        cJSON_AddNumberToObject(r->data, "every", (double)step);
        cJSON *rows = cJSON_AddArrayToObject(r->data, "rows");
        for (long long i = from; vals && t && i < to; ++i) {
            const size_t k = (size_t)(i * step);
            double row[5];
            row[0] = k < nt ? t[k] : NAN;
            for (int j = 0; j < width; ++j) {
                row[1 + j] = vals[k * stride + (size_t)j];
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

/* One quantity on a plane of cells, a page of values at a time. */
static int t_fluid_slice(McpCall *c, const cJSON *args, McpResult *r) {
    void *h = NULL;
    HemWorld *w = mcp_world_lock(c, args, r, &h);
    if (!w) {
        return -1;
    }
    const char *name = NULL;
    void *st = module_of(w, args, &name, r);
    int rc = st ? 0 : -1;
    const FlModel *m = st ? fl_module_model(st) : NULL;
    if (rc == 0 && !m) {
        rc = mcp_fail(r, "the module is not set up");
    }
    const char *qty = mcp_arg_str(args, "quantity");
    qty = qty ? qty : "speed";
    const char *ax = mcp_arg_str(args, "axis");
    const int axis = ax && strcmp(ax, "x") == 0 ? 0 : ax && strcmp(ax, "y") == 0 ? 1 : 2;
    double pos = 0.0;
    int have_pos = rc == 0 ? mcp_arg_num(args, "position", &pos, r) : 0;
    if (have_pos < 0) {
        rc = -1;
    }
    /* the field: the module's own published one, by name */
    char fname[160];
    const char *comp = NULL;
    const char *field = qty;
    if (strcmp(qty, "speed") == 0 || strcmp(qty, "ux") == 0 || strcmp(qty, "uy") == 0 ||
        strcmp(qty, "uz") == 0) {
        field = "u";
        comp = qty;
    } else if (strcmp(qty, "vorticity") == 0) {
        comp = "magnitude";
    }
    snprintf(fname, sizeof fname, "%s.%s", name ? name : "", field);
    const int fi = rc == 0 ? hem_world_find_field(w, fname) : -1;
    HemFieldInfo info;
    memset(&info, 0, sizeof info);
    if (rc == 0 && (fi < 0 || hem_world_field_info(w, fi, &info) != 0)) {
        rc = mcp_fail(r,
                      "no quantity '%s': speed, ux, uy, uz, p, rho, vorticity, lighthill, T, "
                      "wall_heat, mach (compressible), or a scalar's name",
                      qty);
    }
    const HemGridSpec *g = rc == 0 ? hem_world_region_grid(w, info.region) : NULL;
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
        const float *d = hem_world_field_data(w, fi);
        const size_t nc = (size_t)g->n[0] * g->n[1] * g->n[2];
        cJSON_AddStringToObject(r->data, "module", name);
        cJSON_AddStringToObject(r->data, "quantity", qty);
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
        cJSON *vals = cJSON_AddArrayToObject(r->data, "values");
        for (long long i = from; i < to; ++i) {
            size_t idx[3];
            idx[axis] = (size_t)layer;
            idx[a1] = (size_t)(i % (long long)g->n[a1]);
            idx[a2] = (size_t)(i / (long long)g->n[a1]);
            const size_t q = idx[0] + (size_t)g->n[0] * (idx[1] + (size_t)g->n[1] * idx[2]);
            double v;
            if (comp && (strcmp(comp, "speed") == 0 || strcmp(comp, "magnitude") == 0)) {
                const double x = d[q], y = d[nc + q], z = d[2 * nc + q];
                v = sqrt(x * x + y * y + z * z);
            } else if (comp && comp[0] == 'u') {
                v = d[(size_t)(comp[1] - 'x') * nc + q];
            } else {
                v = d[q];
            }
            cJSON_AddItemToArray(vals, cJSON_CreateNumber(v));
        }
        cJSON_AddNumberToObject(r->data, "offset", (double)from);
        cJSON_AddNumberToObject(r->data, "total", (double)total);
        mcp_next_cursor(r->data, "next_cursor", to, total);
    }
    mcp_world_unlock(c->srv, h);
    return rc;
}

const McpTool mcp_tools_fluid[] = {
    {"fluid_setup", "Set up fluid flow",
     "Give an object (its region follows its bounds; 'cell' when new) or an existing region a "
     "fluid module in one undoable step: options (module.fluid: background ('environment', a "
     "material with a fluid group, 'none'), lattice d3q19|d3q27, collision bgk|trt|regularized, "
     "turbulence none|smagorinsky|wale, velocity_scale, mach, device, thermal "
     "none|boussinesq|passive, gravity, boundaries [{where: xmin..zmax|surface|all, type: "
     "wall|velocity|pressure|outflow|symmetry|periodic, velocity, angular_velocity, profile, "
     "pressure, wall_function, interpolation, thermal, temperature, heat_flux, scalars}], "
     "forces [{name, entity|material, reference_area, drag_axis, lift_axis}], probes, planes, "
     "scalars [{name, unit, diffusivity}], sources, initial; null removes one), and with "
     "conjugate_with a heat module coupled both ways (conjugate heat transfer). world_schema id "
     "module.fluid has every key with units and ranges; world_open then runs it.",
     "{'type':'object','properties':{" SCENE_P ",'entity':{'type':'string','description':"
     "'Object to fill with flow (a room, a duct, a tunnel)'},'region':{'type':'string',"
     "'description':'Existing region (or the object region name)'},'name':{'type':'string',"
     "'description':'Module name (default flow)'},'cell':{'description':'Cell size, m (a "
     "number: the cells are cubes)'},'options':{'type':'object','description':'module.fluid "
     "options'},'conjugate_with':{'type':'string','description':'A heat module to couple both "
     "ways'}}}",
     MCP_DESTRUCTIVE, t_fluid_setup},
    {"fluid_report", "Fluid report",
     "For each fluid module of an open world (or the one named): device, cells, time and time "
     "step, the lattice (velocities, collision, turbulence, relaxation time), the fluid "
     "(density, viscosity), the flow (Reynolds number, fastest speed and Mach number, pressure "
     "range), heat (temperature range, heat into bodies), the mass and energy budgets, forces "
     "(now and mean, Cd, Cl, Strouhal number, reference area, length and velocity), flow rates "
     "through planes, probes and scalars, the momentum of the fluid (kg m/s) and, when a "
     "coupling feeds its force_density (the drag of particles), that force (N).",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P "}}", MCP_READ_ONLY | MCP_IDEMPOTENT,
     t_fluid_report},
    {"fluid_series", "Fluid series",
     "A probe's (velocity and gauge pressure) or a force's (N) recording a page at a time "
     "(follow next_cursor), one row per sample with its time. every: keep every n-th sample.",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P ",'probe':{'type':'string'},"
     "'force':{'type':'string'},'every':{'type':'integer','minimum':1}," PAGE_P "}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_fluid_series},
    {"fluid_slice", "Fluid slice",
     "One quantity on a plane of cells a page at a time: speed, ux, uy, uz (m/s), p (Pa "
     "gauge), rho, vorticity (magnitude, 1/s), lighthill (Pa/m^2), T (K), wall_heat (W/m^3), mach "
     "(the compressible solver's Mach number) or a "
     "scalar by its name; axis x|y|z and position (m; default the middle). The whole field is "
     "also world_field.",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P ",'quantity':{'type':'string'},"
     "'axis':{'type':'string','enum':['x','y','z']},'position':{'type':'number'}," PAGE_P "}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_fluid_slice},
};

const int mcp_tools_fluid_count = (int)(sizeof mcp_tools_fluid / sizeof mcp_tools_fluid[0]);
