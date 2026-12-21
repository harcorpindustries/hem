/*
 * Implicit geometry, stage 1 (docs/suite/cad.md, "Stage 1 beyond sketches"; PLAN.md C1.8):
 * signed distance fields built as a small tree of nodes, evaluated on the CPU (the reference the
 * GPU version will be tested against), and sampled into simulation cells as volume fractions.
 *
 * Distances are metres, negative inside. Primitives and sharp booleans of primitives give exact
 * distances outside (sharp booleans are bounds inside some corners, as usual for fields); smooth
 * booleans are bounds (never more than the true distance), so sphere tracing stays safe.
 */
#ifndef HEM_CAD_SDF_H
#define HEM_CAD_SDF_H

#include "cad/curve2d.h"

typedef enum HemSdfKind {
    HEM_SDF_SPHERE = 0, /* centre, radius a */
    HEM_SDF_BOX,        /* centre, half sizes v */
    HEM_SDF_CYLINDER,   /* centre, along z: radius a, half height b */
    HEM_SDF_TORUS,      /* centre, in the xy plane: major radius a, minor b */
    HEM_SDF_EXTRUDE,    /* a closed 2D profile in xy, from z = centre z - b to + b */
    HEM_SDF_REVOLVE,    /* a closed 2D profile in (r, z) turned about the z axis through centre */
    HEM_SDF_UNION,      /* children: min (smooth with k > 0) */
    HEM_SDF_INTERSECT,  /* children: max (smooth with k > 0) */
    HEM_SDF_SUBTRACT,   /* the first child minus the others (smooth with k > 0) */
    HEM_SDF_OFFSET,     /* the first child grown by a (shrunk when a < 0): d - a */
    HEM_SDF_SHELL       /* a wall of thickness a centred on the first child's surface: |d| - a/2 */
} HemSdfKind;

#define HEM_SDF_KIND_COUNT 11

/* A closed 2D profile: loops of curves, each loop ending where it starts. Inside is decided by
 * the even-odd rule, so a loop inside another is a hole. */
typedef struct HemProfile {
    const HemCurve2 *curves;
    int n_curves;
    const int *loop_start; /* index of each loop's first curve; loops run to the next start */
    int n_loops;
    double tol; /* chord tolerance of the inside test's polygon, m (0: 1e-6 of size) */
    /* the polygon of the inside test, made by hem_profile_prepare (owned; freed by
     * hem_profile_release) */
    double *poly;
    int *poly_start;
    int n_poly;
} HemProfile;

/** Make the profile's inside-test polygon (call once, on a profile whose poly fields start
 *  zero, before evaluating). Points within the tolerance of the profile may take either sign;
 *  their distance is below the tolerance. 0 or -1. */
int hem_profile_prepare(HemProfile *pr);
void hem_profile_release(HemProfile *pr);

typedef struct HemSdf {
    HemSdfKind kind;
    double centre[3];
    double a, b; /* sizes as the kind says */
    double v[3]; /* box half sizes */
    double k;    /* smoothing radius of booleans, m (0: sharp) */
    const HemProfile *profile;
    const struct HemSdf *const *children;
    int n_children;
} HemSdf;

/** Signed distance of point p from the 2D profile (negative inside). */
double hem_profile_distance(const HemProfile *pr, const double p[2]);

/** Signed distance of point p from the field. */
double hem_sdf_eval(const HemSdf *f, const double p[3]);

/** Volume fraction (0 .. 1) of each cell of a grid: nx x ny x nz cells of size h from origin
 *  (cell (i, j, k) spans origin + h (i, j, k) .. + h (i + 1, j + 1, k + 1)), from s^3 samples
 *  per cell (cells the field is far from are decided from their centre alone). out holds
 *  nx ny nz floats, x fastest. 0 or -1. */
int hem_sdf_fill(const HemSdf *f, const double origin[3], double h, int nx, int ny, int nz, int s,
                 float *out);

#endif
