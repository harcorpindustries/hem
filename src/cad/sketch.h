/*
 * A 2D sketch and its constraint solver (docs/suite/cad.md, "The Sketcher's data" and "The
 * constraint solver"). This is the in-memory form the solver works on; the document keeps the
 * same content as JSON (C1.5) and builds one of these to solve it.
 *
 * Geometry is in the sketch plane's coordinates, metres. Points are entities of their own and
 * every other entity refers to its points by index, so two lines that share a corner share a
 * point. The unknowns are the points' coordinates, circle radii, ellipse minor radii and, for a
 * point constrained onto a spline, its parameter on the spline.
 */
#ifndef HEM_CAD_SKETCH_H
#define HEM_CAD_SKETCH_H

#include <stddef.h>
#include <stdint.h>

#define HEM_SK_NAME_MAX 64

typedef enum HemSkKind {
    HEM_SK_POINT = 0,
    HEM_SK_LINE,    /* points p[0] -> p[1] */
    HEM_SK_ARC,     /* centre p[0], start p[1], end p[2]; counter-clockwise from start to end */
    HEM_SK_CIRCLE,  /* centre p[0], radius */
    HEM_SK_ELLIPSE, /* centre p[0], end of the major semi-axis p[1], minor semi-axis radius */
    HEM_SK_SPLINE   /* control points p[0 .. n-1] (point entities), weights, degree, knots */
} HemSkKind;

#define HEM_SK_KIND_COUNT 6

typedef struct HemSkEntity {
    HemSkKind kind;
    char name[HEM_SK_NAME_MAX];
    uint64_t id;
    int construction;
    double at[2];  /* point: position */
    int p[3];      /* line, arc, circle, ellipse: the point entities they use */
    double radius; /* circle radius; ellipse minor semi-axis */
    int n;         /* spline: control points */
    int *ctrl;     /* spline: point entity of each control point (heap) */
    double *w;     /* spline: weights (heap) */
    int degree;    /* spline */
    double *knots; /* spline: n + degree + 1 (heap) */
    /* Where a generated entity came from (persistent naming, docs/suite/cad.md): the editing
     * operation that made it (HemSkOp in cad/sketch_edit.h; 0 for geometry drawn directly),
     * that operation's id in the document (0: none), the entities it came from (0: none) and
     * its place among the pieces made from them (the split key). */
    int origin_op;
    uint64_t origin_op_id;
    uint64_t origin_from, origin_from2;
    int origin_key;
} HemSkEntity;

typedef enum HemSkCon {
    /* geometric */
    HEM_SKC_COINCIDENT = 0, /* a, b points */
    HEM_SKC_POINT_ON,       /* point a on curve b (a line counts as its infinite line) */
    HEM_SKC_HORIZONTAL,     /* line a, or points a and b */
    HEM_SKC_VERTICAL,       /* line a, or points a and b */
    HEM_SKC_PARALLEL,       /* lines a, b */
    HEM_SKC_PERPENDICULAR,  /* lines a, b */
    HEM_SKC_COLLINEAR,      /* lines a, b */
    HEM_SKC_TANGENT,        /* curves a, b (at their shared end when they have ends) */
    HEM_SKC_CURVATURE,      /* G2: curves a, b at their shared end (one at least a spline) */
    HEM_SKC_CONCENTRIC,     /* circles, arcs or ellipses a, b */
    HEM_SKC_EQUAL,          /* lines (length) or circles and arcs (radius) a, b */
    HEM_SKC_SYMMETRIC,      /* points a, b about line c */
    HEM_SKC_MIDPOINT,       /* point a at the middle of line b */
    HEM_SKC_FIX,            /* point a at (x, y) */
    /* dimensional (value in metres or radians) */
    HEM_SKC_DISTANCE,  /* point a to point b, or point a to line b, or line a to line b */
    HEM_SKC_HDISTANCE, /* signed x(b) - x(a) of points */
    HEM_SKC_VDISTANCE, /* signed y(b) - y(a) of points */
    HEM_SKC_LENGTH,    /* line a */
    HEM_SKC_RADIUS,    /* circle or arc a */
    HEM_SKC_DIAMETER,  /* circle or arc a */
    HEM_SKC_ANGLE,     /* lines a to b, counter-clockwise, in (-pi, pi] */
    HEM_SKC_ARC_LENGTH /* arc a */
} HemSkCon;

#define HEM_SKC_COUNT 22

typedef struct HemSkConstraint {
    HemSkCon kind;
    char name[HEM_SK_NAME_MAX];
    uint64_t id;
    int a, b, c;   /* entity indices (-1: none) */
    double value;  /* dimensions: the value; fix: x */
    double value2; /* fix: y */
    int driving;   /* dimensions: 1 drives the geometry, 0 measures it (written by the solver) */
    /* Which of the two solutions a non-smooth constraint keeps, chosen from the geometry when
     * the constraint is made (hem_sketch_orient): the side of a point-to-line distance or a
     * tangency, external or internal circle tangency, and the ends where curves meet
     * (0 start, 1 end, -1 none). */
    int sense;
    int end_a, end_b;
} HemSkConstraint;

typedef struct HemSketch {
    HemSkEntity *ent;
    int n_ent, cap_ent;
    HemSkConstraint *con;
    int n_con, cap_con;
} HemSketch;

void hem_sketch_init(HemSketch *s);
void hem_sketch_free(HemSketch *s);
/** A deep copy into dst (initialised here). 0 or -1. */
int hem_sketch_copy(HemSketch *dst, const HemSketch *src);
/** The index of the entity or constraint with this id, or -1. */
int hem_sketch_find(const HemSketch *s, uint64_t id);
int hem_sketch_find_constraint(const HemSketch *s, uint64_t id);
/** Append an entity or constraint (copied; a spline's arrays too). Its index, or -1. */
int hem_sketch_add_entity(HemSketch *s, const HemSkEntity *e);
int hem_sketch_add_constraint(HemSketch *s, const HemSkConstraint *c);

/* Shorthands for building sketches (tests, tools). Each returns the new entity's index. */
int hem_sketch_point(HemSketch *s, double x, double y);
int hem_sketch_line(HemSketch *s, int p0, int p1);
int hem_sketch_arc(HemSketch *s, int centre, int start, int end);
int hem_sketch_circle(HemSketch *s, int centre, double radius);
int hem_sketch_ellipse(HemSketch *s, int centre, int major, double minor);
/** A clamped spline with uniform knots (knots NULL) or the given ones, weights 1 when NULL. */
int hem_sketch_spline(HemSketch *s, int degree, int n, const int *ctrl, const double *w,
                      const double *knots);
/** A constraint; sense and ends are filled in from the current geometry. Its index, or -1. */
int hem_sketch_constrain(HemSketch *s, HemSkCon kind, int a, int b, int c, double value);

/** Is the sketch well formed: references in range and of the right kinds, finite values,
 *  valid splines? 0, or -1 with a message naming the entity or constraint. */
int hem_sketch_check(const HemSketch *s, char *err, size_t err_size);

/** Is constraint i well formed (references in range and of the right kinds)? 0, or -1 with a
 *  message. */
int hem_sketch_check_constraint(const HemSketch *s, int i, char *err, size_t err_size);

/** Fill in sense and end_a / end_b of constraint i from the current geometry. */
void hem_sketch_orient(HemSketch *s, int i);

/** The number of equations a constraint adds (0 for a driven dimension). */
int hem_sketch_equations(const HemSketch *s, int i);

/* ------------------------------------------------------------------ solving */

typedef enum HemSkStatus {
    HEM_SK_WELL = 0,         /* fully defined */
    HEM_SK_UNDER,            /* solved; degrees of freedom left */
    HEM_SK_OVER_REDUNDANT,   /* solved; some constraints repeat what others say */
    HEM_SK_OVER_CONFLICTING, /* no solution: some constraints contradict others */
    HEM_SK_FAILED            /* no solution found, no single constraint to blame */
} HemSkStatus;

typedef struct HemSolveOptions {
    int max_iterations; /* per component (0: 100) */
    double resolution;  /* linear resolution, m (0: 1e-9) */
    double angular;     /* angular resolution, rad (0: 1e-12) */
    int drag;           /* point entity being dragged (-1: none) */
    double drag_to[2];  /* where the pointer wants it */
    int diagnose;       /* 1: find the conflicting constraints when a solve fails */
} HemSolveOptions;

typedef struct HemSolveReport {
    HemSkStatus status;
    int dof; /* degrees of freedom left */
    int unknowns, equations, components;
    int iterations;  /* the most any component took */
    double residual; /* largest residual after solving, m (angles times the sketch size) */
    int *redundant;  /* constraint indices (heap) */
    int n_redundant;
    int *conflicting; /* constraints any one of which, removed, lets the sketch solve */
    int n_conflicting;
    int *entity_dof; /* per entity: free degrees of freedom of its own unknowns (heap) */
} HemSolveReport;

void hem_solve_options_init(HemSolveOptions *o);
void hem_solve_report_free(HemSolveReport *r);

/** Solve the sketch in place: positions move as little as possible to satisfy every driving
 *  constraint; driven dimensions get their measured values. On failure the geometry is left as
 *  it was. Returns 0 when solved (WELL, UNDER or OVER_REDUNDANT), -1 otherwise; the report says
 *  which and why (report may be NULL). */
int hem_sketch_solve(HemSketch *s, const HemSolveOptions *o, HemSolveReport *report);

/** An angle (rad) into (-pi, pi], in closed form: a value that is not finite comes back as it
 *  is, and a huge one (1e300) takes no longer than a small one (the solver's angle residuals). */
double hem_solver_wrap(double a);

/** Which constraints hold at the current geometry, without solving: holds[i] = 1 when every
 *  residual of constraint i is within the linear resolution (m) and the angular one (rad);
 *  driven dimensions always hold. The sketch must pass hem_sketch_check. 0 or -1. */
int hem_sketch_holds(const HemSketch *s, double resolution, double angular, char *holds);

const char *hem_sketch_status_name(HemSkStatus st);
const char *hem_sketch_kind_name(HemSkKind k);
const char *hem_sketch_con_name(HemSkCon k);
/** Lookup by name; -1 when unknown. */
int hem_sketch_kind_from_name(const char *name);
int hem_sketch_con_from_name(const char *name);

#endif
