/*
 * Particle (lagrangian module) tools: lagrangian_setup (the lagrangian.setup operator: a
 * module on an object or region, with a flow's velocity coupled in for tracers),
 * lagrangian_report (counts, budgets and species of each module of an open world),
 * lagrangian_particles (the particles held now, a page at a time) and lagrangian_frames (the
 * recorded frames for replay: the list, or one frame's particles a page at a time).
 */
#include "mcp/internal.h"

#include "particles/particles.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCENE_P  "'scene':{'type':'string','description':'Scene id (default: the most recent)'}"
#define WORLD_P  "'world':{'type':'integer','description':'World id (default: the most recent)'}"
#define MODULE_P "'module':{'type':'string','description':'Particle module (default: the first)'}"
#define PAGE_P                                                                                     \
    "'cursor':{'type':'string','description':'next_cursor of the last page'},'limit':{'type':"     \
    "'integer','minimum':1,'description':'Particles per page (default and most: the server page "  \
    "size)'}"

static const char *const k_method[] = {"tracer", "ballistic", "droplet",
                                       "mpm",    "sph",       "sph_boundary"};
static const char *const k_drag[] = {"schiller_naumann", "stokes"};
static const char *const k_model[] = {"neo_hookean", "sand", "snow"};

/* Whether a module has an mpm species. */
static int has_mpm(const PtConfig *cfg) {
    for (int k = 0; k < cfg->nspecies; ++k) {
        if (cfg->species[k].method == PT_MPM) {
            return 1;
        }
    }
    return 0;
}

static int t_lagrangian_setup(McpCall *c, const cJSON *args, McpResult *r) {
    cJSON *params = cJSON_Duplicate(args, 1);
    cJSON_DeleteItemFromObjectCaseSensitive(params, "scene");
    cJSON *calls = cJSON_CreateArray();
    cJSON *one = cJSON_CreateObject();
    cJSON_AddStringToObject(one, "op", "lagrangian.setup");
    cJSON_AddItemToObject(one, "params", params);
    cJSON_AddItemToArray(calls, one);
    const int rc = mcp_run_ops(c, mcp_arg_str(args, "scene"), calls, "particles", r);
    cJSON_Delete(calls);
    return rc;
}

/* The particle module named by args.module (the first when absent). */
static void *module_of(HemWorld *w, const cJSON *args, const char **name, McpResult *r) {
    const char *want = mcp_arg_str(args, "module");
    for (int m = 0; m < hem_world_module_count(w); ++m) {
        const char *nm = NULL;
        void *st = pt_world_module(w, m, &nm);
        if (st && (!want || strcmp(want, nm) == 0)) {
            *name = nm;
            return st;
        }
    }
    if (want) {
        mcp_fail(r, "no particle module '%s' in this world", want);
    } else {
        mcp_fail(r, "this world has no particle module (lagrangian_setup adds one)");
    }
    return NULL;
}

static void report_module(cJSON *o, void *st, const char *name) {
    PtReport rep;
    const PtConfig *cfg = pt_module_config(st);
    cJSON_AddStringToObject(o, "name", name);
    if (pt_module_report(st, &rep) != 0) {
        cJSON_AddStringToObject(o, "error", "the module has not been set up");
        return;
    }
    cJSON_AddStringToObject(o, "device", rep.on_gpu ? "gpu" : "cpu");
    cJSON_AddNumberToObject(o, "time", rep.time);
    cJSON_AddNumberToObject(o, "time_step", rep.dt);
    cJSON_AddNumberToObject(o, "time_step_option", cfg->dt_option);
    cJSON_AddNumberToObject(o, "steps", (double)rep.steps);
    cJSON_AddNumberToObject(o, "held", (double)rep.held);
    cJSON_AddNumberToObject(o, "capacity", (double)cfg->cap);
    cJSON_AddNumberToObject(o, "injected", (double)rep.injected);
    cJSON_AddNumberToObject(o, "removed", (double)rep.removed);
    cJSON_AddNumberToObject(o, "dropped", (double)rep.dropped);
    cJSON_AddNumberToObject(o, "frames", rep.frames);
    cJSON_AddNumberToObject(o, "mass", rep.mass);
    cJSON_AddItemToObject(o, "momentum", cJSON_CreateDoubleArray(rep.momentum, 3));
    cJSON *e = cJSON_AddObjectToObject(o, "energy");
    cJSON_AddNumberToObject(e, "kinetic", rep.kinetic);
    cJSON_AddNumberToObject(e, "potential", rep.potential);
    if (has_mpm(cfg)) {
        cJSON *m = cJSON_AddObjectToObject(o, "mpm");
        cJSON_AddNumberToObject(m, "held", (double)rep.mpm_held);
        cJSON_AddNumberToObject(m, "wave_speed", cfg->wave_speed);
        cJSON_AddNumberToObject(m, "time_step_limit", rep.dt_wave);
        cJSON_AddNumberToObject(m, "cfl", rep.cfl);
        cJSON_AddNumberToObject(m, "plastic_strain_max", rep.plastic_max);
        cJSON_AddNumberToObject(m, "plastic_strain_mean", rep.plastic_mean);
        cJSON_AddNumberToObject(m, "stress_max", rep.mises_max);
        cJSON_AddNumberToObject(m, "stress_mean", rep.mises_mean);
        cJSON_AddNumberToObject(m, "pressure_mean", rep.pressure_mean);
        cJSON_AddNumberToObject(m, "J_min", rep.J_min);
        cJSON_AddNumberToObject(m, "J_max", rep.J_max);
    }
    if (rep.two_way) {
        /* the droplets' drag on the carrier: the last window's force and the impulse so far */
        cJSON *cr = cJSON_AddObjectToObject(o, "carrier");
        cJSON_AddStringToObject(cr, "exchange", rep.implicit ? "two_way_implicit" : "one_way");
        cJSON_AddNumberToObject(cr, "density", rep.carrier_density);
        cJSON_AddNumberToObject(cr, "viscosity", rep.carrier_viscosity);
        cJSON_AddItemToObject(cr, "drag_force", cJSON_CreateDoubleArray(rep.carrier_force, 3));
        cJSON_AddItemToObject(cr, "drag_impulse", cJSON_CreateDoubleArray(rep.carrier_impulse, 3));
    }
    const double g = cfg->gravity == PT_GRAVITY_NONE ? 0.0 : 9.80665;
    cJSON *arr = cJSON_AddArrayToObject(o, "species");
    for (int k = 0; k < cfg->nspecies; ++k) {
        const PtSpecies *s = &cfg->species[k];
        cJSON *so = cJSON_CreateObject();
        cJSON_AddStringToObject(so, "name", s->name);
        cJSON_AddStringToObject(so, "method", k_method[s->method]);
        if (s->method == PT_MPM) {
            double mu, la;
            pt_lame(s->youngs, s->poisson, &mu, &la);
            cJSON_AddStringToObject(so, "model", k_model[s->model]);
            cJSON_AddNumberToObject(so, "shear_modulus", mu);
            cJSON_AddNumberToObject(so, "lame_lambda", la);
            cJSON_AddNumberToObject(so, "wave_speed", pt_wave_speed(s));
        } else {
            cJSON_AddNumberToObject(so, "particle_mass", s->mass);
        }
        if (s->method == PT_DROPLET) {
            cJSON_AddStringToObject(so, "drag", k_drag[s->drag]);
            cJSON_AddNumberToObject(so, "relaxation_time",
                                    pt_relaxation_time(s, cfg->carrier_viscosity));
            cJSON_AddNumberToObject(so, "settling_velocity",
                                    pt_terminal_velocity(s->drag, s->density, s->diameter,
                                                         cfg->carrier_density,
                                                         cfg->carrier_viscosity, g));
        }
        cJSON_AddNumberToObject(so, "held", (double)rep.held_species[k]);
        cJSON_AddNumberToObject(so, "injected", (double)rep.injected_species[k]);
        cJSON_AddNumberToObject(so, "removed", (double)rep.removed_species[k]);
        cJSON_AddItemToArray(arr, so);
    }
    if (rep.has_sph) {
        cJSON *h = cJSON_AddObjectToObject(o, "sph");
        cJSON_AddNumberToObject(h, "smoothing_length", rep.sph_h);
        cJSON_AddNumberToObject(h, "sound_speed", rep.sph_c0);
        cJSON_AddNumberToObject(h, "sub_step", rep.sph_dt);
        cJSON_AddNumberToObject(h, "sub_steps", (double)rep.sph_substeps);
        cJSON_AddNumberToObject(h, "max_speed", rep.sph_max_speed);
        cJSON_AddNumberToObject(h, "mach", rep.sph_mach);
        cJSON_AddNumberToObject(h, "density_error", rep.sph_density_error);
        cJSON_AddNumberToObject(h, "pressure_min", rep.sph_pressure_min);
        cJSON_AddNumberToObject(h, "pressure_max", rep.sph_pressure_max);
    }
}

static int t_lagrangian_report(McpCall *c, const cJSON *args, McpResult *r) {
    void *h = NULL;
    HemWorld *w = mcp_world_lock(c, args, r, &h);
    if (!w) {
        return -1;
    }
    int rc = -1;
    cJSON_AddNumberToObject(r->data, "world", mcp_world_id(h));
    cJSON_AddNumberToObject(r->data, "time", hem_world_time(w));
    cJSON *arr = cJSON_AddArrayToObject(r->data, "modules");
    const char *want = mcp_arg_str(args, "module");
    for (int m = 0; m < hem_world_module_count(w); ++m) {
        const char *name = NULL;
        void *st = pt_world_module(w, m, &name);
        if (!st || (want && strcmp(want, name) != 0)) {
            continue;
        }
        cJSON *o = cJSON_CreateObject();
        report_module(o, st, name);
        cJSON_AddItemToArray(arr, o);
        rc = 0;
    }
    if (rc != 0 && want) {
        mcp_fail(r, "no particle module '%s' in this world", want);
    } else if (rc != 0) {
        mcp_fail(r, "this world has no particle module (lagrangian_setup adds one)");
    }
    mcp_world_unlock(c->srv, h);
    return rc;
}

/* A page [from, to) of `total` items; 0, or -1 with r failed. */
static int page_of(McpCall *c, const cJSON *args, long long total, long long *from, long long *to,
                   McpResult *r) {
    double limit = (double)c->srv->limits.page_size;
    long long cursor = 0;
    if (mcp_arg_num(args, "limit", &limit, r) < 0 || mcp_cursor(args, "cursor", &cursor, r) != 0) {
        return -1;
    }
    const double page = (double)c->srv->limits.page_size;
    limit = limit < 1.0 ? 1.0 : (limit > page ? page : limit);
    *from = cursor < total ? cursor : total;
    *to = *from + (long long)limit;
    *to = *to < total ? *to : total;
    return 0;
}

static int t_lagrangian_particles(McpCall *c, const cJSON *args, McpResult *r) {
    void *h = NULL;
    HemWorld *w = mcp_world_lock(c, args, r, &h);
    if (!w) {
        return -1;
    }
    const char *name = NULL;
    void *st = module_of(w, args, &name, r);
    const PtStore *s = st ? pt_module_store(st) : NULL;
    int rc = st ? 0 : -1;
    if (rc == 0 && !s) {
        rc = mcp_fail(r, "module '%s' has not been set up", name);
    }
    const char *sp = mcp_arg_str(args, "species");
    const PtConfig *cfg = st ? pt_module_config(st) : NULL;
    int want = -1;
    for (int k = 0; rc == 0 && sp && k < cfg->nspecies; ++k) {
        want = strcmp(cfg->species[k].name, sp) == 0 ? k : want;
    }
    if (rc == 0 && sp && want < 0) {
        rc = mcp_fail(r, "module '%s' has no species '%s'", name, sp);
    }
    long long from = 0, to = 0, total = 0;
    long *pick = NULL;
    if (rc == 0) {
        pick = (long *)malloc((size_t)(s->n ? s->n : 1) * sizeof(long));
        rc = pick ? 0 : mcp_fail(r, "out of memory");
        for (long i = 0; rc == 0 && i < s->n; ++i) {
            if (want < 0 || (int)s->sp[i] == want) {
                pick[total++] = i;
            }
        }
    }
    if (rc == 0 && page_of(c, args, total, &from, &to, r) != 0) {
        rc = -1;
    }
    if (rc == 0) {
        const double *o = pt_module_origin(st);
        const size_t cap = (size_t)s->cap;
        const int mpm = has_mpm(cfg) && s->naux >= PT_MPM_AUX;
        cJSON_AddStringToObject(r->data, "module", name);
        cJSON_AddStringToObject(
            r->data, "columns",
            mpm && s->rho ? "id, species, position m (3, scene), velocity m/s (3), "
                            "plastic strain, von Mises stress Pa, pressure Pa, J "
                            "(volume ratio) (these four 0 for species not mpm), "
                            "density kg/m^3, pressure Pa (these two: sph only, else 0)"
            : mpm         ? "id, species, position m (3, scene), velocity m/s (3), "
                            "plastic strain, von Mises stress Pa, pressure Pa, J "
                            "(volume ratio); the last four 0 for species not mpm"
            : s->rho      ? "id, species, position m (3, scene), velocity m/s (3), "
                            "density kg/m^3, pressure Pa (these two: sph only, else 0)"
                          : "id, species, position m (3, scene), velocity m/s (3)");
        cJSON *vals = cJSON_AddArrayToObject(r->data, "particles");
        const int ncol = 8 + (mpm ? 4 : 0) + (s->rho ? 2 : 0);
        for (long long k = from; k < to; ++k) {
            const long i = pick[k];
            double row[14] = {0};
            row[0] = (double)s->id[i];
            row[1] = (double)s->sp[i];
            for (int a = 0; a < 3; ++a) {
                row[2 + a] = o[a] + (double)s->x[(size_t)a * cap + (size_t)i];
                row[5 + a] = (double)s->v[(size_t)a * cap + (size_t)i];
            }
            if (mpm && cfg->species[s->sp[i] % PT_MAX_SPECIES].method == PT_MPM) {
                float F[9], mat[PT_MAT];
                for (int q = 0; q < 9; ++q) {
                    F[q] = s->aux[(size_t)(PT_AUX_F + q) * cap + (size_t)i];
                }
                pt_material(&cfg->species[s->sp[i] % PT_MAX_SPECIES], mat);
                pt_mpm_measures(mat, F, s->aux[(size_t)PT_AUX_PL * cap + (size_t)i], &row[9],
                                &row[10], &row[8], &row[11]);
            }
            if (s->rho) {
                row[ncol - 2] = (double)s->rho[i];
                row[ncol - 1] = (double)s->p[i];
            }
            cJSON_AddItemToArray(vals, cJSON_CreateDoubleArray(row, ncol));
        }
        cJSON_AddNumberToObject(r->data, "offset", (double)from);
        cJSON_AddNumberToObject(r->data, "total", (double)total);
        mcp_next_cursor(r->data, "next_cursor", to, total);
    }
    free(pick);
    mcp_world_unlock(c->srv, h);
    return rc;
}

static int t_lagrangian_frames(McpCall *c, const cJSON *args, McpResult *r) {
    void *h = NULL;
    HemWorld *w = mcp_world_lock(c, args, r, &h);
    if (!w) {
        return -1;
    }
    const char *name = NULL;
    void *st = module_of(w, args, &name, r);
    int rc = st ? 0 : -1;
    double fi = -1.0;
    if (rc == 0 && mcp_arg_num(args, "frame", &fi, r) < 0) {
        rc = -1;
    }
    const int nf = st ? pt_module_frame_count(st) : 0;
    if (rc == 0) {
        cJSON_AddStringToObject(r->data, "module", name);
        cJSON_AddNumberToObject(r->data, "frames", nf);
    }
    if (rc == 0 && fi < 0.0) {
        cJSON *arr = cJSON_AddArrayToObject(r->data, "list");
        for (int i = 0; i < nf; ++i) {
            const PtFrame *f = pt_module_frame(st, i);
            cJSON *o = cJSON_CreateObject();
            cJSON_AddNumberToObject(o, "frame", i);
            cJSON_AddNumberToObject(o, "time", f->time);
            cJSON_AddNumberToObject(o, "held", (double)f->held);
            cJSON_AddNumberToObject(o, "sampled", (double)f->n);
            cJSON_AddItemToArray(arr, o);
        }
    } else if (rc == 0) {
        const int k = (int)fi;
        const PtFrame *f = fi == floor(fi) ? pt_module_frame(st, k) : NULL;
        long long from = 0, to = 0;
        if (!f) {
            rc = mcp_fail(r, "no frame %g (the module has %d, from 0)", fi, nf);
        } else if (page_of(c, args, f->n, &from, &to, r) != 0) {
            rc = -1;
        } else {
            cJSON_AddNumberToObject(r->data, "frame", k);
            cJSON_AddNumberToObject(r->data, "time", f->time);
            cJSON_AddNumberToObject(r->data, "held", (double)f->held);
            cJSON_AddStringToObject(r->data, "columns",
                                    "id, position m (3, scene), speed m/s, species, plastic "
                                    "strain, von Mises stress Pa (these two: mpm only, else 0), "
                                    "density kg/m^3, pressure Pa (these two: sph only, else 0)");
            cJSON *vals = cJSON_AddArrayToObject(r->data, "particles");
            for (long long i = from; i < to; ++i) {
                const float *d = f->data + (size_t)i * PT_FRAME_CHANNELS;
                const double row[10] = {
                    (double)f->id[i], d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7], d[8]};
                cJSON_AddItemToArray(vals, cJSON_CreateDoubleArray(row, 10));
            }
            cJSON_AddNumberToObject(r->data, "offset", (double)from);
            cJSON_AddNumberToObject(r->data, "total", (double)f->n);
            mcp_next_cursor(r->data, "next_cursor", to, f->n);
        }
    }
    mcp_world_unlock(c->srv, h);
    return rc;
}

const McpTool mcp_tools_lagrangian[] = {
    {"lagrangian_setup", "Set up particles",
     "Give an object (its region follows its bounds; 'cell' when new) or an existing region a "
     "particle module in one undoable step: options (module.lagrangian: time_step, gravity "
     "none|environment|standard, device auto|cpu|gpu, seed, max_particles, record_interval, "
     "mpm_cfl, sph_spacing, sph_smoothing, sph_sound_speed, sph_viscosity, "
     "sph_density_diffusion, sph_density continuity|summation, sph_dimensions 2|3, "
     "sph_courant, species [{name, method tracer|ballistic|droplet|mpm|sph|sph_boundary, drag, "
     "density, diameter, weight; mpm: model neo_hookean|sand|snow, youngs_modulus, "
     "poisson_ratio, friction_angle, cone, hardening, critical_compression, "
     "critical_stretch}], carrier_density, carrier_viscosity, sources [{species, min, max, "
     "count, fill random|lattice, spacing, rate, start, stop, velocity, velocity_spread}], "
     "boundaries [{where all|xmin..zmax, type absorb|reflect|periodic, mpm_wall "
     "separate|slip|sticky, friction}]; null removes one), and with carrier_from "
     "a flow's velocity (fluid.u) coupled in for tracers to follow and droplets to be dragged "
     "by, density_from a flow's density (fluid.rho) for the droplets' drag and buoyancy, and "
     "force_to a fluid's force_density input (fluid.force_density) that the droplets' drag "
     "acts back on (two-way coupling). world_schema id module.lagrangian has every key with "
     "units and ranges; world_open then runs it.",
     "{'type':'object','properties':{" SCENE_P ",'entity':{'type':'string','description':"
     "'Object whose bounds the particles live in (a duct, a room)'},'region':{'type':'string',"
     "'description':'Existing region (or domain)'},'name':{'type':'string','description':"
     "'Module name (default particles)'},'cell':{'description':'Cell size, m (needed for a "
     "new region)'},'options':{'type':'object','description':'module.lagrangian options'},"
     "'carrier_from':{'type':'string','description':'A velocity field to follow, e.g. "
     "flow.u'},'density_from':{'type':'string','description':'A density field of the carrier, "
     "e.g. flow.rho'},'force_to':{'type':'string','description':'A force density input the "
     "droplets drag acts on, e.g. flow.force_density'}}}",
     MCP_DESTRUCTIVE, t_lagrangian_setup},
    {"lagrangian_report", "Particle report",
     "For each particle module of an open world (or the one named): device, time, time step, "
     "steps, particles held, capacity, injected, removed (through absorbing faces) and dropped "
     "(store full) with injected = held + removed + dropped, frames recorded, mass, momentum, "
     "kinetic and potential energy, and per species its method, particle mass and counts; "
     "droplet species add their drag law, Stokes relaxation time (s) and settling velocity in "
     "still carrier under standard gravity (m/s, from the drag law), and modules with "
     "droplets a carrier block: the exchange (two_way_implicit when a fluid takes the drag: "
     "droplets and fluid relax together in each cell; else one_way), density, viscosity, the "
     "last window's drag force on the carrier (N) and the drag impulse given to it so far "
     "(N s). With mpm species (the material point method): the step used and its elastic "
     "limit (time_step_limit, wave_speed), the largest CFL number, plastic strain (max, mean), "
     "von Mises stress (max, mean, Pa), mean pressure and the range of J = det F; per mpm "
     "species its model, Lame parameters and wave speed. For SPH (sph): smoothing length, "
     "sound speed, sub-step and sub-steps per time_step, max speed, Mach number, max density "
     "error |rho/rho0 - 1| and the pressure range.",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P "}}", MCP_READ_ONLY | MCP_IDEMPOTENT,
     t_lagrangian_report},
    {"lagrangian_particles", "Particles",
     "The particles a module holds now, a page at a time (follow next_cursor), in the store's "
     "order (sorted by cell): id, species index, position (m, scene) and velocity (m/s); with "
     "mpm species also plastic strain, von Mises stress (Pa), pressure (Pa) and J = det F; "
     "with sph species last density (kg/m^3) and pressure (Pa). "
     "species: only that species.",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P ",'species':{'type':'string'}," PAGE_P
     "}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_lagrangian_particles},
    {"lagrangian_frames", "Particle frames",
     "The frames a module recorded for replay (every record_interval; saved in .hem projects): "
     "without frame, the list (frame, time, particles held, particles sampled); with frame, "
     "that frame's sample a page at a time: id, position (m, scene), speed (m/s), species, "
     "plastic strain and von Mises stress (Pa; mpm only, else 0), density (kg/m^3) and "
     "pressure (Pa; sph only, else 0).",
     "{'type':'object','properties':{" WORLD_P "," MODULE_P ",'frame':{'type':'integer',"
     "'minimum':0}," PAGE_P "}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_lagrangian_frames},
};

const int mcp_tools_lagrangian_count =
    (int)(sizeof mcp_tools_lagrangian / sizeof mcp_tools_lagrangian[0]);
