/*
 * The option sets of the world model (see schema/options.h): material physics groups, the
 * world block, regions, physics modules and their kinds, couplings, outputs, frames, the
 * environment, object placement, and the operators' parameters. These are edited as JSON; the
 * material groups also say where each value lives in HemMaterialPhysics, and the loader parses
 * and checks those groups from the set itself.
 */
#include "schema/sets.h"

#include "hem/scene.h"

#include <stddef.h>

/* clang-format off */
#define BIG 1e300
#define OFF(field) offsetof(HemMaterialPhysics, field)
/* key, type, unit, min, max, min_open, required, def, def_str, choices, description */
/* one option, as designated initializers: key, type, unit, min, max, min_open, required,
 * default, default string, choices, help, offset, flags, ref */
#define W(k, t, u, lo, hi, open, req, d, ds, ch, h, off, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = (off), .flags = (fl), .ref = (r)}
/* the same with a `when` rule (the option applies only then) */
#define WW(wh, k, t, u, lo, hi, open, req, d, ds, ch, h, off, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = (off), .flags = (fl), .ref = (r), .when = (wh)}
#define OPT(key, type, unit, lo, hi, open, req, def, defs, choices, desc) \
    W(key, type, unit, lo, hi, open, req, def, defs, choices, desc, HEM_NO_OFFSET, 0, NULL)
/* the same with flags and a reference kind (or array element set) */
#define OPTX(key, type, unit, lo, hi, open, req, def, defs, choices, desc, flags, ref) \
    W(key, type, unit, lo, hi, open, req, def, defs, choices, desc, HEM_NO_OFFSET, flags, ref)
#define ANIM HEM_OPTF_ANIMATABLE
#define DENSITY \
    W("density", HEM_OPT_PROPERTY, "kg/m^3", 0.0, 1e6, 1, 0, 0.0, NULL, NULL, \
      "Mass density, one value shared by every group of the material.", OFF(density), \
      HEM_OPTF_SHARED, NULL)
/* clang-format on */

static const HemOption k_thermal[] = {
    DENSITY,
    W("conductivity", HEM_OPT_PROPERTY, "W/(m K)", 0.0, 1e5, 1, 0, 0.0, NULL, NULL,
      "Thermal conductivity.", OFF(conductivity), 0, NULL),
    W("heat_capacity", HEM_OPT_PROPERTY, "J/(kg K)", 0.0, 1e6, 1, 0, 0.0, NULL, NULL,
      "Specific heat capacity at constant pressure.", OFF(heat_capacity), 0, NULL),
    W("emissivity", HEM_OPT_PROPERTY, "1", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
      "Total hemispherical emissivity of the surface, 0 to 1.", OFF(emissivity), 0, NULL),
};

static const HemOption k_fluid[] = {
    W("eos", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, NULL, "incompressible|ideal_gas",
      "Equation of state: constant density, or p = rho R T / M.", HEM_NO_OFFSET, 0, NULL),
    DENSITY,
    W("viscosity", HEM_OPT_PROPERTY, "Pa s", 0.0, 1e9, 1, 0, 0.0, NULL, NULL, "Dynamic viscosity.",
      OFF(viscosity), 0, NULL),
    W("molar_mass", HEM_OPT_NUMBER, "kg/mol", 0.0, 10.0, 0, 0, 0.0, NULL, NULL,
      "Molar mass (ideal gas; must be > 0 then).", OFF(molar_mass), 0, NULL),
    W("gamma", HEM_OPT_NUMBER, "1", 0.0, 10.0, 0, 0, 0.0, NULL, NULL,
      "Heat capacity ratio cp / cv (ideal gas; must be > 1 then).", OFF(gamma), 0, NULL),
    W("surface_tension", HEM_OPT_NUMBER, "N/m", 0.0, 10.0, 0, 0, 0.0, NULL, NULL,
      "Surface tension against air.", OFF(surface_tension), 0, NULL),
    W("expansion", HEM_OPT_NUMBER, "1/K", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
      "Volumetric thermal expansion coefficient of a liquid (its buoyancy in natural "
      "convection; ideal gases use 1/T).",
      OFF(expansion), 0, NULL),
};

static const HemOption k_mech[] = {
    DENSITY,
    W("youngs_modulus", HEM_OPT_PROPERTY, "Pa", 0.0, 1e13, 1, 0, 0.0, NULL, NULL,
      "Young's modulus.", OFF(youngs_modulus), 0, NULL),
    W("poisson_ratio", HEM_OPT_PROPERTY, "1", -1.0, 0.5, 1, 0, 0.0, NULL, NULL,
      "Poisson's ratio, above -1 and at most 0.5.", OFF(poisson_ratio), 0, NULL),
    W("thermal_expansion", HEM_OPT_PROPERTY, "1/K", -1e-2, 1e-2, 0, 0, 0.0, NULL, NULL,
      "Linear thermal expansion coefficient.", OFF(thermal_expansion), 0, NULL),
    W("yield_strength", HEM_OPT_PROPERTY, "Pa", 0.0, 1e12, 1, 0, 0.0, NULL, NULL, "Yield strength.",
      OFF(yield_strength), 0, NULL),
    W("loss_factor", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
      "Material loss factor eta = 1/Q (damping) of compressional deformation: elastic waves "
      "lose 2 pi eta of their energy per cycle (0: perfectly elastic).",
      OFF(loss_factor), 0, NULL),
    W("shear_loss_factor", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
      "Loss factor of shear deformation (shear waves); 0: the same as loss_factor.",
      OFF(shear_loss_factor), 0, NULL),
};

static const HemOption k_acoustic[] = {
    DENSITY,
    W("sound_speed", HEM_OPT_PROPERTY, "m/s", 0.0, 1e5, 1, 0, 0.0, NULL, NULL,
      "Speed of sound (longitudinal waves).", OFF(sound_speed), 0, NULL),
    W("attenuation", HEM_OPT_PROPERTY, "Np/m", 0.0, 1e9, 0, 0, 0.0, NULL, NULL,
      "Amplitude attenuation of sound, the same at every frequency (a frequency-dependent part "
      "comes from the relaxation processes).",
      OFF(attenuation), 0, NULL),
    {.key = "relaxation_frequency",
     .type = HEM_OPT_ARRAY,
     .unit = "Hz",
     .min = 0.0,
     .max = 1e12,
     .min_open = 1,
     .help =
         "Relaxation frequencies of up to four relaxation processes (in air: "
         "oxygen and nitrogen); each absorbs most near its frequency and stiffens the medium above "
         "it.",
     .offset = OFF(relaxation_frequency),
     .max_count = HEM_ACOUSTIC_POLES},
    {.key = "relaxation_strength",
     .type = HEM_OPT_ARRAY,
     .unit = "1",
     .min = 0.0,
     .max = 10.0,
     .help = "Strength of each relaxation process, in the order of relaxation_frequency: the "
             "relative rise of the bulk modulus from below to above its frequency (delta K / K).",
     .offset = OFF(relaxation_strength),
     .max_count = HEM_ACOUSTIC_POLES},
    W("absorption", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
      "Normal-incidence absorption coefficient of this material's surfaces where sound meets a "
      "body acoustics treats as a wall (0: rigid, 1: fully absorbing).",
      OFF(absorption), 0, NULL),
};

static const HemOption k_phase[] = {
    W("melting_point", HEM_OPT_NUMBER, "K", 0.0, 1e5, 0, 0, 0.0, NULL, NULL,
      "Melting point at 1 atm.", OFF(melting_point), 0, NULL),
    W("latent_fusion", HEM_OPT_NUMBER, "J/kg", 0.0, 1e9, 0, 0, 0.0, NULL, NULL,
      "Latent heat of fusion.", OFF(latent_fusion), 0, NULL),
    W("boiling_point", HEM_OPT_NUMBER, "K", 0.0, 1e5, 0, 0, 0.0, NULL, NULL,
      "Boiling point at 1 atm.", OFF(boiling_point), 0, NULL),
    W("latent_vaporization", HEM_OPT_NUMBER, "J/kg", 0.0, 1e9, 0, 0, 0.0, NULL, NULL,
      "Latent heat of vaporization.", OFF(latent_vaporization), 0, NULL),
};

static const HemOption k_world[] = {
    W("end_time", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Simulated time to reach (0: not set).", HEM_NO_OFFSET, 0, NULL),
    W("window", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Synchronisation window between modules (0: chosen by the world).", HEM_NO_OFFSET, 0, NULL),
    W("playback_rate", HEM_OPT_NUMBER, "1", 0.0, BIG, 1, 0, 1.0, NULL, NULL,
      "Simulated seconds per second of playback on the shared time axis (animation, timeline).",
      HEM_NO_OFFSET, 0, NULL),
    W("time_offset", HEM_OPT_NUMBER, "s", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Playback time at which the simulation starts.", HEM_NO_OFFSET, 0, NULL),
    W("auto_couplings", HEM_OPT_BOOL, "", 0, 0, 0, 0, 1.0, NULL, NULL,
      "Wire the couplings two modules that share an object obviously need (one publishes a "
      "heat source the other reads) when the world is built; false: only the couplings listed.",
      HEM_NO_OFFSET, 0, NULL),
    W("dismissed", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Coupling advice set aside (Not now): it stays hidden until its estimate changes by an "
      "order of magnitude, and a wired coupling listed here is not wired.",
      HEM_NO_OFFSET, HEM_OPTF_ADVANCED, "world.dismissed"),
};

static const HemOption k_dismissed[] = {
    OPT("id", HEM_OPT_STRING, "", 0, 0, 0, 1, 0.0, NULL, NULL,
        "The advice's id (couple:em.loss_density>heat.source, suggest:heat@slab, ...)."),
    OPT("key", HEM_OPT_STRING, "", 0, 0, 0, 0, 0.0, "-", NULL,
        "The order of magnitude of its estimate when it was set aside (e+01)."),
};

/* clang-format off */
static const HemOption k_units[] = {
    OPT("length", HEM_OPT_NUMBER, "m", 0.0, 1e30, 1, 0, 1.0, NULL, NULL,
        "One length unit of the module, in metres (1e-9: nanometres)."),
    OPT("time", HEM_OPT_NUMBER, "s", 0.0, 1e30, 1, 0, 1.0, NULL, NULL,
        "One time unit of the module, in seconds (1e-15: femtoseconds)."),
    OPT("energy", HEM_OPT_NUMBER, "J", 0.0, 1e60, 1, 0, 1.0, NULL, NULL,
        "One energy unit of the module, in joules (1.602176634e-19: electronvolts)."),
};

static const HemOption k_frame[] = {
    OPT("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL, "Unique frame name."),
    OPTX("parent", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
        "Parent frame, defined earlier in the list (absent: the world's root).", 0, "frame"),
    OPT("kind", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "fixed", "fixed|rotating|moving|enu",
        "fixed; rotating about axis at rate; moving at velocity; enu: East-North-Up on the "
        "parent body's surface at lat, lon, height."),
    OPTX("origin", HEM_OPT_VEC3, "m", -1e300, 1e300, 0, 0, 0.0, NULL, NULL,
        "Origin in the parent at the epoch (not for enu).", ANIM, NULL),
    OPTX("rotation_axis", HEM_OPT_VEC3, "1", -1e300, 1e300, 0, 0, 0.0, NULL, NULL,
        "Orientation in the parent: axis of a rotation by rotation_angle.", ANIM, NULL),
    OPTX("rotation_angle", HEM_OPT_NUMBER, "deg", -360.0, 360.0, 0, 0, 0.0, NULL, NULL,
        "Orientation in the parent: angle about rotation_axis.", ANIM, NULL),
    OPT("axis", HEM_OPT_VEC3, "1", -1e300, 1e300, 0, 0, 0.0, NULL, NULL,
        "Rotating: the spin axis, in the frame."),
    OPTX("rate", HEM_OPT_NUMBER, "rad/s", -1e30, 1e30, 0, 0, 0.0, NULL, NULL,
        "Rotating: angular rate (Earth: 7.2921159e-5).", ANIM, NULL),
    OPTX("velocity", HEM_OPT_VEC3, "m/s", -1e300, 1e300, 0, 0, 0.0, NULL, NULL,
        "Moving: velocity of the origin in the parent.", ANIM, NULL),
    OPT("epoch", HEM_OPT_NUMBER, "s", -1e300, 1e300, 0, 0, 0.0, NULL, NULL,
        "World time at which origin and orientation hold."),
    OPTX("lat", HEM_OPT_NUMBER, "deg", -90.0, 90.0, 0, 0, 0.0, NULL, NULL,
        "ENU: geodetic latitude.", ANIM, NULL),
    OPTX("lon", HEM_OPT_NUMBER, "deg", -360.0, 360.0, 0, 0, 0.0, NULL, NULL,
        "ENU: longitude (east positive).", ANIM, NULL),
    OPTX("height", HEM_OPT_NUMBER, "m", -1e12, 1e12, 0, 0, 0.0, NULL, NULL,
        "ENU: height above the ellipsoid.", ANIM, NULL),
    OPT("equatorial_radius", HEM_OPT_NUMBER, "m", 0.0, 1e15, 1, 0, 6378137.0, NULL, NULL,
        "ENU: the parent body's equatorial radius (default: Earth, WGS84)."),
    OPT("flattening", HEM_OPT_NUMBER, "1", 0.0, 0.999, 0, 0, 0.0033528106647474805, NULL, NULL,
        "ENU: the parent body's flattening (a - b) / a (default: Earth, WGS84)."),
};

static const HemOption k_environment[] = {
    OPTX("frame", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
        "Frame the vectors and centres are given in (absent: the root).", 0, "frame"),
    OPT("gravity", HEM_OPT_OBJECT, "", 0, 0, 0, 0, 0.0, NULL, "environment.gravity",
        "Gravity."),
    OPT("ambient", HEM_OPT_OBJECT, "", 0, 0, 0, 0, 0.0, NULL, "environment.ambient",
        "The surrounding medium."),
    OPT("radiation", HEM_OPT_OBJECT, "", 0, 0, 0, 0, 0.0, NULL, "environment.radiation",
        "Radiation from a distant source and the background."),
    OPT("magnetic_field", HEM_OPT_OBJECT, "", 0, 0, 0, 0, 0.0, NULL,
        "environment.magnetic_field", "The ambient magnetic field."),
};

static const HemOption k_env_gravity[] = {
    OPT("model", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "none", "none|uniform|point_mass",
        "none; uniform (vector); point_mass (mu, center, radius, j2)."),
    OPTX("vector", HEM_OPT_VEC3, "m/s^2", -1e30, 1e30, 0, 0, 0.0, NULL, NULL,
        "Uniform gravity (Earth's surface: [0, 0, -9.80665] in an ENU frame).", ANIM, NULL),
    OPTX("mu", HEM_OPT_NUMBER, "m^3/s^2", 0.0, 1e30, 0, 0, 0.0, NULL, NULL,
        "Point mass: G M (Earth 3.986004418e14, Mars 4.282837e13, Moon 4.9048695e12).", ANIM, NULL),
    OPTX("center", HEM_OPT_VEC3, "m", -1e300, 1e300, 0, 0, 0.0, NULL, NULL,
        "Point mass: centre of the body.", ANIM, NULL),
    OPT("radius", HEM_OPT_NUMBER, "m", 0.0, 1e15, 0, 0, 0.0, NULL, NULL,
        "Point mass: body radius (J2 reference; gravity falls linearly inside)."),
    OPT("j2", HEM_OPT_NUMBER, "1", -1.0, 1.0, 0, 0, 0.0, NULL, NULL,
        "Point mass: oblateness term about the frame's z axis (Earth 1.08263e-3)."),
};

static const HemOption k_env_ambient[] = {
    OPTX("pressure", HEM_OPT_NUMBER, "Pa", 0.0, 1e15, 0, 0, 0.0, NULL, NULL,
        "Ambient pressure (0: vacuum).", ANIM, NULL),
    OPTX("temperature", HEM_OPT_NUMBER, "K", 0.0, 1e9, 0, 0, 0.0, NULL, NULL,
        "Ambient temperature.", ANIM, NULL),
    OPTX("density", HEM_OPT_NUMBER, "kg/m^3", 0.0, 1e6, 0, 0, 0.0, NULL, NULL,
        "Ambient density (0: not given).", ANIM, NULL),
    OPT("composition", HEM_OPT_MAP, "1", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
        "Mole fractions by species, e.g. {\"N2\": 0.78, \"O2\": 0.21}."),
};

static const HemOption k_env_radiation[] = {
    OPTX("irradiance", HEM_OPT_NUMBER, "W/m^2", 0.0, 1e30, 0, 0, 0.0, NULL, NULL,
        "Irradiance from a distant source (the Sun at 1 au: 1361).", ANIM, NULL),
    OPTX("direction", HEM_OPT_VEC3, "1", -1e300, 1e300, 0, 0, 0.0, NULL, NULL,
        "Direction towards the source.", ANIM, NULL),
    OPTX("background_temperature", HEM_OPT_NUMBER, "K", 0.0, 1e9, 0, 0, 0.0, NULL, NULL,
        "Temperature of the sky or space background (deep space: 2.725).", ANIM, NULL),
};

static const HemOption k_env_magnetic[] = {
    OPT("model", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "none", "none|uniform|dipole",
        "none; uniform (vector); dipole (moment, center)."),
    OPTX("vector", HEM_OPT_VEC3, "T", -1e30, 1e30, 0, 0, 0.0, NULL, NULL,
        "Uniform magnetic flux density.", ANIM, NULL),
    OPTX("moment", HEM_OPT_VEC3, "A m^2", -1e300, 1e300, 0, 0, 0.0, NULL, NULL,
        "Dipole moment (Earth: about 8e22).", ANIM, NULL),
    OPTX("center", HEM_OPT_VEC3, "m", -1e300, 1e300, 0, 0, 0.0, NULL, NULL,
        "Dipole centre.", ANIM, NULL),
};

static const HemOption k_object[] = {
    OPTX("frame", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
        "Frame the object is placed in (absent: the scene's own frame).", 0, "frame"),
};
/* clang-format on */

/* clang-format off */
#define LISTS "materials|objects|sources|probes|monitors|ports|species|particle_sources|" \
              "regions|physics|couplings|outputs|frames|feature_types|features"
static const HemOption k_op_patch[] = {
    OPT("patch", HEM_OPT_ANY, "", 0, 0, 0, 1, 0.0, NULL, NULL,
        "JSON merge patch (RFC 7386) for the top level: objects merge, values replace, null "
        "removes."),
};
static const HemOption k_op_item[] = {
    OPT("list", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL, LISTS, "The list."),
    OPT("item", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
        "item.add: the new entry, in the scene format."),
    OPT("name", HEM_OPT_STRING, "", 0, 0, 0, 0, 0.0, NULL, NULL, "The entry's name."),
    OPT("index", HEM_OPT_INTEGER, "", 0.0, 1e9, 0, 0, 0.0, NULL, NULL,
        "The entry's index (instead of its name)."),
    OPT("patch", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
        "item.update / item.duplicate: merge patch for the entry."),
    OPT("new_name", HEM_OPT_STRING, "", 0, 0, 0, 0, 0.0, NULL, NULL,
        "item.duplicate: name of the copy (default: the next free numbered name)."),
};
static const HemOption k_op_prop[] = {
    OPT("path", HEM_OPT_STRING, "", 0, 0, 0, 1, 0.0, NULL, NULL,
        "Property path: segments separated by '/', list entries by index or name, e.g. "
        "materials/copper/thermal/conductivity."),
    OPT("value", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
        "property.set: the value (checked against the property's option when it has one)."),
};
static const HemOption k_op_entity[] = {
    OPT("entity", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL, "The object."),
    OPT("region", HEM_OPT_NAME, "", 0, 47, 0, 0, 0.0, NULL, NULL,
        "entity.physics.attach: the region (default: named after the object)."),
    OPT("cell", HEM_OPT_VEC3, "m", 0.0, 1e299, 1, 0, 0.0, NULL, NULL,
        "entity.physics.attach: cell size of the region (needed when it is new)."),
    OPT("modules", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
        "entity.physics.attach: physics entries {name, kind, ...} to put on the region."),
    OPT("new_name", HEM_OPT_NAME, "", 0, 47, 0, 0, 0.0, NULL, NULL,
        "entity.rename: the new name."),
};
/* the capability registry's ids (src/doc/capability.c; unit.capabilities checks they agree) */
#define CAPABILITIES                                                                               \
    "core|modelling|electronics|drawings|project|physics.em|physics.particles|physics.heat|"       \
    "physics.acoustics|physics.fluid|physics.structures|world|generate|content"
static const HemOption k_op_capability[] = {
    OPT("capability", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL, CAPABILITIES,
        "The capability: modelling, electronics, drawings, project (management), physics.em, "
        "physics.heat, ..., world, generate, content."),
    OPT("on", HEM_OPT_BOOL, "", 0, 1, 0, 1, 0.0, NULL, NULL,
        "true turns it on, false off (off hides it in the app; nothing is deleted)."),
};
static const HemOption k_op_dismiss[] = {
    OPT("key", HEM_OPT_STRING, "", 0, 95, 0, 1, 0.0, NULL, NULL,
        "The suggestion's key (capabilities_get lists the suggestions with their keys)."),
};
/* the template ids (src/doc/capability.c; unit.capability_suggest checks they agree) */
static const HemOption k_op_template[] = {
    OPT("template", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL,
        "antenna|cooling|flow|structure|room|beam|product", "The kind of project."),
};
static const HemOption k_op_physics[] = {
    OPT("material", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL, "The material."),
    OPT("set", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
        "{group: {key: value}} merged into the material's groups (null removes a key)."),
    OPT("remove_group", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, NULL,
        "thermal|fluid|mechanical|acoustic|phase_change", "A group to remove."),
};
/* clang-format on */

static const HemOption k_region[] = {
    W("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "Unique name; 'domain' is reserved for the electromagnetic domain.", HEM_NO_OFFSET, 0, NULL),
    W("min", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Lower corner (required unless the region is attached to an entity).", HEM_NO_OFFSET, 0,
      NULL),
    W("max", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Upper corner, greater than min on every axis (required unless attached to an entity).",
      HEM_NO_OFFSET, 0, NULL),
    W("cell", HEM_OPT_VEC3, "m", 0.0, BIG, 1, 1, 0.0, NULL, NULL,
      "Cell size (grid limits as for the domain).", HEM_NO_OFFSET, 0, NULL),
    OPTX("frame", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
         "Frame the region is placed in (absent: the world's root).", 0, "frame"),
    OPTX("entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
         "Object the region is attached to: its box follows the object's bounds.", 0, "object"),
};

/* clang-format off */
#define PHYSICS_COMMON(kind_choices)                                                               \
    OPT("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,                                    \
        "Unique module name; its fields are called name.field."),                                  \
    OPT("kind", HEM_OPT_NAME, "", 0, 31, 0, 1, 0.0, NULL, kind_choices,                            \
        "Which physics module runs."),                                                             \
    OPTX("region", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "domain", NULL,                              \
        "Region it runs on ('domain': the electromagnetic domain).", 0, "region"),                              \
    OPT("units", HEM_OPT_OBJECT, "", 0, 0, 0, 0, 0.0, NULL, "units",                               \
        "The module's own length, time and energy units (default SI); the world converts.")
/* clang-format on */

static const HemOption k_physics[] = {PHYSICS_COMMON(NULL)};

static const HemOption k_mod_source[] = {
    PHYSICS_COMMON("source"),
    W("power_density", HEM_OPT_NUMBER, "W/m^3", -1e15, 1e15, 0, 0, 1e6, NULL, NULL,
      "Mean heat-source density over the region.", HEM_NO_OFFSET, ANIM, NULL),
    W("modulation", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
      "Depth of a sinusoidal modulation, 0 to 1.", HEM_NO_OFFSET, ANIM, NULL),
    W("frequency", HEM_OPT_NUMBER, "Hz", 0.0, 1e15, 0, 0, 0.0, NULL, NULL,
      "Frequency of the modulation.", HEM_NO_OFFSET, ANIM, NULL),
    W("max_step", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Largest step it takes (0: one step per window).", HEM_NO_OFFSET, 0, NULL),
};

static const HemOption k_mod_relax[] = {
    PHYSICS_COMMON("relaxation"),
    W("tau", HEM_OPT_NUMBER, "s", 0.0, 1e12, 1, 0, 1.0, NULL, NULL,
      "Relaxation time: du/dt = source - u / tau.", HEM_NO_OFFSET, 0, NULL),
    W("initial", HEM_OPT_NUMBER, "J/m^3", -1e30, 1e30, 0, 0, 0.0, NULL, NULL,
      "Energy density at the start.", HEM_NO_OFFSET, 0, NULL),
    W("max_step", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Largest step it takes (0: one step per window).", HEM_NO_OFFSET, 0, NULL),
};

static const HemOption k_coupling[] = {
    W("from", HEM_OPT_FIELD, "", 0, 0, 0, 1, 0.0, NULL, NULL,
      "Field published by a module, \"module.field\".", HEM_NO_OFFSET, 0, NULL),
    W("to", HEM_OPT_FIELD, "", 0, 0, 0, 1, 0.0, NULL, NULL,
      "Field another module needs, \"module.field\".", HEM_NO_OFFSET, 0, NULL),
    W("kind", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "direct", "direct|time_averaged|picard",
      "direct: held over each window; time_averaged: window mean delivered for the next window; "
      "picard: windows repeated until the exchange settles.",
      HEM_NO_OFFSET, 0, NULL),
    W("transfer", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "trilinear", "trilinear|conservative",
      "trilinear interpolates values; conservative keeps integrals of cell densities.",
      HEM_NO_OFFSET, 0, NULL),
    W("fill", HEM_OPT_NUMBER, "", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Value where the destination lies outside the source region.", HEM_NO_OFFSET, 0, NULL),
    W("max_iterations", HEM_OPT_INTEGER, "", 0.0, 1000.0, 0, 0, 0.0, NULL, NULL,
      "Picard: iterations per window (0: 20).", HEM_NO_OFFSET, 0, NULL),
    W("tolerance", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
      "Picard: relative change that ends a window (0: 1e-6).", HEM_NO_OFFSET, 0, NULL),
    W("theta", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
      "Picard: weight of the end-of-window value (0: 0.5).", HEM_NO_OFFSET, 0, NULL),
};

static const HemOption k_output[] = {
    W("field", HEM_OPT_FIELD, "", 0, 0, 0, 1, 0.0, NULL, NULL, "Field to write, \"module.field\".",
      HEM_NO_OFFSET, 0, NULL),
    W("kind", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL, "series|slice|volume",
      "series: values at a point over time; slice: a plane; volume: the whole field.",
      HEM_NO_OFFSET, 0, NULL),
    W("file", HEM_OPT_PATH, "", 0, 255, 0, 1, 0.0, NULL, NULL,
      "Relative path in the output folder.", HEM_NO_OFFSET, 0, NULL),
    W("every", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Interval between writes (0: every window).", HEM_NO_OFFSET, 0, NULL),
    WW("kind=series", "at", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "Point of a series.", HEM_NO_OFFSET, 0, NULL),
    WW("kind=slice", "axis", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "x", "x|y|z", "Normal of a slice.",
       HEM_NO_OFFSET, 0, NULL),
    WW("kind=slice", "position", HEM_OPT_NUMBER, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "Position of a slice along its axis.", HEM_NO_OFFSET, 0, NULL),
};

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* one set, as designated initializers: id, title, location, description, options, count,
 * strict */
#define S(i, t, loc, d, opts, n, st)                                                               \
    {                                                                                              \
        .id = (i), .title = (t), .location = (loc), .description = (d), .options = (opts),         \
        .count = (n), .strict = (st)                                                               \
    }

/* custom features (docs/suite/cad.md, C0.6; src/doc/feature.h) */
static const HemOption k_feature_type[] = {
    OPT("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
        "The type's name: the operator op_call runs, and what each call's type names."),
    OPT("title", HEM_OPT_STRING, "", 0, 95, 0, 0, 0.0, NULL, NULL,
        "What people see: the operator's title and its undo label."),
    OPT("description", HEM_OPT_STRING, "", 0, 1023, 0, 0, 0.0, NULL, NULL,
        "One line on what it makes, as op_list shows it."),
    OPT("options", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
        "Its parameters: a list of options in the schema language options_schema uses (key, "
        "type number, integer, boolean, string, enum, vec3 or name, unit, min, max, default, "
        "choices, description)."),
    OPT("body", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
        "A node graph: nodes (parameter, read and the node kinds) linked by their inputs, and "
        "outputs that write node values to property paths ({key} fills in a parameter)."),
    OPT("id", HEM_OPT_STRING, "", 0, 16, 0, 0, 0.0, NULL, NULL, "Stable id (read only)."),
};

static const HemOption k_feature[] = {
    OPT("type", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
        "The feature type this call runs (a name of feature_types)."),
    OPT("params", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
        "The call's parameters, checked against its type's options."),
    OPT("id", HEM_OPT_STRING, "", 0, 16, 0, 0, 0.0, NULL, NULL, "Stable id (read only)."),
};

static const HemOptionSet k_sets[] = {
    S("material.thermal", "Thermal", "materials[].thermal",
      "Heat conduction and radiation properties of a material.", k_thermal, N(k_thermal), 1),
    S("material.fluid", "Fluid", "materials[].fluid", "Properties of a liquid or gas.", k_fluid,
      N(k_fluid), 1),
    S("material.mechanical", "Mechanical", "materials[].mechanical",
      "Elastic and strength properties of a solid.", k_mech, N(k_mech), 1),
    S("material.acoustic", "Acoustic", "materials[].acoustic", "Sound propagation properties.",
      k_acoustic, N(k_acoustic), 1),
    S("material.phase_change", "Phase change", "materials[].phase_change",
      "Melting and boiling points and latent heats.", k_phase, N(k_phase), 1),
    S("world", "World", "world", "Run length and synchronisation of the world.", k_world,
      N(k_world), 0),
    S("world.dismissed", "Dismissed coupling advice", "world.dismissed[]",
      "One coupling advice set aside, with the order of magnitude of its estimate then.",
      k_dismissed, N(k_dismissed), 0),
    S("region", "Region", "regions[]", "A box with its own grid for modules to run on.", k_region,
      N(k_region), 0),
    S("physics", "Physics module", "physics[]",
      "A module of the world; each kind adds its own options (module.<kind>).", k_physics,
      N(k_physics), 0),
    S("coupling", "Coupling", "couplings[]", "How a field moves from one module to another.",
      k_coupling, N(k_coupling), 0),
    S("output", "Output", "outputs[]", "A field written to a file while the world runs.", k_output,
      N(k_output), 0),
    S("module.source", "Heat source", "physics[] (kind source)",
      "Publishes q (W/m^3): a uniform heat-source density, optionally modulated, on its region. "
      "A reference module for building and testing couplings.",
      k_mod_source, N(k_mod_source), 1),
    S("units", "Unit scales", "physics[].units",
      "A module's own units, in SI; values it publishes and needs are converted at couplings.",
      k_units, N(k_units), 1),
    S("frame", "Reference frame", "frames[]",
      "A frame of the world's frame tree, placed in its parent.", k_frame, N(k_frame), 1),
    S("environment", "Environment", "environment",
      "Gravity, ambient medium, radiation and magnetic field the modules read.", k_environment,
      N(k_environment), 1),
    S("environment.gravity", "Gravity", "environment.gravity", "The gravity model.", k_env_gravity,
      N(k_env_gravity), 1),
    S("environment.ambient", "Ambient medium", "environment.ambient",
      "Pressure, temperature, density and composition around everything.", k_env_ambient,
      N(k_env_ambient), 1),
    S("environment.radiation", "Radiation", "environment.radiation",
      "A distant source and the background.", k_env_radiation, N(k_env_radiation), 1),
    S("environment.magnetic_field", "Magnetic field", "environment.magnetic_field",
      "The ambient magnetic field.", k_env_magnetic, N(k_env_magnetic), 1),
    S("op.scene.patch", "Patch scene", "operator", "Parameters of the scene.patch operator.",
      k_op_patch, N(k_op_patch), 0),
    S("op.item", "List entry", "operator",
      "Parameters of the item.add, item.update, item.remove and item.duplicate operators.",
      k_op_item, N(k_op_item), 0),
    S("op.property", "Property", "operator",
      "Parameters of the property.set and property.unset operators.", k_op_prop, N(k_op_prop), 0),
    S("op.entity", "Entity", "operator",
      "Parameters of the entity operators (attach / detach physics, rename, remove).", k_op_entity,
      N(k_op_entity), 0),
    S("op.material.physics", "Material physics", "operator",
      "Parameters of the material.physics operator.", k_op_physics, N(k_op_physics), 0),
    S("op.project.dismiss", "Suggestion", "operator",
      "Parameters of the project.capability.dismiss operator.", k_op_dismiss, N(k_op_dismiss), 1),
    S("op.project.template", "Template", "operator",
      "Parameters of the project.template.apply operator.", k_op_template, N(k_op_template), 1),
    S("op.project.capability", "Capability", "operator",
      "Parameters of the project.capability.set operator.", k_op_capability, N(k_op_capability), 1),
    S("object", "Object placement", "objects[]",
      "Version 2 keys of an object (its electromagnetic keys are in docs/scene-format.md).",
      k_object, N(k_object), 0),
    S("feature_type", "Feature type", "feature_types[]",
      "An operator the document defines: its parameters and a node-graph body.", k_feature_type,
      N(k_feature_type), 1),
    S("feature", "Feature", "features[]",
      "A call of a feature type, evaluated again whenever the document changes.", k_feature,
      N(k_feature), 1),
    S("module.relaxation", "Relaxation store", "physics[] (kind relaxation)",
      "Needs source (W/m^3), publishes u (J/m^3) with du/dt = source - u / tau, solved exactly. "
      "A reference module for building and testing couplings.",
      k_mod_relax, N(k_mod_relax), 1),
};

const HemOptionSet *hem_schema_world_sets(int *count) {
    *count = N(k_sets);
    return k_sets;
}
