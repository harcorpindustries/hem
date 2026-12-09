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

#include <stddef.h>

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

/** One physics module. Every callback but create and destroy may be NULL.
 *  `state` is what create returned; `self` is the module's index in the world. */
typedef struct HemModuleClass {
    const char *name;
    /* check a configuration before anything is made */
    int (*validate)(const void *config, char *err, size_t err_size);
    void *(*create)(HemWorld *w, int self, const void *config, char *err, size_t err_size);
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
/** Index of the new module, or -1. The class must outlive the world. */
HEM_API int hem_world_add_module(HemWorld *w, const HemModuleClass *cls, const char *name,
                                 int region, const void *config);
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
/** Field index by "module.field", or -1. */
HEM_API int hem_world_find_field(const HemWorld *w, const char *name);
HEM_API int hem_world_field_info(const HemWorld *w, int field, HemFieldInfo *out);
/** The CPU copy of a field (components one after another, x fastest), or NULL. */
HEM_API float *hem_world_field_data(HemWorld *w, int field);
/** Record the module's GPU buffer for a field (not owned by the world). */
HEM_API int hem_world_field_set_gpu(HemWorld *w, int field, void *gpu_buffer);

HEM_API int hem_world_module_stats(HemWorld *w, int module, HemModuleStats *out);
HEM_API int hem_world_coupling_stats(const HemWorld *w, int coupling, HemCouplingStats *out);
/** Module state, as create returned it (for tests and tools). */
HEM_API void *hem_world_module_state(HemWorld *w, int module);
HEM_API const HemGridSpec *hem_world_region_grid(const HemWorld *w, int region);

/** Parse an SI unit string into exponents of (kg, m, s, A, K, mol, cd). 0 on success. */
HEM_API int hem_unit_parse(const char *unit, int dims[7]);
/** 1 when both strings parse and have the same dimensions. */
HEM_API int hem_unit_compatible(const char *a, const char *b);

/* ------------------------------------------------------------------ checkpoints
 * The whole state of a set-up world: time, every module's checkpoint blob, every field, and
 * the couplings' running averages and statistics, in one versioned file with a CRC-32 on its
 * header and on every chunk (docs/world.md). Loading needs a world set up the same way (same
 * modules, fields and couplings); it checks the whole file first and changes nothing when the
 * file is damaged or does not match. Every module that advances must support checkpoint and
 * restore. A blob handed to restore may sit at any alignment: copy from it, never cast it. */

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
