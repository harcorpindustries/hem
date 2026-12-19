# CAD in HEM: the document foundation (Phase C0) and 2D sketching (Phase C1)

This note is the design of the first stretch of the CAD track of [PLAN.md](../../PLAN.md),
Part C: Phase C0 (the one document, operators, history, the dependency graph, selection and
snapping) and Phase C1 (the geometry kernel's first stage and the Sketcher). The pull-request
breakdown, with acceptance tests, is in PLAN.md under Phase C0 and Phase C1.

It is an explanation of how the pieces fit, and why. Option keys, operators and MCP
([MCP 2026-07-28](../standards.md#mcp)) tools are listed in their reference pages
([scene-format.md](../scene-format.md), [mcp.md](../mcp.md)) as they are built.

## Goals and capability target

- **The design is the simulation input.** A sketch, a datum plane or a variable is part of the
  same document as the materials, regions and physics modules: one file, one undo history, one
  dependency graph, one set of operators, one MCP surface. Nothing is exported to be simulated.
- **Capability target.** The CAD track aims at no less than what the leading cloud-based
  parametric CAD tools offer, feature for feature, and later the electronics track at no less
  than the leading PCB design tools. On top of that HEM adds **computational design**:
  node-based and code-based parametric and generative design, user-defined custom features,
  implicit (field-driven) modelling, lattices and triply periodic minimal surfaces, topology
  optimisation, and generative design with HEM's own physics solvers in the loop. A separate
  gap list (its own PLAN.md pull request) turns that target into items; this note makes sure
  the foundation can carry all of it.
- **Professional numerics.** Geometric decisions (which side, does it cross, is it inside)
  are exact; constraint solving reports why a sketch cannot be solved, not only that it
  cannot.
- **No behaviour change for what exists.** Scenes and `.hem` projects without design data load,
  run and save exactly as before (tested byte for byte, see "Migration").

## What exists today

The C0 base shipped in 1.5 and is described in [architecture.md](../architecture.md):

| Piece | Where | What it does now |
| --- | --- | --- |
| Document | `src/doc/doc.c` | The scene in its JSON ([RFC 8259](../standards.md#json)) form; property paths (`objects/plate/size`); RFC 7386 merge patches and diffs |
| Operators | `src/doc/ops.c`, `src/doc/entity.c`, `*_ops.c` per module | A constant registry of named operators: parameters as an option set (`op.*`), a precondition (`poll`) and an `exec` that runs on a copy, so a failure changes nothing |
| Option schema | `src/schema/` | Every key: type, SI unit ([SI Brochure 9th ed.](../standards.md#si-units)), range, default, flags, references (`HEM_OPT_REF`) |
| Entities and aspects | `src/doc/entity.c` | An object joined with its material, placement, physics regions, modules and couplings; rename and remove follow references |
| History in hem-mcp | `HemDocHistory` (`src/doc/doc.c`) | Up to 1000 steps per stored scene, each a pair of merge patches; `batch` is one step |
| History in the app | `src/app/history.c` | Up to 100 full scene states as JSON text; edits are picked up when the pointer is let go |
| MCP | `src/mcp/tools_doc.c` | `op_list`, `op_call`, `batch`, `prop_get`, `prop_set`, `entity_get`, undo and redo |
| Project file | `src/io/hemfile.c`, `src/project/` | The `.hem` container: the scene is one chunk, with settings, layout, meshes and run state |

What is missing for CAD:

1. **Identity.** Items are found by name. A name is for people and can change; references to
   geometry must survive renames, regeneration and (later) concurrent edits by several people.
2. **Operator metadata.** Operators have no category, flags, undo label or UI hints, and the
   app's menu commands are a separate list (`HemCommand`). Operators cannot be defined by the
   document itself (custom features).
3. **One history.** The app and hem-mcp keep two kinds of history (states and patches), neither
   records *which operator* made a step, neither is bounded by memory, and neither can branch.
4. **Evaluation.** References are followed on rename and remove, and values derived from a
   referenced item are computed where used. There is no graph that re-evaluates dependent
   items in order when an input changes, and nothing to evaluate yet (no expressions, no
   constraints).
5. **Shared editing tools.** Selection is a convention (property paths) but not a shared
   service; there is no snapping or precise input that the 3D view, the Sketcher and later
   editors share.
6. **Geometry.** HEM has shapes for simulation (boxes, spheres, cylinders, wires, sheets, STL
   meshes); it has no curves, no exact predicates and no constraint solver.

## Design principles

1. **One document, extended, not replaced.** Design data goes into new top-level sections of
   the same JSON document (`variables`, `datums`, `sketches`; later `features`, `bodies`,
   `graphs`, `feature_types`). The scene loader validates them through the option schema like
   every other section, so the app's inspector, the MCP tools and the docs describe them with
   no extra code.
2. **Everything is an operator.** Every edit of design data, from adding a line to trimming a
   curve or setting a dimension, is an operator with an option set for its parameters. MCP
   reaches every operator through `op_call` and `batch` (generated from the registry, so
   parity holds by construction) and CI checks it.
3. **The stored document is the evaluated document.** Operators re-evaluate what they change
   (solve the sketch, evaluate the expressions) before the step is committed, so the document
   on disk always holds consistent, solved geometry. Opening a file never has to re-solve to
   show it, and a file written by HEM can be checked by re-evaluating it.
4. **Stable identities, readable names.** Every design item has an immutable `id` and a
   `name`. References are stored by `id`; paths and tools accept either.
5. **Exact where it decides, floating point where it measures.** Predicates are exact; lengths,
   angles and coordinates are IEEE 754 binary64 ([IEEE 754-2019](../standards.md#ieee-754))
   on the CPU. The GPU sees binary32 copies only for drawing and simulation, after the
   floating origin of Phase 1.1b.
6. **Local first.** Everything in C0 and C1, and later the version history with branches and
   merges, works fully offline for one person and the local agent connected through MCP, with
   no account. The data model is ready for sync and several people (stable ids, persistent
   names, operation-based history), but no networking, accounts, sync or sharing is built
   until the end of the roadmap.
7. **Pure core, thin editors.** `src/cad/` and `src/doc/` know nothing about the app; the
   app and hem-mcp are clients. Everything is testable on CI runners without a GPU.

## The document model (C0)

### Identity: ids and names

- Every item of a design section, and every sketch entity and constraint inside a sketch, has
  an `id`: 16 lower-case hex digits, unique in the document, never reused, never changed. An
  operator that creates an item mints the id from the document's `id_seed` (a 64-bit site
  number drawn at random when the document is created) and a per-document counter, so two
  people editing copies of one document mint different ids without talking to each other,
  and tests can pin the seed to get the same ids every run.
- `name` stays what people see and type (`Sketch1`, `L3`, `width`). Names are unique per list
  and can be changed; `entity.rename` and the design operators rewrite only names, never ids.
- References inside design data are stored by id (`"plane": "9f2c...e1"`). `hem_doc_get` and
  every tool accept a name or an id in a path segment, and the inspector shows names.
- Existing scene items (objects, materials, regions, frames) keep their name-based references
  and gain no id until a design item first refers to one. Then the operator adds an `id` key to
  that item. Scenes without design data are therefore written exactly as before.

### Persistent naming of generated topology

Sketch entities are stored, so their ids are simply kept. Geometry that is *generated* (the
faces and edges of a body built by an extrude in Phase C2, the pieces of a trimmed curve, the
copies of a pattern) has no stored record of its own, yet features, dimensions, drawings and
simulation boundary conditions refer to it. HEM names generated topology the way the
persistent-naming literature describes ([Kripac 1997](../standards.md#persistent-naming)):
by its history, not by its index.

- A generated element's name is the id of the operation that made it, the ids of the source
  elements it came from, and its role: `extrude(F7).side(L3)`, `extrude(F7).cap(end)`,
  `fillet(F9).face(E4,E5)`.
- When a source splits (a line trimmed into two, a face cut by a boolean), the pieces keep the
  parent's name plus a split key that is stable under small changes (the order of the pieces
  along the parent's parameter, then the neighbouring elements' names).
- A reference that no longer matches exactly is resolved by the closest match (same role and
  sources, then geometric similarity) and flagged in the feature tree for the user to accept;
  it is never silently re-pointed.
- In C1, trims, splits, offsets, mirrors and patterns already follow this rule: the kept piece
  keeps its id, new pieces get new ids with `origin: {op, from}` recording their lineage, so a
  constraint or dimension on the kept piece survives the trim.

### Aspects and geometry representations

An entity's **shape aspect** can be any of several representations, each with conversions
that are explicit nodes in the graph, never hidden copies:

| Representation | Phase | Notes |
| --- | --- | --- |
| Primitive shapes (box, sphere, cylinder, wire, sheet) | today | Unchanged |
| Mesh (triangles) | today (STL); C6 | Embedded or referenced, as in `.hem` today |
| Curves: lines, arcs, conics, NURBS ([Piegl and Tiller 1997](../standards.md#nurbs)) | C1 | Sketches; later 3D curves |
| B-rep (solids, shells, faces, loops, edges, vertices) | C1 stage 2, C2 | Exact, with persistent names |
| Implicit fields (signed distance and other scalar fields) | C1 stage 1 (SDF), later | Field-driven modelling, lattices, TPMS; evaluated on the GPU |
| Voxels | today (simulation grids) | The world's grids already voxelise shapes |

Simulation modules keep reading shapes through the scene loader as today. A CAD body becomes
simulation input through the same path: tessellated (B-rep, NURBS) or sampled (fields) to the
grid by the existing voxeliser and conformal code, with the tessellation tolerance an option.

### Operators (C0.1)

`HemOperator` (internal, `src/doc/doc.h`) gains, at the end of the struct so every existing
table stays valid:

- `capability`: the project capability the operator belongs to (`modelling`, `electronics`,
  `drawings`, `project`, each simulation physics such as `physics.heat`, `world`, `generate`,
  `content`, or `core` for what every project has). Capabilities are switched on per project,
  stored in the project, and switching one is itself an operator (`project.capability.set`),
  so the app and MCP do it alike. Operators, panels, menu entries, library sections and tools
  of a capability that is off leave no trace in the interface; command search still finds
  their operators and offers "Turn on Modelling to use this".
- `context`: a selection-context test, `int (*relevant)(const HemSelection *sel, const cJSON
  *doc)`, separate from `poll`. `poll` says whether the operator *can* run with these
  parameters; `relevant` says whether it belongs in the **Tools** tab for what is selected now
  (a sketch line selected: trim, extend, offset, constraints that take a line). The Tools tab,
  the context menus and command search rank by it.
- `category` (`sketch`, `datum`, `design`, `scene`, `physics`, ...) for grouping in the Tools
  tab, menus and search;
- `description` (already there) as the one-line text the Tools tab and search show, and
  `shortcut` (a default key, user-remappable in preferences);
- `flags`: `HEM_OPF_INTERNAL` (not listed for people), `HEM_OPF_MODAL` (an interactive tool in
  the app that ends in one operator call, such as drawing a line), `HEM_OPF_NO_UNDO` (reads
  only);
- `label`: the undo label, with parameters filled in ("Add line", "Set D3 to 25 mm");
- a **usage hook**: every run through `hem_operator_run` (app, MCP, scripts) reports the
  operator's name to an optional per-user usage counter kept with the preferences, not in the
  project, so the Tools tab can show **Recent** and usage-ranked tools next to **Favourites**.
  The hook is a function pointer set by the app; the core keeps no global state for it.

A tool's parameters are its operator's option set, so they open in the Tools tab of the left
panel, drawn by the same inspector code as any other options, never in a dialog over the view.

Registries:

- **Constant tables** as today, one per domain (`hem_sketch_operators` in `src/cad/`).
- **Document-defined operators (custom features).** A document can define operator types in a
  `feature_types` section: a name, an option set written in JSON (the same schema language as
  the built-in sets, so the inspector and MCP describe custom parameters with no code), and a
  body. The body is a node graph (below) or, later, a script in a sandboxed language chosen with
  a licence check (decision recorded when C2 custom features are built). A call of a custom
  feature is stored in the feature tree like any built-in feature and regenerates when its
  inputs change. `hem_operator_find` looks in the constant tables, then in the document.
- **The app's commands.** Menu commands that edit the document become operators one at a
  time, starting with the cheap ones (rename, duplicate, delete, add item); the command palette
  lists every operator of a listed category next to the menu commands. Commands that only
  change the view or the layout stay commands.
- **Parity, generated.** `op_list` describes every operator from its option set. A CI test
  (`unit.operator_parity`) walks the registry: every operator has a known option set or none,
  every `op.*` set belongs to an operator, every operator runs through MCP `op_call` on a
  fixture document and gives the same document as running it directly, and every operator in a
  listed category is reachable from the app (palette or editor).

### History: operation-based, bounded, branchable (C0.2)

One history type, `HemDocHistory`, serves the app and hem-mcp. Each step records:

- the operator calls that made it (`[{op, params}]`, one call or a batch), its label, time and
  site (who made it);
- the redo and undo merge patches (RFC 7386), as today;
- the id of the step it follows.

That gives three things at once:

1. **Bounded memory.** Steps are counted in bytes (the patches' size). Past a budget (a
   preference, 256 MiB by default) the oldest steps are folded into a base snapshot. The app's
   history keeps its pick-up rule (a drag is one step) but records patches and the operator
   label instead of whole states, so "Undo Add line" names what it undoes.
2. **Version history with branches and merges, later.** Because steps point at their parent,
   a history is a tree. Saving a named version is a pointer to a step; a branch is a second
   child; merging replays one branch's operator calls on the other (operators address items
   by id, so most calls replay unchanged) and falls back to a three-way merge of the JSON by
   id for the rest, reporting a conflict per property path when both sides changed the same
   value. This lands with Phase C14 (collaboration); C0.2 stores what it needs.
3. **Real-time multi-user editing, last.** (Networking, accounts and sync come after
   everything that works locally.) Operation-based steps on stable ids are what
   replicated editing needs: each site applies its own operations at once and the others' in
   a causal order, and concurrent edits of different items commute. The approach follows the
   conflict-free replicated data type literature ([Shapiro et al. 2011](../standards.md#crdt)) for lists
   and maps, with re-execution of operators (not patches) for edits that touch the same item.
   Nothing in C0 or C1 assumes a single writer: no operator depends on list positions to
   find an item, and ids never collide across sites.

The `.hem` project keeps the history in a chunk of its own (optional, off by default for
sharing), so a project reopens with its undo steps and named versions.

### The dependency graph (C0.4)

`src/doc/graph.c` is one directed graph over document items, built from the document:

- **Nodes**: variables, datums, sketches, and later features, bodies, node graphs, materials,
  regions, physics modules, couplings, outputs and simulation results.
- **Edges**: every reference the option schema declares (`HEM_OPT_REF` options: a sketch's
  plane, a datum's base, a region's entity), every variable an expression names, and edges a
  node declares itself (a node graph's links).
- **Evaluation**: an operator's changes mark nodes dirty; the graph re-evaluates the dirty
  nodes and everything downstream in topological order (Kahn's algorithm), each node once.
  A change that would make a cycle is refused with the cycle named
  (`width -> D3 -> Sketch1 -> width`).
- **Kinds of evaluation**: expressions (CPU), sketch solves (CPU), and later features (CPU),
  tessellation (CPU), node graphs (CPU or GPU per node), fields (GPU), simulations (the world
  scheduler). The graph only orders and schedules; each node kind brings its evaluator.
- **Rename and remove** use the same edges, so the hand-written rules of `src/doc/entity.c`
  become one generic rule: an item's dependants are updated (rename) or removed or flagged
  (remove) by walking its in-edges.

**Node graphs (visual programming).** A node graph is a document item whose nodes have typed
sockets (number, vector, curve, sketch, body, mesh, field, point set, list) and whose links are
edges of the same dependency graph, so a node graph that reads a sketch dimension or a
simulation result re-evaluates when that changes. The node types are operators with a
functional form (inputs to outputs, no side effects), so every node is also callable through
MCP and every operator with a functional form is available as a node. Implicit geometry is a
field-valued socket type evaluated on the GPU; lattices, TPMS and topology optimisation are
node types over fields. The graph evaluator lands in C0.4; node graphs as an editor later
(Phase 12c "one node system").

### Selection, snapping and precise input (C0.5)

- **Selection** becomes a shared service of the open document: a list of references (path or
  id, plus an optional sub-element such as `L3.start`), with the selection's history for
  re-select. MCP reads and sets it (`selection_get`, `selection_set`).
- **Snapping** (`src/doc/snap.c`): given a pointer ray or 2D point, candidate geometry and a
  screen tolerance, return the best snap: grid, end point, mid point, centre, quadrant,
  intersection, nearest on curve, perpendicular, tangent, horizontal or vertical alignment to
  another point, extension of a line. Priority order and tolerance are options. The Sketcher
  is the first client; the 3D view's move, rotate and scale handles and measure tool
  (Phase 12.1, later steps) use the same module.
- **Precise input**: every length or angle field takes an expression with units
  (`25 mm`, `width/2 + 3 mm`, `30 deg`), parsed by `src/cad/expr.c` (C1.3), also for transform
  input in the 3D view.

## The geometry kernel, stage 1 (C1)

### Exact predicates (C1.1)

`src/cad/predicates.c` gives orientation and in-circle tests whose sign is always correct for
binary64 inputs: `orient2d`, `orient3d`, `incircle`, `insphere`, built on floating-point
expansion arithmetic with adaptive precision after
[Shewchuk 1997](../standards.md#robust-predicates). A fast filter answers almost every call
with one floating-point evaluation and an error bound; only near-degenerate inputs go to the
exact stages. The file is compiled with floating-point contraction off (no fused multiply-add),
which the error bounds assume, and a unit test checks that contraction really is off on every
compiler CI uses.

Built (C1.1). The exact stage scales the inputs by a common power of two (exact), forms the
coordinate differences as two-term expansions, and expands each determinant by cofactors with
exact expansion sums and products; the result is exact whenever the largest nonzero
coordinate is at most 2^200 times the smallest. `unit.cad_predicates` checks every test
against an independent big-integer evaluation on random, grid-degenerate and few-ulp
near-degenerate inputs (20 000 cases each), the near-collinear grid where a plain
floating-point determinant gets 4674 of 65 536 signs wrong, scaling by 2^±300, coordinates
near the overflow limit and subnormal ones. `bench.cad` on an Apple M-series laptop (one
core): orient2d 57, orient3d 50, incircle 42, insphere 18 million calls per second when the
filter decides; 3.7, 0.78, 0.38 and 0.16 million on inputs that need the exact stage.

### Curves (C1.2)

`src/cad/curve2d.c` and `src/cad/nurbs.c`: lines, circular arcs, circles, ellipses and elliptic
arcs, and NURBS curves of any degree with weights ([Piegl and Tiller 1997](../standards.md#nurbs)).
For each: evaluation with derivatives, length, tangent and curvature, closest point, bounding
box, splitting at a parameter, reversal, intersections (curve with curve: closed forms for
lines and conics, subdivision and Newton for NURBS, with endpoints and tangencies decided by
the exact predicates), offsets (exact for lines, arcs and circles; NURBS approximated within a
stated tolerance), and tessellation within a chord and angle tolerance for drawing and
voxelising. NURBS also get knot insertion, degree elevation, and conversion of every conic to
an exact rational form, so later surfaces and STEP ([ISO 10303](../standards.md#step)) export
need one representation.

Built (C1.2): `src/cad/nurbs.c` (2D and 3D NURBS: span and basis functions, derivatives of
rational curves, knot insertion and removal, degree elevation through Bezier pieces, split,
reversal, exact circular arcs) and `src/cad/curve2d.c` (the four curve kinds and every
operation above). How each operation works:

- **Intersections.** Two segments are decided with the exact predicates, so touching ends and
  one-ulp misses come out right; collinear overlaps are reported as a stretch. A line or an arc
  against an arc is solved in closed form, with a tangency counted once. Anything else is
  found by subdividing Bezier pieces of the curves' rational forms (a piece lies inside its
  control hull) and refining each candidate with damped Newton steps on the curves themselves;
  near a tangency, where the curves stay within the tolerance over a stretch, the candidates
  merge into one contact.
- **Offsets.** Exact for lines and arcs (an arc's radius changes); for ellipses and NURBS, the
  offset points are interpolated by a cubic B-spline (global interpolation with chord-length
  parameters and averaged knots) with more points until the fit is within the tolerance at four
  points between every pair of samples. Cusps where the offset distance exceeds the radius of
  curvature are left for the trim operators (C1.6).
- **Tessellation.** Arcs get the exact segment count for the chord tolerance; ellipses and
  NURBS are subdivided until three interior points of each piece lie within the chord
  tolerance and the tangent turns by at most the angle tolerance.

`unit.cad_curves` checks The NURBS Book's Example 2.3, rational arcs on their circle within
1e-15 relative, derivatives against central differences, unchanged curves after insertion,
removal, elevation, split and reversal (within 1e-13), the ellipse perimeter with semi-axes 2
and 1 (9.688448220547675) within 1e-12, closest points against dense sampling, intersections
(crossing, touching, one ulp apart, parallel, overlapping, tangent, circle pairs, ellipse with
line and circle, a spline with a line), offsets within tolerance and tessellation within its
chord tolerance. `bench.cad`, same laptop: line with circle 2.7 million intersections per
second, ellipse with circle 3 800 per second, an ellipse tessellated to 1 µm (4 097 points) 318
times per second.

Tolerances: the model's linear resolution is 1 nm (lengths are metres in binary64; HEM
designs range from micrometres to kilometres, and 1 nm keeps 1 km parts within binary64's
relative precision with ample margin); angular resolution 1e-12 rad. Both are document
options, checked against the model's size.

### The Sketcher's data (C1.5, editing operators C1.6)

A sketch lies on a plane (a datum plane, a built-in plane `XY`, `YZ`, `ZX`, or later a planar
face) and stores its geometry in the plane's 2D coordinates, in metres:

```json
{
  "name": "Sketch1", "id": "5d0e3a91c07b2f44", "plane": "XY",
  "entities": [
    {"name": "P1", "id": "...", "kind": "point", "at": [0, 0]},
    {"name": "P2", "id": "...", "kind": "point", "at": [0.04, 0]},
    {"name": "L1", "id": "...", "kind": "line", "points": ["P1", "P2"]},
    {"name": "C1", "id": "...", "kind": "circle", "center": "P1", "radius": 0.01,
     "construction": true}
  ],
  "constraints": [
    {"name": "K1", "id": "...", "kind": "horizontal", "of": ["L1"]},
    {"name": "D1", "id": "...", "kind": "distance", "of": ["P1", "P2"],
     "value": "width", "driving": true}
  ],
  "solve": {"status": "under", "dof": 2, "...": "read-only, written by the solver"}
}
```

(References are shown by name here for reading; the file stores ids.)

- **Entities**: point, line, arc (centre, start, end), circle, ellipse and elliptic arc,
  NURBS spline (control points with weights, degree, knots; or an interpolating spline
  through points), and composite tools that create several entities with their constraints in
  one operator: polyline, rectangle (corner, centre, three-point), slot (straight and arc),
  regular polygon, fillet and chamfer between two curves, and text (outlines from a font, later
  with Phase C13b). Any entity can be **construction** geometry (used by constraints, not by
  features). Points are entities of their own, so coincidence can be a shared point or a
  constraint, and every degree of freedom (DOF) belongs to a point or a scalar.
- **Geometric constraints**: coincident, point on curve, horizontal, vertical, parallel,
  perpendicular, tangent (and smooth G1 joins), curvature continuity (G2) between splines,
  concentric, equal (length or radius), symmetric about a line, midpoint, collinear, fix, and
  "on projected geometry" for references to other sketches and datums.
- **Dimensional constraints**: distance (point to point, point to line, line to line),
  horizontal and vertical distance, length, radius, diameter, angle, arc length, with a value
  that is an expression over document variables with units. A dimension is **driving**
  (constrains the geometry) or **driven** (a measured reference, read-only).
- **Variables** (`variables` section): a name, an expression and a unit; usable in any
  dimension, any datum's offset and, later, any feature parameter or any numeric option of the
  scene (a region's cell size can follow `wall_thickness / 4`).
- **Reference geometry** (`datums` section): planes (fixed, offset from a plane, through three
  points, through a line at an angle, normal to a curve at a point), axes (fixed, two points,
  intersection of two planes), points (fixed, on a curve, centre of a circle), and coordinate
  systems; each can be placed in a world reference frame (`frames[]`, Phase 1.1b), so a
  sketch can sit in a rotating or moving frame like any object.
- **Editing operators**: trim, extend, split, offset (with arcs at the corners or extended
  lines), mirror (with a symmetric constraint option), linear and circular patterns, move,
  rotate, scale and copy with constraints kept where they still hold, convert to and from
  construction, project geometry from another sketch or datum.

### The constraint solver (C1.4)

`src/cad/solver.c`:

1. **Decompose.** The sketch's equations and unknowns form a bipartite graph; it is split into
   connected components, and each component into blocks solved in order where possible, so a
   large sketch solves many small systems.
2. **Solve.** Each block is a system of residual equations `F(x) = 0` (one or two per
   constraint, written with exact derivatives by forward-mode automatic differentiation).
   The solver takes Gauss–Newton steps of minimum norm (so an under-constrained sketch moves as
   little as possible from where it was drawn) with Levenberg–Marquardt damping
   ([Levenberg 1944, Marquardt 1963, Moré 1978](../standards.md#levenberg-marquardt)) when a
   step does not reduce the residual, on the sketch scaled to unit size. It stops when every
   residual is below the linear and angular resolution, or reports failure.
3. **Diagnose.** At the solution, the rank of the Jacobian (from a rank-revealing
   factorisation with a tolerance tied to the resolution) gives the remaining degrees of
   freedom (`dof = unknowns - rank`). Rows that depend on others are **redundant**; if the
   residual of a redundant set is zero they are reported as redundant (consistent), otherwise
   as **conflicting**, with the smallest set of constraints whose removal makes the sketch
   solvable. Each point's own remaining DOF (0, 1 or 2) comes from the Jacobian's null space,
   so the app can colour fully defined geometry and say which points are free.
4. **Report.** The `solve` block of the sketch: status (`well`, `under`, `over_redundant`,
   `over_conflicting`, `failed`), the DOF, iterations, the largest residual, the redundant and
   conflicting constraints, and the free points. MCP returns the same block.

A dragged point in the app is solved with the point's target position as a weak goal, so
dragging moves the free geometry smoothly and stops where constraints hold it.

Performance target: a 200-entity sketch solves in under 10 ms on a CI runner, measured by a
benchmark in `tests/bench/`.

### Stage 1 beyond sketches

PLAN.md's stage 1 also lists mesh and signed-distance geometry. C1.8 adds the SDF primitives
and smooth booleans as field nodes (CPU reference and GPU), so sketches can be extruded into
fields before exact B-rep arrives in stage 2, and the simulation grid can be filled from a
field with the existing voxeliser.

Built (C1.8, CPU part): `src/cad/sdf.c`. Fields are small trees of nodes: sphere, box,
cylinder and torus; a closed 2D profile (loops of sketch curves, holes by the even-odd rule)
extruded or revolved; and union, intersection and subtraction, sharp or smooth. Profile
distances come from the curves' exact closest points; inside or outside from the even-odd rule
on a polygon of the profile within its tolerance, each edge's side decided by the exact
predicates. `hem_sdf_fill` gives each simulation cell its volume fraction (cells the field is
far from by their centre, the others from s³ samples). `unit.cad_sdf` checks the primitives
against closed forms (1e-15), an extruded square against the box field and a revolved
rectangle against the cylinder field (1e-12 at 2 000 random points each), a D-shaped profile
with a square hole (signs and distances exact), the bounds of sharp and smooth booleans, and
volumes: a unit sphere on 48³ cells within 1e-4 of 4π/3 (measured 2.6e-5) and the extruded D
with its hole within 5e-4 of π/2 − 0.04 (measured 1.4e-4). `bench.cad`: 10.8 million cells
per second for a sphere on 64³ cells with 4³ samples in boundary cells. The GPU version, tested
against this one, and field nodes in the dependency graph follow with C1.5.

Built (C1.8, GPU part, the start of the sparse field kernel): `src/cad/sdf_gpu.c` with
`shaders/sdf.wgsl`, through the shared GPU numerics context. The CPU code above stays the
reference and the fallback: `hem_sdf_gpu_create` returns NULL with a message when there is no
usable GPU, and callers use `hem_sdf_fill`.

- **Programs.** A node tree is flattened into a postfix list of 16-word instructions
  (primitives; union, intersection and subtraction with a smoothing radius; offset `d − a`;
  shell `|d| − a/2`; extrusion and revolution of a profile) run with a stack of 16. Profiles go
  to the GPU as exact segments and arcs (other curves as segments within the profile's
  tolerance) plus the even-odd polygon of the CPU reference. The offset and shell nodes were
  added to `src/cad/sdf.c` as well, so the reference covers every instruction. Opcodes 20 to 63
  are reserved for the later primitives of Phase C15: beam-and-node lattices, triply periodic
  surfaces, sweeps along splines with frames, and thickness modulated by a function or a
  channel.
- **Sparse narrow band.** A grid stores the field only in bricks of 8³ cells whose centre is
  within the band (3 cells by default) plus the brick's half diagonal and one cell of the
  surface. Each brick holds the signed distance at its cell centres and up to 15 extra scalar
  channels (a vector is three) on the same cells. A brick table with one entry per brick gives
  each brick's slot in the pool, or the side it lies on. That table is a one-level page table;
  the hash table of C15.2 replaces it for unbounded grids behind the same calls. Bricks are
  classified from the field at their centre: fields here are 1-Lipschitz, so a brick whose
  centre is farther than that threshold holds no band cell. Each stored value is written by
  exactly one invocation, so values are bit-identical run to run (slot order may differ, values
  never do).
- **Operations that never fail.** Union, intersection and subtraction (sharp, or smooth: a
  blend), offset and shell make a new grid from the operands' programs, evaluated only in the
  new band. So coincident surfaces, zero thickness and offsets wider than the band all give
  the exact field. Sharp booleans classify only the bricks in their operands' bands; the
  others take their side from the operands' tables. Re-distancing, sampling and extraction
  come with C15.2.
- **Floating origin.** Node centres are made relative to the grid's origin in binary64 before
  they are rounded to binary32, and cell positions are integer index × h, so no binary32 value
  holds a world coordinate.
- **Fill.** `hem_sdf_grid_fill` gives each cell the same volume fraction as `hem_sdf_fill`:
  cells of inactive bricks by their side, band cells by the stored centre distance, and cells
  the surface may cross by s³ samples.

Tolerance (binary32, never loosened): a GPU distance may differ from the binary64 reference by
δ = 64 u L, with u = 2⁻²⁴ and L the grid's diagonal plus the largest distance of a node centre
from the grid origin, plus the profile's polygon tolerance where a profile is used. A cell's
sample count may differ from the reference's only by samples whose reference distance is
within that tolerance. `gpu.cad_sdf` (software adapters in CI) checks, against the reference:

- every stored distance, every volume fraction, and that every band cell is stored, on spheres,
  boxes, cylinders, tori, an extruded and a revolved profile with holes, and smooth and sharp
  booleans;
- offset and shell nodes, and the same operations on grids: offsets wider than the band, inward
  and outward;
- sharp booleans equal to the operands' minimum and maximum bit for bit, and repeat
  evaluations bit-identical;
- degenerate operations that must not fail: a union of coincident surfaces, a body minus
  itself, a shell of zero thickness and an offset past the centre (empty, 0 bricks);
- a grid 2 km from the world origin, and channels written and read back exactly.

`unit.cad_sdf_program` (CPU) checks the flattened programs against the trees within 1e-12 m.

Measured with `test_gpu_sdf --bench N` on an Apple M3 Pro laptop (Metal), for a sphere of
radius 0.4 with two holes cut by smooth subtraction in a unit cube, 4³ samples per boundary
cell. The CPU reference runs on one core; GPU times include the readback of the dense
fractions.

| Cells | Bricks stored | Sparse memory | Dense memory | CPU fractions | GPU band | GPU fractions |
| --- | --- | --- | --- | --- | --- | --- |
| 128³ | 1 688 of 4 096 | 3.5 MB (41.5 %) | 8.4 MB | 2.2 M cells/s | 6 ms | 35 M cells/s |
| 256³ | 7 190 of 32 768 | 14.9 MB (22.2 %) | 67.1 MB | 4.0 M cells/s | 8 ms | 44 M cells/s |
| 512³ | 29 442 of 262 144 | 61.5 MB (11.4 %) | 536.9 MB | 5.5 M cells/s | 43 ms | 62 M cells/s |

Errors measured: stored distances within 1.2e-7 m of the reference on 1 m grids (δ is about
1e-5 m), 9.8e-9 m on the grid 2 km away (δ 8e-7 m), and no cell's volume fraction differs
from the reference in any case tested.

## Files and migration

- **Scene format.** The design sections are new top-level keys. A document that has any of
  them is written with `schema_version` 3; HEM versions before the change refuse it with their
  existing "unsupported schema_version" message instead of dropping the design data. A
  document without them is written as version 1 or 2, exactly as now.
- **`.hem` projects.** The design sections are part of the scene chunk; the history chunk is
  new and optional. Older projects open unchanged.
- **The C structs.** `HemScene` keeps the design sections as validated JSON text in a pointer
  that takes one of its reserved slots (`design`), as `HemPhysicsSpec.config` does for module
  settings, so the public struct size and ABI do not change (checked by `api.abi`).
  `src/cad/` parses it into its own structures when it evaluates.
- **No behaviour change.** A test loads every example scene and every test fixture, saves it
  and compares bytes with the file from the previous release (`unit.design_migration`); the
  validation suite, the GPU-vs-CPU tests and the `.hem` resume tests run unchanged.

## The app: placement of the Sketcher

This follows the owner's interface decisions recorded in DESIGN.md (workspaces are layout
presets; one selection across all views, one inspector, one search, one health list; no tool
rows over the viewport; tools in a context-sensitive **Tools** tab of the left panel; features
grouped by per-project capabilities). The Sketcher belongs to the **Modelling** capability.

- **Scene tree**: a **Design** group with Variables, Datums and Sketches. Selecting a sketch
  shows it in the inspector (plane, solve status, DOF); **Edit sketch** (double click, Enter,
  the context menu, or the Tools tab) opens it.
- **Sketch view**: a working-area view that appears while a sketch is open (and in view
  windows), looking straight at the sketch plane in 2D, with the 3D view's grid and the
  navigation of the slice view (pan, zoom, no orbit). Nothing is drawn over it but the sketch
  itself, its constraint glyphs and dimensions, and the snapping cues.
- **Tools tab**: the sketch tools are operators of the `sketch` category, listed in the left
  panel's Tools tab by relevance to the selection: with nothing selected, the drawing tools
  (line, arc, circle, ellipse, spline, rectangle, slot, polygon, point, construction toggle);
  with geometry selected, the editing tools (trim, extend, split, offset, mirror, pattern,
  fillet, chamfer) and the constraints that accept that selection (two lines: parallel,
  perpendicular, collinear, equal, angle). Each entry shows its name, description and
  shortcut; **Recent** and **Favourites** sit at the top. A tool's parameters (offset
  distance, pattern count) open in the same tab, never as a dialog over the view.
- **Constraints and dimensions** are drawn as small glyphs and dimension lines in the view;
  a dimension's value is edited in the inspector, or in place with the expression field.
- **Inspector**: the selected entity's options; the sketch's constraints and dimensions as a
  list, its solve status and DOF ("Fully defined", "2 degrees of freedom", "Over-defined: D3
  conflicts with K7"), **Show free points**, and the redundant and conflicting constraints.
  Problems also go to the one health list.
- **Colour**: fully defined geometry in the text colour, free geometry in accent, conflicting
  constraints in the error tone, construction geometry dashed; never colour alone: status text
  and glyph shapes say the same (WCAG 2.2 ([WCAG 2.2](../standards.md#wcag)) 1.4.1).
- **Finish sketch** closes the Sketch view and returns to the previous view; the 3D view draws
  sketches as curves on their planes.

## Order of the work, and why

1. **Plan (this note).**
2. **C1.1 predicates, C1.2 curves, C0.4 dependency graph and C1.3 expressions first.** They
   are pure libraries with no dependency on the app, so they can be built and tested at full
   depth while other work changes the app's files (the 3D view, the panels and focus mode are
   being changed by other pull requests now), and everything after them needs them.
3. **C0.1 operator metadata and C0.3 ids** next: small changes to `src/doc/` that the Sketcher's
   operators rely on.
4. **C1.4 solver**, then **C1.5 the design sections in the document** (option sets, loader,
   operators, MCP, `.hem`): from here, sketches exist for agents and in files, without UI.
5. **C1.6 editing operators**, **C0.2 one history** and **C0.5 selection and snapping** (the last two touch the app).
6. **C1.7 the Sketcher in the app**, after the 3D navigation work has merged; **C0.6 custom features** once the graph evaluates node graphs.
7. **C1.8 SDF stage 1, C1.9 integration test.**

## Later stages

- **C1 stage 2**: exact B-rep topology and booleans (union, subtract, intersect), fillets and
  chamfers, with persistent names.
- **C1 stage 3**: healing imported geometry (STEP, IGES), tolerant modelling.
- **C2**: parametric features with the feature tree (rollback, reorder, suppress,
  configurations), custom features from `feature_types`, the gap list's full feature set.
- **C3, C3b**: assemblies, drawings to the drawing standards (ISO 128 and ISO 129-1
  ([ISO 128-1:2020, ISO 129-1:2018](../standards.md#technical-drawings))), manufacturing.
- **C14**: branches, merges and real-time collaboration on the operation-based history.

## Standards and references

| Topic | Reference |
| --- | --- |
| Floating-point arithmetic | [IEEE 754-2019](../standards.md#ieee-754) |
| Exact adaptive predicates | [Shewchuk 1997](../standards.md#robust-predicates) |
| NURBS | [Piegl and Tiller 1997](../standards.md#nurbs) |
| Nonlinear least squares | [Levenberg 1944, Marquardt 1963, Moré 1978](../standards.md#levenberg-marquardt) |
| Persistent naming | [Kripac 1997](../standards.md#persistent-naming) |
| Replicated editing | [Shapiro et al. 2011](../standards.md#crdt) |
| CAD exchange (later) | [ISO 10303](../standards.md#step) |
| Technical drawings (later) | [ISO 128-1:2020, ISO 129-1:2018](../standards.md#technical-drawings) |
| Units and right-handed axes | [SI Brochure 9th ed.](../standards.md#si-units), [ISO 80000-2:2019](../standards.md#iso-80000-2) |
