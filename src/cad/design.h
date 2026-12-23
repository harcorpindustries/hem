/*
 * The design sections of a document (docs/suite/cad.md, "The Sketcher's data"): `variables`,
 * `datums` and `sketches`, kept as JSON in the scene document and read here into the solver's
 * structures. Everything a sketch refers to is stored by id; names are what people see.
 *
 *   variables: [{id, name, expression, description}]
 *   datums:    [{id, name, kind: plane|axis|point|csys, method, origin, normal, x_axis,
 *                direction, p1, p2, p3, base, offset, frame}]
 *   sketches:  [{id, name, plane, entities: [...], constraints: [...], solve: {...}}]
 *
 * hem_design_update is the one place a changed document is brought back to a solved state:
 * every operator runs it (src/doc/ops.c), so the stored document is always solved, and only
 * the sketches whose content changed, or that use a variable whose value changed (found through
 * the dependency graph, src/doc/graph.c), are solved again.
 */
#ifndef HEM_CAD_DESIGN_H
#define HEM_CAD_DESIGN_H

#include "cad/curve2d.h"
#include "cad/expr.h"
#include "cad/sketch.h"

#include <cJSON.h>
#include <stddef.h>
#include <stdint.h>

/* The three design lists, in the order they are written. */
#define HEM_DESIGN_LIST_COUNT 3
const char *hem_design_list(int i); /* "variables", "datums", "sketches" */

/** 1 when the document has any of the design lists (it is then written as schema_version 3). */
int hem_design_present(const cJSON *doc);

/** Check the design lists of a scene document (the loader's check): ids, names, kinds,
 *  references, expressions and their dimensions, and every sketch's structure. 0, or -1 with a
 *  message naming the item ("sketches/Sketch1/constraints/D1: ..."). */
int hem_design_check(const cJSON *doc, char *err, size_t err_size);

/* ------------------------------------------------------------------ lookup */

/** An item of a design list (or of a sketch's entities / constraints) by id or name, or NULL. */
cJSON *hem_design_find(const cJSON *list, const char *ref);
/** Its index in the list, or -1. */
int hem_design_index(const cJSON *list, const char *ref);
/** The first "<stem>N" (N = 1, 2, ...) that no item of `list` is called. */
void hem_design_unique_name(const cJSON *list, const char *stem, char *out, size_t size);
/** A variable name people may use: letters, digits and _, not a digit first, not pi, a unit
 *  or a function name. */
int hem_design_var_name_ok(const char *name);

/* ------------------------------------------------------------------ variables */

typedef struct HemDesignVars {
    HemVariable *v;
    int n;
    char **ids; /* each variable's id (heap) */
} HemDesignVars;

/** Evaluate the document's variables. 0 (each variable's ok and error say how it went), or -1
 *  for an error of the whole list (duplicate names, a cycle) with the message. */
int hem_design_vars(const cJSON *doc, HemDesignVars *out, char *err, size_t err_size);
void hem_design_vars_free(HemDesignVars *vars);

typedef enum HemDesignQty {
    HEM_QTY_LENGTH = 0, /* metres; a plain number counts as metres */
    HEM_QTY_ANGLE,      /* radians; a plain number counts as radians */
    HEM_QTY_NUMBER
} HemDesignQty;

/** Evaluate an expression against the variables, expecting a quantity of `want`. 0, or -1. */
int hem_design_eval(const HemDesignVars *vars, const char *text, HemDesignQty want, double *out,
                    char *err, size_t err_size);
/** The quantity a dimension of this kind takes. */
HemDesignQty hem_design_con_qty(HemSkCon kind);
/** 1 for a dimensional constraint (it has a value). */
int hem_design_con_is_dimension(HemSkCon kind);
/** A value as an expression people read: "25 mm", "30 deg", "1.5". */
void hem_design_format(double v, HemDesignQty q, char *buf, size_t size);

/** Rename a variable in every expression of the document (variables, datum offsets,
 *  dimensions). The number of expressions changed. */
int hem_design_rename_variable(cJSON *doc, const char *from, const char *to);
/** Paths of the items whose expressions use the variable ("sketches/S1/constraints/D1"), as a
 *  JSON array of strings (caller deletes). */
cJSON *hem_design_variable_users(const cJSON *doc, const char *name);

/* ------------------------------------------------------------------ sketches */

/** Build the solver's sketch from a sketch item: entities and constraints in list order, so
 *  index i is item i. Driving dimensions are evaluated against `vars`. 0, or -1 with a message
 *  naming the entity or constraint. */
int hem_design_sketch_build(const cJSON *sketch, const HemDesignVars *vars, HemSketch *out,
                            char *err, size_t err_size);

typedef struct HemDesignDrag {
    const char *sketch; /* id or name */
    const char *point;  /* id or name of the point entity */
    double to[2];
} HemDesignDrag;

/** Solve one sketch item in place: positions, radii, measured values and its `solve` block.
 *  On a failure to solve, the geometry stays as it was and the block says why. `report`
 *  (may be NULL) gets the solve block with iterations and the largest residual. 0, or -1 when
 *  the sketch cannot be built (message). */
int hem_design_sketch_solve(cJSON *sketch, const HemDesignVars *vars, const HemDesignDrag *drag,
                            cJSON **report, char *err, size_t err_size);

/** Bring `doc` back to a solved state after a change from `before` (NULL: solve every
 *  sketch): variables are evaluated (a variable that fails refuses the change), and every
 *  sketch that is new, whose content changed, or that uses a variable whose value changed is
 *  solved; a drag (may be NULL) solves its sketch holding the point at the target. The design
 *  lists set schema_version 3. Adds "solved": [{sketch, id, status, dof}] to result (may be
 *  NULL). 0, or -1 with a message. */
int hem_design_update(const cJSON *before, cJSON *doc, const HemDesignDrag *drag, cJSON *result,
                      char *err, size_t err_size);

/* ------------------------------------------------------------------ planes and curves */

/** A plane's frame in world coordinates: origin, x and y axes and normal (unit vectors).
 *  `plane` is "XY", "YZ", "ZX" or the id or name of a plane or coordinate-system datum.
 *  0, or -1 with a message. */
int hem_design_plane(const cJSON *doc, const char *plane, double origin[3], double x[3],
                     double y[3], double normal[3], char *err, size_t err_size);

/** The curves of a solved sketch for display, as JSON: [{entity, name, kind, construction,
 *  closed, points: [x, y, ...] in the plane, world: [x, y, z, ...]}], within chord_tol (m) of
 *  the curves; points as [{entity, name, at, world}] in "points". NULL when the sketch does not
 *  build (caller deletes). */
cJSON *hem_design_sketch_curves(const cJSON *doc, const cJSON *sketch, double chord_tol);

/** Entity i of a built sketch as a curve (lines, arcs, circles, ellipses, splines; not a
 *  point): 0, or -1 for a point or a degenerate curve. Free it with hem_curve2_free. */
int hem_design_entity_curve(const HemSketch *s, int i, HemCurve2 *c);

/** Parse a 16-digit id (0 when it is not one). */
uint64_t hem_design_id_value(const char *id);

#endif
