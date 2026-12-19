/*
 * Editing operations on a sketch (docs/suite/cad.md, "The Sketcher's data", C1.6): trim, extend,
 * split, offset, mirror, linear and circular patterns, fillet and chamfer, move, rotate, scale
 * and copy, and the composite builders (polyline, rectangles, slots, regular polygons).
 *
 * This is the geometric core; the document's `sketch.*` operators wrap it. Every operation
 * works on a copy of the sketch and replaces it only when it succeeds, so a refused operation
 * changes nothing and says why in the report's message.
 *
 * Persistent naming (Kripac 1997): an entity that survives an operation keeps its id (a trimmed
 * line is the same line); every new entity gets an id from the caller's minting callback (so the
 * document's ids are used) and an origin {op, operation id, source ids, piece key}. Constraints
 * on kept entities survive while they still hold; a constraint that referenced a removed entity,
 * or that held before the operation and no longer can, is removed and reported.
 *
 * Indices into the sketch change when entities are removed: refer to entities by id across an
 * operation (hem_sketch_find).
 */
#ifndef HEM_CAD_SKETCH_EDIT_H
#define HEM_CAD_SKETCH_EDIT_H

#include "cad/curve2d.h"
#include "cad/sketch.h"

#include <stddef.h>
#include <stdint.h>

/* The operation recorded in a generated entity's origin (HemSkEntity.origin_op). */
typedef enum HemSkOp {
    HEM_SKOP_NONE = 0,
    HEM_SKOP_TRIM,
    HEM_SKOP_EXTEND,
    HEM_SKOP_SPLIT,
    HEM_SKOP_OFFSET,
    HEM_SKOP_MIRROR,
    HEM_SKOP_LINEAR_PATTERN,
    HEM_SKOP_CIRCULAR_PATTERN,
    HEM_SKOP_FILLET,
    HEM_SKOP_CHAMFER,
    HEM_SKOP_TRANSFORM, /* move, rotate, scale (in place) */
    HEM_SKOP_COPY,
    HEM_SKOP_POLYLINE,
    HEM_SKOP_RECTANGLE,
    HEM_SKOP_SLOT,
    HEM_SKOP_POLYGON
} HemSkOp;

#define HEM_SKOP_COUNT 16

const char *hem_sketch_op_name(HemSkOp op);
/** Lookup by name; -1 when unknown. */
int hem_sketch_op_from_name(const char *name);

/** Mints a new, unique id for an entity or a constraint (the document's minting). */
typedef uint64_t (*HemSkMintFn)(void *user);

typedef struct HemSkEditCtx {
    HemSkMintFn mint; /* NULL: one more than the largest id in the sketch */
    void *user;
    uint64_t op_id;    /* the operation's id, recorded in origins (0: none) */
    double resolution; /* linear resolution, m (0: 1e-9) */
    double angular;    /* angular resolution, rad (0: 1e-12) */
} HemSkEditCtx;

/* Why a constraint was removed. */
typedef enum HemSkDropReason {
    HEM_SK_DROP_REMOVED = 0, /* it referenced an entity the operation removed */
    HEM_SK_DROP_BROKEN,      /* it held before the operation and no longer does */
    HEM_SK_DROP_INVALID      /* its references no longer have the kinds it needs */
} HemSkDropReason;

typedef struct HemSkDropped {
    uint64_t id;
    char name[HEM_SK_NAME_MAX];
    HemSkCon kind;
    HemSkDropReason reason;
} HemSkDropped;

typedef struct HemSkEditReport {
    uint64_t *created; /* ids of the new entities, in the order made (heap) */
    int n_created;
    uint64_t *created_con; /* ids of the new constraints (heap) */
    int n_created_con;
    uint64_t *removed; /* ids of the entities removed (heap) */
    int n_removed;
    HemSkDropped *dropped; /* constraints removed (heap) */
    int n_dropped;
    char message[256]; /* why the operation was refused (empty on success) */
} HemSkEditReport;

void hem_sk_edit_ctx_init(HemSkEditCtx *c);
void hem_sk_edit_report_free(HemSkEditReport *r);

/* -------------------------------------------------------------- helpers */

/** The curve of a line, arc, circle, ellipse or spline entity in the parameters of
 *  cad/curve2d.h (an arc runs counter-clockwise from its start angle; a1 - a0 in (0, 2 pi]).
 *  0, or -1 for a point. The caller frees it (hem_curve2_free). */
int hem_sketch_curve(const HemSketch *s, int ent, HemCurve2 *out);
/** The parameter of the entity's curve nearest q (a pick). 0 or -1. */
int hem_sketch_pick(const HemSketch *s, int ent, const double q[2], double *t);

/* -------------------------------------------------------------- operations
 *
 * Each returns 0 on success, or -1 with the sketch unchanged and rep->message saying why.
 * rep may be NULL; when given it is filled in (free it with hem_sk_edit_report_free). */

/** Remove the piece of curve `ent` between the nearest intersections with other curves on
 *  either side of parameter t. The first remaining piece keeps the entity (and its id); a
 *  second remaining piece is new (origin trim, key 1). A cut end lands on the cutting curve:
 *  on its end point when the cut is there, otherwise a new point constrained onto it. With no
 *  intersection on either side the whole curve is removed; a circle needs two. Lines, arcs,
 *  circles (which become arcs) and splines. */
int hem_sketch_trim(HemSketch *s, const HemSkEditCtx *ctx, int ent, double t, HemSkEditReport *rep);

/** Extend end `end` (0 start, 1 end) of a line or arc to the nearest curve it meets beyond
 *  that end (lines along their direction, arcs around their circle). The entity keeps its id;
 *  the new end lands on the target as in trim. Refused when nothing is met. */
int hem_sketch_extend(HemSketch *s, const HemSkEditCtx *ctx, int ent, int end,
                      HemSkEditReport *rep);

/** Split a line, arc or spline at parameter t (strictly inside): the entity keeps [t0, t], a
 *  new entity (origin split, key 1) takes [t, t1] and the original end point, and the two share
 *  a new point at t. Lines get a parallel constraint (with the shared point: one line),
 *  splines a tangent one; arc pieces share the centre. Tangent and curvature constraints at the
 * original end move to the new piece. */
int hem_sketch_split(HemSketch *s, const HemSkEditCtx *ctx, int ent, double t,
                     HemSkEditReport *rep);

typedef enum HemSkCorner {
    HEM_SK_CORNER_ARC = 0, /* an arc of radius |d| about the source corner, tangent to both */
    HEM_SK_CORNER_EXTEND   /* the two offset curves extended (or cut back) to where they meet */
} HemSkCorner;

/** Offset a chain of connected lines and arcs (or one circle) by d to the left of the chain's
 *  direction (negative: right). The chain is ordered from the given entities (any order;
 *  joined by shared or coincident end points; open or closed) and runs along the first given
 *  entity. Where the offset pieces part (convex corners on the offset side) they are joined by
 *  `corner`; where they overlap they are cut back to their intersection. New entities get
 *  origin offset (from the source; a corner arc from the two curves it joins, key 1). Offset
 *  arcs share their source's centre; corner arcs are centred on the source corner and tangent
 *  to both neighbours. With `constrain`, offset lines also get parallel and distance |d|
 *  constraints to their source (extended corners only: with arcs the corners already tie the
 *  offset to its source). A circle offsets to a concentric circle of radius r - d. */
int hem_sketch_offset(HemSketch *s, const HemSkEditCtx *ctx, const int *ents, int n, double d,
                      HemSkCorner corner, int constrain, HemSkEditReport *rep);

/** A similarity transform p -> m p + t (rotation, reflection, uniform scale, translation). */
typedef struct HemSkXform {
    double m[2][2];
    double t[2];
} HemSkXform;

HemSkXform hem_sk_xform_translate(double dx, double dy);
/** Counter-clockwise by angle (rad) about (cx, cy). */
HemSkXform hem_sk_xform_rotate(double cx, double cy, double angle);
/** By factor k (> 0) about (cx, cy). */
HemSkXform hem_sk_xform_scale(double cx, double cy, double k);
/** Reflection in the line through a and b. */
HemSkXform hem_sk_xform_mirror(const double a[2], const double b[2]);

/** Move, rotate or scale the entities (and the points they use) in place. Constraints that held
 *  and no longer hold are removed; scaling scales the dimensions among the moved entities. */
int hem_sketch_transform(HemSketch *s, const HemSkEditCtx *ctx, const int *ents, int n,
                         const HemSkXform *x, HemSkEditReport *rep);

/** Copy the entities with a transform: new entities (origin `op`, key `key`) and copies of the
 *  constraints among them, and of constraints to other entities that hold for the copy.
 *  A point the transform leaves where it is is shared, not copied. op is HEM_SKOP_COPY unless
 *  a pattern or mirror calls it. */
int hem_sketch_copy_xform(HemSketch *s, const HemSkEditCtx *ctx, const int *ents, int n,
                          const HemSkXform *x, HemSkOp op, int key, HemSkEditReport *rep);

/** Mirror copies of the entities about line entity `axis`. With `symmetric`, each point and its
 *  image get a symmetric constraint about the axis (and mirrored circles an equal one), so the
 *  copy follows the original; points on the axis are shared. */
int hem_sketch_mirror(HemSketch *s, const HemSkEditCtx *ctx, const int *ents, int n, int axis,
                      int symmetric, HemSkEditReport *rep);

/** count - 1 copies, copy k translated by k (dx, dy) (origin linear_pattern, key k). */
int hem_sketch_linear_pattern(HemSketch *s, const HemSkEditCtx *ctx, const int *ents, int n,
                              double dx, double dy, int count, HemSkEditReport *rep);

/** count - 1 copies, copy k rotated by k * step (rad) about (cx, cy) (origin
 *  circular_pattern, key k). */
int hem_sketch_circular_pattern(HemSketch *s, const HemSkEditCtx *ctx, const int *ents, int n,
                                double cx, double cy, double step, int count, HemSkEditReport *rep);

/** A fillet of the given radius between curves a and b (lines and arcs) where they meet at an
 *  end: both are cut back to the tangent points and a new arc (origin fillet, from a and b)
 *  joins them, ending on the cut ends (shared points: coincident by construction) with tangent
 *  constraints to both. A cut end keeps the curve's own end point when nothing else used it,
 *  otherwise it is a new point; the corner point goes when nothing else uses it. Refused when the
 * radius does not fit. */
int hem_sketch_fillet(HemSketch *s, const HemSkEditCtx *ctx, int a, int b, double radius,
                      HemSkEditReport *rep);

/** A chamfer between lines a and b where they meet at an end: both are cut back by d1 (along a)
 *  and d2 (along b) and a new line (origin chamfer) joins the cuts, sharing their points.
 *  Refused when a cut does not fit on its line. */
int hem_sketch_chamfer(HemSketch *s, const HemSkEditCtx *ctx, int a, int b, double d1, double d2,
                       HemSkEditReport *rep);

/* -------------------------------------------------------------- composite builders
 *
 * Each creates the entities with the constraints the shape implies (origin op, key = the
 * entity's place in the shape) and reports their ids in order. */

/** Lines through n points (shared corners); closed joins the last to the first. */
int hem_sketch_polyline(HemSketch *s, const HemSkEditCtx *ctx, const double *xy, int n, int closed,
                        HemSkEditReport *rep);

typedef enum HemSkRectMode {
    HEM_SK_RECT_CORNERS = 0, /* p0, p1 opposite corners (axis-aligned) */
    HEM_SK_RECT_CENTRE,      /* p0 the centre, p1 a corner (axis-aligned) */
    HEM_SK_RECT_THREE        /* p0, p1 one side, p2 sets the other side's length (any angle) */
} HemSkRectMode;

/** A rectangle: four lines from the first corner counter-clockwise. Axis-aligned ones get
 *  horizontal and vertical constraints (DOF 4); the centre form adds a construction diagonal
 *  and the centre point at its midpoint; the three-point form gets two parallel and one
 *  perpendicular constraint (DOF 5). */
int hem_sketch_rectangle(HemSketch *s, const HemSkEditCtx *ctx, HemSkRectMode mode,
                         const double p0[2], const double p1[2], const double p2[2],
                         HemSkEditReport *rep);

/** A straight slot: end centres c0, c1, radius r; two end arcs, two lines tangent to them and
 *  the arcs' radii equal, a construction centre line (DOF 5). */
int hem_sketch_slot(HemSketch *s, const HemSkEditCtx *ctx, const double c0[2], const double c1[2],
                    double r, HemSkEditReport *rep);

/** An arc slot: centre line of radius R about c from angle a0 sweeping `sweep` (rad, in (0,
 *  2 pi)), width 2 r: inner and outer arcs about c and two end arcs tangent to both (DOF 6). */
int hem_sketch_arc_slot(HemSketch *s, const HemSkEditCtx *ctx, const double c[2], double R,
                        double a0, double sweep, double r, HemSkEditReport *rep);

/** A regular polygon of n sides (3 .. 1024) about c, first vertex at v: a construction
 *  circumscribed circle with every vertex on it and all sides equal (DOF 4). */
int hem_sketch_polygon(HemSketch *s, const HemSkEditCtx *ctx, const double c[2], const double v[2],
                       int n, HemSkEditReport *rep);

#endif
