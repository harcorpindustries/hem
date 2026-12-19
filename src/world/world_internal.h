/*
 * World internals shared by world.c and checkpoint.c (not part of the public API).
 */
#ifndef HEM_WORLD_INTERNAL_H
#define HEM_WORLD_INTERNAL_H

#include "hem/hem.h"
#include "hem/world.h"

#include <stddef.h>
#include <stdint.h>

typedef struct Region {
    char name[HEM_WORLD_NAME_MAX];
    HemGridSpec g;
    int frame; /* the frame the grid is placed in (0: the root) */
} Region;

typedef struct Module {
    char name[HEM_WORLD_NAME_MAX];
    HemModuleClass cls; /* the world's copy (newer fields NULL for an older module) */
    void *state;
    int region;
    int picard;      /* part of a Picard group */
    double scale[3]; /* SI value of its length, time and energy units */
    double stored0;  /* J stored when the world was set up (or a checkpoint loaded) */
} Module;

typedef struct Field {
    HemFieldInfo info;
    int dims[7];
    float *data;
    int coupling; /* required fields: the coupling that fills it, else -1 */
    int pending;  /* the module holds newer values (on its GPU): provide them before reading */
} Field;

typedef struct Couple {
    HemCouplingDesc d;
    char from[2 * HEM_WORLD_NAME_MAX], to[2 * HEM_WORLD_NAME_MAX];
    int src, dst;
    int power;  /* a cell-centred power density: energy is counted */
    float *acc; /* time average: running integral of the source over the window */
    double acc_t;
    int have_avg;
    float *start, *end; /* Picard: source values at the window start / latest estimate */
    float *blend;
    HemCouplingStats st;
    char env[32]; /* filled from the environment (src is -1): the quantity */
    /* time-averaged: energy the first exchange delivered from the start value, before any
     * window average existed (J; the budget's start-up term) */
    double startup;
} Couple;

struct HemWorld {
    Region region[HEM_WORLD_MAX_REGIONS];
    int nregions;
    Module module[HEM_WORLD_MAX_MODULES];
    int nmodules;
    Field field[HEM_WORLD_MAX_FIELDS];
    int nfields;
    Couple couple[HEM_WORLD_MAX_COUPLES];
    int ncouples;
    int declaring; /* module index inside declare, else -1 */
    int ready;
    double t;
    HemFrameDef frame[HEM_WORLD_MAX_FRAMES]; /* 0: the root */
    int nframes;
    HemEnvironment env;
    int has_env;
    char error[512];
};

/* SI value of one unit of a field (its module's scales and the field's dimensions). */
double hem_world_field_factor(const HemWorld *w, int field);
/* Fill a required field from the environment at the world's time. */
int hem_world_fill_environment(HemWorld *w, int field, const char *quantity);
/* Units and components of an environment quantity; NULL if it is not one. */
const char *hem_environment_unit(const char *quantity, int *components);

/* CRC-32 (IEEE 802.3, as zlib's crc32): start with crc = 0. */
uint32_t hem_crc32(uint32_t crc, const void *data, size_t n);

/* A count stored as a double in a checkpoint blob (steps, solves): 1 when `v` is a whole number
 * in [0, max), with max the largest value of the integer type it goes back into (LONG_MAX,
 * INT_MAX), so the conversion is defined; 0 for anything else (NaN, negative, too large). */
int hem_ckpt_count_ok(double v, double max);

/* A module's provided field is behind the module (its values are still on the GPU): the world
 * asks the module's provide callback for them before anything reads the field. */
void hem_world_field_pending(HemWorld *w, int field);
/* Bring every pending field up to date (a reader outside the world is about to look, or the
 * host waits for the GPU work queued so far). 0 or -1. */
int hem_world_sync(HemWorld *w);

/* Energy a time-averaged coupling holds for its next exchange: the integral of the source
 * over the window so far (J; 0 for other couplings). */
double hem_world_coupling_pending(HemWorld *w, int coupling);

/* Take every module's stored energy as the start of the budget (setup), or the stored energy
 * the saved run's own budget implies (after a checkpoint load: stored - (in - out - lost)). */
void hem_world_budget_start(HemWorld *w, int after_load);

/* Set the world's error message; returns -1. */
int hem_world_fail(HemWorld *w, const char *fmt, ...) HEM_PRINTF_LIKE(2, 3);

#endif
