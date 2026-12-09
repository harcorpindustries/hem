#include "world/options.h"

#include "heat/heat_options.h"
#include "world/module_em.h"
#include "hem/scene.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* clang-format off */
#define BIG 1e300
#define OFF(field) ((long)offsetof(HemMaterialPhysics, field))
/* key, type, unit, min, max, min_open, required, def, def_str, choices, description */
#define OPT(key, type, unit, lo, hi, open, req, def, defs, choices, desc) \
    {key, type, unit, lo, hi, open, req, def, defs, choices, desc, -1, 0, NULL}
/* the same with flags and a reference kind (or array element set) */
#define OPTX(key, type, unit, lo, hi, open, req, def, defs, choices, desc, flags, ref) \
    {key, type, unit, lo, hi, open, req, def, defs, choices, desc, -1, flags, ref}
#define ANIM HEM_OPTF_ANIMATABLE
#define DENSITY \
    {"density", HEM_OPT_PROPERTY, "kg/m^3", 0.0, 1e6, 1, 0, 0.0, NULL, NULL, \
     "Mass density (shared by every group).", OFF(density), 0, NULL}
/* clang-format on */

static const HemOption k_thermal[] = {
    DENSITY,
    {"conductivity", HEM_OPT_PROPERTY, "W/(m K)", 0.0, 1e5, 1, 0, 0.0, NULL, NULL,
     "Thermal conductivity.", OFF(conductivity), 0, NULL},
    {"heat_capacity", HEM_OPT_PROPERTY, "J/(kg K)", 0.0, 1e6, 1, 0, 0.0, NULL, NULL,
     "Specific heat capacity at constant pressure.", OFF(heat_capacity), 0, NULL},
    {"emissivity", HEM_OPT_PROPERTY, "1", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
     "Total hemispherical emissivity of the surface, 0 to 1.", OFF(emissivity), 0, NULL},
};

static const HemOption k_fluid[] = {
    {"eos", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, NULL, "incompressible|ideal_gas",
     "Equation of state: constant density, or p = rho R T / M.", -1, 0, NULL},
    DENSITY,
    {"viscosity", HEM_OPT_PROPERTY, "Pa s", 0.0, 1e9, 1, 0, 0.0, NULL, NULL, "Dynamic viscosity.",
     OFF(viscosity), 0, NULL},
    {"molar_mass", HEM_OPT_NUMBER, "kg/mol", 0.0, 10.0, 0, 0, 0.0, NULL, NULL,
     "Molar mass (ideal gas; must be > 0 then).", OFF(molar_mass), 0, NULL},
    {"gamma", HEM_OPT_NUMBER, "1", 0.0, 10.0, 0, 0, 0.0, NULL, NULL,
     "Heat capacity ratio cp / cv (ideal gas; must be > 1 then).", OFF(gamma), 0, NULL},
    {"surface_tension", HEM_OPT_NUMBER, "N/m", 0.0, 10.0, 0, 0, 0.0, NULL, NULL,
     "Surface tension against air.", OFF(surface_tension), 0, NULL},
};

static const HemOption k_mech[] = {
    DENSITY,
    {"youngs_modulus", HEM_OPT_PROPERTY, "Pa", 0.0, 1e13, 1, 0, 0.0, NULL, NULL, "Young's modulus.",
     OFF(youngs_modulus), 0, NULL},
    {"poisson_ratio", HEM_OPT_PROPERTY, "1", -1.0, 0.5, 1, 0, 0.0, NULL, NULL,
     "Poisson's ratio, above -1 and at most 0.5.", OFF(poisson_ratio), 0, NULL},
    {"thermal_expansion", HEM_OPT_PROPERTY, "1/K", -1e-2, 1e-2, 0, 0, 0.0, NULL, NULL,
     "Linear thermal expansion coefficient.", OFF(thermal_expansion), 0, NULL},
    {"yield_strength", HEM_OPT_PROPERTY, "Pa", 0.0, 1e12, 1, 0, 0.0, NULL, NULL, "Yield strength.",
     OFF(yield_strength), 0, NULL},
};

static const HemOption k_acoustic[] = {
    DENSITY,
    {"sound_speed", HEM_OPT_PROPERTY, "m/s", 0.0, 1e5, 1, 0, 0.0, NULL, NULL,
     "Speed of sound (longitudinal waves).", OFF(sound_speed), 0, NULL},
    {"attenuation", HEM_OPT_PROPERTY, "Np/m", 0.0, 1e9, 0, 0, 0.0, NULL, NULL,
     "Amplitude attenuation of sound.", OFF(attenuation), 0, NULL},
};

static const HemOption k_phase[] = {
    {"melting_point", HEM_OPT_NUMBER, "K", 0.0, 1e5, 0, 0, 0.0, NULL, NULL,
     "Melting point at 1 atm.", OFF(melting_point), 0, NULL},
    {"latent_fusion", HEM_OPT_NUMBER, "J/kg", 0.0, 1e9, 0, 0, 0.0, NULL, NULL,
     "Latent heat of fusion.", OFF(latent_fusion), 0, NULL},
    {"boiling_point", HEM_OPT_NUMBER, "K", 0.0, 1e5, 0, 0, 0.0, NULL, NULL,
     "Boiling point at 1 atm.", OFF(boiling_point), 0, NULL},
    {"latent_vaporization", HEM_OPT_NUMBER, "J/kg", 0.0, 1e9, 0, 0, 0.0, NULL, NULL,
     "Latent heat of vaporization.", OFF(latent_vaporization), 0, NULL},
};

static const HemOption k_world[] = {
    {"end_time", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
     "Simulated time to reach (0: not set).", -1, 0, NULL},
    {"window", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
     "Synchronisation window between modules (0: chosen by the world).", -1, 0, NULL},
    {"playback_rate", HEM_OPT_NUMBER, "1", 0.0, BIG, 1, 0, 1.0, NULL, NULL,
     "Simulated seconds per second of playback on the shared time axis (animation, timeline).", -1,
     0, NULL},
    {"time_offset", HEM_OPT_NUMBER, "s", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
     "Playback time at which the simulation starts.", -1, 0, NULL},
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
              "regions|physics|couplings|outputs|frames"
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
static const HemOption k_op_physics[] = {
    OPT("material", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL, "The material."),
    OPT("set", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
        "{group: {key: value}} merged into the material's groups (null removes a key)."),
    OPT("remove_group", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, NULL,
        "thermal|fluid|mechanical|acoustic|phase_change", "A group to remove."),
};
/* clang-format on */

static const HemOption k_region[] = {
    {"name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
     "Unique name; 'domain' is reserved for the electromagnetic domain.", -1, 0, NULL},
    {"min", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
     "Lower corner (required unless the region is attached to an entity).", -1, 0, NULL},
    {"max", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
     "Upper corner, greater than min on every axis (required unless attached to an entity).", -1, 0,
     NULL},
    {"cell", HEM_OPT_VEC3, "m", 0.0, BIG, 1, 1, 0.0, NULL, NULL,
     "Cell size (grid limits as for the domain).", -1, 0, NULL},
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
    {"power_density", HEM_OPT_NUMBER, "W/m^3", -1e15, 1e15, 0, 0, 1e6, NULL, NULL,
     "Mean heat-source density over the region.", -1, ANIM, NULL},
    {"modulation", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
     "Depth of a sinusoidal modulation, 0 to 1.", -1, ANIM, NULL},
    {"frequency", HEM_OPT_NUMBER, "Hz", 0.0, 1e15, 0, 0, 0.0, NULL, NULL,
     "Frequency of the modulation.", -1, ANIM, NULL},
    {"max_step", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
     "Largest step it takes (0: one step per window).", -1, 0, NULL},
};

static const HemOption k_mod_relax[] = {
    PHYSICS_COMMON("relaxation"),
    {"tau", HEM_OPT_NUMBER, "s", 0.0, 1e12, 1, 0, 1.0, NULL, NULL,
     "Relaxation time: du/dt = source - u / tau.", -1, 0, NULL},
    {"initial", HEM_OPT_NUMBER, "J/m^3", -1e30, 1e30, 0, 0, 0.0, NULL, NULL,
     "Energy density at the start.", -1, 0, NULL},
    {"max_step", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
     "Largest step it takes (0: one step per window).", -1, 0, NULL},
};

static const HemOption k_coupling[] = {
    {"from", HEM_OPT_FIELD, "", 0, 0, 0, 1, 0.0, NULL, NULL,
     "Field published by a module, \"module.field\".", -1, 0, NULL},
    {"to", HEM_OPT_FIELD, "", 0, 0, 0, 1, 0.0, NULL, NULL,
     "Field another module needs, \"module.field\".", -1, 0, NULL},
    {"kind", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "direct", "direct|time_averaged|picard",
     "direct: held over each window; time_averaged: window mean delivered for the next window; "
     "picard: windows repeated until the exchange settles.",
     -1, 0, NULL},
    {"transfer", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "trilinear", "trilinear|conservative",
     "trilinear interpolates values; conservative keeps integrals of cell densities.", -1, 0, NULL},
    {"fill", HEM_OPT_NUMBER, "", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
     "Value where the destination lies outside the source region.", -1, 0, NULL},
    {"max_iterations", HEM_OPT_INTEGER, "", 0.0, 1000.0, 0, 0, 0.0, NULL, NULL,
     "Picard: iterations per window (0: 20).", -1, 0, NULL},
    {"tolerance", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
     "Picard: relative change that ends a window (0: 1e-6).", -1, 0, NULL},
    {"theta", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
     "Picard: weight of the end-of-window value (0: 0.5).", -1, 0, NULL},
};

static const HemOption k_output[] = {
    {"field", HEM_OPT_FIELD, "", 0, 0, 0, 1, 0.0, NULL, NULL, "Field to write, \"module.field\".",
     -1, 0, NULL},
    {"kind", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL, "series|slice|volume",
     "series: values at a point over time; slice: a plane; volume: the whole field.", -1, 0, NULL},
    {"file", HEM_OPT_PATH, "", 0, 255, 0, 1, 0.0, NULL, NULL, "Relative path in the output folder.",
     -1, 0, NULL},
    {"every", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
     "Interval between writes (0: every window).", -1, 0, NULL},
    {"at", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL, "Point of a series.", -1, 0, NULL},
    {"axis", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "x", "x|y|z", "Normal of a slice.", -1, 0, NULL},
    {"position", HEM_OPT_NUMBER, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
     "Position of a slice along its axis.", -1, 0, NULL},
};

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const HemOptionSet k_sets[] = {
    {"material.thermal", "Thermal", "materials[].thermal",
     "Heat conduction and radiation properties of a material.", k_thermal, N(k_thermal), 1},
    {"material.fluid", "Fluid", "materials[].fluid", "Properties of a liquid or gas.", k_fluid,
     N(k_fluid), 1},
    {"material.mechanical", "Mechanical", "materials[].mechanical",
     "Elastic and strength properties of a solid.", k_mech, N(k_mech), 1},
    {"material.acoustic", "Acoustic", "materials[].acoustic", "Sound propagation properties.",
     k_acoustic, N(k_acoustic), 1},
    {"material.phase_change", "Phase change", "materials[].phase_change",
     "Melting and boiling points and latent heats.", k_phase, N(k_phase), 1},
    {"world", "World", "world", "Run length and synchronisation of the world.", k_world, N(k_world),
     0},
    {"region", "Region", "regions[]", "A box with its own grid for modules to run on.", k_region,
     N(k_region), 0},
    {"physics", "Physics module", "physics[]",
     "A module of the world; each kind adds its own options (module.<kind>).", k_physics,
     N(k_physics), 0},
    {"coupling", "Coupling", "couplings[]", "How a field moves from one module to another.",
     k_coupling, N(k_coupling), 0},
    {"output", "Output", "outputs[]", "A field written to a file while the world runs.", k_output,
     N(k_output), 0},
    {"module.source", "Heat source", "physics[] (kind source)",
     "Publishes q (W/m^3): a uniform heat-source density, optionally modulated, on its region. "
     "A reference module for building and testing couplings.",
     k_mod_source, N(k_mod_source), 1},
    {"units", "Unit scales", "physics[].units",
     "A module's own units, in SI; values it publishes and needs are converted at couplings.",
     k_units, N(k_units), 1},
    {"frame", "Reference frame", "frames[]",
     "A frame of the world's frame tree, placed in its parent.", k_frame, N(k_frame), 1},
    {"environment", "Environment", "environment",
     "Gravity, ambient medium, radiation and magnetic field the modules read.", k_environment,
     N(k_environment), 1},
    {"environment.gravity", "Gravity", "environment.gravity", "The gravity model.", k_env_gravity,
     N(k_env_gravity), 1},
    {"environment.ambient", "Ambient medium", "environment.ambient",
     "Pressure, temperature, density and composition around everything.", k_env_ambient,
     N(k_env_ambient), 1},
    {"environment.radiation", "Radiation", "environment.radiation",
     "A distant source and the background.", k_env_radiation, N(k_env_radiation), 1},
    {"environment.magnetic_field", "Magnetic field", "environment.magnetic_field",
     "The ambient magnetic field.", k_env_magnetic, N(k_env_magnetic), 1},
    {"op.scene.patch", "Patch scene", "operator", "Parameters of the scene.patch operator.",
     k_op_patch, N(k_op_patch), 0},
    {"op.item", "List entry", "operator",
     "Parameters of the item.add, item.update, item.remove and item.duplicate operators.",
     k_op_item, N(k_op_item), 0},
    {"op.property", "Property", "operator",
     "Parameters of the property.set and property.unset operators.", k_op_prop, N(k_op_prop), 0},
    {"op.entity", "Entity", "operator",
     "Parameters of the entity operators (attach / detach physics, rename, remove).", k_op_entity,
     N(k_op_entity), 0},
    {"op.material.physics", "Material physics", "operator",
     "Parameters of the material.physics operator.", k_op_physics, N(k_op_physics), 0},
    {"object", "Object placement", "objects[]",
     "Version 2 keys of an object (its electromagnetic keys are in docs/scene-format.md).",
     k_object, N(k_object), 0},
    {"module.relaxation", "Relaxation store", "physics[] (kind relaxation)",
     "Needs source (W/m^3), publishes u (J/m^3) with du/dt = source - u / tau, solved exactly. "
     "A reference module for building and testing couplings.",
     k_mod_relax, N(k_mod_relax), 1},
};

/* The registry: the sets above, then the sets physics modules keep with their code. */
typedef struct ModuleSets {
    int (*count)(void);
    const HemOptionSet *(*at)(int index);
} ModuleSets;

static const ModuleSets k_module_sets[] = {
    {hem_em_option_set_count, hem_em_option_set_at},
    {hem_heat_option_set_count, hem_heat_option_set_at},
};

int hem_option_set_count(void) {
    int n = N(k_sets);
    for (int t = 0; t < N(k_module_sets); ++t) {
        n += k_module_sets[t].count();
    }
    return n;
}

const HemOptionSet *hem_option_set_at(int index) {
    if (index >= 0 && index < N(k_sets)) {
        return &k_sets[index];
    }
    index -= N(k_sets);
    for (int t = 0; index >= 0 && t < N(k_module_sets); ++t) {
        const int n = k_module_sets[t].count();
        if (index < n) {
            return k_module_sets[t].at(index);
        }
        index -= n;
    }
    return NULL;
}

const HemOptionSet *hem_option_set_find(const char *id) {
    for (int i = 0; id && i < hem_option_set_count(); ++i) {
        const HemOptionSet *set = hem_option_set_at(i);
        if (strcmp(set->id, id) == 0) {
            return set;
        }
    }
    return NULL;
}

const HemOption *hem_option_find(const HemOptionSet *set, const char *key) {
    for (int i = 0; set && key && i < set->count; ++i) {
        if (strcmp(set->options[i].key, key) == 0) {
            return &set->options[i];
        }
    }
    return NULL;
}

static const char *const k_type_names[] = {"number", "integer",  "boolean", "string",    "enum",
                                           "vec3",   "property", "name",    "field",     "path",
                                           "object", "map",      "array",   "reference", "any"};

cJSON *hem_option_set_json(const HemOptionSet *set) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", set->id);
    cJSON_AddStringToObject(o, "title", set->title);
    cJSON_AddStringToObject(o, "location", set->location);
    cJSON_AddStringToObject(o, "description", set->description);
    cJSON_AddBoolToObject(o, "strict", set->strict);
    cJSON *arr = cJSON_AddArrayToObject(o, "options");
    for (int i = 0; i < set->count; ++i) {
        const HemOption *p = &set->options[i];
        cJSON *j = cJSON_CreateObject();
        cJSON_AddStringToObject(j, "key", p->key);
        cJSON_AddStringToObject(j, "type", k_type_names[p->type]);
        if (p->unit && p->unit[0]) {
            cJSON_AddStringToObject(j, "unit", p->unit);
        }
        if (p->type == HEM_OPT_NUMBER || p->type == HEM_OPT_INTEGER ||
            p->type == HEM_OPT_PROPERTY || p->type == HEM_OPT_VEC3) {
            if (p->min > -BIG) {
                cJSON_AddNumberToObject(j, "min", p->min);
            }
            if (p->max < BIG) {
                cJSON_AddNumberToObject(j, "max", p->max);
            }
            if (p->min_open) {
                cJSON_AddBoolToObject(j, "min_exclusive", 1);
            }
        }
        cJSON_AddBoolToObject(j, "required", p->required);
        if (p->flags & HEM_OPTF_ANIMATABLE) {
            cJSON_AddBoolToObject(j, "animatable", 1);
        }
        if (p->flags & HEM_OPTF_READONLY) {
            cJSON_AddBoolToObject(j, "readonly", 1);
        }
        if (p->flags & HEM_OPTF_ADVANCED) {
            cJSON_AddBoolToObject(j, "advanced", 1);
        }
        if (p->type == HEM_OPT_REF && p->ref) {
            cJSON_AddStringToObject(j, "references", p->ref);
        }
        if (p->type == HEM_OPT_ARRAY) {
            cJSON_AddStringToObject(j, "items", p->ref ? p->ref : "number");
        }
        if (!p->required) {
            if (p->def_str) {
                cJSON_AddStringToObject(j, "default", p->def_str);
            } else if (p->type == HEM_OPT_NUMBER || p->type == HEM_OPT_INTEGER) {
                cJSON_AddNumberToObject(j, "default", p->def);
            }
        }
        if (p->type == HEM_OPT_OBJECT) {
            cJSON_AddStringToObject(j, "set", p->choices);
        } else if (p->choices) {
            cJSON *ch = cJSON_AddArrayToObject(j, "choices");
            const char *s = p->choices;
            while (*s) {
                const char *e = strchr(s, '|');
                const size_t len = e ? (size_t)(e - s) : strlen(s);
                char buf[64];
                snprintf(buf, sizeof buf, "%.*s", (int)len, s);
                cJSON_AddItemToArray(ch, cJSON_CreateString(buf));
                s += len + (e ? 1 : 0);
            }
        }
        cJSON_AddStringToObject(j, "description", p->description);
        cJSON_AddItemToArray(arr, j);
    }
    return o;
}

cJSON *hem_option_set_json_schema(const HemOptionSet *set) {
    cJSON *s = cJSON_CreateObject();
    cJSON_AddStringToObject(s, "type", "object");
    cJSON_AddStringToObject(s, "description", set->description);
    cJSON *props = cJSON_AddObjectToObject(s, "properties");
    cJSON *req = cJSON_CreateArray();
    for (int i = 0; i < set->count; ++i) {
        const HemOption *p = &set->options[i];
        cJSON *j = cJSON_AddObjectToObject(props, p->key);
        char desc[512];
        snprintf(desc, sizeof desc, "%s%s%s%s", p->description, p->unit && p->unit[0] ? " [" : "",
                 p->unit ? p->unit : "", p->unit && p->unit[0] ? "]" : "");
        cJSON_AddStringToObject(j, "description", desc);
        switch (p->type) {
        case HEM_OPT_NUMBER:
        case HEM_OPT_INTEGER:
            cJSON_AddStringToObject(j, "type", p->type == HEM_OPT_NUMBER ? "number" : "integer");
            if (p->min > -BIG) {
                cJSON_AddNumberToObject(j, p->min_open ? "exclusiveMinimum" : "minimum", p->min);
            }
            if (p->max < BIG) {
                cJSON_AddNumberToObject(j, "maximum", p->max);
            }
            break;
        case HEM_OPT_BOOL:
            cJSON_AddStringToObject(j, "type", "boolean");
            break;
        case HEM_OPT_ENUM: {
            cJSON_AddStringToObject(j, "type", "string");
            cJSON *e = hem_option_set_json(set); /* reuse the choice splitting */
            const cJSON *ch = cJSON_GetObjectItemCaseSensitive(
                cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(e, "options"), i), "choices");
            cJSON_AddItemToObject(j, "enum", cJSON_Duplicate(ch, 1));
            cJSON_Delete(e);
            break;
        }
        case HEM_OPT_OBJECT:
        case HEM_OPT_MAP:
            cJSON_AddStringToObject(j, "type", "object");
            break;
        case HEM_OPT_ARRAY:
            cJSON_AddStringToObject(j, "type", "array");
            if (!p->ref) {
                cJSON_AddStringToObject(cJSON_AddObjectToObject(j, "items"), "type", "number");
            }
            break;
        case HEM_OPT_VEC3:
        case HEM_OPT_PROPERTY:
        case HEM_OPT_ANY:
            break; /* number or array / object: described in words */
        default:
            cJSON_AddStringToObject(j, "type", "string");
            break;
        }
        if (p->required) {
            cJSON_AddItemToArray(req, cJSON_CreateString(p->key));
        }
    }
    if (cJSON_GetArraySize(req) > 0) {
        cJSON_AddItemToObject(s, "required", req);
    } else {
        cJSON_Delete(req);
    }
    return s;
}

/* ------------------------------------------------------------------ checking */

static int oerr(char *err, size_t n, const char *fmt, ...) {
    if (err && n) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static int in_range(const HemOption *o, double v) {
    if (!isfinite(v)) {
        return 0;
    }
    if (o->min_open ? !(v > o->min) : !(v >= o->min)) {
        return 0;
    }
    return v <= o->max;
}

static int name_ok(const char *s, size_t max) {
    if (!s || !*s || strlen(s) > max) {
        return 0;
    }
    for (const char *p = s; *p; ++p) {
        const char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-')) {
            return 0;
        }
    }
    return 1;
}

static int choice_ok(const char *choices, const char *v) {
    const size_t n = strlen(v);
    const char *s = choices;
    while (s && *s) {
        const char *e = strchr(s, '|');
        const size_t len = e ? (size_t)(e - s) : strlen(s);
        if (len == n && strncmp(s, v, n) == 0) {
            return 1;
        }
        s = e ? e + 1 : NULL;
    }
    return 0;
}

static int path_ok(const char *f) {
    if (!f || !*f || strlen(f) >= 256 || f[0] == '/' || f[0] == '\\' || strchr(f, ':')) {
        return 0;
    }
    const char *p = f;
    while (*p) {
        const char *e = p;
        while (*e && *e != '/' && *e != '\\') {
            ++e;
        }
        if (e - p == 2 && p[0] == '.' && p[1] == '.') {
            return 0;
        }
        p = *e ? e + 1 : e;
    }
    return 1;
}

static int field_ok(const char *s) {
    const char *dot = s ? strchr(s, '.') : NULL;
    if (!dot || strchr(dot + 1, '.') || dot == s || strlen(s) >= 96) {
        return 0;
    }
    char mod[96];
    memcpy(mod, s, (size_t)(dot - s));
    mod[dot - s] = 0;
    return name_ok(mod, 47) && name_ok(dot + 1, 47);
}

int hem_option_check_value(const HemOption *o, const cJSON *v, const char *where, char *err,
                           size_t n) {
    switch (o->type) {
    case HEM_OPT_NUMBER:
    case HEM_OPT_INTEGER:
        if (!cJSON_IsNumber(v) || !in_range(o, v->valuedouble) ||
            (o->type == HEM_OPT_INTEGER && v->valuedouble != floor(v->valuedouble))) {
            return oerr(err, n, "%s: '%s' must be a%s number %s%g .. %g%s", where, o->key,
                        o->type == HEM_OPT_INTEGER ? " whole" : "", o->min_open ? "above " : "",
                        o->min, o->max, o->unit && o->unit[0] ? "" : "");
        }
        return 0;
    case HEM_OPT_BOOL:
        return cJSON_IsBool(v) ? 0 : oerr(err, n, "%s: '%s' must be true or false", where, o->key);
    case HEM_OPT_STRING:
        if (!cJSON_IsString(v) || (o->max > 0 && strlen(v->valuestring) > (size_t)o->max)) {
            return oerr(err, n, "%s: '%s' must be a string", where, o->key);
        }
        return 0;
    case HEM_OPT_ENUM:
        if (!cJSON_IsString(v) || !choice_ok(o->choices, v->valuestring)) {
            return oerr(err, n, "%s: '%s' must be one of %s", where, o->key, o->choices);
        }
        return 0;
    case HEM_OPT_NAME:
        if (!cJSON_IsString(v) || !name_ok(v->valuestring, o->max > 0 ? (size_t)o->max : 47) ||
            (o->choices && !choice_ok(o->choices, v->valuestring))) {
            return oerr(err, n, "%s: '%s' must be a name of letters, digits, _ or -%s%s", where,
                        o->key, o->choices ? " and one of " : "", o->choices ? o->choices : "");
        }
        return 0;
    case HEM_OPT_FIELD:
        if (!cJSON_IsString(v) || !field_ok(v->valuestring)) {
            return oerr(err, n, "%s: '%s' must be a field \"module.field\"", where, o->key);
        }
        return 0;
    case HEM_OPT_PATH:
        if (!cJSON_IsString(v) || !path_ok(v->valuestring)) {
            return oerr(err, n, "%s: '%s' must be a relative path (no '..', root or drive)", where,
                        o->key);
        }
        return 0;
    case HEM_OPT_VEC3:
        if (cJSON_IsNumber(v)) {
            return in_range(o, v->valuedouble)
                       ? 0
                       : oerr(err, n, "%s: '%s' is out of range", where, o->key);
        }
        if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) != 3) {
            return oerr(err, n, "%s: '%s' must be a number or 3 numbers", where, o->key);
        }
        for (int a = 0; a < 3; ++a) {
            const cJSON *x = cJSON_GetArrayItem(v, a);
            if (!cJSON_IsNumber(x) || !in_range(o, x->valuedouble)) {
                return oerr(err, n, "%s: '%s' must be 3 numbers in range", where, o->key);
            }
        }
        return 0;
    case HEM_OPT_PROPERTY: {
        if (cJSON_IsNumber(v)) {
            return in_range(o, v->valuedouble) ? 0
                                               : oerr(err, n, "%s: '%s' = %g is out of range",
                                                      where, o->key, v->valuedouble);
        }
        const cJSON *T = cJSON_GetObjectItemCaseSensitive(v, "T");
        const cJSON *val = cJSON_GetObjectItemCaseSensitive(v, "value");
        if (!cJSON_IsObject(v) || !val) {
            return oerr(err, n, "%s: '%s' must be a number, {value} or {T, value}", where, o->key);
        }
        if (!T) {
            return cJSON_IsNumber(val) && in_range(o, val->valuedouble)
                       ? 0
                       : oerr(err, n, "%s: '%s' value is out of range", where, o->key);
        }
        const int m = cJSON_GetArraySize(T);
        if (!cJSON_IsArray(T) || !cJSON_IsArray(val) || m != cJSON_GetArraySize(val) || m < 2 ||
            m > HEM_PROP_POINTS) {
            return oerr(err, n,
                        "%s: '%s' table needs arrays 'T' and 'value' of the same length, 2 to %d",
                        where, o->key, HEM_PROP_POINTS);
        }
        double prev = -1.0;
        for (int i = 0; i < m; ++i) {
            const cJSON *t = cJSON_GetArrayItem(T, i), *x = cJSON_GetArrayItem(val, i);
            if (!cJSON_IsNumber(t) || !isfinite(t->valuedouble) || t->valuedouble < 0.0 ||
                !(t->valuedouble > prev)) {
                return oerr(err, n, "%s: '%s' temperatures must be >= 0 K and increasing", where,
                            o->key);
            }
            prev = t->valuedouble;
            if (!cJSON_IsNumber(x) || !in_range(o, x->valuedouble)) {
                return oerr(err, n, "%s: '%s' table value is out of range", where, o->key);
            }
        }
        return 0;
    }
    case HEM_OPT_OBJECT: {
        const HemOptionSet *sub = hem_option_set_find(o->choices);
        char w2[128];
        snprintf(w2, sizeof w2, "%s.%s", where, o->key);
        return sub ? hem_option_check(sub, v, w2, err, n)
                   : oerr(err, n, "%s: '%s' has no option set", where, o->key);
    }
    case HEM_OPT_ANY:
        return v ? 0 : oerr(err, n, "%s: '%s' is missing", where, o->key);
    case HEM_OPT_REF:
        if (!cJSON_IsString(v) ||
            (v->valuestring[0] && !name_ok(v->valuestring, o->max > 0 ? (size_t)o->max : 47))) {
            return oerr(err, n, "%s: '%s' must name a %s (letters, digits, _ or -)", where, o->key,
                        o->ref ? o->ref : "entity");
        }
        return 0;
    case HEM_OPT_ARRAY: {
        if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) > HEM_OPT_ARRAY_MAX) {
            return oerr(err, n, "%s: '%s' must be a list of at most %d items", where, o->key,
                        HEM_OPT_ARRAY_MAX);
        }
        const HemOptionSet *items = o->ref ? hem_option_set_find(o->ref) : NULL;
        int i = 0;
        for (const cJSON *it = v->child; it; it = it->next, ++i) {
            char w2[128];
            snprintf(w2, sizeof w2, "%s.%s[%d]", where, o->key, i);
            if (items) {
                if (hem_option_check(items, it, w2, err, n) != 0) {
                    return -1;
                }
            } else if (!cJSON_IsNumber(it) || !in_range(o, it->valuedouble)) {
                return oerr(err, n, "%s: must be a number %g .. %g", w2, o->min, o->max);
            }
        }
        return 0;
    }
    case HEM_OPT_MAP: {
        if (!cJSON_IsObject(v) || cJSON_GetArraySize(v) > 16) {
            return oerr(err, n, "%s: '%s' must be an object of up to 16 names and numbers", where,
                        o->key);
        }
        for (const cJSON *it = v->child; it; it = it->next) {
            if (!it->string || !it->string[0] || strlen(it->string) > 15 || !cJSON_IsNumber(it) ||
                !in_range(o, it->valuedouble)) {
                return oerr(err, n, "%s: '%s' entries must be short names with numbers %g .. %g",
                            where, o->key, o->min, o->max);
            }
        }
        return 0;
    }
    }
    return oerr(err, n, "%s: '%s' has an unknown type", where, o->key);
}

int hem_option_check(const HemOptionSet *set, const cJSON *obj, const char *where, char *err,
                     size_t n) {
    if (!cJSON_IsObject(obj)) {
        return oerr(err, n, "%s: must be an object", where);
    }
    for (int i = 0; i < set->count; ++i) {
        const HemOption *o = &set->options[i];
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, o->key);
        if (!v) {
            if (o->required) {
                return oerr(err, n, "%s: missing '%s'", where, o->key);
            }
            continue;
        }
        if (hem_option_check_value(o, v, where, err, n) != 0) {
            return -1;
        }
    }
    if (set->strict) {
        for (const cJSON *it = obj->child; it; it = it->next) {
            if (it->string && !hem_option_find(set, it->string)) {
                return oerr(err, n, "%s: unknown key '%s'", where, it->string);
            }
        }
    }
    return 0;
}

double hem_option_number(const HemOptionSet *set, const cJSON *obj, const char *key) {
    const HemOption *o = hem_option_find(set, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsNumber(v)) {
        return v->valuedouble;
    }
    return o ? o->def : 0.0;
}

const char *hem_option_string(const HemOptionSet *set, const cJSON *obj, const char *key) {
    const HemOption *o = hem_option_find(set, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsString(v)) {
        return v->valuestring;
    }
    return o ? o->def_str : NULL;
}
