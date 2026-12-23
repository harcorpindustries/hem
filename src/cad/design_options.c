/*
 * Option sets of the design lists (variables, datums, sketches, their entities, constraints and
 * solve report) and of the design operators' parameters (sketch_ops.c). The app's inspector,
 * MCP's options_schema and the docs read them from here.
 */
#include "cad/sketch_ops.h"

#include "schema/options.h"

/* clang-format off */
#define O(k, t, u, lo, hi, open, req, d, ds, ch, h, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = HEM_NO_OFFSET, .flags = (fl), .ref = (r)}
#define OW(wh, k, t, u, lo, hi, open, req, d, ds, ch, h, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = HEM_NO_OFFSET, .flags = (fl), .ref = (r), .when = (wh)}
#define RO  HEM_OPTF_READONLY
#define ADV HEM_OPTF_ADVANCED
#define BIG 1e12

#define ENTITY_KINDS "point|line|arc|circle|ellipse|spline"
#define CON_KINDS \
    "coincident|point_on|horizontal|vertical|parallel|perpendicular|collinear|tangent|" \
    "curvature|concentric|equal|symmetric|midpoint|fix|distance|hdistance|vdistance|length|" \
    "radius|diameter|angle|arc_length"
#define DIMS "kind=distance|hdistance|vdistance|length|radius|diameter|angle|arc_length"
#define ID_HELP "Immutable id (16 hex digits), unique in the document; references use it."

static const HemOption k_variable[] = {
    O("id", HEM_OPT_STRING, "", 0, 16, 0, 1, 0.0, NULL, NULL, ID_HELP, RO, NULL),
    O("name", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL,
      "The name expressions use (letters, digits and _; not pi, a unit or a function).", 0,
      NULL),
    O("expression", HEM_OPT_STRING, "", 0, 4096, 0, 1, 0.0, NULL, NULL,
      "Its value: an expression with units over other variables (\"25 mm\", \"width / 2\").", 0,
      NULL),
    O("description", HEM_OPT_STRING, "", 0, 400, 0, 0, 0.0, NULL, NULL,
      "What the variable is for.", 0, NULL),
};

static const HemOption k_datum[] = {
    O("id", HEM_OPT_STRING, "", 0, 16, 0, 1, 0.0, NULL, NULL, ID_HELP, RO, NULL),
    O("name", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL, "The datum's name.", 0, NULL),
    O("kind", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL, "plane|axis|point|csys",
      "A plane, an axis, a point or a coordinate system.", 0, NULL),
    O("method", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "fixed", "fixed|offset|three_points|two_points",
      "How it is placed: fixed (origin and directions), offset from a plane (planes), through "
      "three points (planes) or two points (axes).", 0, NULL),
    OW("method=fixed", "origin", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "Its origin (a point: where it is).", 0, NULL),
    OW("kind=plane|csys", "normal", HEM_OPT_VEC3, "1", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "The plane's normal, or the coordinate system's z axis (default +z).", 0, NULL),
    OW("kind=plane|csys", "x_axis", HEM_OPT_VEC3, "1", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "The direction of the plane's x axis, made perpendicular to the normal (default +x).",
       0, NULL),
    OW("kind=axis", "direction", HEM_OPT_VEC3, "1", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "A fixed axis's direction (default +z).", 0, NULL),
    OW("method=three_points|two_points", "p1", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL,
       NULL, "First point (the origin of a plane through three points).", 0, NULL),
    OW("method=three_points|two_points", "p2", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL,
       NULL, "Second point (sets the plane's x axis from p1).", 0, NULL),
    OW("method=three_points", "p3", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "Third point, off the line p1 p2.", 0, NULL),
    OW("method=offset", "base", HEM_OPT_STRING, "", 0, 63, 0, 0, 0.0, "XY", NULL,
       "The plane it is offset from: XY, YZ, ZX or the id of a plane or coordinate-system "
       "datum.", 0, NULL),
    OW("method=offset", "offset", HEM_OPT_STRING, "", 0, 4096, 0, 0, 0.0, NULL, NULL,
       "Distance along the base plane's normal: an expression with units (\"10 mm\").", 0, NULL),
    O("frame", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "The world frame it is placed in (frames[]); empty: the world.", 0, "frame"),
    O("description", HEM_OPT_STRING, "", 0, 400, 0, 0, 0.0, NULL, NULL, "What it is for.", 0,
      NULL),
};

static const HemOption k_sketch[] = {
    O("id", HEM_OPT_STRING, "", 0, 16, 0, 1, 0.0, NULL, NULL, ID_HELP, RO, NULL),
    O("name", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL, "The sketch's name.", 0, NULL),
    O("plane", HEM_OPT_STRING, "", 0, 63, 0, 0, 0.0, "XY", NULL,
      "The plane it lies on: XY, YZ, ZX or the id of a plane or coordinate-system datum.", 0,
      NULL),
    O("entities", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Its geometry: points, lines, arcs, circles, ellipses and splines.", 0, "sketch.entity"),
    O("constraints", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Its geometric constraints and dimensions.", 0, "sketch.constraint"),
    O("solve", HEM_OPT_OBJECT, "", 0, 0, 0, 0, 0.0, NULL, "sketch.solve",
      "The solver's report, written by HEM.", RO, NULL),
    O("description", HEM_OPT_STRING, "", 0, 400, 0, 0, 0.0, NULL, NULL, "What it is for.", 0,
      NULL),
};

static const HemOption k_entity[] = {
    O("id", HEM_OPT_STRING, "", 0, 16, 0, 1, 0.0, NULL, NULL, ID_HELP, RO, NULL),
    O("name", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL, "The entity's name.", 0, NULL),
    O("kind", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL, ENTITY_KINDS,
      "What it is: point, line (start, end), arc (centre, start, end; counter-clockwise), "
      "circle (centre), ellipse (centre, end of the major semi-axis) or spline.", 0, NULL),
    O("construction", HEM_OPT_BOOL, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Construction geometry: used by constraints, not by features.", 0, NULL),
    OW("kind=point", "at", HEM_OPT_ARRAY, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "The point's position [x, y] in the sketch plane.", 0, NULL),
    OW("kind=line|arc|circle|ellipse|spline", "points", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL,
       NULL, "The point entities it uses, by id.", 0, NULL),
    OW("kind=circle|ellipse", "radius", HEM_OPT_NUMBER, "m", 0.0, BIG, 1, 0, 0.0, NULL, NULL,
       "A circle's radius, or an ellipse's minor semi-axis.", 0, NULL),
    OW("kind=spline", "degree", HEM_OPT_INTEGER, "", 1, 15, 0, 0, 3.0, NULL, NULL,
       "The spline's degree (at most the number of control points less one).", 0, NULL),
    OW("kind=spline", "weights", HEM_OPT_ARRAY, "", 0.0, BIG, 1, 0, 0.0, NULL, NULL,
       "One positive weight per control point (default all 1: not rational).", ADV, NULL),
    OW("kind=spline", "knots", HEM_OPT_ARRAY, "", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "Knot vector, points + degree + 1 values not decreasing (default clamped, uniform).",
       ADV, NULL),
    O("origin", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Where an edited entity came from (persistent naming): {op: trim, extend, split, offset, "
      "mirror, linear_pattern, circular_pattern, fillet or chamfer, op_id, from: the ids of the "
      "entities it was made from, key: its place among the pieces}. Written by the editing "
      "operators; absent for geometry drawn directly.", RO, NULL),
};

static const HemOption k_constraint[] = {
    O("id", HEM_OPT_STRING, "", 0, 16, 0, 1, 0.0, NULL, NULL, ID_HELP, RO, NULL),
    O("name", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL, "The constraint's name.", 0,
      NULL),
    O("kind", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL, CON_KINDS,
      "The geometric constraint or dimension.", 0, NULL),
    O("of", HEM_OPT_ANY, "", 0, 0, 0, 1, 0.0, NULL, NULL,
      "The entities it constrains (1 to 3, by id).", 0, NULL),
    OW(DIMS, "value", HEM_OPT_STRING, "", 0, 4096, 0, 0, 0.0, NULL, NULL,
       "A dimension's value: an expression with units over the variables (\"width / 2\").", 0,
       NULL),
    OW(DIMS, "driving", HEM_OPT_BOOL, "", 0, 0, 0, 0, 1.0, NULL, NULL,
       "Driving dimensions set the geometry; driven ones (false) only measure it.", 0, NULL),
    OW("kind=fix", "at", HEM_OPT_ARRAY, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "Where a fixed point is held [x, y].", 0, NULL),
    OW(DIMS, "measured", HEM_OPT_NUMBER, "", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "The dimension's value in the solved sketch (metres or radians), written by HEM.", RO,
       NULL),
    O("sense", HEM_OPT_INTEGER, "", -2, 1, 0, 0, 1.0, NULL, NULL,
      "Which of two solutions it keeps (side of a line, inner or outer tangency), chosen from "
      "the geometry when it was made.", RO | ADV, NULL),
    O("ends", HEM_OPT_ARRAY, "", -1, 1, 0, 0, 0.0, NULL, NULL,
      "The ends where two curves meet (0 start, 1 end, -1 none), chosen when it was made.",
      RO | ADV, NULL),
};

static const HemOption k_solve[] = {
    O("status", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, NULL,
      "well|under|over_redundant|over_conflicting|failed",
      "well: fully defined; under: degrees of freedom left; over_redundant: some constraints "
      "repeat others; over_conflicting: some contradict others (geometry unchanged); failed.",
      RO, NULL),
    O("dof", HEM_OPT_INTEGER, "", 0, 1e9, 0, 0, 0.0, NULL, NULL, "Degrees of freedom left.", RO,
      NULL),
    O("unknowns", HEM_OPT_INTEGER, "", 0, 1e9, 0, 0, 0.0, NULL, NULL, "Unknowns solved for.",
      RO | ADV, NULL),
    O("equations", HEM_OPT_INTEGER, "", 0, 1e9, 0, 0, 0.0, NULL, NULL, "Equations solved.",
      RO | ADV, NULL),
    O("components", HEM_OPT_INTEGER, "", 0, 1e9, 0, 0, 0.0, NULL, NULL,
      "Independent parts solved separately.", RO | ADV, NULL),
    O("redundant", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Constraints that repeat what others say (ids).", RO, NULL),
    O("conflicting", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Constraints any one of which, removed, lets the sketch solve (ids).", RO, NULL),
    O("free", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Entities with degrees of freedom of their own: [{entity, dof}].", RO, NULL),
};

/* ------------------------------------------------------------------ operator parameters */

#define SKETCH_P O("sketch", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL, \
                   "The sketch (name or id).", 0, NULL)

static const HemOption k_op_var_set[] = {
    O("name", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL,
      "The variable (name or id); a new name creates it.", 0, NULL),
    O("expression", HEM_OPT_STRING, "", 0, 4096, 0, 0, 0.0, NULL, NULL,
      "Its value: an expression with units (\"25 mm\", \"width / 2\").", 0, NULL),
    O("new_name", HEM_OPT_STRING, "", 0, 63, 0, 0, 0.0, NULL, NULL,
      "Rename it (every expression that uses it follows).", 0, NULL),
    O("description", HEM_OPT_STRING, "", 0, 400, 0, 0, 0.0, NULL, NULL,
      "What it is for (empty removes it).", 0, NULL),
};

static const HemOption k_op_var_remove[] = {
    O("variable", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL, "The variable (name or id).",
      0, NULL),
};

#define DATUM_FIELDS \
    O("kind", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, NULL, "plane|axis|point|csys", \
      "A plane, an axis, a point or a coordinate system.", 0, NULL), \
    O("method", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, NULL, "fixed|offset|three_points|two_points", \
      "How it is placed (default fixed).", 0, NULL), \
    O("origin", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL, "Origin (fixed).", 0, NULL), \
    O("normal", HEM_OPT_VEC3, "1", -BIG, BIG, 0, 0, 0.0, NULL, NULL, \
      "Normal of a plane, z axis of a coordinate system (fixed).", 0, NULL), \
    O("x_axis", HEM_OPT_VEC3, "1", -BIG, BIG, 0, 0, 0.0, NULL, NULL, "x axis (fixed).", 0, NULL), \
    O("direction", HEM_OPT_VEC3, "1", -BIG, BIG, 0, 0, 0.0, NULL, NULL, \
      "An axis's direction (fixed).", 0, NULL), \
    O("p1", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL, "First point.", 0, NULL), \
    O("p2", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL, "Second point.", 0, NULL), \
    O("p3", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL, "Third point.", 0, NULL), \
    O("base", HEM_OPT_STRING, "", 0, 63, 0, 0, 0.0, NULL, NULL, \
      "The plane an offset plane follows: XY, YZ, ZX or a datum (name or id).", 0, NULL), \
    O("offset", HEM_OPT_STRING, "", 0, 4096, 0, 0, 0.0, NULL, NULL, \
      "Offset along the base's normal, an expression (\"10 mm\").", 0, NULL), \
    O("frame", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL, \
      "The world frame it is placed in.", 0, "frame"), \
    O("description", HEM_OPT_STRING, "", 0, 400, 0, 0, 0.0, NULL, NULL, "What it is for.", 0, \
      NULL)

static const HemOption k_op_datum_add[] = {
    O("name", HEM_OPT_STRING, "", 0, 63, 0, 0, 0.0, NULL, NULL,
      "Its name (default Plane1, Axis1, ...).", 0, NULL),
    DATUM_FIELDS,
};

static const HemOption k_op_datum_update[] = {
    O("datum", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL, "The datum (name or id).", 0,
      NULL),
    O("name", HEM_OPT_STRING, "", 0, 63, 0, 0, 0.0, NULL, NULL, "A new name.", 0, NULL),
    DATUM_FIELDS,
};

static const HemOption k_op_datum_remove[] = {
    O("datum", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL, "The datum (name or id).", 0,
      NULL),
};

static const HemOption k_op_sketch_create[] = {
    O("name", HEM_OPT_STRING, "", 0, 63, 0, 0, 0.0, NULL, NULL,
      "Its name (default Sketch1, Sketch2, ...).", 0, NULL),
    O("plane", HEM_OPT_STRING, "", 0, 63, 0, 0, 0.0, "XY", NULL,
      "XY, YZ, ZX, or a plane or coordinate-system datum (name or id).", 0, NULL),
    O("description", HEM_OPT_STRING, "", 0, 400, 0, 0, 0.0, NULL, NULL, "What it is for.", 0,
      NULL),
};

static const HemOption k_op_sketch_only[] = {SKETCH_P};

static const HemOption k_op_sketch_rename[] = {
    SKETCH_P,
    O("name", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL, "The new name.", 0, NULL),
};

static const HemOption k_op_sketch_plane[] = {
    SKETCH_P,
    O("plane", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL,
      "XY, YZ, ZX, or a plane or coordinate-system datum (name or id).", 0, NULL),
};

static const HemOption k_op_add_entity[] = {
    SKETCH_P,
    O("kind", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL, ENTITY_KINDS, "What to add.", 0, NULL),
    O("name", HEM_OPT_STRING, "", 0, 63, 0, 0, 0.0, NULL, NULL,
      "Its name (default P1, L1, A1, C1, E1, S1, ...).", 0, NULL),
    O("at", HEM_OPT_ARRAY, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL, "A point's position [x, y].", 0,
      NULL),
    O("points", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "The curve's points in order, each an existing point (name or id) or [x, y] for a new one: "
      "line start, end; arc centre, start, end; circle centre; ellipse centre, major end; spline "
      "control points.", 0, NULL),
    O("radius", HEM_OPT_NUMBER, "m", 0.0, BIG, 1, 0, 0.0, NULL, NULL,
      "Circle radius, or the ellipse's minor semi-axis.", 0, NULL),
    O("degree", HEM_OPT_INTEGER, "", 1, 15, 0, 0, 3.0, NULL, NULL, "Spline degree.", 0, NULL),
    O("weights", HEM_OPT_ARRAY, "", 0.0, BIG, 1, 0, 0.0, NULL, NULL, "Spline weights.", ADV, NULL),
    O("knots", HEM_OPT_ARRAY, "", -BIG, BIG, 0, 0, 0.0, NULL, NULL, "Spline knots.", ADV, NULL),
    O("construction", HEM_OPT_BOOL, "", 0, 0, 0, 0, 0.0, NULL, NULL, "As construction geometry.",
      0, NULL),
};

static const HemOption k_op_add_polyline[] = {
    SKETCH_P,
    O("points", HEM_OPT_ANY, "", 0, 0, 0, 1, 0.0, NULL, NULL,
      "Its corners in order, each an existing point (name or id) or [x, y].", 0, NULL),
    O("closed", HEM_OPT_BOOL, "", 0, 0, 0, 0, 0.0, NULL, NULL, "Close it back to the first point.",
      0, NULL),
    O("construction", HEM_OPT_BOOL, "", 0, 0, 0, 0, 0.0, NULL, NULL, "As construction geometry.",
      0, NULL),
};

static const HemOption k_op_add_rectangle[] = {
    SKETCH_P,
    O("corner", HEM_OPT_ARRAY, "m", -BIG, BIG, 0, 1, 0.0, NULL, NULL,
      "A corner [x, y] (the centre when 'from' is centre).", 0, NULL),
    O("opposite", HEM_OPT_ARRAY, "m", -BIG, BIG, 0, 1, 0.0, NULL, NULL,
      "The opposite corner [x, y].", 0, NULL),
    O("from", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "corner", "corner|centre",
      "Drawn from a corner or from the centre.", 0, NULL),
    O("construction", HEM_OPT_BOOL, "", 0, 0, 0, 0, 0.0, NULL, NULL, "As construction geometry.",
      0, NULL),
};

static const HemOption k_op_remove_entity[] = {
    SKETCH_P,
    O("entity", HEM_OPT_ANY, "", 0, 0, 0, 1, 0.0, NULL, NULL,
      "An entity (name or id) or a list of them.", 0, NULL),
};

static const HemOption k_op_move_point[] = {
    SKETCH_P,
    O("point", HEM_OPT_STRING, "", 0, 63, 0, 0, 0.0, NULL, NULL,
      "The point (name or id); sketch.drag takes a curve as 'entity' instead.", 0, NULL),
    O("to", HEM_OPT_ARRAY, "m", -BIG, BIG, 0, 1, 0.0, NULL, NULL, "Where to [x, y].", 0, NULL),
    O("entity", HEM_OPT_STRING, "", 0, 63, 0, 0, 0.0, NULL, NULL,
      "sketch.drag only: a curve to drag instead of a point (name or id); its points move by "
      "'to' less 'from'.", 0, NULL),
    O("from", HEM_OPT_ARRAY, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "sketch.drag of a curve: where it was grabbed [x, y].", 0, NULL),
};

static const HemOption k_op_construction[] = {
    SKETCH_P,
    O("entity", HEM_OPT_ANY, "", 0, 0, 0, 1, 0.0, NULL, NULL,
      "An entity (name or id) or a list of them.", 0, NULL),
    O("construction", HEM_OPT_BOOL, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "true: construction; false: normal; absent: toggle.", 0, NULL),
};

static const HemOption k_op_constrain[] = {
    SKETCH_P,
    O("kind", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL, CON_KINDS, "The constraint or dimension.",
      0, NULL),
    O("of", HEM_OPT_ANY, "", 0, 0, 0, 1, 0.0, NULL, NULL,
      "The entities (names or ids), 1 to 3; points are put first where the kind needs it.", 0,
      NULL),
    O("value", HEM_OPT_STRING, "", 0, 4096, 0, 0, 0.0, NULL, NULL,
      "A dimension's value, an expression (\"25 mm\", \"width / 2\"); default: the size now.", 0,
      NULL),
    O("driving", HEM_OPT_BOOL, "", 0, 0, 0, 0, 1.0, NULL, NULL,
      "A dimension drives the geometry (true) or only measures it.", 0, NULL),
    O("at", HEM_OPT_ARRAY, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Where fix holds the point [x, y] (default: where it is).", 0, NULL),
    O("name", HEM_OPT_STRING, "", 0, 63, 0, 0, 0.0, NULL, NULL,
      "Its name (default K1, K2, ... and D1, D2, ... for dimensions).", 0, NULL),
};

static const HemOption k_op_remove_constraint[] = {
    SKETCH_P,
    O("constraint", HEM_OPT_ANY, "", 0, 0, 0, 1, 0.0, NULL, NULL,
      "A constraint (name or id) or a list of them.", 0, NULL),
};

static const HemOption k_op_set_dimension[] = {
    SKETCH_P,
    O("constraint", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL,
      "The dimension (name or id).", 0, NULL),
    O("value", HEM_OPT_STRING, "", 0, 4096, 0, 0, 0.0, NULL, NULL,
      "Its value, an expression with units.", 0, NULL),
    O("driving", HEM_OPT_BOOL, "", 0, 0, 0, 0, 1.0, NULL, NULL, "Driving or driven.", 0, NULL),
};

static const HemOption k_op_solve[] = {
    O("sketch", HEM_OPT_STRING, "", 0, 63, 0, 0, 0.0, NULL, NULL,
      "The sketch (name or id); empty: every sketch.", 0, NULL),
};

static const HemOption k_op_pick_curve[] = {
    SKETCH_P,
    O("entity", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL, "The curve (name or id).", 0,
      NULL),
    O("at", HEM_OPT_ARRAY, "m", -BIG, BIG, 0, 1, 0.0, NULL, NULL,
      "The point picked on it [x, y]: trim removes the piece there, split cuts there.", 0, NULL),
};

static const HemOption k_op_extend[] = {
    SKETCH_P,
    O("entity", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL,
      "The line or arc (name or id).", 0, NULL),
    O("end", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, NULL, "start|end", "The end to extend.", 0,
      NULL),
    O("at", HEM_OPT_ARRAY, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Without 'end': a point [x, y] near the end to extend.", 0, NULL),
};

static const HemOption k_op_offset[] = {
    SKETCH_P,
    O("entity", HEM_OPT_ANY, "", 0, 0, 0, 1, 0.0, NULL, NULL,
      "A chain of connected lines and arcs, or a circle (names or ids).", 0, NULL),
    O("distance", HEM_OPT_ANY, "m", 0, 0, 0, 1, 0.0, NULL, NULL,
      "How far, to the left of the chain's direction (negative: right): metres or an "
      "expression (\"5 mm\").", 0, NULL),
    O("corner", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "arc", "arc|extend",
      "Where the offset pieces part: joined by an arc, or extended to meet.", 0, NULL),
    O("constrain", HEM_OPT_BOOL, "", 0, 0, 0, 0, 1.0, NULL, NULL,
      "Tie offset lines to the original with parallel and distance constraints.", 0, NULL),
};

static const HemOption k_op_mirror[] = {
    SKETCH_P,
    O("entity", HEM_OPT_ANY, "", 0, 0, 0, 1, 0.0, NULL, NULL,
      "The entities to mirror (names or ids).", 0, NULL),
    O("axis", HEM_OPT_STRING, "", 0, 63, 0, 1, 0.0, NULL, NULL,
      "The line to mirror about (name or id).", 0, NULL),
    O("symmetric", HEM_OPT_BOOL, "", 0, 0, 0, 0, 1.0, NULL, NULL,
      "Symmetric constraints keep the copy following the original.", 0, NULL),
};

static const HemOption k_op_fillet[] = {
    SKETCH_P,
    O("entity", HEM_OPT_ANY, "", 0, 0, 0, 1, 0.0, NULL, NULL,
      "The two lines or arcs that meet at a corner (names or ids).", 0, NULL),
    O("radius", HEM_OPT_ANY, "m", 0, 0, 0, 1, 0.0, NULL, NULL,
      "The fillet's radius: metres or an expression (\"2 mm\").", 0, NULL),
};

static const HemOption k_op_chamfer[] = {
    SKETCH_P,
    O("entity", HEM_OPT_ANY, "", 0, 0, 0, 1, 0.0, NULL, NULL,
      "The two lines that meet at a corner (names or ids).", 0, NULL),
    O("distance", HEM_OPT_ANY, "m", 0, 0, 0, 1, 0.0, NULL, NULL,
      "How far back along the first line: metres or an expression.", 0, NULL),
    O("distance2", HEM_OPT_ANY, "m", 0, 0, 0, 0, 0.0, NULL, NULL,
      "How far back along the second line (default: the same).", 0, NULL),
};

static const HemOption k_op_pattern[] = {
    SKETCH_P,
    O("entity", HEM_OPT_ANY, "", 0, 0, 0, 1, 0.0, NULL, NULL,
      "The entities to repeat (names or ids).", 0, NULL),
    O("kind", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "linear", "linear|circular",
      "In a row, or round a centre.", 0, NULL),
    O("count", HEM_OPT_INTEGER, "", 2, 1000, 0, 1, 2.0, NULL, NULL,
      "How many in all, the original included.", 0, NULL),
    OW("kind=linear", "step", HEM_OPT_ARRAY, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "From one copy to the next [dx, dy].", 0, NULL),
    OW("kind=circular", "centre", HEM_OPT_ARRAY, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "The centre to turn about [x, y].", 0, NULL),
    OW("kind=circular", "angle", HEM_OPT_ANY, "rad", 0, 0, 0, 0, 0.0, NULL, NULL,
       "From one copy to the next, counter-clockwise: radians or an expression (\"45 deg\"); "
       "default a full turn shared out.", 0, NULL),
};
/* clang-format on */

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const HemOptionSet k_sets[] = {
    {"variable", "Variable", "variables[]",
     "A named value with units that dimensions, datum offsets and other expressions use.",
     k_variable, N(k_variable), 1, 0},
    {"datum", "Datum", "datums[]",
     "Reference geometry: a plane, axis, point or coordinate system that sketches are placed on.",
     k_datum, N(k_datum), 1, 0},
    {"sketch", "Sketch", "sketches[]",
     "A 2D sketch on a plane: entities, constraints and dimensions, kept solved.", k_sketch,
     N(k_sketch), 1, 0},
    {"sketch.entity", "Sketch entity", "sketches[].entities[]",
     "A point, line, arc, circle, ellipse or spline of a sketch, in the plane's coordinates.",
     k_entity, N(k_entity), 1, 0},
    {"sketch.constraint", "Sketch constraint", "sketches[].constraints[]",
     "A geometric constraint or a dimension between entities of a sketch.", k_constraint,
     N(k_constraint), 1, 0},
    {"sketch.solve", "Solve report", "sketches[].solve",
     "The constraint solver's report on the sketch, written by HEM (read only).", k_solve,
     N(k_solve), 1, 0},
    {"op.variable.set", "Set variable", "operator", "Parameters of variable.set.", k_op_var_set,
     N(k_op_var_set), 1, 0},
    {"op.variable.remove", "Remove variable", "operator", "Parameters of variable.remove.",
     k_op_var_remove, N(k_op_var_remove), 1, 0},
    {"op.datum.add", "Add datum", "operator", "Parameters of datum.add.", k_op_datum_add,
     N(k_op_datum_add), 1, 0},
    {"op.datum.update", "Change datum", "operator", "Parameters of datum.update.",
     k_op_datum_update, N(k_op_datum_update), 1, 0},
    {"op.datum.remove", "Remove datum", "operator", "Parameters of datum.remove.",
     k_op_datum_remove, N(k_op_datum_remove), 1, 0},
    {"op.sketch.create", "New sketch", "operator", "Parameters of sketch.create.",
     k_op_sketch_create, N(k_op_sketch_create), 1, 0},
    {"op.sketch.remove", "Delete sketch", "operator", "Parameters of sketch.remove.",
     k_op_sketch_only, N(k_op_sketch_only), 1, 0},
    {"op.sketch.rename", "Rename sketch", "operator", "Parameters of sketch.rename.",
     k_op_sketch_rename, N(k_op_sketch_rename), 1, 0},
    {"op.sketch.set_plane", "Move sketch to plane", "operator", "Parameters of sketch.set_plane.",
     k_op_sketch_plane, N(k_op_sketch_plane), 1, 0},
    {"op.sketch.add_entity", "Add sketch geometry", "operator", "Parameters of sketch.add_entity.",
     k_op_add_entity, N(k_op_add_entity), 1, 0},
    {"op.sketch.add_polyline", "Add polyline", "operator", "Parameters of sketch.add_polyline.",
     k_op_add_polyline, N(k_op_add_polyline), 1, 0},
    {"op.sketch.add_rectangle", "Add rectangle", "operator", "Parameters of sketch.add_rectangle.",
     k_op_add_rectangle, N(k_op_add_rectangle), 1, 0},
    {"op.sketch.remove_entity", "Delete sketch geometry", "operator",
     "Parameters of sketch.remove_entity.", k_op_remove_entity, N(k_op_remove_entity), 1, 0},
    {"op.sketch.move_point", "Move point", "operator",
     "Parameters of sketch.move_point and sketch.drag.", k_op_move_point, N(k_op_move_point), 1, 0},
    {"op.sketch.set_construction", "Construction geometry", "operator",
     "Parameters of sketch.set_construction.", k_op_construction, N(k_op_construction), 1, 0},
    {"op.sketch.constrain", "Add constraint", "operator", "Parameters of sketch.constrain.",
     k_op_constrain, N(k_op_constrain), 1, 0},
    {"op.sketch.remove_constraint", "Delete constraint", "operator",
     "Parameters of sketch.remove_constraint.", k_op_remove_constraint, N(k_op_remove_constraint),
     1, 0},
    {"op.sketch.set_dimension", "Set dimension", "operator", "Parameters of sketch.set_dimension.",
     k_op_set_dimension, N(k_op_set_dimension), 1, 0},
    {"op.sketch.solve", "Solve sketch", "operator", "Parameters of sketch.solve.", k_op_solve,
     N(k_op_solve), 1, 0},
    {"op.sketch.trim", "Trim", "operator", "Parameters of sketch.trim.", k_op_pick_curve,
     N(k_op_pick_curve), 1, 0},
    {"op.sketch.extend", "Extend", "operator", "Parameters of sketch.extend.", k_op_extend,
     N(k_op_extend), 1, 0},
    {"op.sketch.split", "Split", "operator", "Parameters of sketch.split.", k_op_pick_curve,
     N(k_op_pick_curve), 1, 0},
    {"op.sketch.offset", "Offset", "operator", "Parameters of sketch.offset.", k_op_offset,
     N(k_op_offset), 1, 0},
    {"op.sketch.mirror", "Mirror", "operator", "Parameters of sketch.mirror.", k_op_mirror,
     N(k_op_mirror), 1, 0},
    {"op.sketch.fillet", "Fillet", "operator", "Parameters of sketch.fillet.", k_op_fillet,
     N(k_op_fillet), 1, 0},
    {"op.sketch.chamfer", "Chamfer", "operator", "Parameters of sketch.chamfer.", k_op_chamfer,
     N(k_op_chamfer), 1, 0},
    {"op.sketch.pattern", "Pattern", "operator", "Parameters of sketch.pattern.", k_op_pattern,
     N(k_op_pattern), 1, 0},
};

const HemOptionSet *hem_design_option_sets(int *count) {
    *count = N(k_sets);
    return k_sets;
}
