/*
 * Snapping (docs/suite/cad.md, "Selection, snapping and precise input"): given where the pointer
 * is on a plane and the curves and points nearby, the point it should snap to and why. Shared by
 * every editor that places geometry: the Sketcher first, the 3D view's move, rotate and scale
 * handles and the measure tool later (they snap on a working plane through the same call).
 *
 * Everything is in the plane's coordinates, metres; the tolerance is the pointer's reach turned
 * into metres by the caller (pixels times metres per pixel at the current zoom).
 */
#ifndef HEM_CAD_SNAP_H
#define HEM_CAD_SNAP_H

#include "cad/curve2d.h"

typedef enum HemSnapKind {
    HEM_SNAP_NONE = 0,
    HEM_SNAP_ENDPOINT,      /* an end of a curve, or a sketch point */
    HEM_SNAP_INTERSECTION,  /* where two curves cross */
    HEM_SNAP_MIDPOINT,      /* the middle of a curve (by length) */
    HEM_SNAP_CENTRE,        /* the centre of an arc, circle or ellipse */
    HEM_SNAP_QUADRANT,      /* 0, 90, 180, 270 degrees on a circle, arc or ellipse */
    HEM_SNAP_TANGENT,       /* the point of a circle or arc tangent to a line from `from` */
    HEM_SNAP_PERPENDICULAR, /* the foot of the perpendicular from `from` */
    HEM_SNAP_ALIGNED,       /* level with or above a known point (horizontal / vertical) */
    HEM_SNAP_EXTENSION,     /* on a line's continuation past its ends */
    HEM_SNAP_NEAREST,       /* the nearest point of a curve */
    HEM_SNAP_GRID           /* a grid node */
} HemSnapKind;

#define HEM_SNAP_KIND_COUNT 12

typedef struct HemSnapInput {
    double at[2];            /* the pointer */
    double tol;              /* reach, m (> 0) */
    const HemCurve2 *curves; /* curves to snap to */
    int n_curves;
    const double *points; /* free points, x y pairs */
    int n_points;
    int has_from; /* a point the tool started from (perpendicular, tangent) */
    double from[2];
    double grid; /* grid spacing, m (0: no grid) */
    double grid_origin[2];
    unsigned enabled; /* bit per kind (1u << kind); 0: all */
    /* the order in which kinds win when several are within reach (NULL: the enum's order, with
     * extension and nearest before aligned); a kind not listed never wins. The grid applies
     * wherever the pointer is, so it comes last. */
    const HemSnapKind *priority;
    int n_priority;
} HemSnapInput;

typedef struct HemSnapResult {
    HemSnapKind kind;
    double at[2]; /* where to put the point */
    int curve;    /* the curve it lies on (-1: none) */
    double t;     /* its parameter there */
    int curve2;   /* intersections: the other curve */
    double t2;
    int point; /* endpoint snaps to a free point: its index (-1: none) */
    int axis;  /* aligned: 0 level (same y), 1 above or below (same x) */
} HemSnapResult;

/** The snap for the pointer: the highest-priority kind with a candidate within reach, the
 *  nearest of that kind. HEM_SNAP_NONE leaves the point where the pointer is. */
HemSnapResult hem_snap(const HemSnapInput *in);

const char *hem_snap_kind_name(HemSnapKind k);

#endif
