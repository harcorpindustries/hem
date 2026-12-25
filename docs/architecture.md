# Architecture: one document, entities with aspects

HEM is one tool. CAD, electronics, animation, rendering and physics are views of one document.
This note explains how the three cores that exist now fit that model, what each one owns, and
the rules for adding to them. They are the world runtime (`include/hem/world.h`), the option
schema (`src/schema/options.h`) and the document (`src/doc/`).

```text
             people (app editors)        agents (MCP)          scripts, plugins
                        \                    |                    /
                         +------ operators (src/doc) ------------+
                                   |  one registry, one undo history
                                   v
          document  (scene JSON: objects, materials, regions, physics, couplings, ...)
                                   |  checked by the option schema (src/schema)
                                   v
          scene loader  ->  HemScene  (validated; every reference resolved)
                                   |
                                   v
          world runtime  ->  HemWorld  (regions, fields, modules, couplings on GPU grids)
```

## The three layers

**Document (`src/doc/`).** The document is the scene in its JSON ([RFC 8259](standards.md#json)) form. Every change to it is an
**operator**: a named action with parameters described by an option set. Operators run on a
copy and replace the document only when they succeed, so a failure changes nothing. Each change
is one step of the **history**, stored as a pair of merge patches (RFC 7386). The MCP ([MCP 2026-07-28](standards.md#mcp)) tools,
the app and scripts call the same operators by name (`op_list`, `op_call`, `batch`). An agent can
therefore chain steps across domains in one transaction and undo it as one step.

**Option schema (`src/schema/`).** One module and one registry describe every key of every part
of the document once: its label and help, type, SI unit ([SI Brochure 9th ed.](standards.md#si-units)), range, default and flags (animatable,
read-only, advanced). References say what they point to. Scene item sets are also *bound* to
their C structs (each option knows where its value lives), so the app's editors change those
structs directly; every other set is edited as JSON through the document operators. The loader
validates against these descriptions, the MCP tools describe themselves from them
(`options_schema`), and the app's inspector is drawn from them. CI (`unit.option_parity`)
checks that every option is reachable from the app and from MCP and that both change a scene in
exactly the same way, so nothing can be editable in one place and not in the other.

**World runtime (`include/hem/world.h`).** Regions with grids, fields with units, modules
behind a versioned vtable, couplings, sub-cycling and energy bookkeeping. The runtime does not
know about the document. It is built from a validated `HemScene` (`hem_world_from_scene`) and
can be rebuilt at any time. This keeps it a testable pure core and the future plugin ABI small:
a physics plugin sees grids and fields, never the editor.

## Entities and aspects

An **entity** is an object of the scene (`objects[]`). Its **aspects** are kept where the scene
format already keeps them and joined by reference. They are not copied into the entity, so each
fact has one home:

| Aspect | Where it lives | Joined by |
| --- | --- | --- |
| shape | `objects[i]` (box, sphere, cylinder, mesh, wire, sheet) | the entry itself |
| material, appearance and physical properties | `materials[]` (EM keys and the `thermal`, `fluid`, `mechanical`, `acoustic`, `phase_change` groups) | `objects[i].material` |
| placement | `frames[]` | `objects[i].frame` |
| physics participation | `regions[]` with `entity`, and `physics[]` on those regions | `regions[].entity`, `physics[].region` |
| couplings and outputs | `couplings[]`, `outputs[]` | `module.field` names |
| electrical, mechanical, animation, manufacturing, metadata | not yet; see "Adding an aspect" | |

`hem_doc_entity` (MCP `entity_get`) returns one entity with all its aspects in one object. The
app's inspector shows the same object in sections. A region attached to an entity has no box of
its own: `hem_scene_region_bounds` takes it from the object's bounds every time it is used. So
stretching the object stretches the simulation grid, and undoing the stretch shrinks it again.

## One dependency graph

References between parts of the document are the edges of one graph. There is no second copy of
the data to keep in sync. The graph is kept whole in three ways:

1. **Derived, never cached.** Anything computed from a referenced entity, such as a region's box
   from its object, is computed where it is used. It cannot go stale.
2. **Operators follow references.** `entity.rename` updates every reference to the object.
   `entity.remove` and `entity.physics.detach` remove what depends on it: regions, the modules
   on them, and the couplings and outputs that use those modules. Generic operators such as
   `item.remove` do not follow references.
3. **The loader refuses dangling references.** Every operator's result goes through the loader
   before it is stored. A document with a reference to nothing (a region naming a removed
   object, a coupling naming a missing module) is refused, and nothing changes.

The graph also exists as a data structure, `src/doc/graph.c` (`HemGraph`). `hem_graph_from_doc`
builds it from a scene document with the option schema: every reference option (a region's
`entity`, a module's `region`, a frame's `parent`, any item's `frame`) and every field option
(the `module.field` of couplings and outputs) is an edge that runs from the item referred to
towards the item that refers, and so is an object's `material`. Items are nodes named by their path
(`regions/r1`, `couplings/0`). The graph gives:

- an order in which each item comes after everything it depends on (Kahn's algorithm);
- cycles, named along their edges (`frames/b -> frames/a -> frames/b`), for the whole graph,
  for the part below some changed items, and before an edge is added;
- the dirty set: the changed items and everything downstream, each once, in order;
- the dependants of an item, which is what a rename must update and a remove must remove.
  `unit.graph` checks that the dependants of an object are exactly what `entity.remove`
  removes (its regions, the modules on them, and their couplings and outputs).

The same module evaluates **node graphs** (`HemNodeGraph`): nodes of a kind with typed input
and output sockets (number, vector, curve, sketch, body, mesh, field, list), linked output to
input when the types match and no cycle forms. Evaluation runs only the nodes that changed
and what is downstream of them. The built-in kinds are `number` and `add` for now; sketches,
fields and features add theirs (docs/suite/cad.md).

The graph will grow as aspects are added: sketches driving parts, boards referencing outlines,
renders reading simulated fields. The three rules stay the same.

## One time axis

Simulation time and playback time (animation, timeline, video) are one clock with an explicit
mapping in the document: `world.playback_rate` (simulated seconds per second of playback) and
`world.time_offset` (playback time at which the simulation starts).
`hem_world_playback_time` and `hem_world_simulation_time` convert in both directions.
Options flagged `animatable` in the schema will be keyed in playback time when animation lands.
A module will read them at the playback time that matches its simulation time, so a keyframed
robot arm and its simulated dynamics scrub together. The mapping exists now; keyframes do not
yet.

## One operator, undo and MCP surface

- Every edit is an operator in the registry (`hem_operator_count` / `hem_operator_at`). The
  registry joins domain tables: the generic operators (`scene.patch`, `item.*`,
  `property.*`, `material.physics`) and the entity operators (`entity.*`). A new domain adds its
  own table instead of growing a single file: `heat.setup`, `acoustics.setup`, `fluid.setup`
  and `struct.setup` each live with their module.
- Every operator's parameters are an option set (`op.*`), so `op_list` gives agents a JSON
  Schema for each one, and the app can build its parameter panel from the same description.
- Every operator has metadata (`HemOperatorInfo`, `src/doc/capability.c`): the project
  capability it belongs to, its category, default shortcut, undo label, flags and a rule for
  when it is relevant to the selection. Operators that need nothing beyond the defaults (the
  capability and category follow the name's first part: `heat.setup` belongs to
  `physics.heat`) have no row. `hem_operator_run_ctx` refuses an operator whose capability the
  caller has turned off and tells a usage hook about each operator that ran, so the app can
  keep Recent tools. A document's own set of capabilities (the `capabilities` section, or what
  its contents use when it has none) is read with `hem_capabilities_get` and changed by the
  operator `project.capability.set`; `hem_capabilities_context` gives the context that refuses
  the operators of what is off, which MCP's `op_call` and `batch` and the app use.
  `hem_capabilities_suggest` runs each capability's detector (a material group, a load) while
  that capability is off and leaves out what the document dismissed (`project.capability.dismiss`);
  `hem_project_template_apply` (operator `project.template.apply`) sets a kind of project's
  capabilities. The tools registry (`src/doc/tools.h`) builds on it: selection kinds
  (what a selected path is; each domain registers a constant table), the operators each kind
  gets (an operator names its kinds in `HemOperatorInfo.kinds`), the Tools tab's lists (for
  the selection, all tools by category, the command search with the tools of capabilities that
  are off marked "Turn on X to use this") and the one keymap's clash check (`unit.tools_context`,
  `unit.keymap_clash`). CI (`unit.operator_parity`) checks the registry is complete and that MCP
  `op_call` gives the same result as a direct call for every operator.
- There is one history per document, one type for the app and hem-mcp (`HemDocHistory`,
  `src/doc/history.c`). Each step records its label, the operator calls that made it
  (`[{op, params}]`, or none for an edit the app picked up from its editors), its site and
  time, the step it follows (so steps form a tree, ready for branches and merges later), and
  the redo and undo merge patches. `batch` records several operators as one step. The memory
  is counted in bytes: past a budget (256 MiB by default: the app's Settings > Projects,
  hem-mcp `--max-history`) the oldest steps fold into a base snapshot. MCP edits of the app's
  scene are steps of the app's history, so Edit > Undo and MCP `undo` take the same steps.
  The `.hem` chunk `history.json` keeps the steps when Save is asked to (off by default).
  Measured on three examples (`unit.history`, 100 one-value steps): the old history held the
  whole scene per step, 986 to 1586 bytes; a step now holds 238 bytes, its record included.

## Identity

Design items get a stable id beside their name (`hem_doc_mint_id`): 16 hex digits from the
document's seed and counter (`ids`), unique in the document and, with a random seed per
document, across copies edited apart. References between design items are stored by id, so a
rename changes one key. Paths accept an id wherever they accept a name. The scene keeps the
design sections the solvers do not read in `HemScene.design` (`src/scene/scene_design.c`), so
a document round-trips through the struct, the app's history and `.hem` files unchanged.

## One selection

A selection is a list of **property paths** into the document (`objects/plate`,
`materials/al/thermal`, `regions/plate`), the same paths that `prop_get` / `prop_set` and the
operators use. Because every editor addresses the document by these paths, selecting an entity
in one editor can select it everywhere: viewport, outliner, inspector, timeline and field views.
The selection belongs to the open document, not to an editor. MCP will read and set it through
the same paths when the app's selection is exposed. That is not built yet; the paths are the
contract it will use.

## Adding an aspect

An aspect is added the same way every time:

1. An **option set** describing its keys (`src/schema/sets_world.c`), with `ref` on every key that
   names another part of the document.
2. A **home** in the document: keys on the object, when the aspect belongs to one object, or a
   list whose entries reference objects, when it is shared or has its own identity (regions).
3. The loader **validates** it and resolves its references.
4. `hem_doc_entity` **joins** it into the entity view.
5. The entity operators **follow** its references (rename, remove). If it needs actions of its
   own, it gets an operator table of its own.
6. A **cross-domain integration test** in CI edits it through operators together with another
   aspect, undoes the edit, and checks that the document and the world validate again
   (`tests/unit/test_entity.c` is the first).

## Ownership and lifetimes

The C code that implements these rules follows the coding standard in
[coding-standard.md](coding-standard.md) (SEI CERT C ([SEI CERT C (2016)](standards.md#sei-cert-c)) checks in CI, MISRA C ([MISRA C:2025](standards.md#misra-c)) as guidance).
Numbers from text (command lines, environment variables, preferences, resource IDs) are
parsed by one module, `src/io/parse_num.h`: the whole text must be a number in range, so
`10k` or `2x` is refused instead of becoming 10 or 2.

Numbers shown on screen go through one formatter, `src/io/si_units.h`, so every view writes
them the same way: SI prefixes, a space before the unit symbol, a real minus sign and
`× 10ⁿ` for powers of ten (ISO 80000-1 and the SI Brochure). `unit.units_on_screen` checks
that UI code doesn't bypass it.

Project files (`.hem`) are read and written by one module, `src/io/hemfile.h`: a container of
named chunks, each compressed with Zstandard ([RFC 8878](standards.md#zstd)) and checked by its SHA-256 digest ([FIPS 180-4](standards.md#sha2)), listed in a JSON
manifest (docs/hem-format.md). It knows nothing about projects; the layer above it decides which
chunks a project has. Every file it reads is untrusted input, with fixed limits and a fuzz
target, and it saves through a `.part` file that is flushed, read back and checked before it
replaces the old one, so a full disk or a crash never leaves a damaged project. The project
layer above it, `src/project/project.h`, decides what a project holds (the scene, the app's
settings and layout, later the run's state and recording) and is the one path through which
the app, `hem-cli` and the MCP server save and open projects. `hem-cli` and MCP runs record
a field plane through `src/project/recorder.c`, which compresses each frame on a worker
thread (`hem_file_encode`, thread-safe and apart from any writer) while the run goes on. The parameters of those actions
are option sets of the one schema (`op.project.save`, `op.project.open`), and the settings
and layout a project keeps are checked against theirs (`project.settings`, `project.layout`);
MCP's input schemas for `project_save` and `project_open` are made from those sets. A run's
state reaches a project as named parts (`src/io/run_state.h`): each solver (CPU, GPU, several
GPUs, particles on either) hands over every array that changes as it runs and takes them back
after checking every part against its own setup, so a refused resume changes nothing; the
world hands over its checkpoint. On the GPU, every sum that particles add to from many threads
at once (the current, and the heat they carry into metal) is kept in 64-bit fixed point with
integer atomics, so its value does not depend on the order the threads arrive in and a run
repeats, and resumes, bit for bit. Autosave and crash recovery use the platform layer's recovery
folder (`hem_path_recovery_dir`), process ids and directory listing (`src/platform/paths.h`):
each app session writes its own autosave beside a lock with its process id, and a start offers
the copies whose sessions are no longer running.

Field images are coloured by `src/io/slice_image.h`. Magnitudes default to viridis ([viridis (2015), cividis (Nuñez et al. 2018)](standards.md#colormaps)), and
cividis is offered too; both are perceptually uniform and readable with colour-vision
deficiency, which `unit.colormap_cvd` checks for every map and palette.

- The document (cJSON) is owned by whoever opened it: the app, or the MCP scene store.
  Operators borrow it for one call.
- `HemScene` owns everything parsed from the document. It is rebuilt from the document and never
  edited behind the document's back.
- `HemWorld` owns its GPU and CPU state and is built from a `HemScene`. Module configurations are
  parsed when modules are created, so the world keeps no pointer into the scene or the document.
  Either can change or be freed while a world runs.
- Process-wide state that starts lazily, such as the log clock behind `hem_clock_seconds`,
  starts through `hem_once` (`src/platform/thread.h`), so threads that use it first at the
  same time cannot race.
- Registries (operators, option sets, module kinds) are constant tables, and so are the
  material library's names (generated from `data/materials/library.json` at build time) and
  the CRC-32 and SHA-256 tables. Nothing in these paths is filled lazily or shared between instances: state
  that needs a lock lives in the object that owns it (an MCP server's send lock is the server's).

## Architecture description (ISO/IEC/IEEE 42010:2022)

The sections above explain the design for contributors. This section is the architecture
description: who has a stake in HEM, what concerns them, and the viewpoints and views that
answer those concerns. It follows the structure of ISO/IEC/IEEE 42010:2022 (stakeholders,
concerns, viewpoints, views, correspondences and decisions). Nobody certifies against it;
HEM claims no certification.

### Stakeholders and concerns

| Stakeholder | Main concerns |
| --- | --- |
| Engineers and scientists using the app | Correct physics; speed on their GPU; a UI they can learn and operate by keyboard; results they can export |
| AI agents and their operators (MCP) | Every feature reachable through tools; stable, self-describing schemas; safety limits; the same result as the app |
| Integrators using the C SDK | A stable ABI within 1.x; thread safety; no hidden global state |
| Automation users (`hem-cli`) | Scriptable runs; deterministic outputs; exit codes |
| Maintainers and contributors | Modularity; testability without a GPU; CI on three operating systems; clear ownership of data |
| Release and security reviewers | Supply chain (pinned dependencies, SBOM ([ECMA-424 2nd ed. (CycloneDX 1.7)](standards.md#cyclonedx)), provenance); memory safety; secure defaults for the MCP HTTP transport |
| Validation reviewers | Traceability from requirements to tests; documented references for every validation case |

### Viewpoints

| Viewpoint | Concerns it frames | Model kinds | View |
| --- | --- | --- | --- |
| Module | Modularity, dependencies, ownership | Component diagram, dependency rules | [Module view](#module-view) |
| Runtime and coupling | Correctness of coupled physics, time stepping, energy bookkeeping | Sequence diagram, data-flow rules | [Runtime view](#runtime-and-coupling-view) |
| GPU and deployment | Speed, portability, fall-back when there is no GPU | Deployment diagram | [GPU and deployment view](#gpu-and-deployment-view) |
| Interfaces | Parity between app, CLI, MCP and SDK; stability | Interface table | [Interface view](#interface-view) |
| Data | One home for each fact; validation | Entity-aspect table (above) | [Entities and aspects](#entities-and-aspects) |

### Module view

Arrows point from a module to what it uses. Nothing below `hem_core` knows about the app,
the CLI or MCP.

```mermaid
flowchart TB
  subgraph frontends["Front ends"]
    app["hem (app)<br/>src/app, src/platform"]
    cli["hem-cli<br/>src/cli"]
    mcp["hem-mcp<br/>src/mcp"]
    sdk["C SDK users<br/>include/hem"]
  end
  subgraph core["hem_core"]
    doc["document and operators<br/>src/doc"]
    schema["option schema<br/>src/schema"]
    scene["scene loader and checks<br/>src/scene"]
    world["world runtime<br/>src/world"]
    em["electromagnetics, PIC<br/>src/fdtd"]
    heat["heat<br/>src/heat"]
    ac["acoustics<br/>src/acoustics"]
    st["structures<br/>src/struct"]
    rb["rigid bodies<br/>src/rigid"]
    pt["particles<br/>src/particles"]
    fl["fluid flow<br/>src/fluid"]
    thermo["thermodynamic properties<br/>src/thermo"]
    num["GPU numerics<br/>src/numerics"]
    gpu["GPU context<br/>src/gpu"]
    io["I/O and units<br/>src/io"]
  end
  app --> doc
  mcp --> doc
  cli --> scene
  sdk --> scene
  app --> world
  mcp --> world
  cli --> world
  doc --> schema
  doc --> scene
  scene --> schema
  world --> scene
  world --> em
  world --> heat
  world --> ac
  world --> st
  world --> rb
  world --> pt
  world --> fl
  heat --> thermo
  fl --> thermo
  em --> num
  heat --> num
  ac --> num
  st --> num
  pt --> num
  fl --> num
  num --> gpu
  em --> gpu
  world --> io
```

Rules: a physics module depends on the world runtime's interfaces and the GPU numerics
library, never on another physics module (couplings go through the world's fields). Front
ends depend on `hem_core` only through its headers.

The app's platform layer (`src/platform/`) holds what differs between macOS, Windows and Linux:
paths, the file dialog, trackpad gestures, the macOS menu bar, and the system's accessibility
display settings (`os_prefs.c`: Reduce Transparency, Increase Contrast and Reduce Motion, read
from `NSWorkspace`, the registry and `SystemParametersInfo`, or `gsettings`), which decide
whether the app's glass is drawn solid and whether it moves (DESIGN.md, "OS preferences").

One part of it is in `hem_core`, since every front end runs solvers:

- **The run activity** (`activity.c`). While a run goes, HEM tells the operating system that
  the user is waiting for the work. On macOS this is an `NSProcessInfo` activity
  (`NSActivityUserInitiated | NSActivityIdleSystemSleepDisabled`): the process is not put into
  App Nap, its timers are not coalesced and the system does not fall asleep while idle (the
  display still may). On Windows it is a power request (`PowerRequestSystemRequired`); elsewhere
  nothing. The activity is counted, so overlapping runs share it, and it ends when the last run
  stops. It is held by the app while a run, a sweep, a world or the quick checks go; by `hem-cli`
  `run`, `world`, `sparams` and `validate`; by MCP jobs and `world_run` / `world_step`; and by
  `hem_solver_run`.

HEM's worker threads (the CPU solvers' pool, MCP jobs, the quick checks, the recorder) keep the
default scheduling class. Raising them to `QOS_CLASS_USER_INITIATED` on macOS was measured on an
Apple M3 Pro (Release build) and left out, since a speed change is kept only if it is faster.
With HEM in front, QoS on and off showed no difference. With HEM in the background at nice 10
and all 12 cores busy with a competing load (12 `yes` processes at nice 0), three alternating
runs each gave: the GPU demo, minimised, 96.7 steps/s with the raise and 96.3 without (+0.4 %,
within the run-to-run spread); the CPU reference solver 81.5 million cell updates per second
with the raise and 82.6 without (1.3 % slower with it).

### Runtime and coupling view

One world step, with modules on different time steps (sub-cycling). Every exchange goes
through named fields with units, so the world can check them and keep the energy budget.

```mermaid
sequenceDiagram
  participant FE as Front end (app, CLI, MCP)
  participant W as World runtime
  participant EM as EM module
  participant H as Heat module
  FE->>W: hem_world_step(dt_world)
  loop each EM sub-step
    W->>EM: step(dt_em)
    EM-->>W: loss density field (W/m³)
  end
  W->>W: coupling: average loss over the window
  W->>H: step(dt_heat) with the loss as a source
  H-->>W: temperature field (K)
  W->>EM: material update from temperature
  W-->>FE: time, energy budget, outputs
```

### GPU and deployment view

```mermaid
flowchart LR
  subgraph host["User's machine"]
    proc["hem, hem-cli or hem-mcp process"]
    wgpu["wgpu-native (WebGPU)"]
    proc --> wgpu
    wgpu --> metal["Metal (macOS)"]
    wgpu --> d3d["D3D12 (Windows)"]
    wgpu --> vk["Vulkan (Linux, Windows)"]
    proc --> cpu["CPU reference solvers<br/>(threads)"]
  end
  agent["MCP client"] -- "stdio or HTTP on 127.0.0.1" --> proc
```

The app's windows present through a WebGPU surface on each platform's window
(`src/platform/surface_glfw.c`: a `CAMetalLayer` on macOS, an `HWND` on Windows, X11 or
Wayland on Linux). While a window is resized, frames are drawn from GLFW's resize callbacks
inside the system's own event loop. On macOS the layer keeps old pixels at the top left
instead of stretching them, with its `contentsScale` kept equal to the window's backing
scale so frames show at their real size on Retina displays, and presents in step with the
window's edge during a live resize (DESIGN.md "Resizing a window").
`hem_glfw_surface_scales` reads both scales back for `--layout-out`, so the HiDPI checks
(docs/testing.md "HiDPI displays") can compare them. Full screen on macOS is the window's
own (`hem_glfw_toggle_native_fullscreen`, `toggleFullScreen:`; `hem_glfw_native_fullscreen`
reads the state back each frame), never a monitor video mode: a mode switch reconfigures
the displays and stalled the app for seconds (DESIGN.md, "Layout"). A menu held open, a window
moved or an open or save panel also runs the system's own loop: a timer that loop runs too
(`src/platform/modal_tick.c`: a CFRunLoop timer in the common modes on macOS, a window timer
on Windows) steps the solver and draws the frame while the frame loop is held, so a run never
waits for a menu (DESIGN.md "Frames during system loops").

Shaders are WGSL, compiled by wgpu-native for each backend; they must also compile through
D3D's FXC, so they never write a vector component at a run-time index. Every GPU solver has
a CPU reference, and CI compares them (`gpu.vs_cpu`), using a software adapter where the
runner has no GPU.

**Direct3D 12's shader compiler.** On Direct3D 12, wgpu translates WGSL to HLSL and compiles
it to bytecode with FXC (`d3dcompiler_47.dll`, part of Windows, shader model 5.1) or DXC (the
DirectX Shader Compiler, shader model 6). FXC takes far longer per pipeline and has no
16-bit floats, so the preview precision is off with it. (The subgroup reductions stay off on
D3D12 with either compiler: HLSL has no semantic for the `subgroup_id` and `num_subgroups`
built-ins they read, and DXC rejects wgpu 29's translation of them.) With DXC, D3D12 GPUs get
the 16-bit preview precision; Direct3D 12's software adapter (WARP) offers 16-bit floats too,
but HEM does not ask for them there (`open_device`, logged): WARP's 16-bit arithmetic is less
accurate than GPUs'. In `gpu.f16_preview`'s sphere the preview's probes were 3.1e-2 and its
DFT 2.1e-2 (relative) from the full precision on WARP, against 2.7e-3 and 1.6e-4 on an RTX 4090
under D3D12 with DXC and under Vulkan and on an Apple M3 Pro under Metal (the same digits on
all three), and 16-bit fields bring no speed on a CPU. HEM for Windows ships DXC's
`dxcompiler.dll` (cmake/Dxc.cmake: a pinned release checked against its SHA-256) beside `hem.exe`, `hem-cli.exe`, `hem-mcp.exe`, the tests and the SDK's
`hem.dll`, and `hem_gpu_create_instance` points wgpu at the copy beside the module that holds
the GPU code. Without that file wgpu picks a compiler itself: DXC from the search path if there
is one, else FXC; everything works, only slower. The log names the compiler in use
(`gpu: shaders compiled with DXC`), and `HEM_GPU_DX12_COMPILER=fxc` forces FXC to compare.
Shaders still compile through both.

Measured on an RTX 4090 under Windows (the GPU runner, docs/gpu-runner.md; Release build,
`ctest -L gpu`, 42 tests, one run each; FXC before, DXC after): the suite took 1481 s on D3D12
with FXC and 499 s with DXC, against 267 s and 284 s on Vulkan in the same runs.
`gpu.lagrangian`, which builds the particle and numerics pipelines for each of its many scenes,
went from 771 s to 83 s (Vulkan: 32 s and 28 s); `gpu.pic` from 105 s to 41 s, `gpu.reduce` from
8.7 s to 2.5 s, and the small validation cases from 4 to 8 s to 1 to 5 s each. The field
kernels' speed does not depend on the compiler (`bench_workloads` ran as fast on D3D12 as on
Vulkan before). D3D12 still takes about 1.8 times as long as Vulkan over the suite, mostly
in each test's fixed start-up (device and pipeline creation).

**Readbacks on unified memory.** Where CPU and GPU share one memory (Apple Silicon, other
integrated GPUs, software adapters) and wgpu-native offers mappable storage buffers
(`WGPUNativeFeature_MappablePrimaryBuffers`), the device asks for that feature
(`HemGpu.direct_read`, `src/gpu/gpu_context.c`) and the buffers the CPU reads (the FDTD
fields, probes, ports, DFT sums and packed slices, and the shared numerics' buffers that
heat, acoustics and the fluid solvers read) are created mappable. A synchronous read then
maps the buffer itself once the GPU is done with it, instead of copying into a staging
buffer first: field and slice reads, checkpoints and `.hem` saves. Reads the app makes while
the solver keeps running (probes, view statistics) still go through a staging buffer, since
a mapped buffer cannot be used by the next steps. Elsewhere (a discrete GPU, where mapping
would read over the bus) nothing changes. `HEM_GPU_DIRECT_READ=0` keeps the staging copy
everywhere, to compare. The data is the same bits either way (`gpu.readback`).

Measured on an Apple M3 Pro (Metal; Release build; `bench_gpu readback` on the 3.3-million-node
box after 20 steps, medians of repeated reads, three runs each way, alternating): reading all
of E and H (79 MB) took 15.1, 24.5 and 17.1 ms through the staging copy and 7.0, 19.8 and 8.5 ms
in place; a z or y slice 1.3 to 1.8 ms and 0.007 to 0.020 ms; an x slice (packed by a kernel
first) about 1.5 ms either way. The run state for a `.hem` save (`hem-cli run --save-project` with the state read timed,
the box) was read in 67, 70 and 74 ms and in 48, 56 and 63 ms; the whole save is dominated by
compression and did not change measurably. The field kernels kept their speed on the mappable
buffers (`bench_gpu box`: 211 steps/s both ways), and every digest was the same.

Workgroup shapes are tuned per GPU (`src/gpu/gpu_tune.c`, `src/fdtd/fdtd_tune.c`). The first
FDTD run on a hardware GPU (in the app: a worker thread at start, so nothing waits) times the
field updates in each candidate shape on a throw-away box and keeps the fastest when it beats
the built-in 8 x 8 x 4 by 3 % or more. The result
goes to `gpu-tuning.json` in the settings folder, under a key naming the adapter, vendor,
backend, driver and HEM version, so a new driver or a new HEM is timed again. The shapes only
regroup threads that each update their own node, so every shape gives bit-identical fields
(`gpu.vs_cpu`, `gpu.tune`). Software adapters keep the built-in shape. `HEM_GPU_TUNE=0` turns
tuning off, `force` tunes again on each start, and `HEM_FIELD_WG=x,y,z` sets a shape for
benchmarks. `hem-cli gpu-tune`, the MCP tool `gpu_tune` and Settings > Device show the shape
in use and tune again.

The fields stay in x-fastest order (`i + nx (j + ny k)`). A bricked layout (bricks of 4 x 4 x 4
to 32 x 4 x 4 nodes, each brick contiguous) was measured against it on an Apple M3 Pro with a
stand-alone Yee update of 7.1 M and 16.8 M nodes: the best brick ran at 91.5 steps/s against
93.3 for the x-fastest order with a 32 x 8 x 1 workgroup at 16.8 M nodes, and within 2 % at
7.1 M nodes, so it was not adopted.

The FDTD material indices are packed on the GPU (`src/fdtd/mat_pack.c`; docs/numerics.md
"Material indices on the GPU"): each node's six coefficient indices take 1, 2, 5 or 8 bits
each, as few as the scene's coefficient entries need, so a scene with up to four entries
(vacuum, PEC and two more) needs 26 bytes per node for its fields and indices instead of 32.
The kernels unpack them to the same words, so results are bit-identical (`gpu.mat_pack`;
every `bench_workloads` and `bench_gpu` digest unchanged). Measured on an Apple M3 Pro (Metal;
Release builds of this change and its base, alternated, `bench_workloads --repeat 5
fdtd_demo fdtd_large` and `bench_gpu rcs pw box plasma`, 10 to 15 rounds each, the machine busy
with other work: medians of the per-round ratio): `fdtd_large` (9.66 M nodes, two bits per
index) ran 4.9 % faster (93.6 against 97.9 steps/s by median), `fdtd_demo` 3.1 %, `box` 2.6 to
4.0 %, `rcs` and `pw` within their noise (-9 to +3 % and -1 to +2 % across two series). The
peak memory of `hem-cli run` on a 31.9 M-node scene with one dielectric fell from 1700 MB to
1350 MB.

The device asks for the subgroups feature where the adapter offers it (wgpu-native names it
as its own feature on Metal). Reduction shaders then compile with subgroup operations in place
of their workgroup-memory trees (`hem_gpu_shader_module`; docs/numerics.md "Subgroup
reductions"); `HEM_GPU_SUBGROUPS=0` keeps the trees.

### Interface view

| Interface | Audience | Stability | Defined in | Parity check |
| --- | --- | --- | --- | --- |
| C API and ABI | SDK integrators | Additive within 1.x; ABI checked | `include/hem/*.h` | `unit.api`, `unit.abi` |
| Scene format | Everyone | Schema version 1 only grows | [docs/scene-format.md](scene-format.md) | `unit.scene`, `unit.scene_v2` |
| Project files (`.hem`) | Everyone | Format 1.x only grows; every later HEM opens older files | [docs/hem-format.md](hem-format.md) | `unit.hemfile`, `fuzz.hemfile` |
| MCP tools | Agents | Tools and fields only added | [docs/mcp.md](mcp.md) | `unit.option_parity`, `unit.mcp*` |
| App UI | People | Follows [DESIGN.md](../DESIGN.md) | `src/app/` | `unit.option_parity`, `gui.*` |
| CLI | Scripts | Flags only added | `hem-cli --help` | `unit.cli_*`, `gpu.cli_*` |

### Correspondences and decisions

- The option schema is the single description behind the loader, the MCP tool schemas and the
  app's inspector; `unit.option_parity` is the correspondence check between the interface
  view and the data view.
- Requirements and their tests are traced in [docs/requirements.md](requirements.md); the
  test approach is in [docs/testing.md](testing.md).

| Decision | Reason | Alternatives considered |
| --- | --- | --- |
| C11 ([ISO/IEC 9899:2011 (C11)](standards.md#c-language)) (not C23) | MSVC, gcc and clang all compile it with warnings as errors; C23 support in MSVC is incomplete | C23, C++ |
| WebGPU through wgpu-native | One shader language and API for Metal, D3D12 and Vulkan | Vulkan only, CUDA |
| Immediate-mode UI (Nuklear) | Small, portable, no platform UI toolkit | Qt, native toolkits |
| Document as JSON with operators and merge-patch history | One undo for app, MCP and scripts; diffable | Custom binary model |
| Flow solvers as choices of one `fluid` module (`solver: lbm`, `projection` or `compressible`), one per region | The same geometry, materials, boundaries, heat, scalars, couplings, reports, Flow view and MCP tools whichever solver runs; regions with different solvers cross-check each other in one scene | A module per solver (each would repeat the boundaries, reports and UI) |
| Project files as a JSON manifest with Zstandard ([RFC 8878](standards.md#zstd)) chunks checked by SHA-256 ([FIPS 180-4](standards.md#sha2)) | One small, fast, BSD-licensed dependency; chunks stream, so a large file opens at once; the manifest is readable with ordinary tools | HDF5 (large library, own format rules), ZIP (no streaming of large members without extensions, weaker integrity), a custom format without compression |
