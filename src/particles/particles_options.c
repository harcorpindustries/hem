/*
 * Option sets of the particle module (module.lagrangian and the sets of its lists: species,
 * sources, boundaries; the lagrangian.setup operator's parameters) and the parse of a
 * configuration into PtConfig. The sets join the option registry (schema/options.h), so the
 * scene loader, the MCP tools and the app's editors read them like every other set.
 */
#include "particles/particles_options.h"

#include "particles/particles.h"

#include <cJSON.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* clang-format off */
#define BIG 1e300
#define O(k, t, u, lo, hi, open, req, d, ds, ch, h, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = HEM_NO_OFFSET, .flags = (fl), .ref = (r)}
#define ADV HEM_OPTF_ADVANCED

static const HemOption k_module[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "Unique module name; its fields are called name.field (name.number_density, "
      "name.mass_density, name.volume_fraction, name.velocity).", 0, NULL),
    O("kind", HEM_OPT_NAME, "", 0, 31, 0, 1, 0.0, NULL, "lagrangian", "Which physics module runs.",
      0, NULL),
    O("region", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "domain", NULL,
      "Region the particles live in: its box bounds them and its cells bin them and carry the "
      "deposited fields.", 0, "region"),
    O("units", HEM_OPT_OBJECT, "", 0, 0, 0, 0, 0.0, NULL, "units",
      "The module's own units; particles work in SI, so only 1, 1, 1 is accepted.", ADV, NULL),
    O("time_step", HEM_OPT_NUMBER, "s", 0.0, BIG, 1, 0, 1e-3, NULL, NULL,
      "The module's own step; it takes as many as fit in each window of the world. Keep a "
      "particle's travel per step below a cell.", 0, NULL),
    O("gravity", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "environment", "none|environment|standard",
      "Gravity on ballistic particles and droplets: the environment's at each particle, "
      "standard gravity 9.80665 m/s^2 down the z axis, or none.", 0, NULL),
    O("carrier_density", HEM_OPT_NUMBER, "kg/m^3", 0.0, 1e6, 0, 0, 1.2041, NULL, NULL,
      "Density of the fluid droplets move in, for their drag and buoyancy, when no density "
      "field is coupled into carrier_density (default: dry air at 20 C and 101.325 kPa).", 0,
      NULL),
    O("carrier_viscosity", HEM_OPT_NUMBER, "Pa s", 0.0, 1e6, 1, 0, 1.8205e-5, NULL, NULL,
      "Dynamic viscosity of the fluid droplets move in, for their drag (default: dry air at "
      "20 C).", 0, NULL),
    O("device", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "auto", "auto|cpu|gpu",
      "Where the particles run (auto: the GPU from 65536 particles of capacity on, when there "
      "is one).", 0, NULL),
    O("seed", HEM_OPT_INTEGER, "", 0.0, 2147483647.0, 0, 0, 1.0, NULL, NULL,
      "Seed of the random numbers (Philox keyed by each particle's id): the same seed gives "
      "the same run on any device and thread count.", 0, NULL),
    O("max_particles", HEM_OPT_INTEGER, "", 1.0, 268435456.0, 0, 0, 1048576.0, NULL, NULL,
      "Most particles held; sources drop the rest (counted).", 0, NULL),
    O("record_interval", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "A frame of the particles (positions, speeds, species) is recorded this often for "
      "replay (0: at the end of every window).", 0, NULL),
    O("record_particles", HEM_OPT_INTEGER, "", 1.0, 1e7, 0, 0, 20000.0, NULL, NULL,
      "Most particles in a frame (an even sample of the store when it holds more).", ADV, NULL),
    O("max_frames", HEM_OPT_INTEGER, "", 1.0, 100000.0, 0, 0, 600.0, NULL, NULL,
      "Most frames kept (later ones are dropped, with a warning).", ADV, NULL),
    O("ground", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "none", "none|plane|disc",
      "What grains (dem) rest on besides the region's reflecting faces: none, the plane "
      "z = ground_height, or a disc of that plane (radius ground_radius about ground_center: a "
      "base of fixed diameter, as for an angle of repose; grains past its rim fall off).", 0,
      NULL),
    O("ground_height", HEM_OPT_NUMBER, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Height (z) of the ground.", 0, NULL),
    O("ground_center", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Centre of the ground disc (its x and y; z is ground_height).", 0, NULL),
    O("ground_radius", HEM_OPT_NUMBER, "m", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Radius of the ground disc.", 0, NULL),
    O("wall_youngs_modulus", HEM_OPT_NUMBER, "Pa", 0.0, BIG, 1, 0, 1e7, NULL, NULL,
      "Young's modulus of the walls grains touch (the region's reflecting faces and the "
      "ground).", 0, NULL),
    O("wall_poisson_ratio", HEM_OPT_NUMBER, "1", 0.0, 0.5, 0, 0, 0.25, NULL, NULL,
      "Poisson's ratio of the walls.", ADV, NULL),
    O("wall_restitution", HEM_OPT_NUMBER, "1", 0.0, 1.0, 1, 0, 0.5, NULL, NULL,
      "Coefficient of restitution of the walls (a grain's against a wall is the geometric "
      "mean of the two).", 0, NULL),
    O("wall_friction", HEM_OPT_NUMBER, "1", 0.0, BIG, 0, 0, 0.5, NULL, NULL,
      "Sliding friction coefficient of the walls (geometric mean with the grain's).", 0, NULL),
    O("wall_rolling_friction", HEM_OPT_NUMBER, "1", 0.0, BIG, 0, 0, 0.05, NULL, NULL,
      "Rolling friction coefficient of the walls (geometric mean with the grain's).", 0, NULL),
    O("contact_steps", HEM_OPT_NUMBER, "1", 1.0, 1e6, 0, 0, 30.0, NULL, NULL,
      "Grains: sub-steps per Hertz contact duration at the impact speed (the module takes "
      "sub-steps of its time_step short enough for this and rayleigh_fraction).", ADV, NULL),
    O("rayleigh_fraction", HEM_OPT_NUMBER, "1", 0.0, 1.0, 1, 0, 0.2, NULL, NULL,
      "Grains: a sub-step is at most this fraction of the smallest grain's Rayleigh time.", ADV,
      NULL),
    O("impact_speed", HEM_OPT_NUMBER, "m/s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Grains: the fastest impact the sub-step must resolve (0: a fall across the region under "
      "standard gravity plus the fastest source).", ADV, NULL),
    O("species", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Kinds of particles, each with its method and material.", 0, "lagrangian.species"),
    O("sources", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Where particles come from: a box or point filled at the start and fed at a rate.", 0,
      "lagrangian.source"),
    O("boundaries", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "What the region's faces do to particles (faces not listed absorb them).", 0,
      "lagrangian.boundary"),
};

static const HemOption k_species[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL, "Name the sources refer to.", 0,
      NULL),
    O("method", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "tracer", "tracer|ballistic|droplet|dem",
      "tracer: follows the coupled carrier velocity (a flow's), or keeps its own velocity "
      "without one; ballistic: a point mass moved by gravity; droplet: an inertial sphere "
      "(droplet, aerosol, dust) dragged towards the carrier velocity, with gravity and "
      "buoyancy, whose drag acts back on a coupled fluid; dem: a grain (sand, powder, beads) "
      "that touches other grains, the walls and the ground through Hertz-Mindlin contacts "
      "with friction and rolling resistance, and is dragged by the carrier as a droplet is.",
      0, NULL),
    O("drag", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "schiller_naumann",
      "schiller_naumann|stokes|none",
      "Drag law of droplets and grains: schiller_naumann (Stokes drag times 1 + 0.15 Re^0.687 "
      "up to a particle Reynolds number of 1000, Cd = 0.44 above), stokes (creeping flow, Re "
      "below about 1) or none (grains only: no drag and no buoyancy, as in a vacuum).", 0,
      NULL),
    O("density", HEM_OPT_NUMBER, "kg/m^3", 0.0, 1e6, 0, 0, 1000.0, NULL, NULL,
      "Density of the particles' material.", 0, NULL),
    O("diameter", HEM_OPT_NUMBER, "m", 0.0, BIG, 0, 0, 1e-4, NULL, NULL,
      "Diameter of a particle (its mass and volume).", 0, NULL),
    O("weight", HEM_OPT_NUMBER, "1", 0.0, BIG, 1, 0, 1.0, NULL, NULL,
      "Real particles one computational particle stands for (grains: 1).", ADV, NULL),
    O("youngs_modulus", HEM_OPT_NUMBER, "Pa", 0.0, BIG, 1, 0, 1e7, NULL, NULL,
      "Grains: Young's modulus of the material (Hertz contact stiffness). Real glass and "
      "quartz are 60-70 GPa; a softer value keeps the sub-steps long, and the packing and the "
      "angle of repose do not change while the overlaps stay small (the report gives the "
      "largest).", 0, NULL),
    O("poisson_ratio", HEM_OPT_NUMBER, "1", 0.0, 0.5, 0, 0, 0.25, NULL, NULL,
      "Grains: Poisson's ratio of the material.", ADV, NULL),
    O("restitution", HEM_OPT_NUMBER, "1", 0.0, 1.0, 1, 0, 0.5, NULL, NULL,
      "Grains: coefficient of restitution of a normal impact (rebound speed over impact "
      "speed; two species meet with the geometric mean of theirs).", 0, NULL),
    O("friction", HEM_OPT_NUMBER, "1", 0.0, BIG, 0, 0, 0.5, NULL, NULL,
      "Grains: sliding (Coulomb) friction coefficient.", 0, NULL),
    O("rolling_friction", HEM_OPT_NUMBER, "1", 0.0, BIG, 0, 0, 0.05, NULL, NULL,
      "Grains: rolling friction coefficient: the rolling resistance torque is at most "
      "rolling_friction x effective radius x normal force.", 0, NULL),
};

static const HemOption k_source[] = {
    O("name", HEM_OPT_STRING, "", 0, 47, 0, 0, 0.0, "", NULL, "A label.", 0, NULL),
    O("species", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "Species it makes (a name in species).", 0, NULL),
    O("min", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 1, 0.0, NULL, NULL,
      "Lower corner of the box particles start in (equal to max: a point).", 0, NULL),
    O("max", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 1, 0.0, NULL, NULL,
      "Upper corner of the box (at least min on every axis).", 0, NULL),
    O("count", HEM_OPT_INTEGER, "", 0.0, 268435456.0, 0, 0, 0.0, NULL, NULL,
      "Particles placed at the start, uniformly at random in the box.", 0, NULL),
    O("rate", HEM_OPT_NUMBER, "1/s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Particles added per second while the source runs.", 0, NULL),
    O("start", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL, "When the rate starts.", 0,
      NULL),
    O("stop", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "When the rate stops (at most start: never).", 0, NULL),
    O("velocity", HEM_OPT_VEC3, "m/s", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Velocity of the particles it makes.", 0, NULL),
    O("velocity_spread", HEM_OPT_VEC3, "m/s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Each velocity component varies uniformly within plus or minus this.", 0, NULL),
    O("size_spread", HEM_OPT_NUMBER, "1", 0.0, 0.5, 0, 0, 0.0, NULL, NULL,
      "Grains: each grain's diameter varies uniformly within the species' diameter times "
      "1 plus or minus this.", 0, NULL),
};

static const HemOption k_boundary[] = {
    O("where", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL, "all|xmin|xmax|ymin|ymax|zmin|zmax",
      "The face (all: every face).", 0, NULL),
    O("type", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL, "absorb|reflect|periodic",
      "absorb: particles that cross it are removed (counted); reflect: they bounce back "
      "elastically (grains: a wall they touch, with the wall material); periodic: they come "
      "back in through the opposite face (set both).", 0,
      NULL),
};

static const HemOption k_op_setup[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 0, 0.0, "particles", NULL,
      "The particle module (created, or updated when it exists).", 0, NULL),
    O("entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "An object whose bounds the particles' region follows.", 0, "object"),
    O("region", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "An existing region (or 'domain') the particles live in.", 0, "region"),
    O("cell", HEM_OPT_VEC3, "m", 0.0, 1e299, 1, 0, 0.0, NULL, NULL,
      "Cell size of the region (needed when it is new).", 0, NULL),
    O("options", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Options of the module (module.lagrangian), merged into it; null removes one.", 0, NULL),
    O("carrier_from", HEM_OPT_FIELD, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "A velocity (m/s, three components) of another module, such as fluid.u, that tracers "
      "follow and droplets are dragged towards: coupled into the module's carrier_velocity.", 0,
      NULL),
    O("density_from", HEM_OPT_FIELD, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "A density (kg/m^3) of another module, such as fluid.rho, for the droplets' drag and "
      "buoyancy: coupled into the module's carrier_density (else the carrier_density option).",
      0, NULL),
    O("force_to", HEM_OPT_FIELD, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "A force density input (N/m^3) of a fluid module, such as fluid.force_density: the "
      "droplets' drag acts back on that fluid (two-way coupling, momentum conserved).", 0, NULL),
};
/* clang-format on */

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const HemOptionSet k_sets[] = {
    {"module.lagrangian", "Particles", "physics[] (kind lagrangian)",
     "Particles on a region: species of tracers that follow a coupled flow, ballistic point "
     "masses under gravity, droplets dragged by the flow (Stokes or Schiller-Naumann drag, "
     "gravity, buoyancy) and grains (discrete element method: Hertz-Mindlin contacts with "
     "friction and rolling resistance, walls and the ground, drag), from sources that fill a box "
     "or feed it at a rate, with faces that "
     "absorb, reflect or wrap them. One store, sorted by cell every step, deterministic for a "
     "seed on the CPU and the GPU. Publishes number_density (1/m^3), mass_density (kg/m^3), "
     "volume_fraction (1), velocity (m/s, the mass-weighted mean) and, with droplets, "
     "force_density (N/m^3: their drag on the carrier); reads carrier_velocity (m/s) and "
     "carrier_density (kg/m^3) through couplings and gravity (m/s^2) from the environment.",
     k_module, N(k_module), 1, 0},
    {"lagrangian.species", "Particle species", "physics[].species[] (kind lagrangian)",
     "A kind of particle: its method, drag law, material density and size, and the contact "
     "material of grains.",
     k_species, N(k_species), 1, 0},
    {"lagrangian.source", "Particle source", "physics[].sources[] (kind lagrangian)",
     "A box or point that particles start in or are fed into.", k_source, N(k_source), 1, 0},
    {"lagrangian.boundary", "Particle boundary", "physics[].boundaries[] (kind lagrangian)",
     "What a face of the particles' region does to them.", k_boundary, N(k_boundary), 1, 0},
    {"op.lagrangian.setup", "Particles", "operator", "Parameters of the lagrangian.setup operator.",
     k_op_setup, N(k_op_setup), 0, 0},
};

const HemOptionSet *hem_lagrangian_option_sets(int *count) {
    *count = N(k_sets);
    return k_sets;
}

/* ------------------------------------------------------------------ parse */

static int perr(char *err, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
    return -1;
}

static int choice(const char *v, const char *const *names, int count) {
    for (int i = 0; v && i < count; ++i) {
        if (strcmp(v, names[i]) == 0) {
            return i;
        }
    }
    return 0;
}

/* A VEC3 option: three numbers or one for all three (checked already); default d. */
static void vec3(const cJSON *o, const char *key, double d, double out[3]) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    for (int a = 0; a < 3; ++a) {
        out[a] = d;
    }
    if (cJSON_IsNumber(v)) {
        out[0] = out[1] = out[2] = v->valuedouble;
    } else if (cJSON_IsArray(v) && cJSON_GetArraySize(v) == 3) {
        for (int a = 0; a < 3; ++a) {
            out[a] = cJSON_GetArrayItem(v, a)->valuedouble;
        }
    }
}

int pt_config_parse(const char *json, PtConfig *cfg, char *err, size_t n) {
    memset(cfg, 0, sizeof *cfg);
    cJSON *c = cJSON_Parse(json ? json : "{}");
    if (!c) {
        return perr(err, n, "configuration is not valid JSON");
    }
    const HemOptionSet *ms = hem_option_set_find("module.lagrangian");
    const HemOptionSet *ss = hem_option_set_find("lagrangian.species");
    const HemOptionSet *qs = hem_option_set_find("lagrangian.source");
    const HemOptionSet *bs = hem_option_set_find("lagrangian.boundary");
    if (hem_option_check(ms, c, "lagrangian", err, n) != 0) {
        cJSON_Delete(c);
        return -1;
    }
    static const char *const dev[] = {"auto", "cpu", "gpu"};
    static const char *const grav[] = {"none", "environment", "standard"};
    static const char *const meth[] = {"tracer", "ballistic", "droplet", "dem"};
    static const char *const drag[] = {"schiller_naumann", "stokes", "none"};
    static const char *const ground[] = {"none", "plane", "disc"};
    static const char *const wall[] = {"absorb", "reflect", "periodic"};
    static const char *const face[] = {"xmin", "xmax", "ymin", "ymax", "zmin", "zmax"};
    cfg->device = (PtDevice)choice(hem_option_string(ms, c, "device"), dev, 3);
    cfg->gravity = (PtGravity)choice(hem_option_string(ms, c, "gravity"), grav, 3);
    cfg->dt = hem_option_number(ms, c, "time_step");
    cfg->carrier_density = hem_option_number(ms, c, "carrier_density");
    cfg->carrier_viscosity = hem_option_number(ms, c, "carrier_viscosity");
    cfg->seed = (uint64_t)hem_option_number(ms, c, "seed");
    cfg->cap = (long)hem_option_number(ms, c, "max_particles");
    cfg->record_interval = hem_option_number(ms, c, "record_interval");
    cfg->record_max = (long)hem_option_number(ms, c, "record_particles");
    cfg->max_frames = (int)hem_option_number(ms, c, "max_frames");
    PtDem *dm = &cfg->dem;
    dm->ground = (PtGround)choice(hem_option_string(ms, c, "ground"), ground, 3);
    dm->ground_height = hem_option_number(ms, c, "ground_height");
    {
        double gc[3];
        vec3(c, "ground_center", 0.0, gc);
        dm->ground_center[0] = gc[0];
        dm->ground_center[1] = gc[1];
    }
    dm->ground_radius = hem_option_number(ms, c, "ground_radius");
    dm->wall_youngs = hem_option_number(ms, c, "wall_youngs_modulus");
    dm->wall_poisson = hem_option_number(ms, c, "wall_poisson_ratio");
    dm->wall_restitution = hem_option_number(ms, c, "wall_restitution");
    dm->wall_friction = hem_option_number(ms, c, "wall_friction");
    dm->wall_rolling_friction = hem_option_number(ms, c, "wall_rolling_friction");
    dm->contact_steps = hem_option_number(ms, c, "contact_steps");
    dm->rayleigh_fraction = hem_option_number(ms, c, "rayleigh_fraction");
    dm->impact_speed = hem_option_number(ms, c, "impact_speed");
    int rc = 0;
    if (dm->ground == PT_GROUND_DISC && !(dm->ground_radius > 0.0)) {
        rc = perr(err, n, "lagrangian: a ground disc needs a ground_radius above 0");
    }
    const cJSON *it;
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(c, "species")) {
        if (cfg->nspecies == PT_MAX_SPECIES) {
            rc = perr(err, n, "lagrangian: at most %d species", PT_MAX_SPECIES);
            break;
        }
        PtSpecies *s = &cfg->species[cfg->nspecies];
        snprintf(s->name, sizeof s->name, "%s", hem_option_string(ss, it, "name"));
        for (int k = 0; k < cfg->nspecies; ++k) {
            if (strcmp(cfg->species[k].name, s->name) == 0) {
                rc = perr(err, n, "lagrangian: two species are called '%s'", s->name);
            }
        }
        s->method = (PtMethod)choice(hem_option_string(ss, it, "method"), meth, 4);
        s->drag = (PtDrag)choice(hem_option_string(ss, it, "drag"), drag, 3);
        s->density = hem_option_number(ss, it, "density");
        s->diameter = hem_option_number(ss, it, "diameter");
        if (s->method == PT_DROPLET && !(s->density > 0.0 && s->diameter > 0.0)) {
            rc = perr(err, n,
                      "lagrangian: droplet species '%s' needs a density and a diameter "
                      "above 0",
                      s->name);
        }
        s->weight = hem_option_number(ss, it, "weight");
        s->youngs = hem_option_number(ss, it, "youngs_modulus");
        s->poisson = hem_option_number(ss, it, "poisson_ratio");
        s->restitution = hem_option_number(ss, it, "restitution");
        s->friction = hem_option_number(ss, it, "friction");
        s->rolling_friction = hem_option_number(ss, it, "rolling_friction");
        if (s->method == PT_DROPLET && s->drag == PT_DRAG_NONE) {
            rc = perr(err, n,
                      "lagrangian: droplet species '%s' needs a drag law (a droplet without "
                      "drag is a ballistic particle)",
                      s->name);
        }
        if (s->method == PT_DEM) {
            if (!(s->density > 0.0 && s->diameter > 0.0)) {
                rc = perr(err, n,
                          "lagrangian: grain species '%s' needs a density and a diameter above "
                          "0",
                          s->name);
            } else if (s->weight != 1.0) {
                rc = perr(err, n,
                          "lagrangian: grain species '%s': a grain is one particle (weight 1)",
                          s->name);
            } else if (pt_dem_damping_ratio(s->restitution) < 0.0 ||
                       pt_dem_damping_ratio(sqrt(s->restitution * dm->wall_restitution)) < 0.0) {
                rc = perr(err, n,
                          "lagrangian: grain species '%s': a restitution of %g (or against the "
                          "walls) is below what a contact can reach",
                          s->name, s->restitution);
            }
        }
        s->volume =
            s->weight * 3.14159265358979323846 * s->diameter * s->diameter * s->diameter / 6.0;
        s->mass = s->density * s->volume;
        ++cfg->nspecies;
    }
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(c, "sources")) {
        if (rc != 0) {
            break;
        }
        if (cfg->nsource == PT_MAX_SOURCES) {
            rc = perr(err, n, "lagrangian: at most %d sources", PT_MAX_SOURCES);
            break;
        }
        PtSource *q = &cfg->source[cfg->nsource];
        const char *nm = hem_option_string(qs, it, "name");
        snprintf(q->name, sizeof q->name, "%s", nm ? nm : "");
        const char *sp = hem_option_string(qs, it, "species");
        q->species = -1;
        for (int k = 0; k < cfg->nspecies; ++k) {
            if (sp && strcmp(cfg->species[k].name, sp) == 0) {
                q->species = k;
            }
        }
        if (q->species < 0) {
            rc = perr(err, n, "lagrangian: source %d: no species '%s'", cfg->nsource, sp ? sp : "");
            break;
        }
        vec3(it, "min", 0.0, q->lo);
        vec3(it, "max", 0.0, q->hi);
        for (int a = 0; a < 3; ++a) {
            if (!(q->hi[a] >= q->lo[a])) {
                rc = perr(err, n, "lagrangian: source %d: max is below min", cfg->nsource);
            }
        }
        q->count = hem_option_number(qs, it, "count");
        q->rate = hem_option_number(qs, it, "rate");
        q->start = hem_option_number(qs, it, "start");
        q->stop = hem_option_number(qs, it, "stop");
        vec3(it, "velocity", 0.0, q->velocity);
        vec3(it, "velocity_spread", 0.0, q->spread);
        q->size_spread = hem_option_number(qs, it, "size_spread");
        ++cfg->nsource;
    }
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(c, "boundaries")) {
        const char *w = hem_option_string(bs, it, "where");
        const PtWall t = (PtWall)choice(hem_option_string(bs, it, "type"), wall, 3);
        for (int f = 0; f < 6; ++f) {
            if (w && (strcmp(w, "all") == 0 || strcmp(w, face[f]) == 0)) {
                cfg->wall[f] = t;
            }
        }
    }
    for (int a = 0; rc == 0 && a < 3; ++a) {
        if ((cfg->wall[2 * a] == PT_WALL_PERIODIC) != (cfg->wall[2 * a + 1] == PT_WALL_PERIODIC)) {
            rc = perr(err, n,
                      "lagrangian: a periodic face needs its opposite face periodic (%s, %s)",
                      face[2 * a], face[2 * a + 1]);
        }
    }
    cJSON_Delete(c);
    return rc;
}
