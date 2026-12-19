/*
 * HEM world engine core (EXPERIMENTAL: this interface may change in any minor release and is
 * not covered by the ABI guarantee of hem.h).
 *
 * A world holds regions (boxes with their own uniform Cartesian grid), physics modules that
 * each run on one region, the fields the modules publish and consume, and the couplings that
 * carry fields from one module to another. The world advances in synchronisation windows: in
 * each window every module takes as many steps of its own as its stability needs (sub-cycling),
 * and fields are exchanged at the window boundaries.
 *
 * Couplings:
 *   HEM_COUPLE_DIRECT         the consumer gets the provider's field at the start of each window
 *                             and holds it over the window (explicit, one-way per coupling)
 *   HEM_COUPLE_TIME_AVERAGED  the provider's field averaged over a window is delivered for the
 *                             next window (fast physics feeding slow physics, e.g. cycle-averaged
 *                             electromagnetic loss heating a body)
 *   HEM_COUPLE_PICARD         stiff two-way coupling: the window is repeated, exchanging a blend
 *                             of start and end values, until the exchanged fields stop changing
 *                             (modules involved must support checkpoint / restore)
 *
 * Fields live on a region's grid at a location: cell centres, nodes, or staggered on edges or
 * faces (component c on edges sits half a cell along axis c; on faces, half a cell along the two
 * other axes). Between regions, fields are moved by trilinear interpolation or, for cell-centred
 * densities, by conservative volume-weighted averaging that keeps the integral. Units are SI
 * strings ("W/m^3", "K", "m/s", "V/m", "1") and must have the same dimensions at both ends.
 *
 * Copyright (c) 2026 Harcorp Industries. All rights reserved.
 */
#ifndef HEM_WORLD_H
#define HEM_WORLD_H

#include "hem/export.h"
#include "hem/scene.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HEM_WORLD_NAME_MAX    64
#define HEM_WORLD_MAX_REGIONS 64
#define HEM_WORLD_MAX_MODULES 64
#define HEM_WORLD_MAX_FIELDS  256
#define HEM_WORLD_MAX_COUPLES 128

typedef struct HemWorld HemWorld;

/** A box of nx * ny * nz cells starting at `origin`, cells of size `cell` (metres). */
typedef struct HemGridSpec {
    double origin[3];
    double cell[3];
    unsigned n[3];
} HemGridSpec;

typedef enum HemFieldLocation {
    HEM_LOC_CELL = 0, /* cell centres */
    HEM_LOC_NODE,     /* cell corners */
    HEM_LOC_EDGE,     /* 3 components, Yee E-style: component c at half a cell along c */
    HEM_LOC_FACE      /* 3 components, Yee H-style: component c at half a cell off c */
} HemFieldLocation;

typedef enum HemTransferMode {
    HEM_TRANSFER_TRILINEAR = 0, /* interpolate values (states: temperature, velocity) */
    HEM_TRANSFER_CONSERVATIVE   /* volume-weighted average of cell densities (sources, fluxes) */
} HemTransferMode;

typedef enum HemCouplingKind {
    HEM_COUPLE_DIRECT = 0,
    HEM_COUPLE_TIME_AVERAGED,
    HEM_COUPLE_PICARD
} HemCouplingKind;

/** Energy and cost a module reports (J; zero where it does not apply). */
typedef struct HemModuleStats {
    double energy_stored; /* energy held now */
    double energy_in;     /* received from couplings so far */
    double energy_out;    /* emitted to couplings / sources so far */
    double energy_lost;   /* dissipated or left the domain so far */
    double bytes;         /* memory in use */
    long steps;           /* own steps taken */
    double reserved[4];
} HemModuleStats;

/* The module ABI: what a physics module (built in, or a plugin built against another HEM)
 * hands the world. The major version changes only when a callback changes meaning; the minor
 * version grows when callbacks are appended to HemModuleClass, which older modules simply do
 * not have (the world reads them as NULL). */
#define HEM_MODULE_ABI_MAJOR   1u
#define HEM_MODULE_ABI_MINOR   0u
#define HEM_MODULE_ABI_VERSION ((HEM_MODULE_ABI_MAJOR << 16) | HEM_MODULE_ABI_MINOR)
/** The first fields of every module class, in a designated initializer:
 *  static const HemModuleClass k_mine = {HEM_MODULE_CLASS_HEADER, .name = "mine", ...}; */
#define HEM_MODULE_CLASS_HEADER                                                                    \
    .abi_version = HEM_MODULE_ABI_VERSION, .struct_size = (uint32_t)sizeof(HemModuleClass)

/** One physics module. Every callback but create and destroy may be NULL. `state` is what
 *  create made (it may be NULL for a module without state); `self` is the module's index in
 *  the world. The world copies the class when the module is added, so the class need not
 *  outlive the world. */
typedef struct HemModuleClass {
    /* destroy is called for the state create made, when it made one (non-NULL) */
    uint32_t abi_version; /* HEM_MODULE_ABI_VERSION the module was built with */
    uint32_t struct_size; /* sizeof(HemModuleClass) the module was built with */
    const char *name;
    /* check a configuration before anything is made */
    int (*validate)(const void *config, char *err, size_t err_size);
    /* make the module's state in *state; 0, or -1 with a message in err */
    int (*create)(HemWorld *w, int self, const void *config, void **state, char *err,
                  size_t err_size);
    /* register provided and required fields (hem_world_provide / hem_world_require) */
    int (*declare)(void *state, HemWorld *w, int self, char *err, size_t err_size);
    /* after wiring and allocation: fields have their storage */
    int (*setup)(void *state, HemWorld *w, char *err, size_t err_size);
    /* largest stable step, s (<= 0 or NULL: any step) */
    double (*stable_dt)(void *state);
    int (*advance)(void *state, HemWorld *w, double t, double dt, char *err, size_t err_size);
    /* bring a provided field up to date before the world reads it */
    int (*provide)(void *state, HemWorld *w, int field);
    /* a required field has new values */
    int (*accept)(void *state, HemWorld *w, int field);
    /* serialise the whole state into a malloc'd blob / restore it */
    int (*checkpoint)(void *state, void **blob, size_t *size);
    int (*restore)(void *state, const void *blob, size_t size);
    void (*stats)(void *state, HemModuleStats *out);
    void (*destroy)(void *state);
} HemModuleClass;

typedef struct HemFieldInfo {
    char name[HEM_WORLD_NAME_MAX]; /* "module.field" */
    char unit[32];
    HemFieldLocation location;
    int components;
    int region;
    int module;
    int provided;     /* 1: published by the module; 0: required (filled by a coupling) */
    size_t count[3];  /* samples per axis per component (cell: n; node: n + 1) */
    size_t values;    /* floats in the CPU data: components * product of count */
    void *gpu_buffer; /* the module's GPU buffer (a WGPUBuffer), or NULL */
} HemFieldInfo;

typedef struct HemCouplingDesc {
    const char *from; /* provided field, "module.field" */
    const char *to;   /* required field, "module.field" */
    HemCouplingKind kind;
    HemTransferMode transfer;
    double fill;        /* value where the destination is outside the source region */
    int max_iterations; /* Picard: iterations per window (0: 20) */
    double tolerance;   /* Picard: relative change that ends the iteration (0: 1e-6) */
    double theta;       /* Picard: weight of the end value in the exchange (0: 0.5) */
} HemCouplingDesc;

typedef struct HemCouplingStats {
    double energy_sent;     /* J: integral of a power-density field on the source side */
    double energy_received; /* J: the same on the destination side */
    long exchanges;
    long iterations;    /* Picard iterations over all windows */
    double last_change; /* Picard: relative change at the last iteration */
    double reserved[4];
} HemCouplingStats;

HEM_API HemWorld *hem_world_create(void);
HEM_API void hem_world_destroy(HemWorld *w);
/** The latest error message ("" when none). */
HEM_API const char *hem_world_error(const HemWorld *w);

/** Index of the new region, or -1. */
HEM_API int hem_world_add_region(HemWorld *w, const char *name, const HemGridSpec *grid);
/** Index of the new module, or -1 (hem_world_error says why: a class built for another major
 *  module ABI, a missing create or destroy, a refused configuration...). */
HEM_API int hem_world_add_module(HemWorld *w, const HemModuleClass *cls, const char *name,
                                 int region, const void *config);
/** HEM_MODULE_ABI_VERSION of this build (for a plugin loader to check before it registers). */
HEM_API uint32_t hem_world_module_abi(void);
/** From a module's declare: publish a field. Index of the field, or -1. */
HEM_API int hem_world_provide(HemWorld *w, int module, const char *name, const char *unit,
                              HemFieldLocation location, int components);
/** From a module's declare: a field the module needs, filled by a coupling. */
HEM_API int hem_world_require(HemWorld *w, int module, const char *name, const char *unit,
                              HemFieldLocation location, int components);
/** Index of the new coupling, or -1. Checked fully by hem_world_setup. */
HEM_API int hem_world_couple(HemWorld *w, const HemCouplingDesc *desc);
/** Declare, wire and check every field and coupling, allocate, and set every module up. */
HEM_API int hem_world_setup(HemWorld *w);
/** Advance one synchronisation window of `dt` seconds. */
HEM_API int hem_world_step(HemWorld *w, double dt);
HEM_API double hem_world_time(const HemWorld *w);

HEM_API int hem_world_field_count(const HemWorld *w);
/** Field index by "module.field", or -1. The field part may also be the name of a catalogue
 *  quantity the module has a port for ("heat.temperature" finds heat.T; docs/world.md, "Field
 *  catalogue"); a coupling's ends are resolved the same way. */
HEM_API int hem_world_find_field(const HemWorld *w, const char *name);
/** The catalogue quantity a field carries ("temperature", "heat_source_density", ...), or ""
 *  when its module declares none (a module outside the built-in kinds). */
HEM_API const char *hem_world_field_quantity(const HemWorld *w, int field);
HEM_API int hem_world_field_info(const HemWorld *w, int field, HemFieldInfo *out);
/** The CPU copy of a field (components one after another, x fastest), or NULL. */
HEM_API float *hem_world_field_data(HemWorld *w, int field);
/** Record the module's GPU buffer for a field (not owned by the world). */
HEM_API int hem_world_field_set_gpu(HemWorld *w, int field, void *gpu_buffer);

HEM_API int hem_world_module_stats(HemWorld *w, int module, HemModuleStats *out);
HEM_API int hem_world_coupling_stats(const HemWorld *w, int coupling, HemCouplingStats *out);

/* ------------------------------------------------------------------ energy budget
 * Every coupling of a world, with what it carries and the energy it moved, and every module's
 * energy with the part that came from or went to couplings (docs/world.md, "Energy
 * bookkeeping"). A coupling that carries a power density counts the energy it sends and
 * receives; one that carries a state (a temperature, a velocity) or an environment quantity
 * moves no energy itself and says so. */

typedef struct HemCouplingEnergy {
    char from[2 * HEM_WORLD_NAME_MAX]; /* "module.field", or "environment.<quantity>" */
    char to[2 * HEM_WORLD_NAME_MAX];
    char quantity[32];  /* catalogue quantity of the source field ("" when none) */
    int carries_energy; /* 1: a power density, its energy is counted */
    int environment;    /* 1: filled from the environment */
    double sent;        /* J: integral over the source region */
    double received;    /* J: integral over the destination region */
    double uncovered;   /* J: sent - received, the part the destination region does not cover */
    /* time-averaged couplings deliver a window's mean in the next window: */
    double pending; /* J emitted into the current window's mean, delivered at the next exchange */
    double startup; /* J the first exchange delivered from the start value, before any mean */
    double reserved[2];
} HemCouplingEnergy;

typedef struct HemModuleEnergy {
    double stored, stored_change; /* J now, and since the world was set up (or loaded) */
    double in, out, lost;         /* J, as the module reports them (HemModuleStats) */
    double received;              /* J: what the couplings into the module delivered */
    double sent;                  /* J: what the couplings out of the module carried away */
    /* J: what its couplings took from it, sent - startup + pending (a time-averaged coupling
     * delivers one window after it takes) */
    double taken;
    double reserved[3];
} HemModuleEnergy;

typedef struct HemWorldEnergy {
    double sent, received, uncovered; /* J, over every coupling that carries energy */
    double pending; /* J held by time-averaged couplings for their next exchange */
    /* J: energy a module emitted that no coupling took (out - taken, for modules that send),
     * plus energy delivered to a module that it did not take in (received - in, where
     * positive). Zero when the budget is complete. */
    double unaccounted;
    int couplings, energy_couplings;
    double reserved[3];
} HemWorldEnergy;

/** One coupling's energy (environment fills included, after the declared ones). 0, or -1. */
HEM_API int hem_world_coupling_energy(const HemWorld *w, int coupling, HemCouplingEnergy *out);
/** One module's energy with what the couplings brought and took. 0, or -1. */
HEM_API int hem_world_module_energy(HemWorld *w, int module, HemModuleEnergy *out);
/** The world's totals. 0, or -1. */
HEM_API int hem_world_energy(HemWorld *w, HemWorldEnergy *out);
/** Number of couplings, environment fills included. */
HEM_API int hem_world_coupling_count(const HemWorld *w);
/** Module state, as create returned it (for tests and tools). */
HEM_API void *hem_world_module_state(HemWorld *w, int module);
HEM_API const HemGridSpec *hem_world_region_grid(const HemWorld *w, int region);

/** Parse an SI unit string into exponents of (kg, m, s, A, K, mol, cd). 0 on success. */
HEM_API int hem_unit_parse(const char *unit, int dims[7]);
/** 1 when both strings parse and have the same dimensions. */
HEM_API int hem_unit_compatible(const char *a, const char *b);

/* ------------------------------------------------------------------ reference frames
 * A tree of frames from the world's root (an inertial frame: for a planet, its centre; for a
 * lab, the lab) down to regions and objects: body-fixed rotating frames, local East-North-Up
 * frames on a body's surface, moving or fixed frames. Positions are double precision; each
 * region's grid origin is its floating local origin, so GPU arithmetic in float stays accurate
 * however far the region is from the root. Frame 0 is the root. */

#define HEM_WORLD_MAX_FRAMES 64

typedef enum HemFrameKind {
    HEM_FRAME_FIXED = 0, /* origin and orientation fixed in the parent */
    HEM_FRAME_ROTATING,  /* turns about `axis` (through its origin) at `rate` rad/s */
    HEM_FRAME_MOVING,    /* origin moves at `velocity` m/s in the parent */
    HEM_FRAME_ENU        /* East-North-Up at (lat, lon, height) on the parent body's ellipsoid */
} HemFrameKind;

typedef struct HemFrameDef {
    char name[HEM_WORLD_NAME_MAX];
    int parent; /* frame index (0: the root) */
    HemFrameKind kind;
    double origin[3];         /* m, in the parent (fixed, rotating, moving) */
    double rotation[4];       /* orientation in the parent at the epoch: quaternion w, x, y, z */
    double axis[3], rate;     /* rotating: unit axis in the frame, rad/s */
    double velocity[3];       /* moving: m/s in the parent */
    double epoch;             /* s: time at which origin / rotation hold */
    double lat, lon, height;  /* ENU: degrees, degrees, m */
    double equatorial_radius; /* ENU: the parent body's ellipsoid, m */
    double flattening;        /* ENU: (a - b) / a */
    double reserved[8];
} HemFrameDef;

/** Add a frame (before setup). Index of the frame, or -1. */
HEM_API int hem_world_add_frame(HemWorld *w, const HemFrameDef *def);
HEM_API int hem_world_frame_count(const HemWorld *w);
HEM_API int hem_world_find_frame(const HemWorld *w, const char *name);
/** A frame's definition. 0 on success. */
HEM_API int hem_world_frame_info(const HemWorld *w, int frame, HemFrameDef *out);
/** Place a region in a frame (default: the root). */
HEM_API int hem_world_set_region_frame(HemWorld *w, int region, int frame);
/** A point (m) given in frame `from` at time t, expressed in frame `to`. 0 on success. */
HEM_API int hem_world_frame_point(const HemWorld *w, int from, int to, double t, const double p[3],
                                  double out[3]);
/** A vector (direction, velocity, field) rotated from frame `from` to `to` at time t. */
HEM_API int hem_world_frame_vector(const HemWorld *w, int from, int to, double t, const double v[3],
                                   double out[3]);
/** A region-grid point in float relative to the region's origin (its floating origin), and
 *  back: positions in the region's frame in double. */
HEM_API void hem_world_to_local(const HemWorld *w, int region, const double p[3], float out[3]);
HEM_API void hem_world_from_local(const HemWorld *w, int region, const float q[3], double out[3]);

/* ------------------------------------------------------------------ unit scales
 * A module may work in its own units (an atomic-scale module in nanometres and femtoseconds, an
 * orbital one in kilometres and hours). It declares its length, time and energy units in SI
 * (from declare, or the builder before setup); its fields hold values in those units, its
 * advance() gets times in its time unit and stable_dt() answers in it. The world converts at
 * every coupling; field reads, outputs and the energy budget are SI. Mass follows as
 * energy * time^2 / length^2; current, temperature, amount and luminosity stay SI. */

HEM_API int hem_world_set_unit_scales(HemWorld *w, int module, double length, double time,
                                      double energy);
/** A module's length, time and energy units in SI (1, 1, 1 unless set). */
HEM_API int hem_world_get_unit_scales(const HemWorld *w, int module, double out[3]);
/** Factor that turns one of this field's values into SI. */
HEM_API double hem_world_field_si_factor(const HemWorld *w, int field);

/* ------------------------------------------------------------------ environment
 * The surroundings every module reads instead of constants: gravity, the ambient medium,
 * radiation and the magnetic field, in a frame of the tree. A module that requires a field
 * named "gravity" (m/s^2, 3 components), "pressure" (Pa), "temperature" (K), "density"
 * (kg/m^3), "magnetic_field" (T, 3 components) or "irradiance" (W/m^2) with no coupling feeding
 * it gets it from the environment, evaluated at its own samples (in its region's frame) at the
 * start of each window. */

typedef enum HemGravityModel {
    HEM_GRAVITY_NONE = 0,
    HEM_GRAVITY_UNIFORM,   /* constant vector */
    HEM_GRAVITY_POINT_MASS /* -mu (r - c) / |r - c|^3, with J2 when given */
} HemGravityModel;

typedef enum HemMagneticModel {
    HEM_MAGNETIC_NONE = 0,
    HEM_MAGNETIC_UNIFORM, /* constant vector */
    HEM_MAGNETIC_DIPOLE   /* a dipole of moment m at c */
} HemMagneticModel;

#define HEM_ENV_MAX_SPECIES 16

typedef struct HemEnvironment {
    int frame; /* the frame the vectors and centres below are given in */
    HemGravityModel gravity_model;
    double gravity[3]; /* uniform, m/s^2 */
    double mu;         /* point mass: G M, m^3/s^2 */
    double gravity_center[3];
    double body_radius; /* m: J2 reference radius, and inside it gravity is linear in r */
    double j2;          /* oblateness, about the frame's z axis */
    double pressure;    /* Pa */
    double temperature; /* K */
    double density;     /* kg/m^3 (0: not given) */
    int n_species;
    char species[HEM_ENV_MAX_SPECIES][16];
    double fraction[HEM_ENV_MAX_SPECIES]; /* mole fractions */
    double irradiance;                    /* W/m^2 of a distant source (a star) */
    double irradiance_direction[3];       /* unit vector towards the source */
    double background_temperature;        /* K: of the sky / space */
    HemMagneticModel magnetic_model;
    double magnetic[3];      /* uniform, T */
    double dipole_moment[3]; /* A m^2 */
    double dipole_center[3];
    double reserved[16];
} HemEnvironment;

HEM_API int hem_world_set_environment(HemWorld *w, const HemEnvironment *env);
HEM_API const HemEnvironment *hem_world_environment(const HemWorld *w);
/** One environment quantity ("gravity", "pressure", "temperature", "density",
 *  "magnetic_field", "irradiance") at a point of frame `frame` at time t; vectors in that
 *  frame. Components written to out (1 or 3). Number of components, or -1. */
HEM_API int hem_world_environment_at(const HemWorld *w, const char *quantity, int frame, double t,
                                     const double p[3], double out[3]);

/* ------------------------------------------------------------------ checkpoints
 * The whole state of a set-up world: time, every module's checkpoint blob, every field, and
 * the couplings' running averages and statistics, in one versioned file with a CRC-32 on its
 * header and on every chunk (docs/world.md). Loading needs a world set up the same way (same
 * modules, fields and couplings); it checks the whole file first and changes nothing when the
 * file is damaged or does not match. Every module that advances must support checkpoint and
 * restore. A blob handed to restore may sit at any alignment: copy from it, never cast it. */

/* ------------------------------------------------------------------ scenes
 * Worlds from scene documents, for every client of the API (the CLI, scripts, plugins): the
 * same builder the app and the MCP server use. */

/** A set-up world from a scene's version 2 world block: its frames, regions, environment,
 *  physics modules (each configured from its entry and, for kinds such as heat, from the
 *  scene's objects and materials) and couplings. NULL with a message in err. */
HEM_API HemWorld *hem_world_build(const HemScene *scene, char *err, size_t err_size);
HEM_API int hem_world_module_count(const HemWorld *w);
/** A module's name ("" when there is no such module). */
HEM_API const char *hem_world_module_name(const HemWorld *w, int module);
/** One component of a field at the sample nearest a point of its region (m, in the region's
 *  frame), in SI. 0 on success. */
HEM_API int hem_world_field_at(HemWorld *w, int field, int component, const double p[3],
                               double *out);
/** Set one property of a scene document (JSON text) by its path, as the document operators
 *  do: segments separated by '/', list entries by index or name ("physics/heat/scheme",
 *  "physics/heat/boundaries/0/h", "environment/ambient/temperature"). `value` is JSON text
 *  (text that is not JSON is taken as a string) and is checked against the property's option.
 *  The new document (release it with hem_world_free), or NULL with a message. */
HEM_API char *hem_scene_json_set(const char *json, const char *path, const char *value, char *err,
                                 size_t err_size);

HEM_API int hem_world_save(HemWorld *w, const char *path);
HEM_API int hem_world_load(HemWorld *w, const char *path);
/** The checkpoint in memory; release it with hem_world_free. */
HEM_API int hem_world_save_memory(HemWorld *w, void **data, size_t *size);
HEM_API int hem_world_load_memory(HemWorld *w, const void *data, size_t size);
HEM_API void hem_world_free(void *p);

#ifdef __cplusplus
}
#endif

#endif /* HEM_WORLD_H */
