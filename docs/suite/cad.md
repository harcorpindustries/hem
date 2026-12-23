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

Built (C0.3): `hem_doc_mint_id` and the `ids` section (`seed`, `next`), path segments by id
(an id made only of digits is still an id), and `HemScene.design`, which keeps the design
sections through the C structs (`src/scene/scene_design.c`). `unit.doc_ids` mints 100 000 ids
from each of two seeds with no repeat between or within them, checks that undoing a mint
restores the counter, that paths find items by id, name and index, that `ids` round-trips and is
refused when malformed, and that all 15 example scenes are written with no new key and the same
text twice.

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
| Implicit fields (signed distance and other scalar fields) | C1 stage 1 (SDF), C15 | Field-driven modelling, lattices, TPMS; the sparse field geometry kernel on the GPU (below) |
| Voxels | today (simulation grids) | The world's grids already voxelise shapes |

Simulation modules keep reading shapes through the scene loader as today. A CAD body becomes
simulation input through the same path: tessellated (B-rep, NURBS) or sampled (fields) to the
grid by the existing voxeliser and conformal code, with the tessellation tolerance an option.

### Operators (C0.1)

Every operator gets this metadata. It is kept in a table of `HemOperatorInfo` rows beside the
operator tables (`src/doc/capability.c`), so the existing tables stay as they are, and
anything a row leaves out takes a default:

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

Built (C0.1): the metadata table and accessors, the capability registry, `hem_operator_run_ctx`
(capability gating and the usage hook), `op_list` with capabilities, metadata and relevance to
a selection, and `unit.operator_parity`.

Built (PLAN.md 12g.1 to 12g.3): the project's capabilities in the document (the `capabilities`
design section, docs/scene-format.md; `hem_capabilities_get`, `_used`, `_set`), the operator
`project.capability.set` (core, so it is never refused), the app's File > Capabilities and the
interface that hides what is off, MCP `capabilities_get`, and the gate: while a document
names its set, `op_call`, `batch`, every MCP tool built on them and the app refuse an
operator of a capability that is off (`hem_capabilities_context`). A document that names no set
has what its contents use and refuses nothing, as before. The Sketcher's operators belong to
`modelling`, which its sections (`sketches`, `datums`, `variables`) turn on in a document that
names no set.

**The tools registry** (`src/doc/tools.h`, PLAN.md Phase 12g item 12g.6) is what the Tools tab,
the command search and `op_list` build on, so the Sketcher (C1.7) and every later domain join
the Tools tab with constant tables only:

- **Selection kinds** (`HemSelectionKind`: id, capability, "one" and "many" words, a
  `match(path, doc)` test). The core registers one kind per list of the scene (`object`,
  `material`, `region`, `physics`, `source`, ...). A domain adds a table
  (`hem_sketch_selection_kinds`: `sketch.line`, `sketch.arc`, ..., then `sketch`, the most
  specific first) to the list in `tools.c`. `hem_selection_kind_id` gives a selection's kind
  (`none`, a kind, or `mixed`) and `hem_selection_title` the first section's title ("1 face
  selected").
- **Which tools a kind gets**: `HemOperatorInfo.kinds`, space-separated kind ids (`none` for
  nothing selected, `any` for any selection), used when the row has no `relevant` function;
  `hem_operator_applies(op, kind)`. A domain adds its metadata table
  (`hem_sketch_operator_info`) to the list in `capability.c`; fields are only ever appended, so
  positional rows stay valid.
- **The lists**: `hem_tools_for_selection` (the first section), `hem_tools_all` (All tools,
  sorted by category title and title; `hem_tool_category_title`), `hem_tools_search` (every
  listed tool, best match first, with `capability_off` set for those whose capability is off;
  `hem_tool_off_hint` gives "Turn on Modelling to use this").
- **The keymap**: `hem_key_normalise` (one written form, "Mod" for Cmd on macOS and Ctrl
  elsewhere) and `hem_keymap_clashes` (operators' shortcuts and the app's fixed keys clash
  when they share a key in an overlapping context).

In the app, picking a tool shows its option set in the Tools tab with OK and Cancel (the
default), unless the tool registers an app hook: an interactive tool (`HEM_OPF_MODAL`, such as
drawing a line) gets `start`, `preview` and `cancel` calls and ends in one operator call.
Built (12g.5, 12g.6): `HemAppTool {op, start, preview, cancel}` in `src/app/app.h`; a domain
adds a table of them to `k_app_tool_tables` in `src/app/tools_tab.c`
(`hem_sketch_app_tools`), and an interactive tool ends with `hem_app_tool_run(app, op, params,
err, n)`: one undo step, the capabilities' gate, Recent tools. `hem_app_selection_paths` gives
the selection as document paths. Shortcuts are checked against the menus' keys by
`hem --keymap-check` (`gui.keymap_clash`): F (Fit view), H (Hide), I, O, M, V, B, R, the
digits, `[` and `]` are taken, so the Sketcher's single-letter keys must be others or apply
only in its own selection kinds.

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

  Built (C0.6): `src/doc/feature.c`. A type's option set is read from JSON in the schema
  language `options_schema` writes (`hem_option_set_from_json`), so `hem_option_check`
  validates a call exactly as it validates a built-in operator's parameters, and `op_list` and
  `options_schema` (with `scene`) describe it. The body is a node graph of the C0.4 evaluator
  with `parameter` nodes bound to the call's parameters, `read` nodes on document values and
  outputs written to property paths. `hem_operator_find_doc` looks in the constant tables,
  then in the document's `feature_types`. Calls are kept in `features` and evaluated again,
  in dependency order and with cycles refused, after every operator, so they regenerate when
  an input changes; undo restores them like any other step. The app lists the feature types
  and calls on the World group's Feature types and Features pages (once the document defines a
  type), edits a type's name, title and description and a call's parameters with the same
  editors as every other option, and adds calls. A type's options and body are written through
  MCP or the scene file. Script bodies are not built: the script language is a later decision,
  taken with a licence check (scene format: docs/scene-format.md, "feature_types and
  features").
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

Built (C0.2): `HemDocHistory` in `src/doc/history.c` with the step record above (id, parent,
label, time, site, calls, patches) kept as compact JSON text so the bytes counted are the bytes
held; the byte budget with folding into the base snapshot (`unit.history`: never over budget,
undo after folding restores exactly); the app's history on it, with labels from the operator
or from what changed and Edit > Undo naming the step; MCP edits of the app's scene recorded in
the app's history; the budget as a preference (Settings > Projects, `app_control` `history`,
hem-mcp `--max-history`); the `.hem` chunk `history.json` (Save's `history`, off by default),
taken on opening only when its steps lead exactly to the saved scene. Branches, named versions
and merging come with Phase C14; nothing here sends anything over a network.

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

Built (C0.4, first part): `HemGraph` with topological order, named cycles, the dirty set and
dependants, built from a scene document through the schema's reference and field options;
`HemNodeGraph` with typed sockets, type-checked and cycle-checked links, and incremental
evaluation (`number` and `add` as the first node kinds). `src/doc/entity.c` keeps its rules for
now; `unit.graph` shows the graph finds exactly the same dependants, so the switch to the
generic rule can be made without a change in behaviour. Expressions (C1.3) are the first
client.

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
- Built (C0.5, snapping): `src/cad/snap.c`. Every enabled kind proposes candidates within
  the pointer's reach; the first kind in the priority order wins and, within it, the nearest
  candidate. The default order is end point, intersection, midpoint (by length, so an
  ellipse's midpoint halves its length), centre, quadrant, tangent and perpendicular (from the
  tool's start point), extension, nearest, alignment, then the grid, which applies wherever the
  pointer is. `unit.cad_snap` checks each kind on reference configurations, the default and a
  custom order, kinds turned off, the reach at three zooms (6 px at 1 µm, 1 mm and 1 m per
  pixel: just inside snaps, just outside does not) and the nearest candidate winning. The
  selection service and its MCP tools come with the app work.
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

### Expressions and variables (C1.3)

`src/cad/expr.c` evaluates what people and agents type into length and angle fields, and the
document's variables. Built.

- **Grammar**: `+ - * /`, unary minus, `^` (right-associative, binding tighter than unary
  minus: `-2^2` is −4), parentheses, numbers with exponents (`1.5e3`), function calls and
  names. A unit follows a number only (`25 mm`, `25mm`), with an optional whole power bound to
  the unit (`2 mm^2` is 2 mm², while `(2 mm)^2` is 4 mm²).
- **Units**: lengths nm, um (µm), mm, cm, m, km, in, ft; angles rad, deg (°). Results are in
  SI units (metres, radians) with their dimension as powers of length and angle, so
  `30 deg / 1 rad` is a number and `6 m^2 / 2 m` a length.
- **Dimensions are checked** while evaluating, and errors give the 1-based byte position:
  `1 m + 30 deg` gives "at 5: cannot add an angle to a length". A length can only be raised to
  a whole power.
- **Functions**: sin, cos, tan (of an angle, or of a number in radians); asin, acos, atan (to
  an angle); atan2(y, x) (two values of one kind, to an angle); sqrt (even powers of length);
  abs; min and max (values of one kind); floor, ceil and round (numbers only); the constant
  `pi`.
- **Refused**: division by zero, a function outside its domain, a negative number to a
  fractional power, any result that is not finite, text over 4096 bytes, nesting deeper than
  64 levels, names over 64 characters. The text is untrusted input and is fuzzed
  (`fuzz_expr`).
- **Variables**: a list of names and expressions, evaluated in dependency order through the
  document's graph (C0.4). A cycle is refused and named along its edges
  ("variables form a cycle: c -> b -> a -> c"); a variable that fails, or uses one that failed,
  gets its own message and the others are still evaluated. Names are letters, digits and `_`,
  not starting with a digit, and not `pi`.

The `variables` section of the document and its operators come with C1.5.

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

Built (C1.5): the `variables`, `datums` and `sketches` sections (docs/scene-format.md,
"Version 3", which lists every key) with their option sets, checked by the loader
(`src/cad/design.c`), and the design operators (`src/cad/sketch_ops.c`): `variable.set` and
`.remove`; `datum.add`, `.update` and `.remove`; `sketch.create`, `.remove`, `.rename`,
`.set_plane`, `.add_entity`, `.add_polyline`, `.add_rectangle`, `.remove_entity`,
`.move_point`, `.drag`, `.set_construction`, `.constrain`, `.remove_constraint`,
`.set_dimension` and `.solve`. Details beyond the outline above:

- **One format for every kind.** An entity's points are one list, `points`, in the order the
  solver's sketch keeps them (line: start, end; arc: centre, start, end; circle: centre;
  ellipse: centre, end of the major semi-axis; spline: control points). A constraint names its
  entities in `of`. The example above is written this way in the file, by id.
- **Always solved.** `hem_operator_run` hands every operator's result to
  `hem_design_update`, which evaluates the variables (a failing one refuses the change, with its
  message), then solves every sketch that is new, whose content changed, or that uses a variable
  whose value changed: the variables, datums and sketches form one dependency graph
  (`src/doc/graph.c`; edges from the names expressions use, from an offset plane's base and from
  a sketch's plane), and the sketches downstream of the changed variables are the ones solved
  again. Generic edits (`property.set`, `scene.patch`) go through the same step, so no path leaves
  a stored sketch unsolved, and the result is checked as the loader would check it before the
  operator returns.
- **The solver's choices are kept.** Tangency, G2 and point-to-line distance keep which of two
  solutions they hold (`sense`, `ends`), chosen from the geometry when the constraint is made,
  so a reloaded sketch solves to the same shape.
- **Conflicts are kept.** A constraint that contradicts the others is stored; the sketch's
  `solve` block says `over_conflicting` and names the smallest set of constraints in conflict,
  and the geometry stays where it was, so the app and agents can show it and fix it.
- **Ids from the document.** New items take ids minted from the document's `ids` seed; a
  document that has none gets a seed from its content, so the same call made by the app and
  by MCP on the same document gives the same ids (`unit.operator_parity` compares them).
- **Variables by name, references by id.** Expressions name variables; renaming one with
  `variable.set` (`new_name`) rewrites every expression that uses it (names that follow a
  number are units and are left alone). A variable whose name is a unit, a function or `pi` is
  refused.
- **MCP**: `sketch_get` (the sketch, its report, constraints with names and values as text,
  curves tessellated in the plane and in the world) and `design_get` (variables with values,
  datums with the frames they place, sketches with their state).

`unit.cad_doc` builds a document through every design operator and checks that each undoes
exactly and leaves every sketch solved; that a rectangle goes from 4 degrees of freedom to fully
defined, that a wrong fifth length conflicts with the geometry unchanged and the conflict
named, that the right one is redundant and a driven one measures; that a variable's change
solves only the sketch that uses it (directly or through another variable) and the same value
solves nothing; 26 refused documents, each with the message naming the item; version 3 only
with a design section, every example written as before; a `.hem` round trip; and through MCP a
whole sketch in one `batch` (one undo step), `sketch_get` and `design_get`.

Built (C1.6, geometric core): `src/cad/sketch_edit.c` holds the editing operations on the
in-memory sketch; the document's `sketch.*` operators (C1.5) wrap them. Every operation runs on
a working copy and replaces the sketch only when it succeeds, so a refused one changes nothing
and says why. Persistent naming follows [Kripac 1997](../standards.md#persistent-naming): a
kept piece keeps its entity id, every new entity takes an id from the document's minting
callback and records `origin: {op, operation id, from, from2, key}` (the key is the piece's
place along its source, or the copy's number in a pattern). After each operation, a
constraint that referenced a removed entity, that no longer has the kinds of entity it needs,
or that held before and no longer holds at the new geometry, is removed and reported with the
reason; constraints that still hold survive.

- **Trim** removes the piece of a line, arc, circle or spline between the nearest
  intersections on either side of the picked parameter. The first remaining piece keeps the
  entity; a second one is new (key 1). A cut end lands on the cutting curve: on its end point
  when the cut is there, otherwise on a new point with a point-on-curve constraint. A curve
  with nothing crossing it is removed whole; a circle needs two cuts and becomes an arc that
  keeps the circle's id and its radius dimension. Ellipses are refused until elliptic arcs are
  sketch entities.
- **Extend** carries a line or arc end to the first curve it meets (lines along their
  direction, arcs round their circle, backwards for the start).
- **Split** at a parameter: the entity keeps the first part, a new entity the second; they
  share a new point. Line pieces get a parallel constraint (with the shared point, one line;
  collinear would repeat the shared point's equation), arc pieces share the centre, spline
  pieces get a tangent constraint, and tangent or curvature constraints at the far end move to
  the piece that now has that end.
- **Offset** of a chain of lines and arcs (given in any order, open or closed, joined by shared
  or coincident ends) or of one circle, to the left of the chain's direction: exact pieces
  from `hem_curve2_offset`, overlapping corners cut back to their intersection, parting
  corners joined by an arc of radius |d| centred on the source corner and tangent to both
  neighbours, or by extending both pieces to where they meet. Offset arcs share their
  source's centre. With extended corners the offset lines can also get parallel and distance
  constraints to their source (fully defined). An offset larger than an arc's radius, or one
  that leaves nothing of a piece, is refused.
- **Mirror** about a line entity; points on the axis are shared. With the symmetric option each
  point and its image get a symmetric constraint (mirrored circles an equal one) and nothing
  else is copied, so the image follows the original with no new freedom; without it, the
  constraints among the selection are copied (angles change sign, arcs stay counter-clockwise).
- **Move, rotate, scale** (any similarity) in place, and **copy**, **linear** and **circular
  patterns** (count − 1 copies, each with its key). Dimensions among the moved entities scale
  with them; copied constraints are kept only where they hold for the copy (a horizontal
  constraint survives a half turn, not a quarter turn); fixes are never copied.
- **Fillet** between two lines or arcs meeting at an end: the arc is found by intersecting the
  two curves offset by the radius towards each other, both curves are cut back to the tangent
  points, and the arc ends on their cut ends (shared points, so the solver uses the
  perpendicular-radius form of the two tangent constraints; a separate coincident constraint
  would leave the distance form, whose root is double there). The corner point goes when
  nothing else uses it. **Chamfer** between two lines by two distances. Both refuse a size that
  does not fit, with a message naming the curve.
- **Composite builders** create entities with the constraints the shape implies: polyline
  (shared corners), rectangle by corners or centre (horizontal and vertical sides, DOF 4; the
  centre form adds a construction diagonal with its midpoint), by three points (two parallel
  pairs and one right angle, DOF 5), straight slot (end arcs with equal radii, four tangencies
  and a construction centre line, DOF 5), arc slot (inner and outer arcs about one centre and
  two end arcs tangent to both, DOF 6), and regular polygon (a construction circumscribed
  circle, every vertex on it, all sides equal, DOF 4).

`unit.cad_edit` checks each operation on reference sketches: exact geometry (to 1e-12 m), which
ids are kept and which are new with their origins, which constraints survive or are removed and
why, the degrees of freedom and status of the result when solved, and refusals (trim of an
ellipse, extend with nothing beyond, a fillet radius or chamfer too large, an offset too large,
a broken chain, a non-uniform transform, degenerate shapes) that leave the sketch byte for byte
unchanged. `bench.cad` times trims, offsets and patterns on large sketches.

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

A dragged point in the app is first held at the pointer; when that cannot hold, the sketch is
solved from there without it, so the point stops as close as the constraints allow and the
free geometry moves as little as possible.

Built (C1.4): `src/cad/sketch.c` (the in-memory sketch: entities, constraints, checks, and the
side or ends a non-smooth constraint keeps, chosen from the geometry when it is made) and
`src/cad/solver.c`. Details beyond the outline above:

- **Equations.** Residuals are written once over dual numbers that carry derivatives only for
  the unknowns a constraint touches, so the Jacobian is exact and cheap. Angle-like rows
  (parallel, perpendicular, tangent directions, angles) are compared with the angular
  resolution, the rest with the linear one. Tangency where a line or arc ends on another arc
  uses the perpendicular-radius form at the shared point (its root is simple, where the
  distance form's is double), and arcs carry one internal equation each.
- **Linear algebra.** The Jacobian is kept by rows; J J^T is formed from the overlaps of rows
  and factored by an envelope Cholesky (each row from its first nonzero), which is narrow for
  sketches drawn in order. Once within the tolerances, up to three more steps take the
  residual to rounding level while they still reduce it.
- **Diagnosis.** The same factorisation in row order finds the dependent rows: a pivot below
  1e-12 of its diagonal (an independent part under 1e-6 of the row's length) marks the row
  dependent. An entity's own free DOF is |E| − rank(J) + rank(J without E's columns), worked
  out only for components that are not fully defined.

`unit.cad_solver` checks a library of reference sketches: a free point (2 DOF) and the
minimum-movement case (a point 2 m from a fixed origin, held at 1 m, moves straight in to
(1, 0)); a rectangle (4 DOF, then 1 with only the top edge's points free up and down, then
fully defined at 30 × 20 mm, then a fifth length redundant, then a wrong fifth length
conflicting and named, with the geometry left as it was); a triangle whose third side breaks the
triangle inequality (all three distances named); a circle tangent to a line on the side it was
drawn; a fillet arc tangent to two perpendicular lines (centre and tangent points exact to
1e-12 m); concentric, equal and externally tangent circles; angle, equal-length,
symmetric, midpoint, perpendicular, parallel and collinear constraints; a driven dimension
that measures without constraining; a point on an ellipse and a line tangent to it; two cubic
splines joined with G2 (tangent directions within 1e-12, curvatures within 1e-9) and a point on
a spline; dragging (held where it cannot go, following the free circle where it can); checks
of bad sketches; and a 201-entity chain solved fully defined. `bench.cad` on the same laptop:
the 201-entity chain solves in 3.7 ms on average (worst 3.9 ms, 8 iterations); 900 separate
rectangles (7 200 entities, 900 components) in 50 to 80 ms.

Performance target: a 200-entity sketch solves in under 10 ms on a CI runner, measured by a
benchmark in `tests/bench/`.

### Stage 1 beyond sketches

PLAN.md's stage 1 also lists mesh and signed-distance geometry. C1.8 adds the SDF primitives
and smooth booleans as field nodes (CPU reference and GPU), so sketches can be extruded into
fields before exact B-rep arrives in stage 2, and the simulation grid can be filled from a
field with the existing voxeliser. The sparse GPU field geometry kernel of Phase C15 (below)
evaluates the same node trees, with this CPU code as its reference.

## The field geometry kernel (Phase C15)

Owner decision, 2026-12-20: HEM builds **computational engineering models** (reusable models
that take requirements and inputs, generate geometry, run physics and manufacturing checks, and
regenerate when an input changes) on a **field geometry kernel**. The pull-request breakdown,
items C15.1–C15.24 with acceptance tests, is in PLAN.md under Phase C15. This section is the
kernel's design.

### Why a field kernel

Exact B-rep booleans, offsets and fillets fail on hard cases (tangent faces, coincident edges,
offsets larger than a curvature radius, thousands of overlapping bodies), and a generated part
such as a lattice-cored heat exchanger has millions of such cases. A signed distance field held
on a grid has no such cases: a boolean is a minimum or maximum per sample, an offset is a
subtraction, a shell is an absolute value. Every operation is pointwise or a local stencil on a
fixed grid, with no topological case analysis, so complexity costs only memory and time, never
a failure. The kernel keeps a **deliberately small set of operations** and composes everything
else from them. Exact faces, where a part needs them, come from the hybrid kernel (C15.16),
which converts the result to B-rep afterwards.

What the kernel cannot do is resolve detail smaller than its grid: a wall thinner than about
two voxels is lost or merged. That is a resolution limit, not a failure, and the kernel states
it: every field reports its smallest resolved feature (2 h, with h the voxel size), the
manufacturing checks (C15.10) flag any model input that asks for less, and nothing is coarsened
silently. A field that would exceed its memory budget is refused with the number of bricks it
needs.

### Data layout

The surface is stored as a narrow band ([Osher and Fedkiw 2003; Adalsteinsson and Sethian
1995](../standards.md#level-sets)): distances only near the zero level, signs elsewhere.

| Piece | Layout | Why |
| --- | --- | --- |
| Brick | 8 × 8 × 8 voxels, one binary32 ([IEEE 754-2019](../standards.md#ieee-754)) distance per voxel (2 KiB), in metres, clamped to ± w·h with w the band half-width (3 by default, a field option) | 512 voxels match a GPU workgroup; the same brick serves the sparse simulation regions of Phase 9 |
| Brick table | Integer brick coordinates (three 32-bit integers) to a slot, in an open-addressing hash table on the GPU, 32-bit slot indices | Constant-time lookup from any shader; 32-bit indices per the precision policy |
| Brick pool | Slots in a few large storage buffers, grown in fixed chunks; free slots on a list | No per-brick allocation; stable slot numbers within an evaluation |
| Sign map | One bit per brick-sized tile outside the band: inside or outside | Point queries far from the surface still know which side they are on |
| Channels | Extra per-voxel arrays in the same slots: scalar (binary32), vector (three binary32), material id (32-bit, packed as in Phase 12f item 14) | Fields that drive modulation, grading and infill live beside the geometry (C15.8) |
| Placement | A field origin and voxel size in binary64 on the CPU; voxel positions on the GPU are integer index × h relative to that origin | The floating origin of Phase 1.1b: binary32 never holds large absolute coordinates |

### Operations

| Operation | Definition | Notes |
| --- | --- | --- |
| Evaluate | A C1.8 node tree (primitives, profiles, sweeps, lattices, formulas) sampled into the bricks its dilated bounds reach | Candidate bricks come from each node's bounds, so cost follows the surface area, not the volume |
| Union, intersection, subtraction | min(a, b), max(a, b), max(a, −b) per voxel | Exact per sample; smooth versions with a radius k never go above the sharp result (as in C1.8) |
| Offset | d − δ, then re-banding | Bricks are added where the band moves outward and freed where it moves inward |
| Shell | \|d\| − t/2 | Wall thickness t centred on the surface; one-sided shells by offsetting first |
| Fillet and smooth blend | Smooth union with radius k; concave fillets of radius r by offsetting out by r and back in by r (closing), convex rounds the other way (opening) | Always defined, whatever the geometry |
| Re-distance | Fast sweeping ([Zhao 2005](../standards.md#fast-sweeping)) inside the band, so \|∇d\| = 1 again after operations that break it | Run after offsets, smooth operations and deformation |
| Sample | Trilinear (default) or tricubic interpolation of distance and channels; the gradient by central differences | The query used by sweeps, modulation, physics coupling and checks |
| Fill | Each simulation cell's volume fraction, deciding far cells by sign and sampling cut cells, as `hem_sdf_fill` of C1.8 does | Feeds the existing voxeliser and cut cells of every physics module |
| Extract | Watertight mesh with sharp features ([Lorensen and Cline 1987; Ju et al. 2002](../standards.md#isosurface-extraction)); layer contours for slice stacks | Mesh export, display, 3MF, powder-bed slices (C15.10) |
| Transform | Rigid placement by resampling into a new brick set | Patterns and assemblies of generated parts |

Lattices (C15.3) are node trees whose leaves are beams, nodes and periodic functions; a beam
lattice is voxelised **node by node**: each brick looks up only the beams and nodes whose
capsules reach it in a spatial index built on the CPU, so a lattice of a million beams costs
what its occupied bricks cost. Triply periodic minimal surfaces ([Schoen 1970](../standards.md#tpms))
are level sets of trigonometric formulas, sampled directly.

### Precision

The kernel follows PLAN.md's precision strategy (Phase 1.9): 32-bit floats and 32-bit indices
are the default.

- Distances are binary32 and never larger than w·h in the band, so their rounding error is at
  most 2⁻²⁴·w·h, far below the interpolation error of the grid.
- Positions are integer brick and voxel indices times h from a binary64 origin, so no binary32
  value ever holds an absolute coordinate.
- The CPU reference (C1.8, pull request #289) is binary64, compiled without floating-point
  contraction, and is bit-identical on every platform.
- No 16-bit storage by default. A 16-bit distance mode may be offered later only as an explicit
  opt-in, and only if a test shows every validation case below still holds within its
  tolerance.

### GPU and CPU split

| On the CPU | On the GPU |
| --- | --- |
| Node trees, parameters, units and the dependency graph (C0.4) | Evaluate, booleans, offsets, shells, blends, re-distancing |
| Exact predicates (C1.1), curves (C1.2), B-rep and the hybrid kernel (C15.16) | Sampling, cell volume fractions, mesh and slice extraction |
| Brick-set planning from bounds, spatial indices for lattices | Lattices, triply periodic surfaces, overhang and wall-thickness analysis |
| The binary64 reference of every GPU operation, on small grids | Channels and resampling of simulation results |
| File input and output, provenance and hashes | Field derivatives for differentiable geometry (C15.15) |

Every GPU kernel writes each voxel from exactly one invocation and reduces in a fixed tree
order, with no floating-point atomics in results, so the same inputs on the same backend give
bit-identical fields (C15.22). Every GPU operation is tested against the CPU reference on small
grids on the CI software adapters.

### Validation cases

Tolerances are fixed here and never loosened. h is the voxel size, R a radius of curvature.

| Case | Reference | Tolerance |
| --- | --- | --- |
| Primitive evaluation | Closed-form distances in binary64 (CPU reference) | GPU within 4 binary32 units in the last place of the exact value at every voxel |
| Sharp booleans | min and max of the operand fields | Bit for bit at every voxel |
| Smooth booleans | Sharp result | Never above the sharp union; within k/4 of it (as C1.8) |
| Surface position after booleans and offsets (sphere minus box, sphere offset by δ, box offset by δ against the analytic rounded box) | Analytic surfaces | Interpolated zero level within 0.05 h where R ≥ 8 h |
| Re-distancing | \|∇d\| = 1 | Within 1e-2 everywhere in the band; the zero level moves less than 0.01 h |
| Shell thickness | Set thickness t | Within 0.05 h where R ≥ 8 h |
| Volume against voxel size | Sphere, 4πR³/3, at R/h = 8, 16 and 32 | Relative error at most 1e-3 at R/h = 16; observed order at least 1.8 ([Celik et al. 2008](../standards.md#gci)) |
| Area against voxel size | Sphere, 4πR², from the extracted mesh | Relative error at most 2e-3 at R/h = 16; observed order at least 1.8 |
| Strut lattice volume fraction | Cubic cell of size a, strut radius r: 3π(r/a)² − 8√2(r/a)³ (exact for r ≤ a/2) | Within 1e-3 at r/a = 0.1, a/h = 64; observed order at least 1.8 |
| Triply periodic lattice volume fraction | Gyroid and Schwarz P networks at level 0: 0.5 by symmetry | Within 1e-3 at 32 voxels per cell |
| Robustness | 10⁴ random overlapping primitives through every boolean | Every value finite; re-distancing criterion above holds |
| Determinism | Two runs of every case | Every stored value bit-identical on the same backend (the order of bricks in memory may differ between runs, since slots are taken with an atomic counter); the CPU reference bit-identical on every CI platform |

Each case is a test in `unit.field_kernel` (CPU) and `gpu.field_kernel` (software adapters),
and its numbers are reported in the validation report (Phase 14) with the observed order where
there is a refinement study ([ASME V&V 20-2009 (R2021)](../standards.md#vv-20)).

### Engineering models on the kernel

An engineering model (C15.1) is a custom feature type (C0.6) with an input set (requirements
and parameters with units), an output set (bodies, fields, measured values, check results) and
a body that is a node graph (later a script). Its outputs feed the physics modules through
**Fill**, the manufacturing checks through **Sample** and **Extract**, the optimisers through
the field derivatives, and exact CAD through the hybrid kernel. It is called alike from the
inspector, the CLI and MCP, runs headless in batches, and records its provenance in the `.hem`
project. Every kernel operation, node, option, result, check and report is an operator or an
option of the same registry and schema as the app, so MCP reaches all of it by generated parity
(checked in CI), including headless batches, physics-in-the-loop iterations, gradients,
homogenised properties, print compensation, requirement links, rationale and model libraries.
The full list, including physics in the loop, lattice homogenisation, print distortion
compensation, requirements links and model libraries, is in PLAN.md, Phase C15.

Engineering models are not only for volumetric parts. The same model types are the generators
of every other domain (PLAN.md Phase C15, "Engineering models in every domain", items
C15.25–C15.44): power stages, filters and board layouts on the exact geometry of Phases C1 and
C5, analogue cells on the mask geometry of Phase C5d, and heat sinks, absorbers, metasurfaces,
compliant mechanisms and reactor channels on this kernel. A generator in one domain can feed one
in another (PLAN.md Phase 13b).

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
  navigation of the slice view (pan, zoom, no orbit). The owner's Sketcher mockups (December
  2026) add, for this view only, a toolbar on glass (the drawing tools in a rail at the left;
  the constraints, Dimension, Edit, Undo, Redo and Finish sketch in a bar along the top), a
  hint line, value fields beside the pointer, a state legend and a conflict card (DESIGN.md,
  "Sketcher").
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
- **Colour**: under-defined geometry in blue, fully defined in near-white, clashing geometry
  and constraints in orange and dashed, construction geometry dashed; never colour alone: the
  legend, the conflict card, dashes and glyph shapes say the same
  ([WCAG 2.2](../standards.md#wcag) 1.4.1).
- **Finish sketch** closes the Sketch view and returns to the previous view; the 3D view draws
  sketches as curves on their planes.

Built (C1.5 and C1.7 in the app): the Design group, the Properties pages and the design tools
(`src/app/design_ui.c`), and the Sketch view (`src/app/sketch_view.c`) as DESIGN.md
"Sketcher" describes them. Two details beyond the placement above: a snap is turned into a
constraint rather than a shared point (coincident at an end point, midpoint, point on curve,
horizontal or vertical when aligned), so what the pointer found can be seen in the list and
removed; and the Tools tab of the left panel is not built yet, so the tools sit under Properties
in a module of their own until it is. `gui.sketcher` draws a rectangle with a scripted pointer,
constrains it to fully defined, adds a conflicting length and undoes it; `gui.agent_sketcher_*`
does the same through the UI tree, as a screen reader would, at 1x, 2x and in the narrow window.
The editing operators of C1.6 are document operators (`sketch.trim`, `sketch.extend`,
`sketch.split`, `sketch.offset`, `sketch.mirror`, `sketch.fillet`, `sketch.chamfer`,
`sketch.pattern`): each builds the sketch, runs the edit with the document's id minting,
writes it back (kept entities keep their ids and JSON; new ones carry `origin`: `{op, op_id,
from, key}`, [Kripac 1997](../standards.md#persistent-naming)) and reports `created`,
`removed` and `removed_constraints` with the reason for each. The Sketch view's keys (L, P,
R, C, A, D, T, O, M ...) act only while it has a sketch open and come before the app's
shortcuts there, so the menus' keys above keep their meaning everywhere else.
`gui.agent_sketch_toolbar` drives the toolbar, typed values, the Edit menu, in-place
dimensions and the conflict card through the UI tree, at the usual size and a narrow one.
`gui.agent_sketch_direct` covers box selection, dragging a curve within its freedom, the
right-click menu, the grid, the first-use tip and the Tools tab's groups;
`gui.agent_sketch_smooth` keeps sketching smooth with the run going (the run keeps to the
drag's frame budget while a sketch is open); `gui.agent_sketch_a11y` checks names, roles,
target sizes and the Tab order of the toolbar, the canvas and the cards.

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
- **C15**: computational engineering models on the field geometry kernel (above), items
  C15.1–C15.24 in PLAN.md.

## Standards and references

| Topic | Reference |
| --- | --- |
| Floating-point arithmetic | [IEEE 754-2019](../standards.md#ieee-754) |
| Exact adaptive predicates | [Shewchuk 1997](../standards.md#robust-predicates) |
| NURBS | [Piegl and Tiller 1997](../standards.md#nurbs) |
| Nonlinear least squares | [Levenberg 1944, Marquardt 1963, Moré 1978](../standards.md#levenberg-marquardt) |
| Persistent naming | [Kripac 1997](../standards.md#persistent-naming) |
| Replicated editing | [Shapiro et al. 2011](../standards.md#crdt) |
| Level sets and narrow bands | [Osher and Fedkiw 2003; Adalsteinsson and Sethian 1995](../standards.md#level-sets) |
| Re-distancing | [Zhao 2005](../standards.md#fast-sweeping) |
| Isosurface extraction | [Lorensen and Cline 1987; Ju et al. 2002](../standards.md#isosurface-extraction) |
| Triply periodic minimal surfaces | [Schoen 1970](../standards.md#tpms) |
| Verification and validation | [ASME V&V 20-2009 (R2021)](../standards.md#vv-20), [Celik et al. 2008](../standards.md#gci) |
| Additive manufacturing (C15) | [ISO/ASTM 52900:2021](../standards.md#iso-astm-52900), [ISO/ASTM 52910:2018](../standards.md#iso-astm-52910), [ISO/ASTM 52911](../standards.md#iso-astm-52911), [3MF Core 1.4.0](../standards.md#3mf) |
| CAD exchange (later) | [ISO 10303](../standards.md#step) |
| Technical drawings (later) | [ISO 128-1:2020, ISO 129-1:2018](../standards.md#technical-drawings) |
| Units and right-handed axes | [SI Brochure 9th ed.](../standards.md#si-units), [ISO 80000-2:2019](../standards.md#iso-80000-2) |
