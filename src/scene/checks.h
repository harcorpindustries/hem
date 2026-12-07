/*
 * Pre-run checks: plain-language advice on a scene before it is run (nothing excites the
 * fields, cells too coarse for the frequencies in use, objects too close to the absorbing
 * boundary, a run too short for the pulse to leave the domain), each with an optional
 * one-click fix. Pure functions of the scene, so they can be unit tested.
 */
#ifndef HEM_SCENE_CHECKS_H
#define HEM_SCENE_CHECKS_H

#include "hem/scene.h"

typedef enum HemCheckLevel {
    HEM_CHECK_INFO = 0, /* a suggestion */
    HEM_CHECK_WARN,     /* the run works but results will be poor */
    HEM_CHECK_ERROR     /* the run fails or shows nothing */
} HemCheckLevel;

typedef enum HemCheckFix {
    HEM_FIX_NONE = 0,
    HEM_FIX_ADD_SOURCE, /* the app adds a dipole source */
    HEM_FIX_ADD_PROBE,  /* the app adds a probe */
    HEM_FIX_CELL,       /* v[0..2]: new cell size */
    HEM_FIX_DOMAIN,     /* v[0..2] min, v[3..5] max: new domain */
    HEM_FIX_STEPS       /* v[0]: new run length in seconds */
} HemCheckFix;

typedef struct HemCheck {
    HemCheckLevel level;
    HemCheckFix fix;
    char text[200];     /* one or two short sentences */
    char fix_label[32]; /* button text, empty without a fix */
    double v[6];
} HemCheck;

#define HEM_CHECKS_MAX 8

typedef struct HemCheckReport {
    int n;
    HemCheck items[HEM_CHECKS_MAX]; /* most severe first */
    double f_hi;                    /* highest frequency of interest, Hz (0 if none) */
    double cells_per_wl;            /* cells per shortest wavelength (0 if no frequency) */
    double t_end;                   /* simulated time of the run, s */
    double t_need;                  /* estimated time for the pulse to leave, s (0 if n/a) */
    double nodes;                   /* grid nodes including the PML */
} HemCheckReport;

/** Run every check on the scene. */
void hem_checks_run(const HemScene *s, HemCheckReport *r);

/** Apply a HEM_FIX_CELL, _DOMAIN or _STEPS fix to the scene. Returns 0 when applied, -1 for
 *  fixes the caller must handle (adding items). */
int hem_checks_apply_fix(HemScene *s, const HemCheck *c);

#endif
