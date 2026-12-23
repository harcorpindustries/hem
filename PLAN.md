# HEM plan: a GPU world engine—physics, CAD, electronics, robotics, 3D content and film in one tool

HEM today is a GPU 3D FDTD electromagnetic simulator with charged particles (PIC, [Birdsall and Langdon](docs/standards.md#pic)), photon
detectors, far field ([IEEE Std 145-2025](docs/standards.md#far-field)) and RCS ([IEEE Std 686-2024](docs/standards.md#rcs)), S-parameters ([Kurokawa 1965](docs/standards.md#s-parameters)), a desktop app, a CLI, a C API and SDK, and an MCP ([MCP 2026-07-28](docs/standards.md#mcp))
server. This plan takes it beyond electromagnetics: heat and thermodynamics, acoustics, air
and water flow, structures, particle methods, chemistry and a real-world environment layer,
all running on the GPU and coupled in one scene. Alongside the physics, HEM grows a full design suite—parametric CAD, schematic and PCB design, integrated-circuit design, and 3D modelling, sculpting, texturing, rendering and animation—on the same document, so whatever is designed can be simulated without leaving the tool, and every feature is open to people in the app and to AI agents through MCP.

This is a living document: phases are delivered in order as pull requests, and each release
is recorded in [CHANGELOG.md](CHANGELOG.md).

## One universal tool (the architecture everything follows)

HEM is not a bundle of separate programs. CAD, electronics, robotics, 3D content, film, physics and the world layer are **views onto one shared model of the world**, and every feature works with every other one by construction:

- **One object, many aspects.** An object is a single entity that can carry any combination of aspects: shape (B-rep, mesh, curves, SDF, voxels—converted on demand and kept in sync), material (appearance *and* physical properties in one asset), physics participation (which modules see it and how), electrical role (a net, a component, a board), mechanical role (a part, a joint, a body), animation (any property over time), manufacturing data (tolerances, process, toolpaths, print settings), metadata. Adding an aspect never means exporting to another tool. A modelled character can be 3D-printed; a CAD bracket can be sculpted, textured, rendered and simulated; a PCB is also a CAD body in its enclosure and a heat source in a thermal run.
- **One document, one graph.** Everything lives in one document with one dependency graph: change a sketch dimension and the part, its drawing, the board outline that references it, the simulation mesh, the render and the animation that uses it all update. Links across domains are ordinary references between entities, not file exchanges.
- **One time axis.** Animation time, simulation time and video timeline time are the same clock (with explicit mappings when a simulation runs faster or slower than playback). A keyframed robot arm, its simulated dynamics, its motor currents and the film shot of it all play back together and scrub together.
- **One node system.** Geometry, shading, compositing, controllers, simulation set-ups and data processing are all node graphs in one engine with shared node types, so a simulation result can drive a shader, a sensor reading can drive animation, and a geometry node can generate a PCB pattern or a lattice for printing.
- **One selection, one inspector, one set of units and tools.** Selecting something in any editor selects it everywhere (viewport, outliner, schematic, board, timeline, drawing). The inspector shows all of its aspects in sections. Transform, snap, measure, constraint and unit handling are shared by every editor.
- **One viewport and renderer.** The same viewport shows CAD bodies, meshes, boards, robots, terrain and live simulation fields together; the same renderer makes engineering images, product shots and film frames.
- **One material and asset system.** One library holds materials, parts, components, rigs, environments, brushes and presets, each usable in any context.
- **One command system, one undo, one MCP.** Every action in every domain is an operator; undo, macros, scripting, plugins and MCP work identically everywhere, and an agent can chain steps across domains in one transaction.
- **Workspaces are only layouts.** "Model", "Board", "Animate" or "Simulate" are arrangements of editors over the same document, never separate modes that lock data away.
- **Engineering models in every domain.** In every field (electronics, chips, heat and flow, acoustics, optics, structures, chemistry, the world layer and content), engineering knowledge is captured as generators that create a design from requirements, check it with HEM's own physics and regenerate it; they use the same node graphs, scripts, operator registry and MCP everywhere (owner decision, 2026-12-20; Phase C15, "Engineering models in every domain").
- **One design, every physics.** One design is reasoned about across every physics and discipline at once: couplings are wired where physics interact, every module speaks the same named fields, generators and optimisers span domains, and lifecycle, cost and carbon sit beside performance (owner decision, 2026-12-20; Phase 13b).

**Rule: every phase ships integrated.** Each phase states its integration points with the rest of HEM (which aspects it adds to objects, which nodes, which operators, which fields it reads and writes) and adds at least one **cross-domain integration test** to CI—for example: sketch a heatsink in CAD → place it on a PCB → run a thermal simulation with the board's real power map → render it with the simulated temperature as a colour → animate a camera move → export a 3D print; or sculpt a character → rig and animate it → simulate its cloth and hair with the physics modules → film it with a physical camera → edit, grade and deliver the shot.

## How this plan is organised

- **Foundations**: Phase 0 (GPU speed), Phase 1 (multiphysics core) and Phase C0 (the one document model, operators, workspaces), designed together as one core so the universal-tool architecture above holds from the first line.
- **Physics**: Phases 2–8e (heat, acoustics, fluids, structures, particles, environments and celestial bodies, chemistry, gravity, optics, quantum to subatomic).
- **Platform**: Phases 9–14 (scale, scale on modest hardware (9b), geometry, data, visualisation and UI, the HEM experience (12b), future-ready foundations (12c), modular, fast and reliable (12d), optimised by use (12e), Apple Silicon speed (12f), automation and MCP, cross-domain design (13b), quality and security, documentation (14b), standards kept by people and agents (14c)).
- **Design suite (Part C)**: Phases C1–C15 (CAD, electronics, harnesses (C5b), components and
  supply chain (C5c), integrated-circuit design and multiscale device simulation from atoms to
  the packaged chip (C5d), 3D content creation, rendering, animation, VFX, compositing, assets,
  collaboration, release and requirements (C14b), sharing and access (C14c), algorithmic and
  computational design (C15)).
- **Robotics (Part D)**: Phases D1–D3 (robot modelling and dynamics, physically simulated sensors, control, planning, autonomy and learning).
- **Film, video and media (Part E)**: Phases E1–E4 (characters, film production pipeline, professional video editing, 2D and print).
- **Plugin platform (Part F)**: Phases F1–F2 (stable SDK for third-party developers, safety, distribution, tooling).
- **Releases**: Phase 15.

## Requirements and traceability

Each phase lists the IDs of the requirements it states; [docs/requirements.md](docs/requirements.md)
gives each one as a "shall" statement with how it is verified and the tests that do it
(ISO/IEC/IEEE 29148 ([ISO/IEC/IEEE 29148:2018](docs/standards.md#iso-29148))). CI
(`tools/check_traceability.py`) checks that every ID there appears in this plan and every
named test exists. Requirements that come from shipped features or from project rules rather
than from a phase:

- DESIGN.md: REQ-UI-001.
- Shipped: REQ-CLI-001, REQ-CLI-002, REQ-EM-003, REQ-EM-004, REQ-EM-005, REQ-EM-006, REQ-EM-007, REQ-EM-008, REQ-MCP-003, REQ-PIC-001, REQ-PIC-003, REQ-PLT-001, REQ-SCN-002, REQ-SCN-003.
- Shipped (v1.0): REQ-EM-001, REQ-EM-002.
- UI/MCP parity rule: REQ-MCP-001, REQ-OPT-001.

## The range HEM is planned to cover

- **Scale**: from quantum states, atoms and particles, through a single point, a tiny part or a circuit, to machines, buildings and superstructures (bridges, towers, space stations), planets, orbits, star systems and the large-scale universe.
- **Input**: any 2D drawing, SVG or vector file, photo or scan, CAD file, mesh, circuit design, robot description, footage or audio can be brought in and used for design or simulation (Phase C13b and C13).
- **Documenting**: associative engineering drawings and blueprints to international standards (Phase C3b), from a single part to a full plant.
- **Making**: from a low-poly prop to high-poly characters and machines, from a sketch to a manufactured part, a 3D print, a solder-paste or spray stencil, a circuit board, a chip's mask set, or a working robot.
- **Telling**: from a single render to a physically accurate film, edited, graded, mixed and delivered in HEM.
- **Extending**: any developer can add physics, tools, formats, effects or editors as plugins, and everything they add is open to people and to AI agents alike.

## What "world engine" means here

1. **A multiphysics core**: one world, many physics modules (EM, heat, fluids, acoustics, structures, particles, chemistry…) on GPU grids, coupled to each other.
2. **An environment layer**: real terrain, buildings, atmosphere, weather, sun, oceans—so the engine can simulate a piece of the real world (weather changes the air's refractive index, which bends and ducts radio waves, so the environment matters for EM propagation).
3. **Any environment, any scale**: nothing about Earth is hard-coded. Gravity, atmosphere, surface, radiation, magnetic field, day length and terrain all come from an environment description, so a scene can be on Earth, Mars, the Moon, Titan, in orbit, in deep space, inside a vacuum chamber, or on a fully custom world. Scale runs from quantum states and atoms up to planets and orbits, through a set of solvers each valid in its own range, coupled across scales (Phase 8e and the multiscale framework in Phase 1).
4. **A design suite on the same document**: everything a CAD tool, an electronics design tool and a 3D animation and design tool offer (Part C), sharing one data model, one undo history, one file and one MCP surface with the physics.
5. **Two speeds of use**: *accurate* (validated engineering results) and *interactive* (coarser, real-time preview of the same scene). Same scene, same code, different resolution and tolerances.

Ground rules: pure C11 ([ISO/IEC 9899:2011 (C11)](docs/standards.md#c-language)) + wgpu-native + WGSL; every build and test runs on GitHub Actions; GitHub Flow, Conventional Commits ([Conventional Commits 1.0.0](docs/standards.md#conventional-commits)), squash merges, SemVer ([Semantic Versioning 2.0.0](docs/standards.md#semver)); DESIGN.md kept in sync with the UI; every physics module is validated against analytical or published reference results before it ships.

**Rule: feature-rich, not minimal.** Every area in this plan is built to the depth of a professional dedicated tool in that field, not a demo: each phase lists its full feature set, and a phase is done only when that set is complete, validated where it has a correct answer, documented and reachable from the app and MCP. Increments ship early, but the bar for "done" is the professional bar.

**Rule: humans and agents edit everything.** Every option of every physics module, design feature, material, coupling, region, solver setting, output and view is editable both in the app (by people) and through the MCP server (by AI agents), in the same release. The MCP server is never a subset of the app or the C API. Each module describes its options once, in a declarative **option schema** (name, type, unit, range, default, description, which physics it belongs to); the app's editors, the MCP tools, the scene-format docs and validation are all generated from that one description, and a CI check fails if any scene key is missing from the app or from MCP.

---

## Phase 0—GPU speed (in progress)

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-EM-009, REQ-EM-010, REQ-PLT-002, REQ-UI-005.

| # | Item | What | Done when |
| --- | --- | --- | --- |
| 0.1 | Dispatch fusion | Fold the one-thread `advance_step` and the source/probe passes into neighbouring kernels in `shaders/fdtd.wgsl` / `src/fdtd/fdtd_gpu.c` | Fewer dispatches per step, bit-identical results |
| 0.2 | DFT decimation | Frequency monitors accumulate every N steps; N from the excitation's real bandwidth (not just monitor frequencies, to avoid aliasing) with a safety margin; scene `"dft_decimation": "auto" \| N` | All validations inside existing tolerances; N=1 vs auto compared in CI |
| 0.3 | Shared-memory tiling | `update_h`/`update_e` load a tile + halo into workgroup memory; switch `HEM_GPU_TILING` | Kept on only if faster; bit-identical |
| 0.4 | Multi-GPU | Split the grid across several GPUs with deep halos (exchange every k steps); `--gpus`, `HEM_GPUS` | Bit-identical to one GPU in CI (two logical devices on lavapipe). Helps only on machines with >1 GPU |

Phase 0.4's domain decomposition is reused by every later module (it is the start of the scaling layer, Phase 9).

The electromagnetic validations (today's and every later EM feature) follow the procedure of [IEEE Std 1597.1-2022](docs/standards.md#cem-validation), with FSV for curve comparisons, use IEEE Std 1597.2-2010 as a catalogue of canonical problems, and use the code-verification tests of [IEC/IEEE 62704-1:2026](docs/standards.md#sar) where they fit; see Phase 14.

---

## Phase 1—Multiphysics core (the foundation; no new physics yet)

Goal: turn "the FDTD solver" into "EM module #1 inside a world", with **no behaviour change**—every existing test must stay bit-identical.

### 1.1 World, regions, grids

- **World**: time, global units (SI), coordinate frame, list of regions, modules, couplings, outputs.
- **Region**: a box (later: any shape) with its own grid. Each module runs on its own region/grid because physics need different resolution (EM: λ/20; heat: millimetres to metres; fluid: boundary-layer driven).
- **Grid kinds** (added over time, one interface): uniform Cartesian (today) → graded/non-uniform Cartesian → block-structured AMR (Phase 9) → sparse bricks for huge mostly empty worlds (Phase 9). Staggering (cell centre, faces, edges, nodes) is declared per field.

### 1.1b Scales, units and reference frames

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-WLD-003, REQ-WLD-004.

- **Reference frames as a tree**: inertial/celestial frame → body-fixed frame (a planet or moon, rotating) → local surface frame (East-North-Up) → region → object. Every region and object lives in one frame; transforms are exact and time-dependent (orbits, rotation).
- **Positions in double precision on the CPU and relative to a local origin on the GPU** (floating origin), so a millimetre-scale part on a planet or a spacecraft in orbit keeps full f32 accuracy where the physics runs.
- **Per-module non-dimensionalisation**: each module chooses its own length/time/energy scales (Ångström and femtoseconds for atoms, metres and seconds for rooms, kilometres and hours for weather, astronomical units and days for orbits) so values stay well inside f32 range; conversion happens only at coupling and output.
- **Scale handoff (multiscale coupling)**: a finer-scale module produces parameters or fields for a coarser one and vice versa: quantum/atomistic → material properties (permittivity ([IEC 80000-6:2022](docs/standards.md#em-quantities)), conductivity, elastic constants, reaction rates) → continuum solvers → environment. Handoffs are explicit couplings with recorded provenance and validity ranges, never silent.

### 1.2 Field registry

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-WLD-001, REQ-WLD-005.

- Every quantity is a named, typed field: `name`, unit, location (centre/face/edge/node), component count, owner module, GPU buffer, optional CPU mirror.
- Examples: `em.E`, `em.H`, `em.loss_density` (W/m³), `heat.T` (K), `fluid.u` (m/s), `fluid.p` (Pa), `fluid.rho`, `struct.u` (displacement), `species.Y[k]`.
- Modules declare what they **provide** and **require**; the world checks units and wires them at setup (clear error if something required is missing).

### 1.3 Module interface (internal C vtable first, public plugin SDK later)

`create / validate(scene) / setup(gpu) / stable_dt() / advance(t, dt) / provide(field) / accept(field) / checkpoint / restore / destroy`, plus info (memory, cost per step, fields). EM is wrapped first (`src/fdtd/*` behind `src/world/module_em.c`); PIC and photons stay inside EM.

### 1.4 Coupler and multi-rate scheduler (the hard part)

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-WLD-001, REQ-WLD-006, REQ-WLD-007, REQ-WLD-008.

Physics run on wildly different time scales: EM steps are femto- to picoseconds; acoustics microseconds; fluids milliseconds; heat seconds to hours. They cannot all step together. Strategies, chosen per coupling:

- **Time-averaged one-way** (EM → heat): run EM to steady state, take the cycle-averaged loss density from the DFT (`½σ|E|² + ½ωε''|E|²`), feed it to heat as a source for seconds of simulated time.
- **Quasi-static iteration** (EM ⇄ heat): when temperature changes materials (ε(T), σ(T)) by more than a threshold, re-run EM to steady state with the new materials, then continue heat. Converges in a few loops for microwave heating, RF ablation, antenna self-heating.
- **Sub-cycling** (similar rates, for example, fluid ⇄ acoustics, fluid ⇄ heat): the faster module takes n small steps per big step; exchange at the big step.
- **Implicit coupling** (stiff two-way, for example, conjugate heat transfer fluid ⇄ solid): iterate the exchange within a step until the interface flux converges (Picard, later Aitken relaxation).
- **Field transfer between grids**: conservative (volume-weighted) for sources and fluxes so energy is conserved; trilinear for state values; mismatched staggering handled in one GPU transfer kernel library.
- **Energy bookkeeping**: every coupling reports energy sent and received per exchange; a world-level budget shows leaks (a built-in check, also used in tests).
- **Couplings found, not only declared**: when modules share an object, the coupler wires the couplings the field registry shows and proposes the ones whose effect depends on size, with an estimate (Phase 13b item 13b.1).

### 1.5 Materials v2

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-OPT-002.

- One material = property groups, each optional: **electromagnetic** (today's ε, μ, σ, poles), **thermal** (k, cp, ρ, emissivity ([ISO 80000-7:2019](docs/standards.md#emissivity)), absorptivity, transmissivity), **fluid** (μ viscosity, equation of state, surface tension), **mechanical** (E, ν, α thermal expansion, yield, damping), **acoustic** (c, ρ, attenuation), **phase change** (melt/boil temperatures, latent heats), **chemical** (species, reactions).
- Any property can be a constant, a table vs temperature (piecewise linear), or later a function of other fields. GPU kernels read per-material tables; temperature-dependent properties are re-evaluated when T changes past a threshold.
- **Material library**: built-in common materials (air, water, copper, aluminium, steel, FR-4, glass, concrete, soil, tissue types…) with every value's source recorded; user libraries as JSON ([RFC 8259](docs/standards.md#json)) files; editor in the UI.
- API keeps `HemMaterial` (it has `reserved[8]` for 1.x) and adds a parallel `HemMaterialPhysics` so nothing breaks.

### 1.6 Scene format v2

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-SCN-001.

- `schema_version: 2` adds `world`, `regions`, `physics` (one section per module), `couplings`, `materials` (v2), `outputs`. Version 1 files keep loading (upgraded internally to an EM-only world); EM-only scenes still save as v1 so older HEM versions open them.
- Same limits/validation discipline as today (`HEM_MAX_*`, non-finite rejected), per module and for total memory.

### 1.7 API v2 (additive, stays 1.x)

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-API-001, REQ-API-002.

- Keep every `hem_solver_*` call (wrapped over the EM module).
- Add `hem_world_*`: create/destroy, step/run with progress, list modules and fields, `hem_field_read` (whole/slice/probe), per-module result calls through a generic named-results interface, checkpoint/restore, energy budget.
- Version 2.0.0 only if something truly must break; the plan avoids that.

### 1.8 Checkpoint / restart

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-WLD-002.

Long multiphysics runs (hours) need it: every module serialises its GPU state; world writes one checkpoint file (chunked, compressed, checksummed, versioned); resume from CLI/GUI/MCP; also used for "branching" what-if runs.

### 1.9 Shared GPU numerics library (`src/numerics/`)

Needed by most later modules, built once and tested once:

- Reductions/scans (extend `src/fdtd/gpu_reduce.c`), radix sort (particles, binning), stream compaction.
- **Linear solvers on GPU**: Jacobi/Chebyshev smoothers, conjugate gradient, BiCGStab, **geometric multigrid** (Poisson for pressure, electrostatics, implicit heat). Matrix-free stencils.
- GPU FFT (3D, for spectral solvers, convolution, and fast Poisson on periodic boxes).
- Interpolation/transfer kernels, stencil helpers, random numbers (counter-based, deterministic).
- **Precision strategy** (the user's decision, confirmed with v1.12.0):
  - **32-bit floats are the default** ([IEEE 754-2019](docs/standards.md#ieee-754) binary32),
    with 32-bit indices. WGSL has no 64-bit float type; Apple GPUs have no 64-bit float
    hardware; consumer GPUs run 64-bit floats at 1/16 to 1/64 of the 32-bit rate; and in these
    solvers the discretisation error is far larger than round-off, so 64-bit storage would cost
    speed and memory without making results more accurate.
  - **Where round-off does matter**: store *deviations* where absolute values swamp increments
    (temperature as T − T₀, pressure as p − p₀, LBM distributions as f − f_eq(ρ₀)); compensated
    (Kahan) sums for long accumulations; optional double-float (two f32) for sensitive
    reductions.
  - **16-bit storage only as the opt-in preview mode** (`solver.precision: "preview"`, shipped in
    v1.12.0): never the default, never for results or validation, and it refuses what it cannot
    do accurately: scenes it has no accuracy test for run at full precision with a warning.
  - **If a validation case ever needs more**, that step alone gets mixed precision (a wider
    format only in that step), never the whole solver.

Exit criteria for Phase 1: all v1 tests bit-identical; a dummy second module (for example, a "decay" field) couples to EM in a test; checkpoint/restore bit-identical; energy budget test.

---

## Phase 2—Heat transfer & thermodynamics (first new physics)

### 2.1 Conduction

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-HEAT-001.

- ρ cp ∂T/∂t = ∇·(k∇T) + Q on a Cartesian grid, anisotropic k allowed, material interfaces with harmonic-mean conductivity.
- Time stepping: explicit (simple, small dt) **and** implicit (backward Euler / Crank–Nicolson with the GPU multigrid/CG) for the long time scales heat needs. Steady-state solve option.
- Boundary conditions: fixed T, fixed flux, convection h(T − T∞), radiation εσ(T⁴ − T∞⁴), symmetry, periodic, contact resistance between parts.

### 2.2 Sources and couplings

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-HEAT-004.

- EM → heat (absorbed power from Phase 1.4), PIC → heat (particles hitting walls deposit energy), volumetric/surface heat sources, later fluid ⇄ heat (Phase 4) and chemistry (Phase 8).
- Heat → EM: temperature-dependent ε, σ (quasi-static loop).

### 2.3 Radiation heat transfer

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-HEAT-003.

- Surface-to-surface with view factors (GPU ray-cast hemicube or Monte Carlo) for enclosures; participating media later via P1 approximation or discrete ordinates; solar load from the environment layer (Phase 7).

### 2.4 Phase change

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-HEAT-003.

- Enthalpy method (melting/solidification) with latent heat; mushy zone; later evaporation/condensation coupled to fluids.

### 2.5 Thermodynamics

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-TH-001.

- Equations of state: ideal gas, Peng–Robinson ([Peng and Robinson 1976](docs/standards.md#peng-robinson)) real gas, incompressible liquids, tabulated (water/steam tables from IAPWS formulations).
- Moist air & psychrometrics ([ASHRAE Fundamentals ch. 1](docs/standards.md#psychrometrics)) (humidity, dew point, latent loads)—needed by the atmosphere layer and HVAC-style scenes.
- Thermodynamic properties as functions for fluids & chemistry modules.

### 2.6 Validation

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-HEAT-001, REQ-HEAT-002.

1D slab transient vs analytical (erfc), steady 3D conduction vs analytical, contact resistance, radiation between parallel plates/concentric spheres, Stefan problem for melting, microwave heating of a lossy slab (coupled EM→heat vs analytic absorbed power + heat equation), energy conservation to machine-level tolerance.

Standards followed: [ASME V&V 20-2009 (R2021)](docs/standards.md#vv-20) for code verification, solution verification and validation (E ± u_val), its supplement ASME VVUQ ([ASME VVUQ 1-2022](docs/standards.md#vv-terminology)) 20.1-2024 for multivariate comparisons, and the grid convergence index of [Celik et al. 2008](docs/standards.md#gci); water and steam against [IAPWS R7-97(2012)](docs/standards.md#iapws-if97) (IF97), [IAPWS R6-95(2018)](docs/standards.md#iapws-95) (IAPWS-95) and [IAPWS R14-08(2011)](docs/standards.md#ice-sublimation) (ice); moist air against [ASHRAE Handbook Fundamentals 2025, ch. 1](docs/standards.md#psychrometrics); σ from [CODATA 2022](docs/standards.md#stefan-boltzmann); quantities and units per [ISO 80000-5:2019](docs/standards.md#thermodynamic-quantities).

---

## Phase 3—Acoustics (cheap win, reuses the FDTD machinery)

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-AC-001, REQ-AC-002.

- Linear acoustics on a staggered pressure–velocity grid: the equations have the same shape as EM's Yee scheme, so the kernels, CPML ([Roden and Gedney 2000](docs/standards.md#cpml)), sources, probes, DFT monitors and far-field code are reused.
- Materials: c, ρ, attenuation (frequency-dependent via relaxation, same as EM poles); boundaries: rigid, soft, impedance (absorbers), CPML.
- Sources: monopoles, pistons, imported signals (WAV, [RIFF WAVE 1991](docs/standards.md#wav)); outputs: SPL ([ISO 1683:2015](docs/standards.md#sound-pressure-level)) maps, impulse responses, room acoustics (RT60, [ISO 3382-1:2009](docs/standards.md#reverberation-time)), auralisation (write WAV at a listener).
- Couplings: structure ⇄ acoustics (Phase 5), fluid → acoustics (aeroacoustics via Lighthill/FW-H source terms from Phase 4), heat → acoustics (c(T)).
- Validation: point source in free space vs analytic, rectangular room modes, plane-wave reflection from an impedance wall, Helmholtz resonator.
- Standards followed: [ISO 3382-1:2009](docs/standards.md#reverberation-time) and ISO 3382-2:2008 (room-acoustic parameters from impulse responses), [IEC 61260-1:2014](docs/standards.md#octave-bands) (octave and fractional-octave filters), [ISO 266:1997](docs/standards.md#preferred-frequencies) (band labels), [ISO 9613-1:1993](docs/standards.md#air-absorption) and ISO 9613-2:2024 (air absorption and outdoor propagation), [ISO 354:2003](docs/standards.md#sound-absorption) (absorption coefficients), [ISO 1683:2015](docs/standards.md#sound-pressure-level) (reference values), [ISO 80000-8:2020](docs/standards.md#acoustic-quantities) (quantities); V&V per ASME V&V 20-2009 (R2021).

---

## Phase 4—Fluids ("air", water and more)

### 4.1 Lattice Boltzmann (primary solver—best GPU fit)

- D3Q19 / D3Q27, cumulant or regularised collision for stability, local and explicit: the same voxel-grid style as FDTD, scales to billions of cells.
- Turbulence: LES (Smagorinsky, WALE) built into the collision.
- Boundaries: bounce-back walls, interpolated curved walls, velocity/pressure inlets/outlets, moving walls, periodic, wall functions for high Reynolds numbers.
- Thermal: coupled advection–diffusion for T (double-distribution or finite-difference), Boussinesq buoyancy for natural convection, conjugate heat transfer with solids (Phase 2).
- Multiphase/free surface: free-surface LBM (volume-of-fluid style) for water; Shan–Chen for simple multiphase.

### 4.2 Incompressible Navier–Stokes (finite volume on a MAC grid)

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-FLD-001, REQ-FLD-002, REQ-FLD-003, REQ-FLD-004.

- Projection method with the GPU multigrid pressure solve. Better than LBM for low-Mach, low-speed, very viscous or long-time problems; second solver for cross-checking LBM.

### 4.3 Compressible flow

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-FLD-005, REQ-FLD-006.

- Finite-volume Euler/Navier–Stokes with HLLC fluxes ([Toro 2009](docs/standards.md#compressible-flow)), MUSCL/WENO reconstruction, SSP Runge–Kutta: shocks, blasts, high-speed air, supersonic flow, nozzles. Uses the thermodynamics EOS (Phase 2.5).

### 4.4 Species and scalars

- Passive scalars (smoke, pollutants, humidity) advected by any fluid solver; diffusion; sources; feeds chemistry (Phase 8).

### 4.5 Couplings

Fluid ⇄ heat (conjugate), fluid → acoustics, fluid ⇄ structures (Phase 5, FSI), fluid ⇄ particles (drag on DEM ([Cundall and Strack 1979](docs/standards.md#dem))/SPH ([Monaghan 2005](docs/standards.md#sph))/droplets), fluid → EM (plasma flows / ionised air refractive index, weather refractivity in Phase 7).

### 4.6 Validation

Poiseuille & Couette (analytic), lid-driven cavity (Ghia et al. 1982), flow past a cylinder (Strouhal ≈ 0.16–0.21 for Re 100–200, drag coefficient), natural convection in a square cavity (de Vahl Davis 1983), Rayleigh–Bénard onset (Ra ≈ 1708), Sod shock tube (compressible, exact Riemann solution), turbulent channel vs DNS data (Moser, Kim & Mansour) for LES, dam break ([Martin and Moyce 1952](docs/standards.md#dam-break)) (free surface) vs experiments.

Standards followed: ASME V&V 20-2009 (R2021) with ASME VVUQ 20.1-2024 and the GCI of Celik et al. 2008 (see [ASME V&V 20](docs/standards.md#vv-20)); the classic benchmarks above plus Schäfer–Turek (1996) flow around a cylinder and the NASA Turbulence Modeling Resource cases ([fluid benchmarks](docs/standards.md#fluid-benchmarks)); fluid properties against NIST REFPROP and the Chemistry WebBook ([NIST SRD](docs/standards.md#nist-data)).

---

## Phase 5—Structural mechanics & bodies

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-ST-001, REQ-ST-002, REQ-ST-003, REQ-ST-004, REQ-ST-005, REQ-ST-006, REQ-ST-007, REQ-RB-001, REQ-RB-002, REQ-RB-003, REQ-RB-004, REQ-RB-005, REQ-RB-006, REQ-RB-007.

- **Elastic waves** (elastodynamics) on a staggered velocity–stress grid ([Virieux 1986](docs/standards.md#velocity-stress))—again Yee-like; seismic and ultrasonic waves, attenuation.
- **Statics & slow deformation**: voxel finite elements solved matrix-free with GPU CG/multigrid (works directly on the voxelised scene, no meshing).
- **Thermal stress**: temperature from Phase 2 → expansion → stress/deformation; deformation → geometry update for EM (antenna detuning when hot).
- **Rigid-body dynamics**: bodies with mass/inertia, contacts, joints; driven by fluid forces/pressure or EM forces (Lorentz/Maxwell stress).
- **Fluid–structure interaction** (later): immersed boundary with LBM.
- Nonlinear materials (plasticity), fracture: later, via MPM ([Sulsky et al. 1994](docs/standards.md#mpm)) (Phase 6).
- **Large structures and superstructures**: beams, shells and cables at building, bridge, tower, dam, ship, aircraft and space-station scale (structural elements on top of the voxel solver, sparse/AMR grids from Phase 9), wind and seismic loading from the fluid and elastic-wave modules, buckling, modal and fatigue analysis, construction sequencing.
- **Simulation in the design**: a part or assembly from Part C is a structural scene with no
  export; mates and fasteners become connections automatically (bonded, contact with friction,
  bolted with pre-load, pinned, sliding); parts can be marked rigid to save time; results include
  safety factor against the material's yield and fatigue limits, probes, and a results table
  across configurations and versions that runs in the background (Phase 12b item 7).
- Validation: cantilever deflection (beam theory), Lamb's problem ([Lamb 1904](docs/standards.md#lamb-problem)), plate modes, thermal expansion of a bar, rigid pendulum/projectile.
- Standards followed: [ASME V&V 10-2019](docs/standards.md#vv-10) (with ASME V&V 10.1-2012 as the worked example) and the [NAFEMS benchmarks](docs/standards.md#nafems); for any medical-device use, [ASME V&V 40-2018](docs/standards.md#vv-40).

---

## Phase 6—Particle methods (beyond today's PIC)

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-PIC-002, REQ-PIC-004, REQ-PIC-005, REQ-PIC-006, REQ-PIC-007, REQ-PART-001, REQ-PART-002, REQ-PART-003, REQ-PART-004, REQ-PART-010, REQ-PART-011, REQ-PART-012, REQ-PART-013, REQ-PART-014, REQ-PART-015, REQ-PART-020, REQ-PART-021, REQ-PART-022, REQ-PART-023, REQ-PART-024, REQ-PART-025, REQ-PART-026, REQ-PART-027, REQ-PART-028, REQ-PART-029, REQ-PART-030, REQ-PART-031, REQ-PART-032, REQ-PART-033, REQ-PART-034, REQ-PART-035, REQ-PART-036, REQ-PART-037, REQ-PART-038, REQ-PART-039, REQ-PART-040, REQ-PART-041, REQ-PART-042, REQ-PART-043, REQ-PART-044, REQ-PART-045, REQ-PART-046, REQ-PART-047, REQ-PART-048, REQ-PART-049.

- **PIC upgrades**: Monte Carlo collisions ([Vahedi and Surendra 1995](docs/standards.md#mcc)) (electron–neutral, ion–neutral), ionisation/excitation → gas discharges and plasma breakdown; secondary emission; coupling to fluid neutral gas and heat.
- **DEM** granular (sand, powders) with GPU neighbour search (sorted cells); fluid drag.
- **SPH** for splashing liquids where grids struggle.
- **MPM** (material point method): snow, soil, fracture, large deformation.
- **Lagrangian tracers/droplets/aerosols** in fluids (sprays, pollution, rain).
- Shared: GPU sort/bin from Phase 1.9, deterministic RNG, one particle renderer.
- Validation: two-stream instability growth rate, Paschen ([Paschen 1889, Lieberman and Lichtenberg 2005](docs/standards.md#paschen)) breakdown curve, granular angle of repose ([ISO 4324:1977](docs/standards.md#angle-of-repose)), SPH dam break, MPM sand column collapse ([Lube et al. 2005](docs/standards.md#column-collapse)) vs experiments, Stokes drag ([Stokes 1851, Schiller and Naumann 1933](docs/standards.md#stokes-drag)) settling velocity.
- Standards followed: ASME V&V 20-2009 (R2021) for verification and validation uncertainty; particle-field results compared with FSV per [IEEE Std 1597.1-2022](docs/standards.md#cem-validation) where the output is a curve; gas properties and cross-sections from NIST data.

### 6.0 Design (one store, one sort, one renderer)

The design note is [docs/physics/particles.md](docs/physics/particles.md). In short:

- **Two homes, one set of tools.** Charged particles stay inside the electromagnetic solver (`src/fdtd/pic*`, the `particles` world module), because their push is interleaved with the Yee update. Every other particle method lives in one new world module kind, `lagrangian` (`src/particles/`), whose **species** each pick a method: `tracer`, `droplet` (inertial, with drag), `dem`, `sph` or `mpm`. Species of one module share one store, one sort and one neighbour search, so grains, droplets and fluid particles in one module can touch each other.
- **Storage**: structure of arrays in binary32 ([IEEE 754-2019](docs/standards.md#ieee-754)), positions relative to the region's origin (the floating origin of Phase 1.1b), 32-bit ids and indices (the f32 / 32-bit default). Per particle: position, velocity, species, a unique id (which keys the random numbers), and method fields in side arrays (radius and angular velocity for DEM, density and pressure for SPH, deformation gradient and affine matrix for MPM).
- **Sort and bin**: particles sorted by cell key every step with a stable radix sort built on the Phase 1.9 scan (`hem_gpu_num_scan_u32`), cell ranges from the sorted keys, neighbours from the 27 surrounding cells. The CPU reference and the GPU give the same permutation bit for bit.
- **Random numbers**: Philox4x32-10 ([Salmon et al. 2011](docs/standards.md#philox)) keyed by (seed, particle id, step, purpose), so a particle's random numbers do not depend on thread count, order or device.
- **World integration**: modules publish cell fields (number density, mass density, volume fraction, mean velocity, force on the carrier fluid, heat) and read carrier fields (`fluid.u`, temperature, density) through couplings; checkpoint/restore carries every particle, so `.hem` projects save, resume bit for bit and replay.
- **One renderer**: the 3D view draws every particle source (PIC sample and every `lagrangian` module) with one point renderer, coloured by species, speed, a method quantity or id; recorded frames replay on the timeline with the rest of the run.

### 6.1–6.8 Breakdown into pull requests

Each item is one pull request (stacked no deeper than three or four), with UI and MCP parity, docs, a CHANGELOG entry, validation tests on the CPU and (where it runs there) the GPU, and its requirement IDs added to docs/requirements.md with the tests.

| Item | Content | Validation case (reference, tolerance set in the test, never loosened) | Done when | Base |
| --- | --- | --- | --- | --- |
| 6.1 Foundation | `src/particles/`: species and store, stable GPU radix sort and cell ranges, neighbour search, Philox per-particle streams, the `lagrangian` module with ballistic and tracer motion, sources (box fill, point and plane injectors), walls (reflect, absorb, periodic), cell deposits, checkpoint and `.hem` resume, recorded frames for replay; option schema, MCP report / particles / frames tools, app panel and the shared particle renderer | Projectile under gravity (exact to rounding); tracer in solid-body rotation (radius drift, second order); GPU sort permutation and cell ranges equal to the CPU's bit for bit; Philox words equal on CPU and GPU; restart equals continuous run bit for bit; deposits conserve the particle count and mass | All tests green on every CI platform; the app shows the particles live and in replay; MCP reads them | main |
| 6.2 PIC Monte Carlo collisions | Null-collision MCC ([Vahedi and Surendra 1995](docs/standards.md#mcc)) on the CPU and GPU for electron–neutral (elastic, excitation, ionisation) and ion–neutral (isotropic elastic, charge exchange) collisions against a background gas (uniform, from the environment, or coupled from a fluid module's density and temperature); cross-section tables in the LXCat text format ([Pitchford et al. 2017](docs/standards.md#lxcat)) with the data the user loads (LXCat terms forbid redistribution) and a built-in argon set from Phelps's analytic fits ([Phelps, unpublished (JILA compilation)](docs/standards.md#phelps-argon)); still to do: cross-check against, or switch to, the peer-reviewed Phelps and Petrović (1999) set | Constant collision frequency: the unscattered fraction decays as exp(−ν t) and elastic energy loss follows the analytic rate; electron swarm in argon (drift velocity and mean energy against E/N) against published swarm data ([Nakamura and Kurachi 1988](docs/standards.md#argon-swarm)); two-stream growth rate (existing `unit.pic`) reported with V&V 20 uncertainty; REQ-PIC-002 with collisions on | CPU threads and GPU give the same totals with collisions; results reproducible for a seed | 6.1 |
| 6.3 Breakdown and secondary emission | Ionisation avalanches, ion-induced secondary electron emission (γ per material, constant or energy-dependent), electron emission yield on impact, ion bombardment heat to the heat module, neutral heating to a fluid | Paschen breakdown voltage of argon against pd ([Paschen 1889, Lieberman and Lichtenberg 2005](docs/standards.md#paschen)): simulated breakdown points against the Townsend–Paschen curve and published measurements, compared with FSV ([IEEE Std 1597.1-2022](docs/standards.md#cem-validation)) | Paschen points within the stated band; FSV grade reported | 6.2 |
| 6.3b Effective cathode yield against E/N | An effective secondary yield of the cathode as a function of the reduced field (ions, fast atoms and photons lumped, after the argon compilation of [Phelps and Petrović 1999](docs/standards.md#argon-see)) for breakdown cases, beside the constant and ion-energy yields of 6.3 | Paschen breakdown voltage of argon ([Paschen 1889, Lieberman and Lichtenberg 2005](docs/standards.md#paschen)) from 0.6 to 5 Torr cm against the [measured curve](docs/standards.md#argon-paschen-data), FSV ([IEEE Std 1597.1-2022](docs/standards.md#cem-validation)) | The curve's shape follows the measurement: FSV GDM ≤ 0.4 (REQ-PIC-007), which the constant yield of 6.3 does not reach | 6.3 |
| 6.4 Tracers, droplets and aerosols | Inertial particles with drag (Stokes, Schiller–Naumann ([Stokes 1851, Schiller and Naumann 1933](docs/standards.md#stokes-drag))), gravity and buoyancy, carrier velocity from any fluid solver (LBM, projection, compressible), two-way momentum coupling (force density to the fluid), turbulent dispersion off by default, evaporation of droplets (d² law), deposition on walls | Stokes settling: terminal velocity and relaxation time against the exact solution; Schiller–Naumann terminal velocity at Re 10–100 against the correlation; two-way coupling conserves momentum | Exact cases within their tolerances on CPU and GPU | 6.1 |
| 6.5 DEM | Spheres with Hertz–Mindlin contacts ([Cundall and Strack 1979](docs/standards.md#dem)), damping from restitution, Coulomb friction ([Stewart 2000](docs/standards.md#rigid-contact)), rolling resistance, walls, the ground and scene objects, GPU contact search on the sorted cells, fluid drag from 6.4 | Normal impact: restitution and Hertz contact time ([Johnson 1985](docs/standards.md#dem-contact)) against the analytic values; granular angle of repose ([ISO 4324:1977](docs/standards.md#angle-of-repose)) of a funnel-poured pile against measured angles for glass beads | Pile angle within the stated band; energy budget closes | 6.4 |
| 6.6 SPH | Weakly compressible SPH ([Monaghan 2005](docs/standards.md#sph)) with a Tait equation of state, Wendland C2 kernel, artificial viscosity and density diffusion, boundary particles, surface tension later | Hydrostatic pressure; dam break ([Martin and Moyce 1952](docs/standards.md#dam-break)) surge front against the measurements (FSV for the curve) | Front position within the stated band; mass conserved exactly | 6.1 |
| 6.7 MPM | MLS-MPM / APIC transfers ([Sulsky et al. 1994](docs/standards.md#mpm)) on the module's grid, neo-Hookean elasticity, Drucker–Prager sand, snow plasticity, damage for fracture, coupling to the structures and rigid modules | Elastic vibration against the exact frequency; granular column collapse ([Lube et al. 2005](docs/standards.md#column-collapse)) run-out and final height against the measured scaling laws | Run-out within the stated band | 6.1 |
| 6.7b Granular rheology for MPM | The μ(I) rheology ([Jop et al. 2006](docs/standards.md#mu-i-rheology)) for sand material points (rate-dependent friction from the inertial number, as in the material point form of Dunatunga and Kamrin 2015), with a grid-independent regularisation of the shear bands, beside the Drucker–Prager model of 6.7 | Granular column collapse ([Lube et al. 2005](docs/standards.md#column-collapse)) on three grids at aspect ratios from 0.25 to 6: run-out and final height against the scaling laws, and the change between grids | Run-out converges under grid refinement and stays within the 25 % band at every aspect ratio, with one friction law; the tests no longer pinned to one grid | 6.7 |
| 6.8 Integration | A cross-domain integration test (droplets in a fluid flow heated by EM loss, or sand poured into water), the benchmark workload `particles` in `bench_workloads`, docs and tutorial | The integration scene's budgets close | Phase 6 complete | 6.1–6.7 |

---

## Phase 7—The world/environment layer (any body, any environment)

### 7.0 Environment descriptions and celestial bodies

- An **environment** is data, editable in the app and via MCP like everything else, and saved in the scene or as a reusable preset file:
  - **Body**: mass (GM), radius/ellipsoid, rotation period and axis, gravity model (point mass, J2 oblateness, spherical-harmonic field from public models), surface gravity.
  - **Atmosphere**: none (vacuum) or composition by gas, temperature/pressure/density profiles vs altitude (tables or layered models), scale height, winds, dust/aerosols, clouds; refractive index and absorption derived from composition.
  - **Ionosphere/plasma environment**: electron density profiles (they bend and absorb radio waves), solar wind.
  - **Magnetic field**: none, dipole, or a spherical-harmonic model; crustal anomalies.
  - **Radiation and light**: host star spectrum and distance (solar flux), albedo, day/night cycle, eclipse, cosmic/particle radiation levels.
  - **Surface**: terrain from elevation models, regolith/soil/rock/ice/ocean materials with EM, thermal, mechanical and optical properties.
  - **Temperature and climate**: surface and subsurface temperature models, seasons.
- **Built-in presets** from public-domain data (NASA/USGS/ESA fact sheets and models, each value's source recorded): Earth, Moon, Mars, Venus, Mercury, Titan, Europa, Jupiter (atmosphere layers), the Sun (as a light and particle source), low Earth orbit, geostationary orbit, deep space, laboratory vacuum chamber, underwater. Users clone a preset and change anything, or build a world from scratch.
- Terrain data for other bodies (for example, Mars and Moon laser-altimeter elevation models, which are public) loads through the same terrain path as Earth's.
- Every module reads gravity, ambient pressure/temperature/composition, radiation and fields from the environment instead of constants, so moving a scene from Earth to Mars changes buoyancy, heat transfer, radio propagation, dust transport and everything else consistently.
- Validation: preset values against their sources; hydrostatic atmospheres vs the profile tables; Mars/Moon surface temperature cycles vs published measurements; radio propagation through the Martian/Earth ionosphere vs published cases.
- Standards followed: atmosphere and constants from their published sources and [CODATA 2022](docs/standards.md#stefan-boltzmann); propagation per Phase 7.6.

### 7.1 Geography

- Coordinate systems: WGS84 lat/lon/height ↔ local East-North-Up metres; map projections for display.
- **Terrain** from digital elevation models (GeoTIFF, SRTM/Copernicus DEM); **buildings** from footprints + heights (OpenStreetMap-derived or user files); land cover/ground materials (soil, water, vegetation, urban) with EM, thermal and acoustic properties.
- Tiled, level-of-detail storage so a city or a valley fits in GPU memory; streams tiles in.

### 7.2 Atmosphere & weather

- Standard atmosphere profiles; user profiles; import of weather model output (GRIB2/NetCDF) for temperature, pressure, humidity, wind.
- Derived: air density, refractivity N (ITU-R P.453), gas absorption (ITU-R P.676), rain attenuation (ITU-R P.838), clouds/fog (P.840).
- Optional local weather dynamics with the fluid module (boundary-layer winds over terrain, heat islands).

### 7.3 Sun, sky and surface energy

- Sun position from date/time/location; direct + diffuse solar radiation; surface energy balance (solar, longwave, convection, ground conduction) → realistic surface temperatures for heat and thermal imaging.

### 7.4 Ocean & water surfaces

- Sea-surface roughness spectra for radar clutter and scattering; later wave dynamics.

### 7.5 Propagation at world scale (EM over kilometres, where full FDTD is too big)

- **Parabolic equation** solver (split-step Fourier, GPU FFT) over terrain with refractivity profiles → ducting, diffraction.
- **Ray tracing / shooting-and-bouncing rays** over terrain & buildings (GPU BVH) for urban coverage, multipath, delay spread.
- **ITU-R empirical models** (P.452, P.526, P.1546, P.2108…) as fast baselines and cross-checks.
- **Hybrid**: FDTD near antennas/structures, PE or rays in the far region, with documented hand-off.
- Outputs: coverage maps, path loss ([IEEE Std 211-2018](docs/standards.md#propagation-terms)), link budgets, interference, radar detection maps.

### 7.6 Validation

ITU reference cases for each implemented recommendation, PE vs analytic flat-earth two-ray and published ducting cases, ray tracing vs measured urban data sets where licensing allows, solar position vs NOAA algorithm.

Standards followed: the latest ITU-R recommendations in force ([ITU-R P.525-5](docs/standards.md#itu-r-propagation), P.526-16, P.527-6, P.676-13, P.838-3, and the others as implemented), terms per [IEEE Std 211-2018](docs/standards.md#propagation-terms), and curve comparisons with FSV per IEEE Std 1597.1-2022; acoustics outdoors per ISO 9613-2:2024.

---

## Phase 8—Chemistry, combustion, reactions

- Species transport (Phase 4.4) + reaction kinetics (Arrhenius, stiff solvers on GPU per cell), mechanism import (simple text format; Cantera-compatible subset).
- Combustion: premixed/non-premixed flames, heat release into heat & fluid; fire spread in the world layer.
- Electrochemistry (batteries, electrolysis) and surface reactions as later packs.
- Validation: 1D laminar flame speed vs reference mechanisms, ignition delay, simple equilibrium vs NASA polynomials.
- Standards followed: thermochemistry against the NIST-JANAF Thermochemical Tables (4th ed., 1998) and the NIST Chemistry WebBook ([NIST SRD](docs/standards.md#nist-data)); V&V per ASME V&V 20-2009 (R2021).

## Phase 8b—Further domains (packs, later; listed so nothing is forgotten)

- Low-frequency EM: electrostatics, magnetostatics, eddy currents/induction heating (quasi-static solvers on multigrid)—also gives PIC proper initial fields.
- Semiconductors: drift–diffusion (devices, solar cells), coupled to heat and EM; Phase C5d builds
  the full device-simulation level of its multiscale chip flow on this module.
- Bio-heat (Pennes equation) for medical RF/microwave.
- Molecular dynamics (simple pair potentials) as a particle pack—only if needed.
- Out of scope (stated honestly): production-scale quantum chemistry, reactor physics/neutronics, quark-level physics (lattice QCD), full general relativity, full global climate models. Plugins (Part F) can add any of these later on the same core.

## Phase 8c—Gravity, orbits and the universe

- **World gravity setting** used by every module automatically: a constant vector by default; in the environment layer, real Earth gravity varying with latitude and height (normal gravity formula), optionally a geoid/gravity-anomaly grid.
- Where it acts: fluid buoyancy and hydrostatic pressure, free surfaces, the atmosphere's pressure and density profile, rigid bodies, DEM/SPH/MPM, droplets and tracers, charged particles (where it matters), structural self-weight.
- **Self-gravity** (Newtonian): mass density → gravitational potential with the GPU multigrid/FFT Poisson solver; used by fluids and particles for self-gravitating gas, dust and debris clouds.
- **Many-body orbital mechanics**: N-body with symplectic integrators (leapfrog/Yoshida), Barnes–Hut tree or particle-mesh on GPU for large N; orbits, tides, satellite paths that the environment layer can use (for example, a satellite link moving overhead).
- Options in the option schema, editable in the app and via MCP like everything else.
- Validation: hydrostatic column (exact), Kepler orbits and energy/angular-momentum conservation over many orbits, two-body vs analytic, Plummer sphere equilibrium, projectile motion, buoyant plume vs similarity solutions.
- Standards followed: constants from [CODATA 2022](docs/standards.md#stefan-boltzmann); code verification (observed order) per ASME V&V 20-2009 (R2021).
- **Solar system and beyond**: planetary ephemerides from public data, star catalogues for sky rendering and navigation, binary and multi-star systems, planetary rings, small bodies (asteroids, comets) with shape models.
- **Cosmological scale**: N-body in comoving coordinates on an expanding background (standard cosmological models), particle-mesh and tree-PM gravity on GPU, simple hydrodynamics for gas, halo finding and statistics (power spectrum, mass function), visualisation of the large-scale structure; validated against published cosmological N-body comparisons at small scale.
- Weak-field relativistic corrections where measurable (post-Newtonian precession, light travel time, gravitational time dilation for satellite clocks); full general relativity stays out of scope.

## Phase 8d—Optics

HEM already does wave optics through FDTD (double slit, nanoscale gold sphere, photon detectors). This phase adds the methods that scale to real optical systems:

- **Ray optics**: sequential and non-sequential GPU ray tracing through lenses, mirrors, prisms and arbitrary meshes; dispersion (Sellmeier/Cauchy, glass catalogues from public data), polarisation (Jones/Mueller), Fresnel losses, aberrations, spot diagrams, MTF, ray fans.
- **Physical optics**: Gaussian beam propagation, Fresnel/Fraunhofer diffraction and the angular-spectrum method (GPU FFT), beam propagation method (BPM) for waveguides, thin-film stacks (transfer-matrix coatings, filters, mirrors).
- **Guided optics**: fibre and waveguide mode solvers (finite-difference eigenmodes), coupling efficiency, dispersion.
- **Scattering and transport**: Monte Carlo light transport in scattering media (tissue, fog, clouds, paint), Mie scattering tables, volumetric absorption.
- **Imaging**: cameras and sensors (pixel size, quantum efficiency, noise) that turn the light at a detector into images; photometric/radiometric units.
- **Hybrid**: FDTD for wavelength-scale structures (gratings, metasurfaces, nanoparticles) handing off to rays or angular spectrum for the large-scale system.
- **Couplings**: optics → heat (laser heating, absorbed light as a source), heat → optics (thermo-optic index change, thermal lensing), optics → structures (radiation pressure), environment → optics (atmospheric refraction, sky/sun illumination).
- Options in the option schema, editable in the app and via MCP.
- Validation: thin-lens and thick-lens formulas, Snell/Fresnel, Airy disk and Gaussian beam waist vs analytic, grating orders, thin-film reflectance vs transfer-matrix references, step-index fibre modes vs analytic LP modes, Monte Carlo transport vs diffusion theory and published tissue benchmarks.
- Standards followed: optical element specifications per the [ISO 10110](docs/standards.md#optics-drawings) series (ISO 10110-1:2019), colorimetry per CIE 015:2018, radiometric quantities per [ISO 80000-7:2019](docs/standards.md#radiation-quantities); field results compared with FSV per IEEE Std 1597.1-2022.

## Phase 8e—Quantum, atomic and subatomic scales

Each item is a module on the same core, coupled upward to continuum physics. Some are research-grade and will be labelled as such until validated.

- **Quantum states (wave mechanics)**: time-dependent and stationary Schrödinger equation on grids (split-operator FFT, Crank–Nicolson; eigenstates by Lanczos/LOBPCG on GPU) for wells, barriers, tunnelling, atoms in fields, quantum dots; spin; density matrices for open systems (Lindblad).
- **Light–matter at the quantum level**: two-level and multi-level atoms coupled to FDTD (Maxwell–Bloch), lasers and gain media, saturable absorbers; this extends today's EM directly.
- **Quantum information**: state-vector and density-matrix simulator for qubits on GPU (gates, noise channels, measurement), with pulses designed from EM simulations of the control hardware.
- **Electronic structure**: tight-binding first; then real-space Kohn–Sham density functional theory for small systems (molecules, unit cells) to compute band structures, permittivity and conductivity that feed EM and heat. Large-scale production quantum chemistry stays out of scope (it is a field of its own). Phase C5d uses this, the tight-binding and the atomistic items below as the lowest levels of its multiscale chip simulation.
- **Atomistic**: classical molecular dynamics on GPU (Lennard-Jones, Coulomb with particle-mesh Ewald, embedded-atom metals, simple bonded force fields); thermostats/barostats; outputs thermal conductivity ([ISO 80000-5:2019](docs/standards.md#thermodynamic-quantities)), viscosity, diffusion, elastic constants for the continuum modules.
- **Subatomic and high-energy particles**: relativistic charged-particle tracking (today's PIC pusher is relativistic) through fields over any distance; particle–matter interaction by Monte Carlo (stopping power from Bethe–Bloch, multiple scattering, ionisation, simple electromagnetic showers, radiation dose); radiation environments from Phase 7.0 (solar particles, cosmic rays, radiation belts) hitting spacecraft and surfaces.
- **Nuclear decay and activation** (simple): decay chains and heat from radioactive sources (for example, radioisotope power sources), not reactor physics.
- Below that (quarks, lattice QCD) is out of reach on this design and is stated as such.
- Validation: particle in a box, harmonic oscillator and hydrogen levels (analytic), tunnelling coefficients, Rabi oscillations, standard quantum gates and circuits, tight-binding graphene bands, DFT total energies vs reference codes for small molecules, MD argon (Lennard-Jones) properties vs published data, stopping powers vs NIST tables.
- Standards followed: constants from [CODATA 2022](docs/standards.md#stefan-boltzmann); reference data from NIST Standard Reference Data; V&V terms per [ASME VVUQ 1-2022](docs/standards.md#vv-terminology).

---

## Phase 9—Scale

- Multi-GPU for every module (built on Phase 0.4): domain decomposition, deep halos, load balancing.
- **Cluster / cloud**: MPI between machines (C, optional build), job runner that ships a scene + checkpoint, collects results.
- **AMR** (block-structured, octree bricks) so fine cells go only where needed; **sparse worlds** (only allocate occupied bricks and skip empty space). Expected saving: 50 to 90 % less memory on mostly empty scenes (an antenna in a large air box, a building in open terrain), measured per workload before it ships. This is the largest of the memory savings listed in Phase 12f ("Memory and compression"). The sparse brick library is built first for the field geometry kernel of Phase C15 (item C15.2) and shared: one brick layout for generated geometry and for sparse simulation regions, so a part's field fills a region without resampling where cell sizes match.
- Out-of-core streaming for terrain tiles and huge output time series.
- Interactive mode: coarse grid + temporal upsampling for live preview, then the same scene at full accuracy.
- Performance regression tracking per module in the bench workflow; published cells/second per GPU type.

## Phase 9b—Scale on modest hardware (large runs on any machine, given time)

Goal: a simulation that is too big or too slow for the machine still runs, and runs correctly,
when the user gives it time. Memory is the hard limit: a slow machine only takes longer, while a
grid larger than memory cannot run at all. Everything here is built once in the shared engine, so
it serves every physics module and the world layer, and it works the same on macOS, Windows and
Linux through wgpu (Metal, Direct3D 12, Vulkan). Precision stays 32-bit (Phase 1.9): extra
precision is added only where a test shows it changes the answer.

In order of work:

1. **Stop on convergence.** Runs that settle or ring down stop when the result has converged,
   not after a fixed step count: energy decay, monitored quantities and frequency-domain results
   are watched, and a ringing signal is extrapolated (Prony and matrix-pencil fits) with its error
   estimate shown. Often 2–10× fewer steps. Applies to every time-stepping module.
2. **Out-of-core streaming.** The grid lives in system memory or on disk and streams through the
   GPU in slabs; each slab advances several steps while it is resident (temporal blocking), so
   transfers are paid once per several steps. Any grid size runs; it only takes longer. This
   matters most on discrete GPUs with 4–12 GB of memory; Apple silicon already shares system memory
   with the GPU. Results must be bit-identical to an in-memory run.
3. **Pause, resume and the run queue.** Long runs are checkpointed on a schedule (Phase 1.8),
   survive sleep, quit and reboot, and resume from the app, CLI and MCP. A queue runs jobs in turn
   overnight. Background mode lowers priority and follows the operating system's thermal and power
   state (battery, low-power mode), using each platform's own interfaces.
4. **Fewer cells for the same answer.**
   - Graded (non-uniform) Cartesian grids: fine cells only near small features.
   - Subgridding and block-structured refinement (with Phase 9 AMR) for local detail.
   - Symmetry planes for every module: a half, quarter or eighth of a symmetric problem.
   - Periodic unit cells (today for EM) for every module that supports them.
   - Compact material storage: a small material index per cell and per-material tables instead
     of per-cell coefficients. The first step, packing the per-cell material IDs into 8 or 16
     bits, is Phase 12f's next item.
   - Outputs written while the run goes and kept to what was asked for.
5. **Fewer steps for the same answer.**
   - Local time stepping: fine cells take small steps and coarse cells large ones.
   - Optional unconditionally stable schemes (ADI-FDTD for EM; implicit heat and flow
     solvers already planned) where tiny cells force tiny steps, with their accuracy cost stated.
   - Coarse-then-fine runs with Richardson extrapolation (Celik et al. 2008, [grid convergence](docs/standards.md#gci))
     to estimate the fine answer and its error from cheaper grids.
6. **The right solver for the problem.** Electrically small, low-frequency problems (a coil far
   smaller than its wavelength) use the quasi-static EM solvers of Phase 8b instead of
   full-wave time stepping: one solve instead of thousands of steps. A single frequency can use a
   frequency-domain solve. The app suggests the cheaper solver when a scene qualifies, and never
   switches without the user's choice.
7. **More machines when one is not enough.** CPU cores join or replace a weak GPU (the CPU path
   used for reference tests today, made fast); several GPUs in one machine (Phase 0.4); "Run in the
   cloud" from the app, sending the scene and a checkpoint to an approved cloud GPU and bringing the
   results back; several of the user's own machines on a network (Phase 9 cluster runs).
8. **Surrogates, later and with care.** Reduced-order models and learned surrogates for sweeps
   and optimisation (Phase 13), always checked against full runs and never the default.

Every item is an option in the app and through MCP, the same as every other option. Each has a
validation test against an ordinary in-memory, fixed-step run: bit-identical where the method is
exact (streaming, checkpoints, symmetry), or within a stated tolerance where it is not (graded
grids, early stop, extrapolation). The tests run on every CI platform, and memory and time are
reported per run so the saving is visible. Requirement IDs are added to
[docs/requirements.md](docs/requirements.md) as each item is built.

---

## Phase 10—Geometry & meshing

- Keep voxel + conformal (today) for grids; add signed-distance-field geometry (CSG on SDFs, smooth booleans), cut-cell boundaries for fluids.
- Import: STL/OBJ (today), PLY, glTF ([ISO/IEC 12113:2022](docs/standards.md#gltf)); STEP ([ISO 10303](docs/standards.md#step))/IGES (CAD)—pure-C options are limited, so: tessellate via an optional external converter process (kept outside the core), or a small STEP-tessellation subset; decision recorded per format.
- Terrain/buildings importers (Phase 7), point clouds (LiDAR) → surfaces.
- Parametric shapes and assemblies with transforms, instancing, motion paths (moving/rotating parts: fans, rotating radar dishes).

## Phase 11—Data, I/O, results

- Time series for every field: VTI/VTU + PVD (ParaView), chunked HDF5-compatible container or own chunked format with compression (decision: avoid heavy deps; evaluate HDF5's C library licence/size).
- Results database per run: metadata, scene hash, version, timings, energy budget, all outputs—queryable from CLI/MCP.
- Ensembles & sweeps stored together; diff two runs.
- **Stronger compression of saved results, time series and checkpoints**: lossless by default
  (byte shuffling and delta coding before Zstandard ([RFC 8878](docs/standards.md#zstd)), tuned per field); an optional error-bounded
  mode for large time series only, under the same rules as Phase 11b item 5 (the bound stored and
  shown, never for run state or validated results). See Phase 12f, "Memory and compression".
- Exports: CSV ([RFC 4180](docs/standards.md#csv)), Touchstone ([Touchstone 2.1](docs/standards.md#touchstone)) (today), WAV (acoustics), GeoTIFF/KML (coverage maps), glTF (animated geometry), images/video (MP4 via an optional encoder, else PNG ([PNG 3rd ed. (W3C 2025)](docs/standards.md#png)) sequences).

## Phase 11b—HEM project files (.hem): save, resume and replay

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-PRJ-001, REQ-PRJ-002, REQ-PRJ-003, REQ-PRJ-004, REQ-PRJ-005, REQ-PRJ-006, REQ-PRJ-007, REQ-PRJ-008, REQ-PRJ-009, REQ-PRJ-010, REQ-PRJ-011, REQ-PRJ-012, REQ-PRJ-013, REQ-PRJ-014, REQ-PRJ-015.

1. **One project file.** A `.hem` file holds the scene, materials, settings and workspace
   layout, and optionally the run's state and its recording, so a project reopens exactly as it
   was left. Save, Save As, autosave and crash recovery. Scene `.json` files still import and
   export. The format is versioned with Semantic Versioning ([Semantic Versioning 2.0.0](docs/standards.md#semver)): every
   later HEM opens older files, and a file from a newer HEM says which version it needs. It is
   documented in `docs/hem-format.md`. Its media type, `application/vnd.harcorp.hem`, is used
   today as an unregistered vendor-tree name (the Linux file managers know it since v1.12.0);
   see item 7 for its registration.
2. **The container.** A header with the format version; a manifest in JSON
   ([RFC 8259](docs/standards.md#json)); chunks compressed with Zstandard
   ([RFC 8878](docs/standards.md#zstd)), each with a SHA-256 digest
   ([FIPS 180-4](docs/standards.md#sha2)); field data as little-endian IEEE 754 binary32
   ([IEEE 754-2019](docs/standards.md#ieee-754)). Chunks stream, so a large file opens
   without reading all of it. It is the checkpoint format of Phase 1.8. Every reader has size
   limits and is fuzzed (Phase 14).
3. **Pause, quit and resume.** A paused or unfinished run saved with its state resumes later,
   on the same or another machine, bit-identical to a run that was never stopped (tested in CI).
4. **Replay a finished run.** The recording (chosen planes, volumes at a chosen interval,
   every probe and output) is saved in the file, so a finished run replays and scrubs later
   without running again. The recording budget (memory and disk) is shown before the run.
5. **Compression.**
   - Project state and run state are always lossless (byte shuffling, then Zstandard), so a
     resumed run stays bit-identical.
   - Recordings are lossless by default. An optional mode keeps each value within an absolute
     error bound the user sets per field; the bound is stored in the file and shown on every
     view and export of that data. It is never used for run state or for results that are
     validated against a reference (S-parameters, far fields, probe signals used in reports).
   - Live runs compress their recording as they go, on worker threads, and spill it to disk when
     memory is short (Phase 9b).
6. **Same everywhere.** Save, open, resume, replay and export from the app, the CLI and MCP.
7. **Media type registration, later.** Registering `application/vnd.harcorp.hem` with IANA in
   the vendor tree ([RFC 6838](docs/standards.md#media-types), clause 3.2) waits until the
   format version is frozen and its specification is published at a release tag, so the
   registration points at a stable document. Open decision for the user: the vendor name,
   `harcorp` (as today) or `harcorpindustries` (as the macOS Uniform Type Identifier
   `com.harcorpindustries.hem.project` uses, [Apple Uniform Type Identifiers](docs/standards.md#uti)).
   The name is settled before the registration and before anything else depends on it.
8. **Meshes: embed or reference.** Both stay. Embedding (the default) makes a project portable,
   reproducible and safe to share: it carries its meshes, each checked by its digest.
   Referencing suits large meshes and meshes edited in another program while the project is
   open. Referenced meshes are kept inside the project's folder: a path outside it needs the
   user's permission each time (Phase 14).

## Phase 12—Visualisation & UI/UX

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-UI-001, REQ-UI-002, REQ-UI-003, REQ-UI-004, REQ-UI-006, REQ-UI-007, REQ-UI-008, REQ-UI-009, REQ-UI-010.

- **Multi-field view**: any field from any module as slice, volume, isosurface; several fields overlaid (temperature volume + EM isosurface + flow streamlines).
- Vector fields: glyphs, streamlines/pathlines, line-integral convolution; particles for DEM/SPH/MPM/tracers; deformation shown magnified.
- Timeline replay for all modules (fixes today's gap where particles/volume show live state during replay).
- **World view**: terrain, buildings, sky/sun, map overlays, coverage maps draped on terrain, camera fly-through.
- **Physics setup UX**: physics picker on the start screen; one panel per module; a coupling graph (modules as boxes, couplings as arrows with their strategy); material library editor; region editor; run queue with per-module progress, dt, energy budget and stability warnings.
- Editors that are missing today: ports, plane waves, monitors (part of this phase's UI work).
- **Context (right-click) menus everywhere it helps**, built from the same operator registry so they never drift from the main menus, the command palette or MCP: in every viewport (on an object: select similar, isolate/hide, focus, properties, duplicate, delete, material, add probe/monitor/port here, set slice here, physics aspects, convert shape type, snap/align; on empty space: insert at cursor, view and display options, frame all), the scene tree/outliner, the inspector (reset to default, copy/paste value, copy property path for scripts and MCP, keyframe, show in docs), plots and colour bars (range, scale, colour map, export data/image), the timeline (markers, ranges, jump), the log (copy, filter, clear), tabs and panels (detach to window, dock, collapse), text fields (cut, copy, paste, select all), node editors, schematic/board editors, sketches and drawings (each domain's own context actions). Opened by right click, two-finger click or Ctrl-click on macOS trackpads, long-press on touch, and Shift+F10/Menu key from the keyboard on the focused item; actions show their shortcut; menus stay short (most-used first, rest under "More").
- Keyboard focus/navigation for custom widgets (today's accessibility gap); Linux pinch if GLFW allows.
- DESIGN.md updated with every new panel/pattern; screenshots from CI for review on every UI PR.

### 12.1 3D navigation (approved design, v1.13)

The 3D view's navigation, as the user approved it for v1.13:

- **Navigation gizmo** at the top right of the 3D view: the six axis ends (+X, −X, +Y, −Y, +Z,
  −Z) as labelled buttons. A click looks along that axis; a second click on the same end flips
  to the opposite side; dragging the gizmo orbits the view.
- **Perspective / Orthographic** switch beside the gizmo.
- **Frame all** (replaces today's Fit) and **Frame selected**.
- **X-ray, Slice and Volume** become icon buttons in a column under the gizmo, each with its name
  as tooltip and accessible name.
- The **view tabs** move to the left of the top of the view; the **full-screen button** moves to
  the bottom bar.
- **Ground grid** with adaptive spacing (it refines as the view zooms in) and a corner label
  that gives the current spacing with its unit.
- **Keyboard views**: keys for front, back, left, right, top, bottom, the opposite view,
  Frame all and Frame selected, listed in Keyboard shortcuts and the command palette.
- **MCP parity**: every control above (view direction, flip, orbit, projection, frame all,
  frame selected, the display toggles, the grid) is an operator, so MCP
  ([MCP 2026-07-28](docs/standards.md#mcp)) reaches all of it and reads the camera back.
- **Accessibility** ([WCAG 2.2](docs/standards.md#wcag)): the axes are told apart by their
  letters, not by colour alone (1.4.1); focus order runs gizmo, projection, frame buttons, then
  the display column (2.4.3); every target is at least 24 × 24 CSS px (2.5.8).
- **Right-handed axes** ([ISO 80000-2:2019](docs/standards.md#iso-80000-2)): the gizmo, the
  grid and every view keep X, Y and Z right-handed.

Later, each as its own step: move, rotate and scale handles with snapping; a measure tool
(distance and angle); fly and walk navigation for the world layer (Phase 7). Pie menus come
only as an **optional** mode, off by default (owner decision, 2026-12-19): every pie item is
also in the normal menus, the command search and on the keyboard, and the pie menus themselves
are keyboard-navigable and named for screen readers. Dense shortcut schemes stay not planned,
since they are hard to discover and hard to use with a keyboard or a screen reader.

Requirement IDs are added to [docs/requirements.md](docs/requirements.md) as each item is built.

## Phase 12b—The HEM experience: from an EM app to the universal tool

HEM's layout grew from one EM solver: view tabs per EM result type (Slice, 3D, Far, S-par.,
Phot., Sound, Flow) and fixed Simulation, Grid and Display panels. That does not scale to every
physics module, the world layer and the design suite. This phase is the near-term path to the
Phase C0 document model, workspaces and editors, in the order users feel it most. Every item keeps
the design system in DESIGN.md (monochrome, rimless glass on containers, data never on glass),
is editable in the app and through MCP, and is checked by CI screenshots and the a11y tests.

1. **Outliner and inspector.** Left: one tree of everything in the world (geometry, materials,
   sources, probes, monitors, regions, physics modules, couplings, outputs). Right: the properties
   of whatever is selected, built from the option schema, so a material shows its EM, thermal and
   mechanical groups and a module shows its solver options. Today's Simulation, Grid and Display
   panels become the inspector of the "World" item; a new module adds groups, not panels.
2. **One viewport with layers.** The result tabs become layers in one 3D view (EM slice,
   temperature volume, flow streamlines, sound pressure per [ISO 80000-8:2020](docs/standards.md#acoustic-quantities), geometry), each with visibility, opacity
   and colour map (Phase 12 multi-field view). Plot results (S-parameters, far-field polar plots,
   probe traces, spectra) move into chart panels that dock beside the view, several at once.
3. **Workspaces.** Model, Simulate and Results first, then the Phase C0 set (Design, Electronics,
   Animate and the rest); each is a saved layout of the same panels, and users can save their own.
   Workspaces are layout presets, never modes, and only those of the project's capabilities
   are offered (Phase 12g).
4. **Docking and split views.** Any panel to any edge, split viewports (3D beside a slice beside a
   chart), layouts saved per workspace, glass over the view as today. The top header is glass
   as well, with the view running under it.
   **Panels in their own windows**, as browser developer tools do: every panel (inspector,
   outliner, charts, log, jobs, probes) has "Open in new window" (button, context menu and
   shortcut), and dragging its tab out of the window does the same; closing the window or
   dragging it back docks it again. Each window follows its own screen's scale, so a panel
   moved between a laptop and a monitor resizes itself; the arrangement is saved per workspace,
   and a window whose screen is gone comes back onto a visible one. Windows stay live (selecting
   in the view updates the inspector window at once). A window with no view behind it draws
   its panels solid. Every window is in the accessibility tree, and MCP lists, opens, moves and
   closes windows.
5. **Pre-run check.** Before a run: memory, estimated time, cells and steps, and suggestions with
   one-click actions from Phase 9b (a cheaper solver, a symmetry plane, a graded grid). The
   "No issues" line grows into a health list where each issue has a fix.
6. **Welcome screen.** Templates by domain (antenna, PCB trace, microwave heating, room
   acoustics, airflow, coverage map) with a thumbnail, what each shows and its estimated run
   time, plus Blank world and Open; recent projects with thumbnails, last opened and run status
   (done, paused, failed) and one-click Resume, Replay or Open; examples that open and run in
   one click; Learn (tutorials in the app, What's new); this machine's GPU, memory and a "runs
   about N million cells comfortably" hint from Phase 9b. The box to describe a simulation in
   words appears only while an agent is connected over MCP; without one it is not shown. The
   whole screen, header included, is on glass over a bright, slow animated background (the
   welcome screen only): soft light drifting on cycles of 20 s or more, with no flashing at all
   (WCAG 2.2 success criterion 2.3.1), a visible control to pause it (2.2.2), stopped under Reduce
   motion and while the window is in the background, and text held at 4.5:1 or more by the
   adaptive glass tint. It costs little GPU time. It can be turned off and reopened from File › Welcome Screen at any time (it
   is in the Help menu today), and works fully from the keyboard and with a screen reader.
   File › New Window (⌘⇧N, Ctrl+Shift+N) opens another HEM window with its own project.
7. **Jobs and comparisons.** A Jobs panel (queue, per-module progress, pause, resume, run in the
   cloud); sweeps as a table and chart with every row openable; any two runs compared as fields,
   plots and numbers.
8. **The agent built in.** An agent panel that sets up scenes, explains results and compares runs
   in plain language, through the same MCP tools and operators as everything else, so every
   change it makes shows in the outliner and the undo history.
9. **Smaller things that add up.** Unit-aware fields everywhere ("3 mm", "2.4 GHz", "25 °C");
   a visible undo history; the command palette also finds objects, settings and help pages; a
   "?" on every setting (Phase 14b); a Simple/Advanced switch that hides expert options until
   wanted. A quick-favourites menu each person fills, operator search by name, fully
   customisable keymaps saved per person, and an optional keymap that follows common industry
   conventions.

   **Pie menus** as an **optional** mode, off by default (owner decision, Phase 12.1), with
   accessible alternatives always present: every pie item is also in the normal menus, the
   command search and on the keyboard, and the pie menus themselves are keyboard-navigable and
   named for screen readers.
10. **Charts and probes to explore.** Every chart (probe traces, S-parameters, spectra,
    far-field plots) zooms with scroll or pinch, pans by dragging, box-zooms with a modifier and
    resets on double-click; hover shows exact values with units; clicks drop markers, and two
    markers show the difference (Δt, Δf, ΔdB); legends toggle series; axes switch linear/log and
    dB/linear; data exports as CSV, PNG or SVG. Double-click or "Open in new window" opens a
    **detail window**: a large live chart with a marker table, peak and −3 dB finding,
    averaging, the spectrum of a probe trace, and earlier runs or other probes overlaid.
    Clicking a probe in the view or outliner highlights it and focuses its trace; the chart's time
    cursor and the timeline follow each other. Charts have a keyboard cursor with a spoken
    readout, and MCP reads every series and sets markers and ranges.
11. **Playback control.** Play and pause; one frame back or forward; go to a frame, step or time
    by typing it; speed from 0.1× to 16× of recorded time, or a fixed rate in frames per second
    (up to the display's refresh rate); loop between in and out points; markers on the timeline.
    Keys: Space, ← and → for one frame, Shift with them for ten, and J, K and L. While a run is
    live, the simulation's speed and the display rate are shown apart. The same controls are
    in MCP.
12. **Edit values where they are shown.** Every value on screen can be edited in place: in the
    inspector, on labels in the view, chart axes and ranges, the timeline's numbers, and probe
    and source positions by dragging their handles in the view. Fields understand units, and
    every edit can be undone. A change a running simulation can take applies at once (display,
    colour ranges, new probes to record); a change that needs a rebuild (grid, geometry,
    materials) is marked as such and applies on Restart, with a prompt.

Order: items 1 and 2 first (they are the foundation and make every later module cheaper to add),
built together with the option schema docs of Phase 14b, then 5, 10, 11, 12, 3, 4 (with panels
in their own windows), 6, 7, 8 and 9.

## Phase 12c—Future-ready foundations

Decisions that are cheap now and expensive later. Items 1–4 shape the layout and architecture and
are fixed with the Phase 12b design; items 5–9 are planned and built later.

1. **One timeline for any axis.** The playback bar of Phase 12b item 11 scrubs whatever axis a
   result has: time, frequency ("Go to 2.4 GHz"), a sweep's rows, an optimiser's iterations, a
   convergence history. It hides when a result has none. Simulated time shows in readable units
   from femtoseconds to hours. The bar opens into **lanes**, one per physics module, with its
   steps, coupling exchanges and checkpoints marked, so modules on different time scales
   (Phase 1.4) are visible together. The same timeline later carries keyframes for animation
   (Phase C10), so HEM has one timeline, not several.
2. **The interface is a client of the engine.** The app talks to the simulation engine only
   through the same interface MCP uses (Phase 13), never through private calls. That gives runs
   on another machine or in the cloud viewed from a laptop, several windows on one project, a
   viewer in a browser later, and an agent that sees exactly what the person sees. A CI check
   fails when UI code calls engine internals directly.
3. **Design tokens by role.** Every colour, size, spacing, radius (at most 8 px, the user's
   rule) and motion value is a named role ("panel background", "primary button", "control
   radius"), never a raw value in code. That leaves room for a light theme (presentations,
   printing), **Compact** and **Comfortable** densities, and a touch and pen mode with
   44 px targets (WCAG 2.2 ([WCAG 2.2](docs/standards.md#wcag)) 2.5.5), with no redesign. The token lint
   (`tests/lint/ui_tokens.py`) is extended to every new role.
4. **Built for huge scenes.** The outliner draws only the rows on screen, groups, filters and
   searches, and shows a repeated item as one pattern ("2638 sources, helix") that expands on
   request. The inspector edits many selected items at once, showing mixed values as mixed.
   Charts stay readable with many series: beyond about eight, series are told apart by
   highlighting one at a time, not by colour alone. Budgets (frame time, memory) are tested in
   CI with scenes of a million objects.
5. **Ready for other languages.** No fixed-width labels; layouts take text up to twice as long;
   right-to-left scripts per [UAX #9](docs/standards.md#uax9); number and date formats from
   [Unicode CLDR](docs/standards.md#cldr) (SI units and symbols, per the [SI Brochure 9th ed.](docs/standards.md#si-units), stay as they are). All
   strings live in message catalogues from the start.
6. **Rules for plugin panels.** Plugin UI (Part F) is built only from HEM's components and the
   option schema, so it inherits the look, accessibility, MCP access, units and the 8 px rule.
   A plugin cannot draw its own controls except inside a sandboxed canvas panel.
7. **Clear agent actions.** Everything an agent changes is labelled with "Agent" in the undo
   history and the log, and can be undone. Anything that costs money (cloud runs), deletes
   data or leaves the machine asks the person first, every time.
8. **Notifications.** A notifications centre ("Run finished", "Sweep 4 of 12 done", "Cloud
   job needs approval"), with optional system notifications, so long runs need no watching.
   Each notification links to what it is about.
9. **A screenshot test for every component.** Each component is checked at 75–200 % size,
   in both densities and in every theme, against a reviewed reference, so the design stays
   exact as HEM grows.

## Phase 12d—Modular, fast and reliable in every condition

The two product qualities of [ISO/IEC 25010:2023](docs/standards.md#iso-25010) this phase
serves are performance efficiency and reliability. It is built with Phase 12c item 2, since
the engine running as its own process is the same work.

**Load only what is used**

1. **Physics modules load when a scene needs them** and unload when it no longer does (EM,
   heat, acoustics, fluids and the rest), through the module interface of Phase 1.3; third-party
   plugins (Part F) use the same mechanism.
2. **GPU work on first use.** Shaders, pipelines and buffers for a view or solver are created
   when first needed and cached on disk, so a start compiles nothing it does not use and later
   starts are immediate.
3. **Panels and data are lazy.** A panel builds its contents when it opens; recordings, results
   and terrain stream from the `.hem` file (Phase 11b) and from disk (Phase 9b) instead of
   loading whole.
4. **Budgets, checked in CI:** start to welcome screen under 1 s; every frame under 16 ms at
   60 Hz on the reference machines; idle memory under a fixed limit that grows only with what is
   open. A change that breaks a budget fails CI.

**Reliable when things go wrong**

5. **The engine runs in its own process.** A solver crash or GPU reset leaves the window open
   and the project safe, and the run resumes from its last checkpoint.
6. **GPU loss recovery.** When the driver resets the GPU (sleep, a display change, a driver
   update), HEM recreates its GPU state and carries on instead of freezing.
7. **Autosave and crash recovery** through the `.hem` file (Phase 11b).
8. **Low memory and disk.** HEM warns early, streams to disk, and refuses a run it cannot finish
   instead of failing halfway; a full disk never corrupts a saved file (write, verify, then
   replace).
9. **The window never blocks.** File reading and writing, saving, loading and shader compiling
   run off the UI thread; the window redraws during live resize at the new size (v1.8.2) and
   stays responsive while anything runs.
10. **Tested under bad conditions.** CI injects a lost GPU mid-run, low memory, a full disk, a
    killed engine process, slow storage, and sleep and wake, and checks that HEM recovers
    without losing work.

## Phase 12e—Optimised by use, not only by feature

Phases 0, 9b and 12d make each feature fast on its own test cases. This phase makes HEM fast
and clear for the way people actually work: whole sessions on real scenes, measured end to end
and improved where time is really spent. It serves performance efficiency and usability in
[ISO/IEC 25010:2023](docs/standards.md#iso-25010), and runs between feature releases, never
after all of them.

**Measure real work**

1. **Reference workloads.** A versioned set of realistic scenes and sessions, kept in
   `tests/bench/workloads/` next to today's GPU benchmark: a many-source coil (the 2 638-source
   Rodin coil that found the v1.8.1 index overflow), an antenna that heats up, a room's
   acoustics, a heated fluid cavity, a large `.hem` project resumed and replayed, and a new
   user's path from the welcome screen to a first result. Each one is scripted through MCP, so it
   runs the same way every time.
2. **End-to-end measures for each workload:** time to open, time to the first result on screen,
   total run time, peak and idle memory (CPU and GPU), frame time while running and while idle,
   input-to-response time in the interface, and file sizes. Recorded per platform and per GPU
   class, from software rasterizers to discrete GPUs.
3. **Regression gate.** CI runs the workloads on every change that touches them; a measure that
   gets worse by more than its noise band fails the build, and the history is published with the
   benchmark report.
4. **Budgets per workload**, extending Phase 12d item 4: for example the interface never drops
   below 30 fps while a solver runs, and a typical scene finishes within a stated time on a
   mid-range laptop. Budgets only tighten.

**Learn from use, with consent**

5. **Usage statistics, opt-in and local first.** Off by default. When on, HEM records on the
   machine which tools and options are used, run sizes and durations, waits over one second, and
   errors, never scene contents, file names or personal data. The person can read the file,
   delete it, and choose to share it; nothing leaves the machine without that choice
   (Phase 12c item 7). The same records are readable through MCP.
6. **Crash and slowness reports.** After a crash or a long stall, HEM offers to save a report
   (versions, GPU, the last actions, timings, no scene data) that the person can inspect and
   send. Nothing is sent automatically.
7. **Profiling built in.** A per-frame and per-solver timing overlay and a trace export in a
   standard trace format, so a slow session on any machine can be examined without a special
   build.

**Act on it**

8. **Performance releases.** After each feature release, a patch release profiles the reference
   workloads and the shared reports, and fixes the largest costs first. New workloads are added
   whenever a user scene exposes a problem the set did not cover.
9. **Defaults from evidence.** Grid sizes, recording settings, quality levels and layouts start
   from what real sessions show works, documented with the measurements that chose them.
10. **Usability from evidence.** Steps that people repeat, undo or abandon are reviewed and
    simplified; each change is checked against the workloads so speed and clarity improve
    together.

## Phase 12f—Apple Silicon speed

Apple Silicon Macs (M1 and later) share one memory between CPU and GPU, have performance and
efficiency cores, and run wgpu on Metal. This phase makes HEM use that hardware well without
changing any result. Items 1–13 were done in v1.12.0 (see "Results" below); items 14 and 15 are
next, for v1.13. It is a focused part of Phase 12e: it is measured on the same reference
workloads (Phase 12e item 1) and serves performance efficiency in
[ISO/IEC 25010:2023](docs/standards.md#iso-25010). Every item keeps the same code path working
on Windows (Direct3D 12, Vulkan), Linux (Vulkan, lavapipe) and Intel Macs: Apple-only code is
guarded and has a portable fallback, and where another platform has a simple equivalent it gets
it too.

**Rules for every item**

- **Measured on the reference workloads.** Each item is measured with the reference benchmark
  (`hem-bench`, Phase 12e item 1; see [docs/testing.md](docs/testing.md)), which prints steps
  per second and million cell updates per second (Mcell/s) for the FDTD demo scene, a large
  FDTD grid, heat, acoustics and a fluid cavity. The pull request states the machine, the
  workload, the median of repeated runs before and after, and how it was run; the numbers are
  also kept in the docs.
- **Kept only if faster.** A change is kept only where it is clearly faster than its noise band
  on the workloads it targets and no slower elsewhere. Otherwise it is left off (or
  removed) and the measurement is recorded so it is not tried again blindly.
- **Tolerances never loosen.** Results stay inside the existing GPU-versus-CPU and validation
  tolerances ([IEEE Std 1597.1-2022](docs/standards.md#cem-validation) for EM,
  [ASME V&V 20-2009 (R2021)](docs/standards.md#vv-20) elsewhere). Changes that only reorder
  work (workgroup sizes, layouts, batching, readbacks, compiler flags) are tested to be
  bit-identical where the arithmetic is unchanged. 32-bit floats
  ([IEEE 754-2019](docs/standards.md#ieee-754) binary32) and 32-bit indices stay the
  default; lower precision exists only as an opt-in mode for fields where a test shows the
  accuracy holds.
- **Options are editable everywhere.** Any item that adds a user option (only item 6 does) puts
  it in the option schema, so it appears in the app and through MCP
  ([MCP 2026-07-28](docs/standards.md#mcp)) in the same release.

**Items**

| # | Item | What it does | How it is measured | Result |
| --- | --- | --- | --- | --- |
| 1 | Auto-tuned workgroup sizes | Each kernel's workgroup size is picked per GPU (adapter name, vendor, limits) from a small candidate set, timed once and cached, instead of one fixed size for every GPU | Steps/s per workload against the fixed size; bit-identical fields | Shipped in v1.12.0: `box` +28 %, `rcs` +21 % on an M3 Pro, bit-identical |
| 2 | Subgroup reductions | Reductions (energy, norms, maxima, dot products) use subgroup operations where the adapter supports them, with the shared-memory tree as the fallback | Reduction time and steps/s for heat and fluid (iterative solvers); results within the existing reduction tolerance | Shipped in v1.12.0: GPU reductions +50 to +100 % |
| 3 | Unified-memory readbacks | On unified-memory adapters, results the CPU reads (probes, monitors, views) avoid the extra staging copy where wgpu allows mapping the data directly | Readback time per step and frame time while running; bit-identical data | Shipped in v1.12.0: reading back all fields 41 % faster (16.6 to 9.9 ms) |
| 4 | Many steps per submit | Several time steps are recorded into one command buffer and submitted together, with the count chosen so the view and input stay responsive | Steps/s with the window hidden and shown; bit-identical fields | No separate change: the solver already submits many steps at once; v1.12.0 made auto speed time the steps alone and keep a hidden window at full speed |
| 5 | Brick (Morton) field layout | Fields are stored in small 3D bricks in Morton order so neighbouring cells sit close in memory, improving cache use in the stencils | Steps/s and Mcell/s on the large FDTD grid and fluid cavity; bit-identical fields | Not kept: measured, not faster (best brick 91.5 against 93.3 steps/s; [docs/architecture.md](docs/architecture.md)) |
| 6 | Preview speed (opt-in f16 storage) | An explicit "preview speed" mode stores chosen fields in 16-bit floats ([IEEE 754-2019](docs/standards.md#ieee-754) binary16) and computes in 32-bit; never the default, never used for validation | Steps/s against binary32, and an accuracy test per field against the binary32 result; only fields that pass are offered | Shipped in v1.12.0 as `solver.precision: "preview"`: +16 % on plane-wave scenes |
| 7 | Adapter maximum buffer limits | The device is requested with the adapter's own maximum buffer and binding sizes instead of the portable defaults, so large grids fit without splitting | Largest grid that runs, and steps/s on the large FDTD grid | Shipped in v1.12.0 |
| 8 | No App Nap or idle sleep during runs | While a run is going, HEM holds a user-initiated activity (`NSProcessInfo beginActivityWithOptions:` with `NSActivityUserInitiated` and `NSActivityIdleSystemSleepDisabled`) and ends it when the run stops; on Windows `SetThreadExecutionState` does the same; elsewhere it does nothing | A test that the activity is held during a run and released when it stops; a long run with the window hidden, steps/s before and after | Shipped in v1.12.0 |
| 9 | Solver threads on performance cores | Solver and worker threads set `QOS_CLASS_USER_INITIATED` (`pthread_set_qos_class_self_np`) so macOS schedules them on performance cores | CPU-side solver steps/s and the hidden-window long run | Not kept: +0.4 % on the GPU demo (within the spread), CPU reference solver 1.3 % slower under load |
| 10 | Compiler tuning | Apple Silicon CPU target (`-mcpu=apple-m1`, so every Apple Silicon Mac runs it) on arm64 macOS only; link-time optimisation for Release builds on every CI compiler that supports it; profile-guided optimisation as an opt-in build option trained on the reference workloads, used in releases only if measured faster and reproducible | Steps/s of every workload, CPU-heavy ones (CPU reference, heat, fluid set-up) above all | Not kept: not measurably faster (PR #245 closed) |
| 11 | Apple Accelerate | CPU-side FFTs (vDSP) and dense linear algebra (BLAS, LAPACK) use Apple's Accelerate framework on macOS, with the portable code as the fallback elsewhere | Time of the CPU FFT and linear-algebra steps (spectra, far field, small dense solves); results within the existing tolerances | Shipped in v1.12.0: FFT of 2^22 points 3.9 to 0.18 s; far field over 362 directions 309 to 28 ms |
| 12 | Lower redraw rate while running | On high-refresh displays the view redraws at a lower rate while a solver runs, while input is still handled every frame, so more GPU time goes to steps | Steps/s with the window shown at 120 Hz; input-to-response time unchanged | Shipped in v1.12.0: 30 frames a second while a run goes, on every display |
| 13 | Native Metal kernels | Hand-written Metal kernels for the hottest loops, adopted one kernel at a time and only where measured clearly faster than the WGSL kernel; WGSL stays the portable path and the reference | Steps/s per kernel against WGSL; results within the GPU-versus-CPU tolerance | Benchmark only, not adopted: same results, under 3 % faster; WGSL stays ([docs/metal-kernels.md](docs/metal-kernels.md)) |

**Results: shipped in v1.12.0 (tag v1.12.0, 2026-12-19)**

The planned v1.11.1 patch release was folded into v1.12.0. Measured on an Apple M3 Pro (Metal,
Release builds), v1.11.0 against v1.12.0, each figure the median of alternating runs:

| Workload | v1.11.0 | v1.12.0 |
| --- | --- | --- |
| Live app, demo scene, window visible | 32 steps/s | 177 steps/s |
| Live app, demo scene, window minimised | 31 steps/s | 224 steps/s |
| `bench_workloads` fdtd_demo | 224 steps/s | 309 steps/s (+38 %) |
| `bench_workloads` fdtd_large | 41.2 steps/s | 55.9 steps/s (+36 %) |
| `bench_workloads` heat_explicit | 56.3 steps/s | 129.6 steps/s (+130 %) |
| `bench_gpu` box / rcs / pw | 86 / 135 / 80 steps/s | 147 / 240 / 129 steps/s (+62 to +78 %) |
| Far-field transform, 362 directions | 309 ms | 28 ms |
| CPU FFT, 2^22 points | 3.9 s | 0.18 s |
| GPU reductions (field energy, a sum) | 220 / 3.5 per s | 331 / 7.0 per s (+50 %, +100 %) |
| Readback of all of E and H | 16.6 ms | 9.9 ms (−41 %) |
| 16-bit preview, plane-wave scenes | full precision | +16 % |

Implicit heat, acoustics and fluids did not change beyond run-to-run spread. Every result
digest is identical between v1.11.0 and v1.12.0.

Not kept, because measured and not faster: Apple CPU tuning, link-time and profile-guided
optimisation (item 10, PR #245 closed); worker-thread QoS (item 9, taken out of PR #246: +0.4 %
on the GPU, 1.3 % slower for the CPU solver under load); the brick memory layout (item 5);
native Metal kernels (item 13, a benchmark only, [docs/metal-kernels.md](docs/metal-kernels.md)).

**Decisions (the user's)**

- Keep wgpu (WGSL) as the only GPU path; no native Metal path.
- Pace frames at 30 a second while a run goes, on every display, and spend the rest on steps.
- 32-bit floats stay the default (Phase 1.9, "Precision strategy").

**Next in Phase 12f (v1.13)**

| # | Item | What it does | Rule | Status |
| --- | --- | --- | --- | --- |
| 14 | Material-ID packing | The per-cell material IDs are stored in 8 or 16 bits, chosen per scene from how many materials it has; lossless, so results are bit-identical | Kept only if faster | In progress |
| 15 | Photon workload and faster photon sampling | A photon-detector workload joins the reference benchmark set; photon sampling, histograms and CSV export get faster | The same seed gives the same events; kept only if faster | In progress |

**Windows and Linux speed round (on hold)**

On hold until a Windows or Linux machine with a real GPU is available to measure on; CI has
only software GPUs, which cannot show whether a change is faster. The cross-platform items
already apply there (workgroup tuning, subgroup reductions, the adapter's limits, preview
precision, frame pacing, and the portable FFT and far-field changes). The Mac-only
items get their equivalents, each measured and kept only if faster:

- **FFT and dense linear algebra**: a library whose licence is compatible with HEM's proprietary
  licence, pocketfft or Intel MKL (FFTW is excluded because it is GPL).
- **Thread priority**: opting out of Windows EcoQoS, and thread priority on Linux.
- **Compiler**: x86 AVX2 code paths chosen at run time, so the same build still runs on older
  CPUs.
- **No sleep during runs on Linux** (inhibit idle sleep while a run goes), as item 8 does on
  macOS and Windows.
- **Hand-written CPU SIMD** for the CPU hot spots (CPU particle-in-cell and plasma, mesh import
  and voxelisation, the CPU reference solver): NEON on Apple silicon and AVX2 with run-time
  dispatch on x86, each with a plain C fallback, with results identical to the fallback. No
  inline assembly: it is not portable, MSVC has none on x64, and it is hard to maintain.
- **CUDA is not planned**, for the same reasons as native Metal: a second GPU path to keep
  identical to WGSL, with no measured gain to pay for it (item 13).

**Memory and compression**

Compression does not make results more accurate by itself; it lets a finer grid fit in the same
memory, and the finer grid is what improves accuracy.

- **Material-ID packing**: item 14 above.
- **Sparse allocation, skipping empty space**: Phase 9 (sparse bricks); expected 50 to 90 % less
  memory on mostly empty scenes.
- **Stronger compression of saved results, time series and checkpoints**: Phase 11; lossless
  by default, with an optional error-bounded mode for large time series.
- **Shared-exponent (block floating point) field storage**: research only. If it is ever built,
  it is opt-in, and only for fields where the validation tolerances still hold.

Requirement IDs are added to [docs/requirements.md](docs/requirements.md) as each item is built.

## Phase 12g—One tool: capabilities, tools panel and project home

The owner approved this direction on 2026-12-19 (the **Unified**, **ProjectHome**,
**ModelTools** and **Capabilities** mock-ups). DESIGN.md "One tool, not a bundle" holds the
rules; this phase breaks them into pull requests. It is how "One universal tool" above looks
to a person: one tool that shows only what a project uses, not a bundle of programs. It
follows ISO 9241-110 ([ISO 9241-110:2020](docs/standards.md#iso-9241-110)) and ISO 9241-112
([ISO 9241-112:2025](docs/standards.md#iso-9241-112)) for the interaction and the presentation,
the human-centred process of ISO 9241-210 ([ISO 9241-210:2019](docs/standards.md#iso-9241-210))
(moderated sessions before the minor release that ships it), [WCAG 2.2](docs/standards.md#wcag)
level AA, and serves interaction capability in ISO/IEC 25010:2023. Project words follow
ISO 21502 ([ISO 21502:2020](docs/standards.md#iso-21502)).

Every item is local first: it works on one machine, offline, with no account, for one person
and the local agent over MCP ([MCP 2026-07-28](docs/standards.md#mcp)). What needs a network or
an account is in Phase 15, "Networked and account features (last)".

Each item is one pull request with UI and MCP parity, DESIGN.md and docs updated, a CHANGELOG
entry, the gui-smoke screenshots and the accessibility walk. Requirement IDs go into
[docs/requirements.md](docs/requirements.md) with their tests when each item is built; the test
names below are the planned ones.

| Item | Content | Acceptance tests | Base |
| --- | --- | --- | --- |
| 12g.1 Capabilities in the document | A capability registry (Modelling, Electronics, Drawings, Project management, one per physics module, World, Generate, Content; a module or plugin registers its own); the project's set as a document option; one operator `capability.set` (one undo step) used by the app, templates and MCP; every operator, panel, tab, menu item, inspector section, library section and health check names its capability; old projects open with the capabilities their contents use, so nothing disappears | `unit.capabilities`: turning a capability off and on gives a byte-identical document, undo restores the set, `.hem` round trip, every operator names a known capability; `unit.option_parity` and `unit.operator_parity` cover the operator; `gui.capabilities_mcp`: the set changed through MCP shows in the app in the same frame and the reverse | Phase C0 items C0.1 and C0.2 |
| 12g.2 No trace when off | Menus, context menus, the command list, side-panel tabs, tree groups, inspector sections, library sections, view types, health checks and shortcut hints are filtered by the capabilities that are on | `gui.capability_off`: for each capability in turn, off: no node of it in `app_ui_tree`, no menu or context-menu item, no tab, no drawn label (`hem_ui_audit_text`); on again: all back; screenshots of a heat-only project | 12g.1 |
| 12g.3 Search finds what is off | The command search lists tools of capabilities that are off, dimmed, with "Turn on Electronics to use this" (the capability's name); choosing it turns the capability on (one undo step) and starts the tool | `gui.search_disabled_tool`: type a tool's name with its capability off, it is listed with the hint, Enter turns it on and opens the tool; `gui.a11y` names the row and its hint | 12g.2 |
| 12g.4 Capabilities page, suggestions and new projects | The project home's Capabilities page (groups, a toggle and one line each, Apply a template, Ask the agent); suggestions from detectors each capability registers, one-click **Turn on** and **Not now**, never automatic, a dismissal kept per project; File > New project: "What are you making?" with templates (each listing its capabilities) or a description while an agent is linked | `unit.capability_suggest`: a detector suggests, nothing turns on by itself, a dismissed suggestion stays dismissed until its reason changes; `gui.new_project`: a template sets its capabilities; `gui.a11y_capabilities` walk; screenshots at 1x, 2x and the narrow window | 12g.1 |
| 12g.5 Side panel tabs | The left panel becomes tabs: Project (today's Scene tree grown into the outliner, Phase 12b item 1), Tools, Library, and Tasks while project management is on; each tab shown only with content | `gui.side_tabs`: tabs follow the capabilities, Tab order tabs then content (WCAG 2.2 2.4.3), the tab kept in `prefs.txt`; screenshots | 12g.2, Phase 12b item 1 |
| 12g.6 The Tools tab | Context sections from operator metadata (each operator names the selection kinds it applies to): create with nothing selected; sketch tools and constraints; face tools; routing for a net; edit and sculpt for a mesh; physics, boundaries and probes for a region; each row with name, one-line description and shortcut; Your recent (this session, and over time only with the opt-in records of Phase 12e item 5), Favourites (pinned, in the prefs), All tools grouped and folded; a picked tool's settings open in the panel from the option schema, with its preview in the view, OK and Cancel; never a dialog over the model | `unit.tools_context`: selection kind to tool list for every kind; `unit.keymap_clash`: no shortcut clash within a context; `gui.tools_panel`: through `app_ui_act`, pick a face, pick a tool, its settings show in the panel and no sheet opens over the view, Esc cancels with the document unchanged; `gui.a11y` over every row | 12g.5, C0.1 |
| 12g.7 Nothing over the view but the content | The working area draws only the navigation gizmo with its view column (Phase 12.1), the selection pill, the corner label and a lens's colour bar; today's field header and hint line move into the view's header and the status bar | `gui.view_clear`: every control and label drawn over a view is one of the allowed four, in every view type and at 75 % to 200 %; `gui.a11y_3d_*` unchanged; screenshots | 12g.5, Phase 12.1 |
| 12g.8 Layouts, split views and cross-probing | Workspaces as layout presets from **Layout** in the top bar (presets follow the capabilities; the person's own saved by name); split views of any editors, each with a header naming its editor and what it shows; one selection across every view and window (the selection service of C0.5), with the inspector saying where the selection is shown | `unit.layout_presets`: a preset changes no document data; `gui.split_views`: two editors side by side, each with its own camera; `gui.cross_probe`: select in one view, highlighted in every other and in the inspector, through the app and MCP | 12g.7, C0.5, Phase 12b item 4 |
| 12g.9 Simulation as a lens; one inspector | A result shown over design views as a lens with its colour bar and value at the pointer, chosen in the view's header; a requirement's verdict beside the value in words; the right panel as the one inspector with sections (shape, electrical, material, physics, results, requirement, task, comments) | `gui.lens`: a heat result on the 3D view, colour bar and readout present, the description for screen readers names the lens; `unit.inspector_sections`: sections follow the aspects and the capabilities | 12g.8, Phase 12b items 1 and 2 |
| 12g.10 One search | ⌘K (Ctrl+K) and the top bar's search field find commands, tools, objects, nets, variables, results, settings, help pages and people (the authors in the project's history), grouped by kind | `unit.search_index`: every kind indexed, ranking stable, 20 most used commands within 3 typed characters (DESIGN.md usability goal); `gui.palette_kinds` | 12g.3 |
| 12g.11 One health list | **Health** in the top bar with its count; one list of every check (sketches, rules, requirements, out-of-date simulations, drawing checks, pre-run checks) from providers each capability registers; Go to and a fix per row | `unit.health`: providers follow the capabilities, counts match; `gui.health_goto`: Go to selects the object and shows it in a view | 12g.2, Phase 12b item 5 |
| 12g.12 Project home and tasks | Project home: status cards, milestones, task board (To do, Doing, In review, Done), activity, watching; tasks as document entities with owner, date and milestone, linked by stable id to design objects (selecting a task selects them), assignable to the agent, which works and reports through MCP; notifications on this machine | `unit.tasks`: links survive rename and undo, a task's objects resolve; `gui.project_home` screenshots and a11y walk; `gui.agent_task`: a task assigned to the agent is picked up through MCP and its changes are labelled "Agent" and undoable | 12g.4, C0.3 |
| 12g.13 Requirements as live checks | Requirements in the document that name a result and a limit, re-checked when the design or its simulation changes, shown on the cards, the inspector, the health list and beside the value in views (ISO/IEC/IEEE 29148) | `unit.requirement_check`: pass, fail and out of date on a fixture as a variable changes; `gui.requirement_lens`: a failing limit shows its words beside the value | 12g.9, 12g.11 |
| 12g.14 Branches, reviews, releases and changes, local | Branches of the project from the operation history (C0.2), compare (parameters, geometry overlay, netlists) and merge; reviews, releases, change requests and change orders as local records with where-used (Phase C14 and the release, change and requirements management that follows it); templates for project kinds | `unit.branch_merge`: three-way merge of operations, conflicts listed; `unit.where_used`; `gui.compare` screenshots | 12g.12, C0.2, C0.3 |
| 12g.15 Pie menus (optional) | Pie menus as an optional mode, off by default (owner decision, 2026-12-19), every item also in the menus, the search and on the keyboard; keyboard-navigable and named for screen readers | `gui.pie_menu`: off by default, on through Settings and MCP, Tab and arrows reach every item; `gui.a11y` | 12g.6 |
| 12g.16 Cross-domain integration | One project through the whole path | `integration.one_tool`: a template sets Modelling, Electronics, Heat and Project management; a processor selected on the board is selected in 3D; the heat lens shows its temperature; its requirement fails; a task is assigned to the agent through MCP, which changes a variable; the requirement passes; Electronics off leaves no trace (as 12g.2) and on again gives the board back unchanged | 12g.1 to 12g.13 |

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-UI-011, REQ-UI-012, REQ-UI-013, REQ-UI-014, REQ-UI-015, REQ-UI-016, REQ-UI-017.

Order: 12g.1 to 12g.3 first (they make "everything earns its place" true and are cheap), with
Phase C0 items C0.1 to C0.3; then 12g.5 to 12g.7 with Phase 12b items 1 and 2; then 12g.4,
12g.8 to 12g.11; then 12g.12 to 12g.14 and 12g.16; 12g.15 when the Tools tab exists.

## Phase 13—Automation, scripting, optimisation

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-MCP-002, REQ-MCP-004, REQ-MCP-005, REQ-SEC-002, REQ-SEC-003.

- CLI: `hem-cli run world.json`, per-module flags, sweeps, checkpoints, `--gpus`.
- **MCP (full parity, a rule)**: every option of every module, generated from the option schema, readable and writable by agents; tools to create/edit/delete every scene item, region, material and coupling; run/pause/step/checkpoint/restore; read any field, slice, probe, monitor or result; drive the views (camera, slice, volume settings) and export images; run sweeps, optimisations and validations; inspect the energy budget, logs and errors. Resources for the material library, the option schemas and the scene format. No rate limiting of tool calls on the local link (remote clients: the gateway below); safety limits only where they protect the machine, configurable and reported to clients; a CI check that nothing in the app or C API is missing from MCP. The design suite's MCP surface is described at the end of Part C.
- **Agents can do everything a person can.** Beyond the scene and results: load and unload
  physics modules and plugins (Phase 12d); open, move, dock and close windows, panels and
  workspaces; change layouts, density, size and appearance; drive playback (go to, speed, loop,
  markers) on any axis; save, open, resume and replay projects; and run every operator in the
  registry. Each new feature reaches MCP through the operator registry and option schema, never
  by hand, so the parity check (REQ-MCP-001) covers it automatically. The only confirmations
  are the ones the person sets; by default, spending money, deleting data and sending data off
  the machine (Phase 12c item 7).
- In-app agent link: same tools.
- **Agent gateway for a large tool surface** (pure C11 in `src/mcp/`, no outside service, no
  network call, no new runtime). Parity means hundreds of tools today and thousands once every
  module is in; sending every description up front costs agents most of their context. The
  gateway keeps the full tool list for clients that want it and adds a small, always-on set:
  1. **Discovery instead of a full list.** A handful of core tools stay listed (status, run,
     read results, the UI tree); every other operator is found through `tool_search`
     (ranked matches with one-line summaries, filters by module, domain, read-only or
     destructive, and paging), `tool_describe` (one tool's full input schema, examples and
     units) and `tool_call` (run any tool by name). When one match is clearly best, the
     search returns its schema too, so a task can take one round trip instead of three. The
     server remembers which schemas a session has fetched and does not resend them. The full
     `tools/list` stays available, and a client setting picks full list, gateway or both.
  2. **Search built in C over the operator registry.** An index built at start-up from the
     operator registry and option schema: names, summaries, parameter names, units, module and
     domain tags, menu paths and keywords. Ranking is BM25 with field weights, plus trigram
     matching for typos and partial words, plus a curated synonym table kept next to the
     operators (for example "permittivity" and "dielectric constant", "fillet" and "round").
     It rebuilds when a module or plugin loads. An optional meaning-based ranker is a small
     embedding model run in C on the CPU (int8, weights shipped as a data file pinned by
     SHA-256) and on the GPU when one is free; the word ranker stays the default and the
     fallback.
  3. **Plans: several steps in one call.** `plan_run` takes an ordered list of tool calls,
     where a step can use an earlier step's output (`$step[2].id`), with per-step checks, stop
     or continue on error, and a dry run that checks every step's input against its schema
     without changing anything. A plan is one undo step: one undo reverts the whole plan, and a
     failed step rolls the plan back unless the caller asked to keep partial work. The result
     lists every step's outcome and time.
  4. **Large results are never cut silently.** Any answer over the size cap is shortened,
     marked as shortened with its full size, and kept in full as a result object
     (`hem://result/{id}`) that `result_read` pages through by byte range, row range or array
     slice. Fields, meshes, logs and tables are stored in their binary form with their
     schema, not as JSON text. Result objects expire by age and total size (both
     configurable) and survive a reconnect of the same session. Long work returns a job id at
     once; `job_status` and progress notifications follow it, and the finished job's output
     is a result object.
  5. **Approval tied to the exact input.** For the confirmations the person has set (by
     default spending money, deleting data and sending data off the machine, as above) a call
     first returns a preview of what will change and a one-time approval token bound to the
     SHA-256 of the canonical input, the session and a short expiry. The call runs only with
     that token and that exact input; any change to the input needs a new preview. Previews
     and approvals show in the app, so the person sees what the agent is about to do. The
     docs state the limit honestly: the server cannot prove that a person read the preview.
  6. **Audit trail.** Every call is recorded: time, session, client name, tool, outcome,
     duration, and the SHA-256 of the input and the output instead of the data itself, so the
     trail can be shared without leaking a design. Recording raw inputs is an opt-in for
     debugging. The trail is append-only with each record chained to the hash of the one
     before, readable in the app and through MCP, and exportable.
  7. **Limits for remote and shared clients.** The local link keeps no rate limit. Once HEM
     is reachable from other machines (Phase C14c), each remote client gets a configurable
     call rate, a cap on concurrent calls and jobs, and a GPU-time budget, reported in
     `initialize` and in every refusal so clients can back off.
  8. **Discovery quality is measured.** A test set of real requests with known right tools,
     run in CI: how often the right tool is first and how often it is in the top five, tracked
     per release with a floor that fails the build. A second test feeds wording hidden inside
     scene names, notes and file contents to the search and checks that it cannot change which
     tools appear or bypass an approval. A benchmark records tokens, round trips and time per
     task for full list against gateway.
- **The whole interface for agents** (v1.8.0): the app's accessibility tree, the one screen readers get, served on the agent link as `app_ui_tree` and the subscribable resource `hem://ui/tree` (stable ids, filters, bounded answers, changes since a revision; REQ-MCP-004), with `app_ui_act` acting on any control through the screen reader's own action path (REQ-MCP-005); only on the app's link, with secrets never returned (REQ-SEC-003).
- Python bindings (ctypes/cffi over the C SDK, shipped as a wheel built in CI) and a small embedded scripting option for in-app automation (decision: Lua is pure C and tiny—recommended).
- **Optimisation & inverse design**: parameter sweeps, gradient-free optimisers (Nelder–Mead, CMA-ES), then **adjoint methods** (adjoint FDTD for EM inverse design, adjoint heat/flow) for gradient-based shape/topology optimisation.
- **Design of experiments**: full and fractional factorial, central composite, Latin hypercube,
  Sobol and Halton sequences ([ISO 3534-3](docs/standards.md#iso-3534-3)).
- **Multi-objective optimisation** (NSGA-II class, [Deb et al. 2002](docs/standards.md#nsga-ii))
  with Pareto fronts, **Bayesian optimisation** for expensive runs, and robust and
  reliability-based design using the UQ below.
- **Design-space explorer**: every sweep, DOE or optimisation as a table with parallel-coordinate
  plots, scatter matrices, sensitivity ranking (Sobol indices) and the Pareto front; any row
  opens the design and its results (Phase 12b item 7).
- Uncertainty quantification: Monte Carlo/Latin hypercube over material and geometry tolerances.
- **Engineering models as design variables**: the inputs of computational engineering models
  (Phase C15) are the variables of every sweep, design of experiments, optimisation and
  uncertainty study above; headless batches (item C15.11), gradients through the field geometry
  kernel and the adjoint solvers (item C15.15), and Pareto fronts with robustness (item C15.20).
- **Cross-domain design**: generators, optimisation and uncertainty studies that span several physics and disciplines at once, reduced and system models, lifecycle, cost and carbon objectives (Phase 13b).
- Plugin SDK: see Part F (stable C ABI, every plugin feature exposed in the app and through MCP).

## Phase 13b—Cross-domain design

Owner decision, 2026-12-20: HEM mixes all its fields so that one design is reasoned about
across every physics and every discipline at once, the way an engineer who knows every field
would. This is "One universal tool" applied to the physics and the engineering knowledge, not
only to the data: the same object is a part, a heat source, a radiator, a load path, a cost and
a carbon footprint, and a change made for one reason is checked against all the others.

It builds on what is already planned and adds no side system: the world, field registry,
coupler and scheduler of Phase 1, the physics of Phases 2–8e, the world layer of Phase 7, the
optimisation and uncertainty studies of Phase 13, the engineering models and generators of
Phase C15 (items C15.1–C15.44), and requirements as live checks (Phase 12g.13). It is not a
capability of its own (DESIGN.md, "One tool, not a bundle"): its views and checks appear with
the capabilities a project has on, and a coupling that needs a capability that is off is
suggested, never turned on by itself (DESIGN.md rule A.4).

Every item is local first. Live connections to measured data and online life-cycle data are in
"Networked and account features (last)" (Phase 15). Each item is one pull request with UI and
MCP ([MCP 2026-07-28](docs/standards.md#mcp)) parity, docs, a CHANGELOG entry and tests;
tolerances are stated and never loosened; energy budgets close where the physics conserves
energy (Phase 1.4). Requirement IDs go into [docs/requirements.md](docs/requirements.md) with
their tests when each item is built; the test names below are the planned ones.

| Item | Content | Acceptance tests | Base |
| --- | --- | --- | --- |
| 13b.1 Coupled by default where physics interact | When two modules that are on share an object, the coupler (Phase 1.4) wires the couplings whose fields one provides and the other reads (losses → heat; heat → material properties → EM detuning; heat → stress → deformation → EM geometry; flow ↔ heat; vibration ↔ acoustics ↔ structure; particles ↔ fields). Couplings whose effect depends on size are estimated first with dimensionless measures (temperature rise, frequency shift against bandwidth, deformation against wavelength, energy exchanged against the budget) and proposed with the estimate in words; the person or the agent accepts, and the choice is one undo step. Every accepted coupling reports energy sent and received | `unit.coupling_detect`: on fixtures (a powered antenna on a lossy substrate, a heated board in a duct, a panel in a sound field) the detector lists the expected couplings and no others, with estimates within 10 % of the coupled run; `validation.coupled_detuning`: a dielectric resonator heated by its own losses shifts in frequency by the analytic −½ Δε/ε f within 2 %, and a dipole's resonance moves with thermal expansion by the analytic 1/(1 + αΔT) within 2 %; the world energy budget closes within the Phase 1 tolerance on both | Phase 1.4, Phases 2, 3, 4 and 5 |
| 13b.2 Shared fields as the common language | Every module reads and writes named fields from one vocabulary (temperature, stress, strain, displacement, density, velocity, pressure, current density, loss density, species, dose and the rest), each with one quantity and unit per ISO 80000 ([ISO 80000-1:2022](docs/standards.md#iso-80000-1)), so any domain's output is any other domain's input; generators read fields as inputs (item C15.8) and write them as outputs | `unit.field_vocabulary`: every registered field names a quantity and unit from the vocabulary, wiring refuses a unit mismatch with the reason, a generator takes `heat.T` from a run as its input and regenerates when the run changes | Phase 1.2, C15.8 |
| 13b.3 Cross-domain generators and co-optimisation | One engineering model spanning domains: an antenna with its radome, its thermal mount, its board, its enclosure and its mast in wind, generated and optimised jointly with multi-objective and uncertainty studies (Phase 13); gradients through coupled adjoints where every module in the chain has one, gradient-free methods elsewhere | `validation.coupled_adjoint`: the gradient of a coupled EM → heat objective against central finite differences within 1e-2 relative; `integration.antenna_system`: the joint optimisation finds at least one design that dominates the design made by optimising each domain alone in turn, and repeats bit for bit from the same seed | C15.15, C15.20, C15.28, Phase 13 |
| 13b.4 System level: reduced models and system models | Reduced-order models ([Benner et al. 2015](docs/standards.md#model-reduction)) and surrogates generated from the full physics, each with a stated error bound and the parameter range it was trained on, so whole products, assemblies and fleets run fast; system models (block diagrams, control loops, state machines) coupled to the 3D physics by co-simulation; models exchanged through the Functional Mock-up Interface ([FMI 3.0.2](docs/standards.md#fmi)), import and export, for co-simulation and model exchange; system models written in the Modelica language ([Modelica 3.7](docs/standards.md#modelica)) read as an interchange, a subset first, with a report of what is not supported | `validation.rom_bounds`: a reduced model of a Phase 2 plate and of a Phase 3 duct stays within its stated bound against the full model at 100 random parameter points, and the bound is never exceeded; `unit.fmi`: the published reference units of the FMI project import and reproduce their reference results within their stated tolerances, and an exported unit passes the specification's checks; `validation.cosim_loop`: a PI temperature controller around a Phase 2 heater gives the analytic closed-loop step response of the first-order plant within 1 % | Phases 2, 3 and 13, C4 behavioural models |
| 13b.5 Lifecycle | Manufacturing (process simulation, print distortion of item C15.18, moulding and machining as they arrive), operation in its environment from the world layer (weather, terrain, sun, sea; Phase 7), ageing, fatigue ([Miner 1945](docs/standards.md#fatigue-damage)) and reliability from the simulated load histories, and end of life; cost and carbon as design objectives beside performance, carbon per [ISO 14067:2018](docs/standards.md#iso-14067) and the life-cycle assessment framework and requirements of [ISO 14040:2006](docs/standards.md#iso-14040) and [ISO 14044:2006](docs/standards.md#iso-14044) (goal and scope, functional unit, system boundary, inventory, impact assessment, interpretation, each recorded); inventory data comes from local libraries with every source recorded | `validation.fatigue`: the damage sum of a block-loading history equals the analytic Miner sum, and the life under a simulated wind history matches a hand calculation from the same S–N curve within 1 %; `unit.lca`: a fixture bill of materials rolls up to the hand-calculated inventory and carbon footprint exactly, and the study records functional unit, system boundary, cut-off and data quality; `integration.lifecycle_objectives`: cost and carbon appear with performance on one Pareto front and move when the material or process changes | C15.18, C15.20, Phases 5, 7 and C5c |
| 13b.6 Analogies across physics | The shared numerics library (Phase 1.9) recognises the mathematical forms the modules share (diffusion, waves, transport, potential problems, eigenproblems), so one solver, one set of verification methods (manufactured solutions and grid convergence, [Celik et al. 2008](docs/standards.md#gci)) and one set of generators serve every domain with that form; documented in [docs/numerics.md](docs/numerics.md), "Shared mathematical forms" | `unit.form_registry`: every module equation names its form; heat conduction and species diffusion with mapped coefficients give bit-identical fields through the one diffusion operator; one manufactured-solution test per form runs for every module that uses it and shows the expected order of accuracy | Phase 1.9 |
| 13b.7 Knowledge layer | Each engineering model and each module states its physics assumptions, validity limits (frequency, size against wavelength, Reynolds and Knudsen numbers, temperature range, small strain), the standards it follows and its validation evidence; credibility recorded per [NASA-STD-7009B](docs/standards.md#nasa-7009) and [ASME V&V 40-2018](docs/standards.md#vv-40); HEM warns when a design leaves a model's validity range (a lumped model used above its frequency limit) and suggests the higher-fidelity domain, in the health list and through MCP | `unit.validity_warn`: a lumped inductor whose size exceeds a tenth of the wavelength at the run's highest frequency raises a warning naming the limit and offering the 3D EM model; each limit type triggers on a fixture just outside it and not just inside; `unit.model_card`: every shipped model type and module has assumptions, limits, standards and evidence filled in (a CI check) | C15.1, Phase 12g.11 |
| 13b.8 Digital twin (later) | A design linked to measured data to calibrate its models (parameter estimation with uncertainty, Phase 13 Bayesian methods), terms per [ISO/IEC 30173:2023](docs/standards.md#digital-twin) and, for manufacturing, [ISO 23247-1:2021](docs/standards.md#digital-twin); local first, from files (CSV, [Touchstone 2.1](docs/standards.md#touchstone) and the other formats HEM reads); live connections are in "Networked and account features (last)" | `validation.calibration`: synthetic measurements from a known model with noise; calibration recovers the parameters within two standard errors; a new measurement file re-calibrates and the provenance records both files | Phase 13, Phase 11 |
| 13b.9 The agent as a cross-domain collaborator | Through MCP the agent sees all domains of the document at once: it lists couplings and their estimates, proposes cross-domain trade-offs, runs coupled studies and explains results with their evidence (validation report, assumptions, validity limits, standards); every step is an operator in the one history, visible and undoable (Phase 12c item 7) | `integration.mcp_polymath`: an MCP session on the 13b.10 fixture lists the couplings, proposes and applies a trade-off, runs a coupled study, reads the evidence and undoes each step in order; every answer equals a direct C API call | 13b.1–13b.7, Phase 13 |
| 13b.10 Flagship cross-domain integration test | A drone: airframe structure, propulsion aerodynamics and acoustics, motor electromagnetics and heat, battery chemistry and heat, the flight-controller board's EM and thermal behaviour, antenna coverage over terrain in weather, manufacturing, cost and carbon, in one document; each part checked against its validation basis, energy budgets closing, run through the app and through MCP only | `integration.drone` in CI at reduced size and nightly at full size: every sub-result within the tolerance of its own validation case, the world energy budget closes, app and MCP runs give identical results | 13b.1–13b.9, C15.44 |

**Everything through MCP.** Each item's operators, options, results and reports come from the
operator registry and option schema, so the parity checks (`unit.option_parity`,
`unit.operator_parity`) cover them. What each item adds:

| Item | Reachable through MCP |
| --- | --- |
| 13b.1 | Detected couplings with estimates and reasons; accept, reject and edit a coupling; energy sent and received per coupling |
| 13b.2 | The field vocabulary; read and write any field; wire any output to any input |
| 13b.3 | Cross-domain model types, joint objectives, coupled gradients, fronts and uncertainty results |
| 13b.4 | Build, validate and run reduced models with their bounds; system models; FMI import and export; Modelica import with its report |
| 13b.5 | Manufacturing, operation, fatigue, reliability, cost and carbon studies; the life-cycle study record |
| 13b.6 | The form of each equation; the shared solvers and verification runs per form |
| 13b.7 | Assumptions, limits, standards and evidence of any model; validity warnings and suggested models |
| 13b.8 | Measured data sets, calibration runs, calibrated parameters and their uncertainty |
| 13b.9 | The tools above, which are the agent's tools |
| 13b.10 | The whole drone study |

MCP acceptance tests, run in CI on the software adapters with MCP only and compared with direct
C API runs: `integration.mcp_couplings` (13b.1, 13b.2), `integration.mcp_cooptimise` (13b.3),
`integration.mcp_system` (13b.4), `integration.mcp_lifecycle` (13b.5),
`integration.mcp_knowledge` (13b.6, 13b.7), `integration.mcp_twin` (13b.8),
`integration.mcp_polymath` (13b.9) and `integration.drone` (13b.10).

Order: 13b.2 and 13b.1 with the next module coupling after Phase 1 (the field registry and
coupler exist); 13b.6 and 13b.7 alongside, since every later item uses them; 13b.3 after the
Phase 13 adjoint solvers and C15.20; 13b.4 and 13b.5 after Phase 13 studies and Phase 7; 13b.9
as each tool lands; 13b.10 when its parts exist; 13b.8 last among the local items, with its live
part in Phase 15.

## Phase 14—Quality, safety, security

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-QA-001, REQ-SEC-001.

- **Validation suite per module** (listed in each phase) runs in CI on small grids; a nightly/weekly workflow runs larger validation and publishes a validation report (tables + plots) as an artifact; tolerances never loosened to make a test pass.
- **V&V standards** (always the latest edition; editions and definitions live in [docs/standards.md](docs/standards.md)):
  - Electromagnetics: [IEEE Std 1597.1-2022](docs/standards.md#cem-validation) with Feature Selective Validation (FSV: amplitude, feature and global difference measures ADM, FDM and GDM, graded by GRADE and SPREAD); [IEEE Std 1597.2-2010](docs/standards.md#cem-benchmarks) (inactive-reserved) as a catalogue of canonical problems; the code-verification tests of [IEC/IEEE 62704-1:2026](docs/standards.md#sar) where they fit; antenna and radar terms per [IEEE Std 145-2025](docs/standards.md#antenna-terms) and [IEEE Std 686-2024](docs/standards.md#rcs).
  - Heat, fluids and other continuum physics: [ASME V&V 20-2009 (R2021)](docs/standards.md#vv-20) and ASME VVUQ 20.1-2024; solution verification by the grid convergence index of [Celik et al. 2008](docs/standards.md#gci) (observed order of accuracy, Richardson-extrapolated value, GCI band); validation reported as comparison error E ± validation uncertainty u_val. Structures per [ASME V&V 10-2019](docs/standards.md#vv-10); medical-device contexts per [ASME V&V 40-2018](docs/standards.md#vv-40); terms per [ASME VVUQ 1-2022](docs/standards.md#vv-terminology); credibility reporting per [NASA-STD-7009B](docs/standards.md#nasa-7009).
  - Process: [IEEE Std 1012-2024](docs/standards.md#vv-process): each requirement traced to the validation cases and report rows that verify it.
  - Nightly validation report: `.github/workflows/validation.yml` runs every case on standard GitHub-hosted runners (no paid runners) and publishes the report as Markdown, HTML and JSON workflow artifacts. GPU cases run on software adapters (lavapipe, WARP, the hosted macOS virtual GPU); real-hardware runs are listed separately once they exist.
  - Honest wording: HEM follows the procedure of these standards; no body certifies simulation software and HEM claims no certification.
- Coupled-physics benchmarks (microwave heating, conjugate heat transfer, thermal stress of an antenna, aeroacoustic cylinder tone).
- Energy-conservation and determinism tests for every module; GPU-vs-CPU reference implementation for every kernel (small grids), as today.
- Sanitizers, TSan, cppcheck, clang-tidy, MSVC /analyze on all new code (as today); **fuzzing** of every parser (scene v2, GRIB/NetCDF/GeoTIFF readers, mesh importers, MCP JSON) in a CI fuzz job; size/count limits for all new inputs; untrusted data files never trusted.
- **Untrusted paths in documents** (shipped in PR #269 for v1.13): mesh paths in scene files
  and projects are confined to the document's own folder, resolved with every link, against
  path traversal, link following and exposure of other files
  ([CWE](docs/standards.md#cwe)-22, CWE-59, CWE-200). A path outside it needs permission for
  that one open: a confirmation in the app (Don't load is the default, nothing is remembered),
  `--allow-outside-meshes` in the CLI, `allow_outside_meshes` in MCP. Mesh files must be regular
  files (no devices, pipes, sockets or folders), and a save embeds only meshes the session was
  allowed to load. Later readers of other external files (terrain, weather data, textures) follow
  the same rule.
- Licence review of every new dependency (THIRD_PARTY_NOTICES), SHA-256-pinned downloads as today; data-set licences (terrain, building, material data) recorded.
- Documentation per module: theory, numerics, limits, validation results, examples; `docs/` grows `physics/*.md`.

## Phase 14b—Documentation (one source, everywhere)

1. **One source for every option.** Each option is defined once in its option schema with
   description, unit, range, default and the standard it follows. The tooltip, the "?" help in
   the app, the reference page in `docs/` and the MCP tool description are generated from it, and
   a CI check fails when any of them is missing or stale.
2. **Help inside the app.** All of `docs/` ships inside HEM, so it works offline and matches the
   installed version; F1 or "?" opens the page for what is in focus; the command palette searches
   it.
3. **Docs website.** Generated from the same files for every release, with a version picker.
4. **Each physics module** gets theory, numerics and limits pages, and a validation page that CI
   generates from the actual test results (tables and plots against the reference), so it shows
   what the engine does today.
5. **Tutorials in the app.** Each opens a real example scene with its steps beside it, and its
   steps are checked in CI the way the GUI tests are.
6. **What's new.** Shown once after an update, generated from the CHANGELOG.

## Phase 14c—Standards everywhere, kept by people and by agents

HEM keeps its rules as checks, not as guidance, because a check holds for a person, a script and
an agent alike. Two boundaries cover everything that reaches HEM:

- **Agents that use HEM** (the in-app agent and any MCP client):
  - every MCP call goes through the same validators as the UI (units required and converted,
    ranges, physical limits), so an agent cannot set what a person could not;
  - every result carries its unit, method, the standard it follows, its validation status and
    its uncertainty;
  - a `hem://standards` resource serves the standards registry (docs/standards.md), and the
    server instructions state HEM's rules;
  - a report tool writes results with their citations, so summaries cite correctly;
  - everything an agent changes appears in the outliner and the undo history.
- **Agents and people who change the code:**
  - `AGENTS.md` at the repository root (the vendor-neutral convention many coding agents read)
    points to CONTRIBUTING.md, DESIGN.md, PLAN.md and the standards registry;
  - every rule that matters is also a CI check; to the existing gates (citations, docs updated,
    traceability, units on screen, design tokens, no rims, formatting, MISRA, fuzzing) add:
    every option has its schema text, help page and MCP entry; generated docs are current; every
    MCP output carries units; commit messages and branch names follow the conventions; a word
    list for the public repository;
  - local pre-commit hooks run the fast checks before anything leaves the machine.
- **No option breaks a standard.** Every option's allowed values come from its schema and stay
  within the standards it follows; there is no "unsafe" or override switch to step outside them.
  Options that trade accuracy for speed (a coarser grid, stopping early, a bounded-error
  recording) stay within the standard's procedure and always show the resulting error estimate.
  A CI check fails when an option has no bounds or no standard named.
- **Honest limit**: HEM cannot control what an outside agent writes elsewhere; it guarantees that
  nothing that reaches the engine or the repository breaks the rules.

## Phase 14d—Hardening after v1.14.0 (depth before breadth)

HEM grew quickly in breadth; this phase makes what exists dependable before new physics areas
start. No new physics module begins until items 1–4 are done.

1. **Validation on real GPU hardware.** A scheduled workflow runs the validation suite on real
   discrete GPUs from at least two vendors besides Apple silicon, on short-lived rented machines
   within the project's runner budget. Results join the nightly report
   ([IEEE Std 1597.1-2022](docs/standards.md#cem-validation) for EM cases, [ASME V&V 20-2009
   (R2021)](docs/standards.md#vv-20) for the rest) as their own rows beside the software-adapter
   runs, so driver differences, memory limits and speed are measured, not assumed.
2. **Finish what is open.** 6.3b (cathode yield against E/N, so the Paschen curve meets FSV GDM
   ≤ 0.4), 6.7b (grid-independent granular rheology), 6.8 (the Phase 6 integration scene), the
   cross-check of the built-in argon collision data against the reviewed Phelps and Petrović set,
   the next 12g batch and C0.5. Each closes with its stated validation, tolerances unchanged.
3. **Every feature reachable and usable.** For each GUI feature, a scripted test starts from
   launch and reaches it using only visible controls (menus, tabs, buttons, shortcuts), then uses
   it, within a frame-time budget (no frame over 250 ms, steady interaction at the display's rate).
   A feature that is hidden behind another panel's state fails the test. The README feature list
   is generated from the capability registry, so it cannot fall behind a release.
4. **CI within a time budget.** Each test declares a time budget; the suite fails when a test
   exceeds it, instead of raising job limits. GPU tests use small particle and grid capacities
   and read results back only where the check needs them. The slowest platform job is split
   across parallel jobs. Target: a PR's slowest required job under 60 minutes.
5. **No endless loops.** A static check flags loops whose exit depends on a floating-point value
   that can be infinite or NaN, or on a step that can underflow to no progress
   ([CWE](docs/standards.md#cwe)-835); every such loop gets an iteration bound or an integer
   count. Fuzzing extends to the sketch solver and sketch geometry (huge, tiny, infinite and NaN
   coordinates).
6. **Error budget per module.** Each module's docs page states where f32 is enough and where it
   uses compensated sums or wider precision, with a test for its longest supported run.
7. **Early users.** A small opt-in preview group gets each release candidate. Crash reports are
   local first and sent only with the user's consent, with no scene data; what is used and what
   fails decides the next priorities.
8. **Release steps as one script.** Preview build, HiDPI check, signing, version checks and
   install run from one script with a checklist report, so no step can be skipped.

*Done when:* all eight items are complete, the validation report has real-hardware rows, and a
full release goes through the single release script.

## Part C—The design suite: CAD, electronics, and 3D content creation

HEM becomes the place where things are **designed, built, animated and simulated** in one document: a part drawn in CAD, the circuit board inside it, the textured and animated model of the product, and the physics of all of it share one data model, one undo history, one file and one MCP surface. Nothing is exported between tools to be simulated; the design *is* the simulation input.

Every feature below follows the ground rules: editable in the app **and** through MCP (generated from the same option schema and operator registry, Phase C0), validated where it has a correct answer, documented, and kept in DESIGN.md's theme.

**Breadth target.** In each area of Part C, HEM offers at least what the leading cloud
parametric CAD tools, the leading PCB design tools with their cloud collaboration platforms,
the leading open 3D content creation suites and the leading computational-design tools
offer. The parity checklist is kept in `docs/parity.md`, one line per capability with the phase
that delivers it. A CI check fails when a line has no phase.

Beyond that target, because HEM's solvers share the design's document:

- **Physics while designing**: an interactive-speed preview (Phase 1 "two speeds") of the chosen
  physics updates as geometry, parts or routes are edited, with the accurate run one click away.
- **EMC pre-compliance**: radiated and conducted emissions of a board or product computed with
  HEM's EM solvers and compared with limit lines ([CISPR 32](docs/standards.md#cispr-32),
  [FCC Part 15](docs/standards.md#fcc-15)), with immunity set-ups from the
  [IEC 61000-4](docs/standards.md#iec-61000-4) series.
- **Simulation-aware layout**: placement and routing scored live by board temperature and EMI
  from the solvers.
- **Digital twins**: a released design linked to measured data from the real product (sensor
  logs, thermal images; Phase C13b), with the model calibrated against it and deviations shown.
- **Cost and carbon**: estimated cost per process and a cradle-to-gate carbon footprint from
  materials, mass and processes ([ISO 14067](docs/standards.md#iso-14067)).

### Phase C0—Document model, operators and workspaces (foundation for the whole tool)

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-DOC-001, REQ-DOC-002, REQ-DOC-003.

- **One document model** (the physics world of Phase 1 is part of it, not beside it): a typed object graph (entities with aspects/components) holding everything: CAD bodies and features, meshes, curves, NURBS ([Piegl and Tiller 1997](docs/standards.md#nurbs)), volumes/voxels, SDFs, materials and shader graphs, textures, cameras, lights, rigs, animation, node trees, schematics, boards, simulation regions/modules/couplings, environments, results. Every property is described by the **option schema** (Phase 1) so it is automatically editable in the app, settable via MCP, saved in files, animatable and undoable.
- **Operator registry**: every action in the app (a menu item, a tool, a modifier, a sketch constraint, a routing step, a brush stroke) is a named operator with typed parameters, preconditions and undo data. The app, keyboard shortcuts, the command palette, scripts, macros and **MCP all call the same operators**—that is how parity is guaranteed, not hoped for.
- **Undo/redo** over the whole document (operator-based, with memory-bounded history), autosave, crash recovery.
- **Dependency graph**: parametric features, modifiers, constraints, drivers, node trees and simulations re-evaluate incrementally on the GPU/CPU when inputs change.
- **Project file**: one container (chunked, compressed, versioned, checksummed—the checkpoint format from Phase 1.8) with embedded or linked assets; incremental saves; linked libraries across files.
- **Workspaces** in the app: Model (CAD), Mesh & Sculpt, Texture & Shade, Schematic, Board (PCB), Rig & Animate, Render, Compose & Edit (video), Simulate, World, Results—each a saved layout of editors over the same document, all multi-window capable; picked from **Layout** in the top bar as layout presets, never modes, and offered only for the project's capabilities (Phase 12g items 12g.1 and 12g.8). The **operator registry** above also records each operator's capability and the selection kinds it applies to, which drives the Tools tab, the menus and the command search (Phase 12g items 12g.2, 12g.3 and 12g.6).
- **Editors** (panels usable in any workspace or window): 3D viewport, 2D sketch view, outliner/scene tree, properties/inspector, node editor (shading, geometry, compositing, simulation graphs), timeline, dope sheet, graph editor, NLA, UV editor, image/texture editor, schematic editor, board editor, library browser, asset browser, spreadsheet (attribute data), console, text/script editor, file browser, info/log, 2D drawing canvas, sequencer, movie-clip tracker, preferences.
- **Selection, snapping and transforms** shared by all editors: pivot modes, orientations (global/local/normal/view/custom), precision input with units and expressions, snapping to grid/vertex/edge/face/centre/perpendicular/tangent/increment, measure tools.

#### C0 status and breakdown (started 2026-12-19)

The design note is [docs/suite/cad.md](docs/suite/cad.md). HEM is local first: C0 and C1, and later branches and merges, work fully offline for one person and the local agent over MCP, with no account; the data model is kept ready for sync and several people, but networking, accounts, sync and sharing come last. The C0 base shipped in 1.5 (the document as JSON, the operator registry, merge-patch undo in hem-mcp, entities with aspects, the option schema). What C0 still needs, so that it can carry everything Part C and computational design ask of it (custom features, node graphs, implicit geometry, version history with branches and merges, real-time multi-user editing), is split into the items below. Each item is one pull request with UI and MCP parity, docs, a CHANGELOG entry and tests; its requirement IDs go into docs/requirements.md with the tests when it is built.

| Item | Content | Acceptance tests | Base |
| --- | --- | --- | --- |
| C0.1 Operator metadata, capabilities and generated parity | `HemOperator` gains a capability tag (per-project capabilities: Modelling, Electronics, Drawings, Project management, each physics, World, Generate, Content; switching one is the operator `project.capability.set`, stored in the project), a selection-context relevance test beside `poll` (drives the Tools tab), category, shortcut, flags (internal, modal, no undo), an undo label template and a usage hook (per-user Recent and usage-ranked tools, kept with the preferences); command search lists every operator, with "turn on X to use this" for a capability that is off; the app's cheap document edits (rename, duplicate, delete, add item) run as operators | `unit.operator_parity`: every operator has a known option set or none and a capability, every `op.*` set belongs to an operator, each operator run through MCP `op_call` on a fixture gives the same document as a direct run, every listed operator is reachable from the app; `unit.capabilities`: an operator of a capability that is off is refused with the message naming it, and switching undoes; existing `unit.doc`, `unit.entity`, `unit.option_parity` unchanged | main |
| C0.2 One operation-based history | One `HemDocHistory` for the app and hem-mcp: each step keeps its operator calls, label, site, time and parent step, with redo/undo patches; a memory budget in bytes (preference, 256 MiB default) folds the oldest steps into a base snapshot; Edit > Undo names the step; optional history chunk in `.hem`; steps form a tree ready for branches and merges (Phase C14) | `unit.history`: budget never exceeded, undo after folding restores exactly (REQ-DOC-002), a batch is one step; app undo labels in `gui.smoke`; `.hem` round trip of the history chunk; old projects open unchanged | C0.1 |
| C0.3 Stable ids | Every design item, sketch entity and constraint has an immutable 64-bit `id` minted from the document's `id_seed` and counter (unique across sites without coordination); references stored by id; paths and tools accept a name or an id; existing scene items gain an id only when a design item refers to them | `unit.doc_ids`: rename keeps every reference, ids never reused after delete and undo, two sites mint disjoint ids; `unit.design_migration`: every example and fixture saves byte for byte as before | C0.1 |
| C0.4 Dependency graph and node evaluation | `src/doc/graph.c`: nodes are document items, edges come from the schema's references (`HEM_OPT_REF`), expression variables and node links; topological re-evaluation of dirty nodes, cycles refused with the cycle named; rename and remove follow the same edges (replacing the hand-written rules); typed node sockets (number, vector, curve, sketch, body, mesh, field) and the evaluator interface for node graphs and implicit geometry | `unit.graph`: order, cycle report, each dirty node evaluated once, unchanged nodes not evaluated; `unit.entity` gives identical results through the generic rule (REQ-DOC-003) | main |
| C0.5 Selection, snapping and precise input | A shared selection service per document (paths or ids with sub-elements) with MCP `selection_get` / `selection_set`; `src/doc/snap.c` (grid, end, mid, centre, quadrant, intersection, nearest, perpendicular, tangent, alignment, extension) with priorities and a screen tolerance, used by the Sketcher and later by the 3D view's handles and measure tool (Phase 12.1); expression input with units in every length and angle field | `unit.snap`: each snap kind on reference configurations, priority ties, tolerance in pixels at several zooms; selection shared across view windows and MCP in `gui.smoke` | C0.3 |
| C0.6 Custom features (document-defined operators) | A `feature_types` section: a name, an option set written in JSON and a body (a node graph from C0.4; a sandboxed script language later, chosen with a licence check); calls are stored and regenerate with their inputs; MCP and the inspector describe custom parameters with no code; computational engineering models (Phase C15, item C15.1) are custom feature types with an input and an output set | `unit.custom_feature`: a custom feature's parameters validate like a built-in set, it regenerates when an input variable changes, undo restores it, `op_call` runs it | C0.4 |

### Phase C1—CAD: 2D sketching and the geometry kernel

- **Geometry kernel in C** (staged, because this is the largest piece of the suite): robust predicates (exact/adaptive arithmetic), curves (lines, arcs, conics, splines, NURBS), surfaces (planes, quadrics, tori, NURBS, offsets, sweeps, lofts), topology (B-rep: solids, shells, faces, loops, edges, vertices), tessellation for display and simulation, tolerant modelling. Stage 1: mesh + SDF + NURBS; stage 2: exact B-rep booleans and fillets; stage 3: healing imported geometry.
- **Sketcher**: lines, polylines, arcs, circles, ellipses, splines, slots, polygons, text, construction geometry, offsets, trims/extends, mirrors, patterns; **geometric constraints** (coincident, parallel, perpendicular, tangent, concentric, equal, symmetric, horizontal/vertical, fix, midpoint, curvature continuity) and **dimensional constraints** with expressions and variables; a GPU/CPU constraint solver with diagnosis of under/over-constrained sketches.
- Reference geometry: planes, axes, points, coordinate systems.
- **More sketch tools**: Bézier curves with split, trim, degree raising and lowering; projecting
  model edges, intersection curves and silhouettes into a sketch (kept associative); pierce and
  normal constraints; live constraint inference while drawing (horizontal, tangent, coincident and
  others proposed and shown before they are added); G2 and G3 transitions between sketch curves.
- **3D curves and frames**: helix and spiral; 3D fit spline through points; bridging curve
  (G0–G3); composite, projected, offset, intersection and isoparametric curves; control-point
  editing of any curve; points and curves from CSV tables. **Mate connectors**: named coordinate
  frames on parts (at a vertex, the centre of a face or edge, or offset from another mate
  connector) that features, patterns, transforms and assembly mates attach to.
- **Routing curves**: a 3D path through points with a bend radius per corner and an optional set
  total length, for pipes, tubes, wires and cables (used by Phase C3 routing and Phase C5b).

#### C1 breakdown (started 2026-12-19)

Design: [docs/suite/cad.md](docs/suite/cad.md). Geometry is binary64 ([IEEE 754-2019](docs/standards.md#ieee-754)) on the CPU with a 1 nm linear and 1e-12 rad angular resolution (document options); the GPU sees binary32 copies only for drawing and simulation. Each item is one pull request with docs, a CHANGELOG entry, tests, and UI and MCP parity where it has anything to set.

| Item | Content | Acceptance tests | Base |
| --- | --- | --- | --- |
| C1.1 Exact predicates | `src/cad/predicates.c`: `orient2d`, `orient3d`, `incircle`, `insphere` with a filtered fast path and exact expansion arithmetic ([Shewchuk 1997](docs/standards.md#robust-predicates)); compiled without floating-point contraction | `unit.cad_predicates`: degenerate inputs (collinear, cocircular, coplanar, cospherical, repeated points, tiny and huge coordinates, subnormals) give exact zero; random near-degenerate inputs agree with an exact rational reference; a check that contraction is off; bench of calls per second | main |
| C1.2 Curves and NURBS | `src/cad/curve2d.c`, `src/cad/nurbs.c`: lines, arcs, circles, ellipses and elliptic arcs, NURBS of any degree with weights ([Piegl and Tiller 1997](docs/standards.md#nurbs)); evaluation and derivatives, length, curvature, closest point, bounds, split, reverse, intersections, offsets, tessellation within chord and angle tolerances, knot insertion, degree elevation, conics as exact rational NURBS | `unit.cad_curves`: The NURBS Book's worked examples; a rational circle stays on the circle within 1e-15 relative; intersections including tangent and end-point cases decided by the predicates; offset distance within tolerance; tessellation never exceeds its chord tolerance | C1.1 |
| C1.3 Expressions and variables | `src/cad/expr.c`: numbers, units (SI with prefixes, mm, in, ft, deg, rad), `+ - * / ^`, parentheses, functions, variables, dimension checking (length, angle, dimensionless); the `variables` section | `unit.cad_expr`: precedence, units, dimension errors with positions, division by zero and overflow refused; `fuzz_expr` fuzz target with a corpus; cycles refused through C0.4 | C0.4 |
| C1.4 Constraint solver | `src/cad/solver.c`: decomposition into components and blocks, residuals with forward-mode exact derivatives, minimum-norm Gauss–Newton with Levenberg–Marquardt damping ([Levenberg 1944, Marquardt 1963, Moré 1978](docs/standards.md#levenberg-marquardt)), rank-revealing diagnosis: DOF, per-point free DOF, redundant and conflicting constraints with the smallest conflicting set | `unit.cad_solver` on a library of reference sketches (fully, under- and over-defined, redundant, conflicting, tangent chains, splines with G2): status and DOF exact, residual below resolution, smallest change from the drawn position; bench: a 200-entity sketch in under 10 ms on a CI runner | C1.2 |
| C1.5 Sketches and datums in the document | `variables`, `datums` and `sketches` sections with option sets; loader validation; `schema_version` 3 only for documents that have them; `HemScene.design` in a reserved slot (ABI unchanged); operators `variable.*`, `datum.*`, `sketch.*` (create, add and remove entities and constraints, set a dimension, toggle construction, solve), re-evaluated through the graph; MCP `sketch_get` with the solve report; saved in `.hem` | `unit.cad_doc`: every operator undoes exactly, batch of a full sketch is one step, a variable change re-solves only the sketches that use it; MCP and app parity (`unit.option_parity`, `unit.operator_parity`); `.hem` round trip; `unit.design_migration` byte for byte; `api.abi` unchanged | C1.4, C0.3 |
| C1.6 Sketch editing operators | Trim, extend, split, offset, mirror, linear and circular patterns, fillet and chamfer between curves, move, rotate, scale and copy keeping valid constraints, project geometry from datums and other sketches; composite tools (polyline, rectangles, slots, polygons); kept pieces keep their ids, new pieces record their origin ([Kripac 1997](docs/standards.md#persistent-naming)) | `unit.cad_edit`: each operator on reference sketches, constraints on kept pieces survive, ids and origins as specified, undo exact | C1.5 |
| C1.7 The Sketcher in the app | The Design group in the Scene tree, the Sketch view (nothing over it but the sketch, glyphs, dimensions and snapping cues), sketch tools in the left panel's Tools tab by selection relevance with parameters in the tab, constraints, dimensions, solve status and DOF in the inspector and problems in the health list, free points shown, conflicting constraints listed (Modelling capability); the 3D view draws sketches on their planes; every tool in the palette with a shortcut; DESIGN.md section | `gui.sketcher` driven through `app_ui_act`: draw, constrain to fully defined, conflict shown, undo; screenshots at 1x, 2x and the narrow window; `gui.a11y` walk of every new control; token lint | C1.6, after the 3D navigation work (PR #277) |
| C1.8 Implicit geometry, stage 1 | Signed-distance primitives, smooth booleans and extrude/revolve of a closed sketch profile as field nodes (CPU reference and GPU), voxelised into simulation regions by the existing code; this CPU binary64 code is the reference for the sparse GPU field geometry kernel of Phase C15 (item C15.2), which evaluates the same node trees | `unit.cad_sdf`: distances exact for primitives, GPU within binary32 tolerance of the CPU reference, voxelised volume against the analytic volume | C1.5, C0.4 |
| C1.9 Cross-domain integration | A sketch drives a heat region: profile → field extrude → material → heat module; changing a dimension variable re-evaluates the shape, the region and the run setup; undo restores all of it | `integration.design_heat` in CI | C1.8 |

*Requirements* ([docs/requirements.md](docs/requirements.md)): REQ-CAD-001, REQ-CAD-002, REQ-CAD-003, REQ-CAD-004, REQ-CAD-005, REQ-CAD-006, REQ-CAD-007 (C1.5, C1.7).

Stage 2 (exact B-rep booleans, fillets and chamfers with persistent names) and stage 3 (healing imported geometry) follow C1 as their own items, before and alongside Phase C2.

### Phase C2—CAD: parametric part modelling

- Features: extrude, revolve, sweep, loft, boundary/blend, rib, hole (standard hole wizard: clearance, tapped, counterbore, countersink), thread (cosmetic and modelled), fillet (constant/variable/face/full-round), chamfer, shell, draft, thicken, offset, split, combine, mirror, linear/circular/curve-driven/sketch/table patterns, wrap/emboss, deform/flex.
- Booleans (union, subtract, intersect), multi-body parts, direct modelling (push/pull faces, move/replace/delete faces) alongside history-based modelling; feature tree with rollback, reorder, suppress, configurations/variants and design tables; global parameters and equations.
- Surfacing: ruled, filled/patch, extend, trim/untrim, knit, offset surfaces; class-A continuity tools (G1/G2/G3), zebra/curvature analysis.
- Sheet metal: base/edge/miter flanges, hems, jogs, bends with K-factor/bend tables, unfold/flat patterns, forming tools, relief.
- Weldments/frames: structural profiles along sketches, trims, gussets, cut lists.
- Mould tools: parting lines/surfaces, core/cavity, draft analysis.
- Mass properties, interference/clearance checks, section views, measurement.
- **More features**: enclose (fill a volume bounded by surfaces); transform as a history feature
  (move, rotate, scale, copy, by mate connector); copy and paste of features between part documents
  and documents with their references remapped; mesh bodies used directly in features (booleans,
  splits and offsets between imported meshes and B-rep bodies).
- **Sheet metal, complete**: convert a solid, faces or a sketch into sheet metal; lofted sheet
  metal between two profiles; corner treatments (open, closed, overlap, butt, custom relief
  shapes), rip and joint (rip or bend) editing; a live flat pattern shown beside the folded model
  and a sheet-metal table (each bend with angle, radius, K-factor and order) that edits both;
  bend allowance from K-factor, tables or DIN 6935 ([DIN 6935](docs/standards.md#din-6935)).
- **Freeform**: control-point editing of curves and surfaces; subdivision-surface modelling that
  converts to exact B-rep (G2 except at extraordinary points); surfaces fitted to meshes and point
  clouds for reverse engineering, with a deviation map; deviation, minimum-radius and
  wall-thickness analyses.
- **Variables, derived parts and links**: variables measured from geometry (a length, an angle,
  a mass) that drive other features; shared variable documents that many part documents and
  assemblies reference, themselves configurable; derived parts (bring parts, sketches, variables
  and mate connectors from another part document, at a chosen version and configuration);
  every link pinned to a version, with "update available" shown and one-click update or compare.
- **Materials per configuration and per variable**, persistent centre of mass shown in parts and
  drawings.
- **Generated bodies as features**: bodies from computational engineering models and the field
  geometry kernel (Phase C15, items C15.1 and C15.2) sit in the feature tree like any feature,
  and the hybrid kernel (item C15.16) turns them into exact B-rep with persistently named faces,
  so later features, mates and drawings attach to them.

### Phase C3—CAD: assemblies, drawings and manufacturing

- **Assemblies**: components and sub-assemblies, mates/joints (coincident, concentric, distance, angle, gear, rack-and-pinion, cam, screw, limit), motion study driven by the physics engine (rigid-body dynamics, Phase 5), exploded views, interference detection, bills of materials, top-down design (in-context references, skeletons), large-assembly modes (lightweight/LOD), patterns of components, fasteners/standard part libraries.
- **Drawings**: full engineering drawings and blueprints, see Phase C3b.
- **Tolerancing**: tolerance stack-up analysis (worst case, RSS, Monte Carlo—reusing Phase 13 UQ).
- **Manufacturing (CAM)**: 2.5/3/5-axis milling toolpaths (facing, pocketing, contour, adaptive clearing, drilling, finishing), turning, laser/plasma/waterjet cutting, tool libraries, simulation of material removal (voxel/SDF), G-code post-processors; **3D printing**: slicing for FDM, resin (SLA/DLP), powder (SLS/MJF) and multi-material printers; supports (tree, linear, organic), infill and lattice structures (gyroid, TPMS, graded), adaptive layers, non-planar paths, printer and material profiles, print-time and cost estimates, print simulation (thermal warping and residual stress from Phases 2 and 5), export (G-code, 3MF). For powder-bed and lattice parts, the field geometry kernel of Phase C15 supplies lattices and infill (items C15.3 and C15.9), overhang and trapped-powder checks, slice stacks and 3MF beam lattices (item C15.10), and distortion compensation, supports and build orientation (item C15.18). **Stencils**: solder-paste stencils generated from the PCB paste layer (Phase C5) with aperture reduction rules, spray/paint and lettering stencils from 2D designs with automatic bridges, laser-cut and 3D-printed stencil output.
- **Import/export**: STEP (AP203/214/242), IGES, STL, 3MF, OBJ, DXF/DWG (DXF first), Parasolid/ACIS where specs allow, glTF, USD; PMI (product manufacturing information) where the format carries it.
- **Mates, complete**: mates by degrees of freedom (fastened, revolute, slider, cylindrical,
  planar, pin-slot, ball, parallel, tangent, width/centring) built on mate connectors, alongside
  the geometric mates already listed; group, fix and insert-and-mate; replicate (one instance
  placed on every matching hole or face); patterns of instances driven by part patterns, and
  assembly mirror; flexible sub-assemblies; replace instance and update to a newer version.
- **Named positions** (stored mate values) and configured positions, kinematic animation of mates
  without dynamics, and display states (isolate, hide, transparency per instance).
- **Standard content in holes**: fasteners chosen and sized from the hole they go into (thread,
  length from the stack, washer and nut) to ISO and ASME fastener standards
  ([ISO 4762](docs/standards.md#iso-4762), [ASME B18](docs/standards.md#asme-b18)).
- **Pipe and tube routing**: routes on routing curves with fittings, flanges, elbows and reducers
  from pipe-size tables ([ASME B36.10](docs/standards.md#asme-b36-10)), bend tables for bent
  tube, cut lists and spool drawings; design checks to the chosen piping code
  ([ASME B31.3](docs/standards.md#asme-b31-3)); the fluid inside is a Phase 4 domain directly.
- **CAM, complete**: setups with stock, fixtures and work-holding; machine models with their
  kinematics and limits, and full machine simulation (tool, holder, spindle, fixtures, collisions,
  over-travel) beside the voxel stock simulation; tool data per ISO 13399
  ([ISO 13399](docs/standards.md#iso-13399)); G-code per ISO 6983
  ([ISO 6983](docs/standards.md#iso-6983)) and STEP-NC export
  ([ISO 10303-238](docs/standards.md#step-nc)); manufacturability checks for machined, moulded,
  cast and sheet-metal parts (tool access, minimum radii, wall thickness, undercuts, bend reliefs)
  with a cost estimate per process.
- **More import/export**: JT ([ISO 14306](docs/standards.md#jt)); the open NURBS exchange format
  used by freeform modellers; import of native files from the major commercial CAD systems
  through optional converter processes kept outside the core (the Phase 10 rule), with a
  conversion report; drawings of configurations as configuration tables (Phase C3b).

### Phase C3b—Engineering drawings and blueprints

Drawings are generated from the 3D model and stay associative (change the part, the drawing updates), and can also be drawn from scratch as pure 2D drafting.

- **Sheets and standards**: sheet sizes (ISO A0–A4, ANSI A–E, architectural, custom), multiple sheets per document, title blocks and borders as editable templates with fields filled from document properties (part number, revision, material, mass, scale, author, approvals, dates), revision tables and revision clouds, drawing standards ISO 128/129/1101/2768, ASME Y14.5/Y14.100, DIN, JIS, BS, GB, with per-standard defaults for line types, arrowheads, text height, projection angle (first/third angle symbols).
- **Views**: base/standard views from any orientation, projected views, isometric and other axonometric/trimetric views, auxiliary views, full/half/offset/aligned/revolved/removed sections, broken-out sections, detail views (circular/rectangular, any scale), broken views, crop views, alternate-position views (assembly motion ghosts), exploded views with trails, perspective views, views of configurations/variants, hidden-line/visible-line/shaded/shaded-with-edges styles, tangent edges, thread display, hatching patterns per material (ISO/ANSI hatch libraries), view labels and scales.
- **Dimensioning**: linear, aligned, angular, radial, diameter, arc length, chamfer, ordinate (baseline and chain), coordinate tables, hole callouts generated from features (thread specs, counterbores, countersinks, depths), auto-dimensioning from model intent, driving vs reference dimensions, tolerances (symmetric, bilateral, limits, fits with ISO 286 tables), dual units, precision and rounding rules, inspection dimensions/balloons for quality plans.
- **Geometric dimensioning and tolerancing**: feature control frames for every characteristic (form, orientation, location, profile, runout), datums and datum targets, modifiers (MMC, LMC, RFS, projected zone, free state, tangent plane, unequal profile), composite frames, all-around/all-over, basic dimensions; checks that the GD&T scheme is complete and consistent, linked to tolerance stack-up analysis (Phase C3).
- **Annotations and symbols**: notes with linked properties, leaders and multi-leaders, surface finish (ISO 1302 / ASME Y14.36), weld symbols (ISO 2553 / AWS A2.4), edge-condition symbols, centre marks and centre lines, cosmetic threads, datum feature symbols, balloons (auto-numbered from the BOM), stacked balloons, section/detail labels, revision symbols, custom symbol libraries.
- **Tables**: bill of materials (indented, parts-only, top-level; with custom columns and properties), hole tables, bend tables (sheet metal), weld tables, cut lists (weldments), general tables, Excel-style editing inside the table.
- **Specialised drawings**: sheet-metal flat patterns with bend lines/notes, weldment drawings, mould and casting drawings, piping and P&ID-style schematics, electrical wiring and harness drawings (linked to Phase C4/C5), PCB fabrication and assembly drawings (generated from the board), architectural plans, sections and elevations, structural steel drawings, assembly instructions with exploded steps.
- **Blueprint styles**: classic blueprint (white on blue), whiteprint, technical pen styles, presentation styles; line weights per standard; plot styles for printing.
- **2D drafting (without a model)**: lines, arcs, circles, polylines, splines, hatch, blocks with attributes, layers, constraints and dimensions shared with the sketcher, snapping and tracking, xrefs/underlays (PDF, images, DXF—Phase C13b).
- **Checking and release**: drawing checker against the chosen standard (missing dimensions, over-dimensioning, unattached annotations, outdated views), compare drawing revisions (overlay diff), sign-off/approval workflow, release states and watermarks.
- **Output**: print and plot (scales, paper, plot styles, tiling for large sheets), PDF (vector, layered, with 3D PDF where open specs allow), DXF/DWG-class export, SVG, high-resolution images; model-based definition (PMI on the 3D model itself, STEP AP242 with semantic PMI) for paperless manufacturing.
- Every view, dimension, annotation and table is an operator/property, so drawings can be created and edited through MCP too (for example, an agent can produce a fully dimensioned drawing from a part).
- **Assisted drawing creation**: views, dimensions and notes proposed from the model's features
  and its semantic PMI ([ASME Y14.41](docs/standards.md#asme-y14-41),
  [ISO 16792](docs/standards.md#iso-16792)), checked against the chosen standard, and accepted or
  edited by the person or an agent; configuration tables (one table that lists every variant's
  values).

### Phase C4—Electronics: schematics and circuit simulation

- **Schematic capture**: hierarchical sheets, buses, net labels, power symbols, multi-unit parts, annotations, ERC (electrical rules check), net classes, variants, cross-probing with the board.
- **Libraries**: symbols, footprints and 3D models linked per part; library editor; part parameters (manufacturer, MPN, ratings), supplier data fields; import of common library formats.
- **Circuit simulation**: SPICE-class analog simulator in C (DC operating point, DC sweep, AC, transient, noise, Monte Carlo, temperature sweeps) with standard device models (R, L, C, sources, diodes, BJTs, MOSFETs incl. BSIM-class models, transmission lines, controlled sources, behavioural sources); digital logic simulation (event-driven, Verilog subset) and mixed-signal; **S-parameter blocks from HEM's EM solver** inside the circuit (a board trace or antenna simulated in 3D becomes a circuit element).
- RF tools: Smith chart, matching-network synthesis, filter design (lumped and distributed), transmission-line calculators, link budgets.
- **Generators**: power stages, filters, matching networks, regulator and bias networks and clock trees generated from specifications and checked in simulation are Phase C15 items C15.25, C15.26 and C15.33–C15.35.
- Power: power-tree, regulator/thermal checks.
- **Schematic, complete**: signal harnesses (named bundles of mixed signals through the
  hierarchy); alternate symbol views (for example IEEE/IEC graphic styles per
  [IEEE 315](docs/standards.md#ieee-315) and [IEC 60617](docs/standards.md#iec-60617));
  **multichannel design** (one sheet used N times with designator schemes, and the matching
  rooms and placement replicated on the board); reusable circuit blocks and snippets with
  where-used and update; directives that carry net classes, differential pairs and rule
  parameters from the schematic to the board; board-level and positional annotation with
  back-annotation; schematic PDF with net and part bookmarks.
- **Simulation, complete**: pole-zero, transfer function, sensitivity, worst-case and parameter
  sweeps; a fast piecewise-linear mode for switching power supplies with periodic operating
  point and small-signal AC of the switching circuit; reading vendor models written in the common
  SPICE dialects (with a compatibility report per model); compact and behavioural models in
  Verilog-A and VHDL-AMS ([Accellera Verilog-AMS](docs/standards.md#verilog-ams),
  [IEEE 1076.1](docs/standards.md#vhdl-ams)); digital in Verilog/SystemVerilog subsets
  ([IEEE 1800](docs/standards.md#systemverilog)); a measurement and probe dashboard on the
  Phase 12b charts.
- **IBIS and IBIS-AMI** driver and receiver models ([IBIS](docs/standards.md#ibis), the line that
  began as ANSI/EIA-656) in the circuit and SI tools.

### Phase C5—Electronics: PCB layout and verification

- **Board editor**: stack-up manager (layers, materials, thicknesses, impedance), board outline, keep-outs, footprints placement (manual, grouped, rooms), interactive router (push-and-shove, walk-around), differential pairs, length tuning/meanders, length/phase matching groups, via types (through, blind, buried, micro, back-drilled), teardrops, copper pours/planes with thermal reliefs, stitching/shielding vias, autorouter (GPU-assisted maze/topological), multi-board projects, flex/rigid-flex, embedded components.
- **Rules**: design rules (clearances, widths, via sizes per net class), DRC (live and batch), manufacturing checks (DFM: acid traps, slivers, annular ring), assembly checks (DFA).
- **Analysis with HEM's own solvers** (the reason this belongs here): impedance and crosstalk (2D field solver + 3D FDTD), signal integrity (eye diagrams, S-parameters of nets and connectors), power integrity (PDN impedance, IR drop via DC solver), EMI/EMC radiation (FDTD of the whole board in its enclosure), antenna design on board, **thermal** (Phase 2: component power → board temperature), **mechanical** (Phase 5: warpage, vibration), drop tests.
- **Outputs**: Gerber X2/X3, Excellon drill, ODB++, IPC-2581, IPC-D-356 netlists, pick-and-place, BOM, assembly drawings, fabrication drawings, 3D board export (STEP) to the CAD side of the same document (enclosure fit checks live).
- Integrated-circuit design, from atoms to the packaged chip, is Phase C5d; FPGA flows stay a later pack.
- **Generators and physics in the loop**: layout with thermal, signal-integrity, power-integrity and EMC checks in the loop, gradient and topology optimisation of copper, antennas, matching networks, filters and tapers, periodic structures (metamaterials, frequency-selective surfaces, band-gap structures, via fences), aperiodic antenna arrays and graded structures are Phase C15 items C15.27–C15.32.
- **Stack-up, complete**: a dielectric library with frequency-dependent permittivity and loss
  (wideband Debye / Djordjevic–Sarkar) and copper roughness (Huray), impedance profiles
  (single-ended, differential, coplanar) that set the trace width per layer while routing, at
  least 128 signal layers, rigid-flex with several sub-stacks, bending lines and 3D fold and
  unfold, HDI build-ups with stacked and staggered microvias, via protection and fill types
  ([IPC-4761](docs/standards.md#ipc-4761)), and design to
  [IPC-2221](docs/standards.md#ipc-2221), [IPC-2222](docs/standards.md#ipc-2222),
  [IPC-2223](docs/standards.md#ipc-2223) (flex) and [IPC-2226](docs/standards.md#ipc-2226) (HDI)
  with fabrication classes from [IPC-6012](docs/standards.md#ipc-6012) and
  [IPC-6013](docs/standards.md#ipc-6013).
- **Placement and routing, complete**: pin, part and gate swapping with back-annotation; unions
  and reusable placed blocks; assisted placement (clusters from the schematic, thermal- and
  SI-aware scoring from the Phase 2 and EM solvers); any-angle routing; glossing and retrace
  (clean-up of existing routes); multi-trace bus routing; **signal paths across series parts**
  (length and delay matched from driver to receiver through resistors, capacitors and branches);
  delay-based tuning in picoseconds from the stack-up's propagation speed; BGA fan-out and escape
  routing; net ties; split planes; a pour manager (order, names, repour).
- **Rules, complete**: a rule query language (scopes by net, class, layer, object type, region
  and any parameter) with priorities; reusable rule sets; a constraint spreadsheet showing every
  rule with minimum, maximum and preferred values; 3D clearance between objects on different
  layers; **engineering change orders**: schematic and board compared and synchronised both ways
  with a reviewed change list.
- **More technologies**: printed electronics (printed conductive and dielectric layers);
  chip-on-board with wire bonds in 3D and their clearances; panelisation (arrays, rails,
  fiducials, tooling holes, V-score and tab routing); test points with a manager, coverage report
  and flying-probe/bed-of-nails outputs ([IPC-D-356](docs/standards.md#ipc-d-356)); FPGA and
  ASIC pin assignment synchronised with the board.
- **Power and signal integrity, complete**: trace and via current capacity and temperature rise
  ([IPC-2152](docs/standards.md#ipc-2152)), decoupling-capacitor selection and placement
  optimisation against a target PDN impedance, channel compliance with standard eye masks for
  memory and serial links ([JEDEC JESD79](docs/standards.md#jedec-ddr) and the published serial-link
  specifications), component junction temperatures from the Phase 2 board thermal with package
  models per [JEDEC JESD51](docs/standards.md#jedec-jesd51).
- **Outputs, complete**: Gerber per the latest Gerber Layer Format Specification
  ([Gerber](docs/standards.md#gerber)) with X2 attributes and X3 component data; ODB++
  ([ODB++](docs/standards.md#odbpp)) and [IPC-2581](docs/standards.md#ipc-2581) with a choice of
  what is exported (protecting design data); one-click **output release**: every output in one
  checked, versioned package (Phase C14b); a CAM viewer that imports Gerber, drill, ODB++ and
  IPC-2581 and compares them with the design; netlists in common formats; STEP AP242 and AP210
  ([ISO 10303-242](docs/standards.md#step), [ISO 10303-210](docs/standards.md#step-ap210));
  incremental board/enclosure exchange with external mechanical tools through IDX
  ([ProSTEP iViP EDMD](docs/standards.md#idx)); land patterns per
  [IPC-7352](docs/standards.md#ipc-7352); assembly to [IPC-A-610](docs/standards.md#ipc-a-610).
- **Multi-board, complete**: connectivity checked across connectors, cables and harnesses
  (pin-to-pin, swapped pins, missing nets), and the multi-board system as one Phase 2/4 thermal
  and Phase 0 EM scene.

### Phase C5b—Wire harness and cable design

- **Wiring diagrams** linked to the schematics of every board in the system: connectors, pins,
  wires (gauge, colour, insulation), splices, shields, twisted pairs, cables.
- **3D harness** on routing curves (Phase C1) through the assembly: bundles with diameters from
  their wires, minimum bend radii, clips and grommets, lengths with service loops.
- **Harness layout drawing (formboard)** generated from the 3D harness: flattened bundles,
  connector views, connection tables split across pages, labels, harness BOM and cut lists
  (Phase C3b).
- Electrical checks: voltage drop and wire current capacity, and temperature rise in a bundle
  from Phase 2; EMC coupling between wires from the EM solvers.
- Standards: workmanship to [IPC/WHMA-A-620](docs/standards.md#ipc-whma-a-620), aerospace wiring
  to [SAE AS50881](docs/standards.md#sae-as50881), harness data exchange through KBL/VEC
  ([VDA 4964 / VDA 4968](docs/standards.md#vda-kbl-vec)).

### Phase C5c—Components, libraries and supply chain

- **Managed component library**: each component (symbol, footprint, 3D model, simulation model,
  thermal and mechanical properties, parameters) has revisions and lifecycle states (new, in
  design, released, not recommended, obsolete), templates, where-used across every design, and
  part requests routed to librarians (Phase C14b workflows).
- **Footprint generator** for every standard package family to
  [IPC-7352](docs/standards.md#ipc-7352) density levels (most, nominal, least), with pad trimming,
  moulded packages and courtyard rules; a padstack editor (per-layer pads, thermals, masks and
  paste, via-in-pad).
- **Parametric part search** over manufacturer catalogues (specifications, datasheets, models)
  through optional data providers configured by the user; live price, stock, lifecycle and risk;
  approved alternates per part; several providers merged.
- **BOM management**: the BOM is live data (quantities by variant, alternates, prices at build
  quantity, stock and lead-time risks, cost roll-up), checked before release, and the same BOM is
  used by the mechanical side (Phase C3); materials declarations per
  [IPC-1752](docs/standards.md#ipc-1752).
- Database libraries linked to a company's own part databases, library health checks, and
  import of libraries and complete designs from other ECAD formats with a conversion report.

### Phase C5d—Integrated circuits: chip design and multiscale device simulation

Owner decision, 2026-12-20: HEM plans integrated-circuit (chip) design at the depth of a
professional design flow, with simulation that reaches down to atoms through a **multiscale**
approach. It is part of the one document, not a side tool: a chip is an object with electrical,
layout, process, thermal and mechanical aspects, sitting in its package on the board of Phase C5
inside the enclosure of Phase C3, and every level below reuses HEM's physics modules.

**Why multiscale, not atom by atom.** A whole chip cannot be simulated atom by atom on any
computer, now or in the foreseeable future. The transistor and interconnect layers of a 1 cm²
die hold of order 10¹⁸ atoms (silicon has about 5 × 10²² atoms per cm³, and those layers are
a few hundred nanometres thick), and an exact quantum treatment of the electrons costs
exponentially more with every electron added ([Kohn 1999](docs/standards.md#dft)). Even
approximate electronic-structure methods reach only thousands of atoms, atomistic transport
about a single transistor, and classical molecular dynamics billions of atoms for nanoseconds.
So each level is simulated with the method that is accurate for it, and hands its results up to
the next as parameters, tables or models, with the hand-off checked against the level below:

| Level | Methods | Hands up | Built on |
| --- | --- | --- | --- |
| 1. Electrons and bonding | Kohn–Sham density functional theory and similar ab-initio methods ([Hohenberg and Kohn 1964; Kohn and Sham 1965](docs/standards.md#dft)) on unit cells, interfaces and defects (hundreds to a few thousand atoms) | band structures, effective masses, band offsets, permittivity, defect levels, interatomic potentials, tight-binding parameters | Phase 8e electronic structure |
| 2. Atomistic transport (single devices) | Tight-binding ([Slater and Koster 1954](docs/standards.md#tight-binding)) and non-equilibrium Green's functions ([Datta 2005](docs/standards.md#negf)) for nanowires, gate-all-around and 2D-material channels, tunnelling and contacts; ballistic and with scattering | current–voltage curves, ballistic limits, quantum corrections and mobility data for level 4 | Phase 8e quantum states |
| 3. Fabrication process | Molecular dynamics ([Stillinger and Weber 1985](docs/standards.md#stillinger-weber) and other published potentials) and kinetic Monte Carlo ([Bortz, Kalos and Lebowitz 1975](docs/standards.md#kinetic-monte-carlo)) for growth, implant damage and etch chemistry; continuum process steps: ion implantation (moment and Monte Carlo profiles), dopant diffusion and activation, thermal oxidation ([Deal and Grove 1965](docs/standards.md#deal-grove)), deposition, epitaxy, wet and plasma etch with level-set topography, chemical-mechanical polishing, silicidation, lithography (level 7) | device geometry, doping and stress maps, film thicknesses, line-edge roughness | Phase 8e atomistic, Phase 8 chemistry, Phase 6 particles, Phase 2 heat, Phase 5 stress |
| 4. Device (TCAD) | Drift–diffusion ([Scharfetter and Gummel 1969](docs/standards.md#scharfetter-gummel)), energy balance and hydrodynamic transport, density-gradient and Schrödinger–Poisson quantum corrections, band-to-band and trap-assisted tunnelling, impact ionisation, self-heating, mechanical stress effects on mobility, noise, statistical variability (random dopants, line-edge roughness, metal grain) | current–voltage and capacitance–voltage curves over bias, temperature and geometry | Phase 8b semiconductors, Phase 2, Phase 5, quasi-static EM of Phase 8b |
| 5. Compact models | Extraction of the standard published compact-model families (bulk, FinFET, gate-all-around, silicon-on-insulator, bipolar, passive and interconnect models) and of the user's own Verilog-A models ([Verilog-AMS 2023](docs/standards.md#verilog-ams)) from level 4 results and measurements, with corners, mismatch statistics and aging models | model cards and statistical corners | Phase 13 fitting ([Levenberg–Marquardt](docs/standards.md#levenberg-marquardt)) |
| 6. Circuit | The Phase C4 analogue, mixed-signal and digital simulators, grown to chip size (below) | timing, power and waveforms per block | Phase C4 |
| 7. Physical chip | Layout and its manufacturability (lithography, density), and the chip as a physics object: EM and RF on chip and in the package, IR drop, electromigration, self-heating, thermal and mechanical stress and warpage, with the board and enclosure around it | signoff results, power and temperature maps back to levels 4–6 | Phases 0, 2, 5 and 8b, C3, C5 |

Each arrow down is also available: a timing path can open its cells' compact models, a model its
TCAD runs, a device its process steps and a material its ab-initio inputs, all in the same
document with the dependency graph (Phase C0) marking what is out of date when a lower level
changes.

**Design flow, complete.**

- **Specification and architecture**: requirements as live checks (Phase 12g.13) for
  performance, power, area, cost and reliability; block diagrams; architecture exploration with
  transaction-level and behavioural models; power, clock and reset domain planning; IP blocks
  described for integration (registers, address maps, bus interfaces) in IP-XACT
  ([IEEE 1685-2022](docs/standards.md#ip-xact)).
- **Hardware description**: an editor with language services for SystemVerilog
  ([IEEE 1800-2023](docs/standards.md#systemverilog)), VHDL
  ([IEEE 1076-2019](docs/standards.md#vhdl)) and Verilog
  ([IEEE 1364-2005](docs/standards.md#verilog), now part of IEEE 1800), and the analogue and
  mixed-signal extensions ([IEEE 1076.1](docs/standards.md#vhdl-ams), Verilog-AMS); lint and
  clock-domain-crossing and reset-domain-crossing checks; power intent
  ([IEEE 1801-2024](docs/standards.md#upf)): power domains, isolation, retention and level
  shifters, checked through the whole flow.
- **Simulation and formal verification**: event-driven and cycle-based logic simulation on CPU
  cores and the GPU, constrained-random stimulus, assertions and functional coverage, a
  methodology library, waveform viewing on the Phase 12b charts and the one timeline; formal
  property checking, equivalence checking between RTL, netlist and layout-extracted netlist, and
  X-propagation checks; mixed-signal co-simulation with the Phase C4 analogue engine.
- **Logic synthesis**: RTL to gates with technology mapping onto the imported cell libraries,
  retiming, clock gating, multi-voltage and multi-threshold optimisation, and timing-, power- and
  area-driven optimisation from the same constraints as timing analysis.
- **Static timing analysis**: multi-corner, multi-mode analysis with on-chip variation and
  statistical timing, crosstalk delay and noise, path-based analysis, clock skew and jitter,
  timing constraints edited as document data, delay files per
  [IEEE 1497](docs/standards.md#sdf) and parasitics per [IEEE 1481-2019](docs/standards.md#spef).
  Cell timing, power and noise libraries are read from the common text library formats, which
  have no published standard; HEM can also build them itself by characterising cells with the
  level 6 simulator.
- **Design for test**: scan insertion and compression, automatic test-pattern generation with
  fault coverage for stuck-at, transition and path-delay faults, memory and logic built-in
  self-test, boundary scan ([IEEE 1149.1-2013](docs/standards.md#jtag)), core test wrappers
  ([IEEE 1500-2022](docs/standards.md#ieee-1500)), embedded instrument access
  ([IEEE 1687-2014](docs/standards.md#ijtag)), validated on published benchmark circuits
  ([Brglez and Fujiwara 1985](docs/standards.md#iscas-85)).
- **Floorplanning and power planning**: die and core size, macro and IO placement, hierarchy and
  partitions, voltage areas from the power intent, power rings, straps and bumps sized from the
  IR-drop and electromigration analysis below.
- **Placement, clock tree synthesis and routing**: global and detailed placement (timing-,
  congestion- and power-driven, on the GPU), clock tree and clock mesh synthesis with useful
  skew, global and detailed routing with double patterning and other multi-patterning colour
  rules, shielding and non-default rules, engineering change orders (incremental, as in Phase C5),
  and the result kept on the same document as the netlist (cross-probing with the schematic,
  RTL and timing paths).
- **Analogue and custom layout**: schematic-driven layout from Phase C4 schematics, parameterised
  cells written in the Phase C15 feature language, device matching (common-centroid,
  interdigitation, dummies, guard rings), symmetric and constraint-driven routing, layout-dependent
  effects shown while editing, and the post-layout result simulated in one step; parameterised
  analogue cells sized from specifications with their layout generated are Phase C15 item C15.36.
- **Physical verification**: design rule checks (live while editing and in batch), layout versus
  schematic, antenna, density and fill, electrical rule checks, latch-up and electrostatic
  discharge path checks; the rules are written in HEM's rule language (the Phase C15 design rules
  grown to mask geometry), with an importer that converts common rule-deck formats and lists what
  it could not convert.
- **Parasitic extraction**: resistance, capacitance and inductance from the 2D and 3D field
  solvers (the Phase C5 impedance solvers and HEM's EM solver for the 3D cases), with
  process-dependent widths and thicknesses from level 3, written to the parasitic formats above
  and fed back to timing and circuit simulation.
- **Signoff**: timing, power (static and dynamic, vector-based and vectorless), EM and IR drop,
  signal electromigration, reliability and aging (bias-temperature instability, hot-carrier
  injection and time-dependent dielectric breakdown from level 4 and 5 models, with failure
  mechanisms per [JEDEC JEP122H](docs/standards.md#jedec-jep122)), electrostatic discharge, and
  the thermal map of the chip in its package from Phase 2.
- **Mask data preparation**: layout written and read in the GDSII stream format (the de facto
  layout stream format; it has no published standard) and in OASIS
  ([SEMI P39-0416](docs/standards.md#oasis)), with layer maps, hierarchy kept, fracturing for mask
  writers, mask rule checks and a job deck; layout geometry is stored in integer database units,
  so a round trip is exact.
- **Optical proximity correction and lithography simulation**: aerial and resist images from
  partially coherent imaging ([Hopkins 1953](docs/standards.md#hopkins-imaging)) on the GPU FFT,
  with the vector and thin-film effects of Phase 8d optics where they matter; rule-based and
  model-based correction, sub-resolution assist features, process window (focus and dose) and
  hotspot detection, and the printed contours handed to extraction and to level 3.
- **Process design kits as user data**: the user imports a process design kit (device models,
  rule decks, layer maps and stack data, cell and IO libraries, parameterised cells) from its
  owner; its licence stays with its owner, and HEM bundles none. A project refers to a kit by
  path and hash, so sharing a project never shares a kit by accident. A kit can also be built in
  HEM from levels 1–5 for a process the user is developing; publicly released open kits import
  like any other.
- **Packaging, chiplets and 3D integration**: package substrates, interposers, bumps, wire bonds,
  through-silicon vias and hybrid bonding; die-to-die interfaces per
  [UCIe 4.0](docs/standards.md#ucie); chip–package–board co-design data per
  [IEEE 2401-2019](docs/standards.md#ieee-2401); multi-die timing, power, thermal and
  mechanical analysis as one Phase 2/5 scene.
- **Co-design with the board and enclosure**: the package is a part on the Phase C5 board (pin
  assignment synchronised both ways, as for FPGA and ASIC pins there), IBIS models
  ([IBIS 8.0](docs/standards.md#ibis)) generated from the IO cells' level 6 simulation, the
  board's power-delivery network and the chip's own analysed together, and the whole product's
  thermal and mechanical results feeding back to the chip's junction temperatures, timing and
  reliability ([JEDEC JESD51](docs/standards.md#jedec-jesd51) package models where a compact
  model is enough).

**On-chip physics with HEM's own solvers** (the reason this belongs in HEM): IR drop and
electromigration ([Black 1969](docs/standards.md#black-electromigration)) on the power grid from
the quasi-static solvers of Phase 8b; self-heating of devices and wires and the chip's
temperature map from Phase 2; thermal stress, warpage and bump and through-silicon-via stress
from Phase 5, fed back to mobility in level 4; on-chip inductors, transformers, transmission
lines, antennas-in-package and substrate coupling from the FDTD solver as S-parameter blocks
([Kurokawa 1965](docs/standards.md#s-parameters)) inside the circuit; package and board EMC
from Part C's EMC tools.

**Integration with the one document.** A chip adds aspects to objects (RTL, netlist, layout,
process, device, package) and registers operators, nodes and health checks like every other area:
a cell's layout is a CAD body with layers as extrusions, so it can be viewed in 3D, cut,
measured, rendered and meshed for any physics module; a timing path, a net, a device and a
transistor's mesh are selectable in every view at once (Phase 12g.8); results show as lenses
(Phase 12g.9). Every option is in the option schema, editable in the app and through MCP, and
every step of the flow is an operator an agent can run, so an agent can take a block from RTL to
signoff through MCP with every step undoable.

**A capability of its own.** Chip design is its own capability (Phase 12g.1), off unless the
project needs it, under the "One tool, not a bundle" rules of DESIGN.md: with it off, nothing of
it shows. Importing a process design kit, a hardware description file or a mask layout suggests
turning it on, and never turns it on by itself (12g.4). The physics levels use the capabilities
of the modules they run on (Phase 8e and 8b), so a materials project can use levels 1–4 without
the chip design flow.

**Precision and scale** (consistent with the precision strategy of Phase 1.9: 32-bit floats on
the GPU by default; a step that needs more runs that step alone in 64-bit
([IEEE 754-2019](docs/standards.md#ieee-754) binary64) on the CPU or in mixed precision, and the
docs state which step and the test that shows the need):

- 64-bit on the CPU, with GPU help only where a test shows the answer holds: the self-consistent
  ab-initio loop and its eigensolver orthogonalisation (level 1), Green's function recursion with
  small broadening (level 2), the device Newton solve, whose carrier densities span more than 20
  orders of magnitude (level 4), compact-model extraction (level 5), circuit Newton and stiff
  time integration (level 6), and kinetic Monte Carlo's sums of rates and clock.
- 32-bit on the GPU, with deviation storage, compensated sums and double-float reductions where
  Phase 1.9 lists them: molecular-dynamics forces (positions stored relative to their cell),
  continuum process steps, lithography images, placement, extraction field solves, and the
  chip-level EM, heat and stress modules.
- Exact integers: layout coordinates (64-bit database units) and logic simulation and timing
  time stamps (64-bit integer femtoseconds), so results are deterministic and order-independent.
- Scale: placement, routing, logic simulation, design-rule checks and extraction run hierarchically
  and stream large layouts out of core (Phase 9b item 2); large runs use several GPUs and machines
  (Phase 9).

**Validation** (each case in `tests/validation/ic/` with its tolerance, never loosened; V&V per
[ASME V&V 20-2009 (R2021)](docs/standards.md#vv-20)):

| Level | Case | Reference | Tolerance |
| --- | --- | --- | --- |
| 1 | Equation-of-state curves of elemental crystals for a given functional and pseudopotential | published all-electron reference ([Lejaeghere et al. 2016](docs/standards.md#dft)) | Δ gauge ≤ 1 meV per atom |
| 1 | Silicon lattice constant | CODATA 2022 silicon lattice parameter ([CODATA 2022](docs/standards.md#stefan-boltzmann)) | within 1.5 % with semilocal functionals |
| 1 | Silicon indirect band gap at 0 K | measured 1.170 eV ([Bludau et al. 1974](docs/standards.md#silicon-gap)) | within 0.1 eV with a hybrid functional; the known underestimate of semilocal functionals is reported, not passed |
| 2 | Silicon bands from the published sp3s\* parameters | [Vogl et al. 1983](docs/standards.md#tight-binding) | band energies at Γ, X and L within 0.01 eV |
| 2 | Ballistic conductance of a perfect wire | 2e²/h per mode (Landauer, [Datta 2005](docs/standards.md#negf)); measured steps of [van Wees et al. 1988](docs/standards.md#negf) | 10⁻⁶ relative |
| 2, 4 | Ballistic limit of a MOSFET | [Natori 1994](docs/standards.md#ballistic-mosfet), [Lundstrom 1997](docs/standards.md#ballistic-mosfet) | drain current within 2 % for the same device parameters |
| 3 | Molecular-dynamics silicon (Stillinger–Weber) | published lattice constant and cohesive energy of the potential | within 0.1 % |
| 3 | Kinetic Monte Carlo surface diffusion | analytic random-walk diffusion coefficient | within 3 standard errors of the run |
| 3 | Thermal oxide thickness over time | Deal–Grove analytic solution | within 0.5 % |
| 3 | Constant-source and limited-source dopant diffusion | analytic erfc and Gaussian profiles | within 0.5 % |
| 4 | Ideal diode current, MOS capacitor C–V, long-channel MOSFET I–V | analytic results of [Sze, Li and Ng 2021](docs/standards.md#semiconductor-devices) | 1 % (diode, C–V), 2 % (charge-sheet MOSFET) |
| 4 | Short-channel devices | the device sets of the IRDS More Moore tables ([IRDS 2024](docs/standards.md#irds)), drift–diffusion compared with level 2 | within 10 % of each other in the regimes both are valid; outside them the difference is reported |
| 5 | Compact-model extraction | the level 4 data it was fitted to; the published compact-model quality tests (symmetry and continuity) | RMS drain-current error ≤ 1 %; quality tests pass |
| 6 and test | Logic simulation and test-pattern fault coverage | published benchmark circuits (Brglez and Fujiwara 1985) | outputs exact; fault coverage equal to published values for the same fault list |
| 7 | Coherent and partially coherent image of lines and spaces | analytic Fourier-optics and Hopkins results | intensity within 0.5 % |
| 7 | IR drop on a uniform power grid; electromigration lifetime scaling | analytic grid solution; Black's equation with known parameters | 0.5 %; exponent and activation energy recovered within 1 % |
| 7 | GDSII and OASIS round trip | the written file read back | geometry identical |

**Cross-domain integration test** (planned name `integration.chip_to_enclosure`): a small block
taken through MCP from RTL to layout with a test process kit; its extracted power map heats the
die in its package on the Phase C5 board inside a Phase C3 enclosure (Phase 2); the junction
temperatures come back to timing, a requirement on maximum temperature fails, an agent changes the
floorplan, and the requirement passes; the chip renders in 3D with the temperature lens; Chip
design off leaves no trace (Phase 12g.2) and on again gives the chip back unchanged.

**Quantum computers (optional, later).** For some level 1 calculations (strongly correlated
electrons, accurate molecular energies) a quantum computer may one day beat classical methods, as
proposed by [Feynman 1982](docs/standards.md#quantum-simulation). HEM plans it as an optional
backend for those calculations only, never needed for anything else, with the Phase 8e state-vector
simulator as the local stand-in for development and testing. A real quantum computer is reached
through a network service, so this backend belongs to Phase 15, "Networked and account features
(last)", not to this phase.

Order of work: the flow from RTL through signoff and mask data on imported process kits first
(levels 5–7, on the Phase C4 simulator and the existing EM, heat and stress modules); then device
TCAD (level 4) with Phase 8b; then the process (level 3) and atomistic levels (1 and 2) with Phase
8e. Requirement IDs go into [docs/requirements.md](docs/requirements.md) with their tests when each
part is built.

### Phase C6—3D content: polygon modelling and procedural geometry

- **Mesh modelling**: vertices/edges/faces, extrude, inset, bevel (with profiles), loop cut, knife, bridge, fill, grid fill, spin, screw, merge, dissolve, split, separate, symmetry/mirror editing, proportional editing, edge creasing and sharpness, normals tools (custom split normals), poly-build, retopology tools (snapping to surfaces, quad remesher).
- **Modifiers** (non-destructive stack): subdivision surface (Catmull–Clark on GPU), mirror, array, bevel, boolean, solidify, remesh (voxel/quad), decimate, smooth/laplacian, displace, shrinkwrap, lattice/curve/surface deform, weld, wireframe, triangulate, data transfer, weighted normals, cast, simple deform, skin, screw, multires.
- **Curves and surfaces for art**: Bézier and NURBS curves, bevelled/extruded curves, text objects with fonts, metaballs, point clouds, volumes (OpenVDB-style sparse grids reused from Phase 9).
- **Geometry nodes**: a procedural node system for modelling, scattering, instancing, attribute processing, simulation zones (connected to the physics modules), field evaluation on GPU.
- Instances and collections, linked duplicates, attributes on any element (spreadsheet editor to inspect them).
- Full selection tool set (more/less, linked, similar, loops, rings, shortest path, by
  attribute, by trait); edge and vertex slide, shrink/fatten, push/pull, to sphere, shear,
  randomise, smooth vertices; mesh analysis overlays (thickness, intersections, distortion,
  sharp edges, overhangs) with 3D-print checks ([ISO/ASTM 52910](docs/standards.md#iso-astm-52910)).
- Remaining modifiers: hook, laplacian deform, warp, wave, corrective smooth, explode, particle
  instance, UV project, UV warp, vertex-weight edit/mix/proximity, build, mask, edge split, volume
  to mesh; modifiers built as node groups and shared as assets.
- Geometry-node zones (simulation, repeat, for-each), bundles, lists, closures and menu switches;
  **node tools** (operators built from nodes, run in edit and sculpt modes).
- Volume files in the open sparse-volume format ([OpenVDB](docs/standards.md#openvdb)), import
  and export.
- Speakers (positioned sound sources played through the Phase 3 acoustics or the mixer).

### Phase C7—3D content: sculpting

- Brushes: draw, clay, clay strips, inflate, blob, crease, smooth, flatten, fill, scrape, pinch, grab, snake hook, thumb, nudge, rotate, elastic deform, pose, boundary, cloth (simulated), layer, mask, draw face sets, multiplane scrape, displacement eraser/smear, paint (vertex colour)—each with falloff curves, stroke methods (space, dots, drag-dot, line, curve, anchored), spacing, stabiliser, pressure/tilt support for tablets, symmetry (radial and mirrored), dyntopo (dynamic topology), multiresolution levels, voxel remesh, masking/face sets/auto-masking, alphas/stencils, custom brush assets.
- GPU sculpt engine for millions of polygons; undo per stroke.
- Sculpt filters (mesh, cloth, colour), hide/trim/project tools (box, lasso, line, polyline) and
  expand masks and face sets.

### Phase C8—3D content: UVs, texturing and materials

- **UV editing**: seams, unwrap (angle-based, conformal, smart project, lightmap pack), pinning, stitching, packing (with rotation/margins), UDIM tiles, texel-density tools, distortion display.
- **Texture painting**: paint on the model and in 2D, layers with blend modes and masks, brushes shared with sculpting, stencils, clone/smear/soften, projection painting, baking (normal, AO, curvature, position, thickness, cavity, displacement, lightmaps, from high-poly to low-poly with cages), procedural textures (noise, Voronoi, wave, gradient, brick, checker, musgrave/fractal), smart materials and generators driven by mesh curvature/AO.
- **Materials**: physically based shading (metal/roughness, specular, clearcoat, sheen, transmission with dispersion, subsurface scattering, emission, thin film, anisotropy, volume absorption/scattering) in a **shader node editor**; material layers; the same material carries **physical properties** for HEM's solvers (Phase 1.5) so the render look and the simulated physics come from one asset.
- Image editor: layers, adjustments, colour management (ACES/OCIO-style transforms, display transforms), HDR/EXR support.
- Shaders written in the open shading language ([OSL](docs/standards.md#osl)); light-path,
  ray-portal, bevel, AO, AOV-output and raycast nodes; true displacement with adaptive
  subdivision; line-style rendering for non-photorealistic outlines.

### Phase C9—Rendering

- **Real-time viewport renderer** (WebGPU): PBR, image-based lighting, shadows, screen-space reflections/AO, bloom, depth of field, motion blur, volumetrics, transparency, wireframe/matcap/x-ray modes.
- **Path tracer** on GPU (compute-shader BVH traversal, hardware ray queries where wgpu exposes them): unidirectional with MIS, next-event estimation, light trees for many lights, caustics options, spectral rendering mode (uses physical dispersion), volumes, hair/curves, motion blur, depth of field, adaptive sampling, denoising (built-in GPU denoiser), render passes/AOVs, light groups, cryptomatte-style ID passes, render layers/view layers, holdouts.
- **Physically based camera and sensor** shared with optics (Phase 8d): lenses with real aberrations if wanted, exposure, ISO, shutter, white balance.
- Lights: point, spot, area (rect/disk/mesh), sun/sky (physical sky from the environment layer, any planet), HDRI, IES profiles, emissive meshes.
- Batch rendering, render farm through the job runner (Phase 9), render queue in the app.
- Path guiding, shadow catcher, light and shadow linking, null-scattering volumes, a texture cache
  for scenes with very many textures; light probes and irradiance
  ([ISO 80000-7:2019](docs/standards.md#radiation-quantities)) volumes with light baking for the
  real-time renderer; panoramic (equirectangular, fisheye) and stereo cameras for batch renders.

### Phase C10—Rigging and animation

- **Rigging**: armatures/bones, bone constraints (IK with pole targets, spline IK, copy location/rotation/scale, damped track, stretch-to, limit, child-of, action, armature), automatic and manual skin weights (heat diffusion on GPU), weight painting, shape keys/blend shapes, corrective shapes, drivers with expressions, custom bone shapes, rig templates (biped, quadruped, face), deformers (lattice, mesh deform, surface deform), control widgets.
- **Animation**: keyframes on **any property** (because every property is in the option schema—including simulation parameters, environments and EM sources), timeline, dope sheet, graph editor (Bézier/linear/constant, handles, F-curve modifiers: noise, cycles, envelope), non-linear animation (actions, strips, blending), motion paths, onion skinning, pose library, auto-keying, keying sets, retiming, baking.
- **Character tools**: motion capture import (BVH, FBX-style skeletons), retargeting, walk-cycle helpers, crowd basics (instanced agents with simple behaviours).
- Camera animation, camera rigs (crane, dolly, follow path), shot management.
- Curved (B-spline) bones and bone collections; animation layers (several layered actions
  blended per property).

### Phase C11—Simulation for animation and VFX (reusing the world engine)

- The same physics modules, in "art direction" mode with controllable parameters and caches: rigid bodies, soft bodies, **cloth** (with self-collision), **hair/fur** (grooming tools: comb, cut, length, clump, guides, children, dynamics), particles (emitters, forces, collisions), **liquids** (free-surface fluids, Phase 4), **smoke and fire** (Phase 4 + Phase 8 combustion), destruction/fracture (MPM/rigid fracture, Phase 6), force fields (wind, vortex, turbulence, magnetic, gravity from the environment), ocean surfaces.
- Caching to disk (per frame, streamed), cache editing/retiming, simulation nodes in geometry nodes.
- Dynamic paint (surfaces that record contact: wetness, ripples, displacement).

### Phase C12—Compositing, video editing, 2D and motion tracking

- **Compositor**: node-based, GPU: colour correction, keying (chroma/luminance/difference), mattes, blurs, glare, lens distortion, defocus from depth, denoise, render-pass compositing, masks, file and render inputs, viewer/split views, outputs.
- **Video sequence editor** (the basics here; Phase E3 grows it into a professional editor): tracks/channels, cuts, transitions, effects, speed changes, colour grading, titles/text, audio tracks with waveform, mixing, scopes (waveform, vectorscope, histogram), proxies, export (image sequences; video via royalty-free codecs such as AV1/VP9 with optional encoders).
- **2D drawing and animation in 3D space**: stroke-based drawing with layers, frames, onion skin, fills, modifiers and effects.
- Line art (contours and creases from 3D as editable strokes), stroke fill with holes, stroke
  interpolation and sequences, vertex paint on strokes.
- **Motion tracking**: 2D feature tracking, camera solving (match-moving), planar tracking, object tracking, masks from tracks, lens undistortion; used to put rendered or simulated objects into filmed footage.
- **2D vector design and layout**: paths and shapes with booleans, gradients and patterns, typography, artboards and pages, export SVG/PDF/PNG; used for drawings, panels, labels, silkscreen art and presentation sheets.
- **Audio**: import, playback, scrubbing, sync with the timeline; acoustics module (Phase 3) can auralise a scene into the soundtrack.

### Phase C13—Assets, libraries and interchange

- Asset browser: local and shared libraries of materials, parts, footprints, symbols, brushes, rigs, environments, node groups, HDRIs; tags, search, previews generated in CI-style batch jobs; drag-and-drop into any document.
- Standard parts: fasteners, bearings, profiles, electronic components (with symbol + footprint + 3D model + physical properties).
- Interchange (3D; for 2D, vector and image formats see C13b): glTF 2.0, USD (layers, variants, references), FBX-class skeleton/animation import, Alembic-class caches, OBJ/MTL, PLY, STL/3MF, STEP/IGES, DXF/SVG, image formats (PNG, JPEG, EXR, HDR, TIFF), audio (WAV, FLAC), all import/export operators exposed through MCP with the same limits discipline.
- **Online asset libraries**: libraries hosted on a server (the user's own or a shared one),
  browsed in the app and downloaded on demand, with versions and licences shown.
- **Library overrides**: a linked asset (character, part, rig) can be overridden locally in one
  document while still receiving updates from its source; relative paths, pack and unpack of
  resources.
- Export as well as import for every interchange format: glTF, USD
  ([OpenUSD](docs/standards.md#openusd)) with export hooks, FBX-class, OBJ, Alembic, STL, PLY, X3D
  ([ISO/IEC 19775](docs/standards.md#x3d)), BVH, SVG and PDF.

### Phase C13b—2D, vector and image import and use everywhere

HEM opens and uses 2D content as a first-class input to every part of the tool, not only as a picture:

- **Vector import**: SVG (paths, shapes, groups, transforms, text as outlines or editable text, gradients, clip paths, stroke styles, units/viewBox), PDF and EPS (vector content of pages), DXF/DWG-class CAD drawings (layers, blocks, dimensions), font outlines (TrueType/OpenType). Imported vectors become editable 2D geometry with their layers kept.
- **Image import**: PNG, JPEG, WebP, TIFF (including 16-bit and multi-page), BMP, GIF, EXR and HDR (float), RAW camera images where an open decoder exists, image sequences; colour profiles respected (ICC), alpha kept; very large images tiled.
- **What 2D input can become**:
  - CAD: sketches (with optional constraint inference), extrusions, revolves, embossing/engraving text and logos onto parts, drawing underlays and templates;
  - electronics: board outlines, silkscreen art and logos, copper artwork, panel/front-plate designs, stencil artwork;
  - 3D content: reference images in the viewport (front/side/top, camera-matched), textures and decals, displacement and normal maps, height maps to terrain or relief meshes, image-based lighting, curves from SVG paths for modelling, motion paths and text;
  - 3D printing and manufacturing: lithophanes and reliefs from images, cutting/engraving paths (laser, plasma, vinyl, CNC) from vectors, stencils with automatic bridges;
  - physics: geometry and material maps (an image or SVG becomes a dielectric pattern, a metasurface, a heat-source map, an obstacle layout for fluids), measured data images (for example, thermal camera frames) as boundary or comparison data;
  - film and video: footage, stills, titles, overlays, masks and mattes.
- **Bitmap to vector**: tracing (outline and centreline, colour quantisation, smoothing, corner detection) to turn scans, logos and drawings into editable vectors.
- **2D editing and export**: the vector/2D editor of Phase C12/E4 edits all of it; export SVG, PDF, DXF, PNG/JPEG/EXR/TIFF; image adjustments, crop, scale and colour conversion built in.
- Every import and conversion is an operator with options, so it is available in the app and through MCP with the same limits discipline (size checks, fuzzed parsers—Phase 14).

### Phase C14—Collaboration, versioning and extensibility

- **Real-time multi-user editing** of one document (operation-based sync over the operator
  registry, so every edit by a person or an agent is one operation), presence, **follow mode**
  (watch another person's view and selection live), comments and mark-ups pinned to geometry,
  nets, frames or table cells, @mentions, and tasks with assignee, due date and status.
- **History, versions, branches and merge**: every change recorded automatically and restorable;
  named immutable versions; branches of a whole document; **merge** of one branch into another
  with a three-way merge over the operation log (features, sketches, mates, schematic objects,
  board objects, nodes, keyframes) and a visual conflict view where each conflict is resolved by
  choosing or editing; visual compare of any two versions (geometry overlay, parameter table,
  schematic and board diff, BOM diff, image diff of renders); history kept compact (Phase 11b).
- **Design reviews**: a review is a set of versions, checklists and comments with reviewers and
  a sign-off; open review items block a release when the workflow says so (Phase C14b).
- Scripting (embedded Lua + Python over the C SDK), macros recorded from operators, custom panels from scripts, add-ons/plugins (C + WGSL modules, sandboxed), custom node types, custom brushes/materials/parts.
- Localisation and accessibility: translatable UI strings, keyboard-only use, screen-reader labels where the platform allows, colour-blind-safe palettes inside the theme.

### Phase C14b—Release, change and requirements management

- **Release management**: part and document numbers (schemes set per company), revision schemes,
  release candidates checked automatically (drawings up to date, DRC clean, outputs generated,
  open reviews closed), approvals, released and obsolete states, watermarks; configuration
  management per [ISO 10007](docs/standards.md#iso-10007) and
  [EIA-649](docs/standards.md#eia-649).
- **Workflows** set by each team: release, change request, change order, part request, review;
  states, transitions, approvers and required fields, shown as a diagram and editable in the app
  and through MCP.
- **Change management**: change requests and change orders that list the affected items,
  versions before and after, impact (where-used) and approvals.
- **Requirements**: requirements written in the document or imported
  ([ReqIF](docs/standards.md#reqif), CSV, documents with assisted extraction), linked to any
  object (a part, a net, a simulation result, a test), with status; **requirements verified by
  simulation**: a requirement can name a result ("junction temperature ≤ 105 °C at 40 °C
  ambient", "S11 ≤ −10 dB from 2.4 to 2.5 GHz") and HEM re-checks it whenever the design changes,
  following ISO/IEC/IEEE 29148 ([ISO/IEC/IEEE 29148:2018](docs/standards.md#iso-29148)).
- **Projects, search and where-used**: projects, folders and labels; search across every
  document a person can open (names, properties, part numbers, nets, text in drawings);
  where-used for any part, component, material or asset.
- **Release packages for manufacturing**: a release is shared with a supplier as a package
  (drawings, models, board outputs, BOM, notes), with their questions and comments kept on it.

### Phase C14c—Sharing, access from anywhere, identity and integrations

- **Sharing and permissions**: per document and project: view, comment, export, copy, edit,
  link-share with expiry, teams, companies and guests; roles set by administrators.
- **HEM in a browser**: a viewer (Phase 12c item 2) that grows into full editing on the same
  engine interface: models, drawings, schematics, boards, BOMs and results can be viewed,
  measured, marked up and commented on with nothing installed.
- **Phones and tablets**: viewing, measuring, mark-up, comments, review and approvals, AR view of
  a part at real size, touch and pen (Phase 12c item 3).
- **Local first, sync when online**: HEM keeps working without a network; changes sync when
  connected, through the same operation log as multi-user editing; documents can stay entirely
  on the user's own machines or servers.
- **Identity and audit**: single sign-on ([SAML 2.0](docs/standards.md#saml),
  [OpenID Connect](docs/standards.md#oidc)), user provisioning ([SCIM 2.0](docs/standards.md#scim)),
  an audit log of who did what and when, usage analytics for administrators, data-residency and
  export-control settings for regulated work; security managed per
  [ISO/IEC 27001](docs/standards.md#iso-27001).
- **Web API and integrations**: an HTTP API ([OpenAPI 3.2](docs/standards.md#openapi)) with
  OAuth 2.0 ([RFC 6749](docs/standards.md#oauth2)) and webhooks, generated from the operator
  registry like MCP (one parity rule for both); connectors to PLM, ERP, issue trackers and chat
  tools as plugins (Part F), using [OSLC](docs/standards.md#oslc) where the other side supports it.
- **Release channels**: stable and early-access channels so new features can be tried before
  they are the default.

### Phase C15—Algorithmic and computational design

Design by rules, code, fields and optimisation, on the same document, graph and solvers as
everything else.

- **Visual programming for CAD**: the one node system (Phase C0) gains CAD nodes: sketches,
  features, B-rep queries, mate connectors, parts and assemblies as node inputs and outputs;
  number sliders, lists and nested data trees, galleries of variants; a node graph can output a
  feature in the feature tree that regenerates with it.
- **Custom features in code**: a feature language (on the embedded scripting of Phase C14) whose
  features appear in the feature tree with their own dialogs, previews, manipulators and
  editing logic, regenerate like built-in features, and are versioned and shared as documents;
  custom part properties, custom tables and custom analyses; the built-in features themselves are
  written the same way where practical, and their source is readable.
- **Code-first CAD**: a whole part or assembly written as a script (text, diffable, in version
  control), round-tripping with the interactive model; **notebooks** that keep parameters, code,
  geometry, results and notes together.
- **Implicit and field-driven modelling**: signed-distance bodies (Phase 10; the sparse field geometry kernel, item C15.2
  below) with smooth
  booleans, offsets, shells and blends that never fail; **fields** from formulas, images, distances,
  curvature, or any simulation result (stress, temperature, flow speed, field strength) driving
  thickness, offsets, lattice density, cell size and material grading; exact conversion between
  implicit, mesh, SubD and B-rep with stated tolerances.
- **Lattices**: beam lattices from unit cells (cubic, BCC, FCC, octet, Kelvin and others),
  conformal lattices that follow curved volumes, stochastic (Voronoi) lattices, TPMS sheets and
  networks (gyroid, Schwarz P and D, diamond) with graded thickness; exported through the
  3MF beam-lattice and volumetric extensions ([3MF](docs/standards.md#3mf)); homogenised
  lattice properties computed with the Phase 5 and Phase 2 solvers so a lattice region can be
  simulated as a material (items C15.3 and C15.17 below).
- **Topology optimisation, complete**: density and level-set methods on the adjoint solvers of
  Phase 13 ([Bendsøe and Sigmund 2003](docs/standards.md#topology-optimisation)), several load
  cases, any physics (structural, thermal, flow, EM, acoustic) and couplings; manufacturing
  constraints (additive overhang angle, minimum member size, symmetry, extrusion and milling
  directions, cast draft); results rebuilt as smooth editable SubD or B-rep bodies with their
  deviation shown; design for additive manufacturing per
  [ISO/ASTM 52910](docs/standards.md#iso-astm-52910) and
  [ISO/ASTM 52911](docs/standards.md#iso-astm-52911).
- **Generative design**: from preserved regions, obstacles, loads and goals, many outcomes across
  materials and processes are produced on the GPU and shown in a gallery to filter, compare and
  turn into parts.
- **CAD-parameter sensitivities**: gradients of any result with respect to sketch dimensions and
  feature parameters (adjoint shape derivatives mapped to parameters), shown on the model and
  used by gradient-based optimisers.
- **Pattern and form generators**: Voronoi and Delaunay patterns, circle and sphere packing,
  tilings, attractor-driven patterns, panelling of freeform surfaces, L-systems, growth and
  reaction-diffusion forms; each a node.
- **Design rules**: rules written by a team ("wall ≥ 1.2 mm", "no trace within 0.5 mm of the
  enclosure", "every hole has a callout") checked live across CAD, board and drawing, with fixes
  offered.
- **Generation through agents**: text, sketches or images to a parametric model built from real
  features and constraints through MCP operators, so the result is editable and every step is in
  the undo history (Phase 12c item 7).
- Validation: classic topology-optimisation benchmarks (MBB beam, cantilever) against published
  compliance values; lattice homogenised moduli against analytic and published values; round trip
  of code-first models.

#### Computational engineering models and the field geometry kernel (owner decision, 2026-12-20)

Owner decision, 2026-12-20: HEM adopts **computational engineering models** in full, and goes
further where only a tool with validated multiphysics in the same document can. An engineering
model is reusable, versioned design knowledge in the document: it takes requirements and inputs
(thrust, flow, power, loads, envelope, material, process), generates the geometry, runs physics
and manufacturing checks on it, and regenerates when an input changes. Its geometry comes from
a **field geometry kernel**: a sparse narrow-band signed distance field on the GPU
([Osher and Fedkiw 2003; Adalsteinsson and Sethian 1995](docs/standards.md#level-sets)) with a
deliberately small set of operations that never fail, whatever the complexity of the part, and
that everything else is composed from. The design is in
[docs/suite/cad.md](docs/suite/cad.md), "The field geometry kernel". Additive-manufacturing
terms follow [ISO/ASTM 52900:2021](docs/standards.md#iso-astm-52900).

How it fits what is already planned:

- **Phase C0, item C0.6 (custom features)** is the container: an engineering model type is a
  custom feature type with an input set, an output set and a body (a node graph from C0.4 first;
  a script on the embedded scripting of Phase C14 and the code-first CAD above later). The
  inspector, the CLI and MCP ([MCP 2026-07-28](docs/standards.md#mcp)) describe and call it from
  its option sets with no code of their own.
- **Phase C1, item C1.8 (implicit geometry, stage 1)**: the CPU signed distance node trees in
  binary64 (pull request #289) stay the reference implementation. The kernel evaluates the same
  node trees into sparse bricks on the GPU in binary32 ([IEEE 754-2019](docs/standards.md#ieee-754)),
  and every GPU operation is tested against the CPU reference on small grids, as C1.8 already
  requires.
- **Phase C2** features and the exact B-rep of C1 stage 2 meet the kernel in item C15.16 (the
  hybrid kernel), so a generated part gets exact faces, mates and drawings.
- **Phase C3** 3D printing (slicing, supports, infill and lattices, print simulation, 3MF
  export) uses items C15.3, C15.9, C15.10 and C15.18 for lattice and powder-bed parts.
- **Phase 9**: one sparse brick library serves the field kernel first and the sparse worlds and
  AMR of Phase 9 later, with one layout, so a generated part's field fills a sparse simulation
  region without resampling where the cell sizes match.
- **Phase 13** supplies sweeps, design of experiments, multi-objective and Bayesian
  optimisation, adjoint solvers and uncertainty quantification; engineering-model inputs are
  their design variables (items C15.11, C15.15 and C15.20).

Items C15.1–C15.13 adopt the approach; C15.14–C15.23 go further; C15.24 is the cross-domain
integration test. Items C15.25–C15.44 (below, "Engineering models in every domain") take the
same models to every other field. Each item is one pull request with UI and MCP parity, docs, a CHANGELOG entry
and tests; tolerances are stated and never loosened; requirement IDs go into
docs/requirements.md with the tests when an item is built.

| Item | Content | Acceptance tests | Base |
| --- | --- | --- | --- |
| C15.1 Engineering models | A `model_types` section (custom feature types of C0.6 with an input set, an output set and a body) and model instances in the feature tree; inputs with units and ranges, outputs (bodies and fields, measured values, check results); regeneration through the C0.4 graph when an input changes; each type versioned with [Semantic Versioning 2.0.0](docs/standards.md#semver) and each instance pinned to a version with "update available" shown, as for derived parts (Phase C2); callable from the app (inspector and Tools tab), the CLI (`hem-cli model run`) and MCP (`op_call`, `model_run`); authored as node graphs first, as scripts later | `unit.eng_model`: inputs validated like any option set (units, ranges, refusals with the reason), an input change re-evaluates only the nodes downstream of it, outputs identical through the app, the CLI and MCP on a fixture, undo restores the previous outputs exactly, a pinned instance keeps its version when the type changes | C0.6, C1.8 |
| C15.2 Field geometry kernel | `src/field/`: sparse bricks of 8³ voxels in a narrow band around the surface, binary32 distances, 32-bit indices, GPU kernels with the CPU binary64 reference of C1.8; the operations: evaluate a node tree into bricks, union, intersection and subtraction (sharp and smooth), offset, shell, smooth blend and fillet, re-distancing by fast sweeping ([Zhao 2005](docs/standards.md#fast-sweeping)), sampling, cell volume fractions for simulation grids, mesh and slice extraction; nothing else, every other geometric operation is a composition of these | `unit.field_kernel` (CPU) and `gpu.field_kernel` (software adapters): the validation cases of docs/suite/cad.md with their tolerances; GPU within binary32 tolerance of the CPU reference; 10⁴ overlapping random primitives combined by every boolean give a valid field (every value finite, \|∇d\| within 1e-2 of 1 in the band); `bench.field`: bricks evaluated per second, before and after each speed change | C1.8, C0.4 |
| C15.3 Lattices | Beam-and-node lattices from unit cells (cubic, body-centred, face-centred, octet, Kelvin, any user graph) and stochastic (Voronoi) lattices, voxelised node by node: each brick evaluates only the beams and nodes whose capsules reach it, so cost follows the occupied bricks, not the beam count times the grid; triply periodic minimal surfaces as sheets and networks (gyroid, Schwarz P and D, diamond, any formula) ([Schoen 1970](docs/standards.md#tpms)); graded lattices (cell size, beam radius or sheet thickness from a field, C15.6 and C15.8) and conformal lattices (cells mapped into a curved volume along a field-aligned parametrisation) | `validation.field_lattice`: a cubic strut lattice's volume fraction against the exact 3π(r/a)² − 8√2(r/a)³ (strut radius r, cell size a) within 1e-3 at r/a = 0.1 and a/h = 64, with observed order of at least 1.8 over three grids ([Celik et al. 2008](docs/standards.md#gci)); gyroid and Schwarz P networks at level 0 have volume fraction 0.5 (by symmetry) within 1e-3 at 32 voxels per cell; `bench.field`: lattice time proportional to occupied bricks from 10³ to 10⁶ beams | C15.2 |
| C15.4 Aperiodic patterns | 2D aperiodic tilings (rhomb and kite-and-dart tilings by the pentagrid and cut-and-project methods, single-tile aperiodic sets) ([de Bruijn 1981; Smith et al. 2024; Shechtman et al. 1984](docs/standards.md#aperiodic-tilings)) as sketch curves and as fields; 3D quasi-crystalline (icosahedral) point sets and lattices by cut-and-project from six dimensions; each a node | `unit.aperiodic`: every tile congruent to a prototile (edge lengths and angles to binary64 rounding), no two tiles overlap (decided by the exact predicates of C1.1), the thick-to-thin rhomb ratio within 1e-3 of the golden ratio on a patch of 10⁵ tiles, no translation maps the patch onto itself; 3D point sets map onto themselves under the icosahedral rotations | C15.2, C1.2 |
| C15.5 Sweeps along splines with frames | A profile (a sketch, a 2D field or a base shape) swept along a NURBS ([Piegl and Tiller 1997](docs/standards.md#nurbs)) or routing curve with a frame rule: rotation-minimising ([Wang et al. 2008](docs/standards.md#rotation-minimising-frames)), aligned to a target axis, to a fixed direction, or radial or cylindrical about an axis; frames drawn in the view on request | `unit.field_sweep`: a circle swept along a straight line equals the cylinder field within binary32 tolerance; along a helix, the tube's radius measured from the field within 0.05 h (h the voxel size); rotation-minimising frames twist less than 1e-9 rad per segment against the double-reflection reference in binary64; each frame rule keeps its target exactly | C15.2, C1.2 |
| C15.6 Modulation | Any radius, thickness or scalar node input varying along a curve's parameter or over a surface: a constant, an expression with units (C1.3), a point list with linear or cubic interpolation, or a field (C15.8) including any simulation result | `unit.field_modulation`: a linearly modulated sweep matches the analytic cone within 0.05 h; a point-list modulation passes through its points exactly at their parameters; a field modulation follows the field's value at the surface within binary32 tolerance | C15.5, C15.8 |
| C15.7 Base-shape library | Box, cylinder, sphere, lens, ring, pipe, pipe segment, lattice pipe, manifold (one inlet to n outlets with smooth junctions); each a node with dimensions, mate connectors (Phase C1) and an exact distance where one exists | `unit.field_shapes`: closed-form distances within 1e-15 relative on the CPU (as `unit.cad_sdf`); volumes against the analytic values within the C15.2 tolerances; a pipe's wall thickness and bore from the field within 0.05 h | C15.2 |
| C15.8 Fields in the same grid | Scalar and vector field channels stored in the same sparse bricks as the distance: from expressions, images, distances, curvature, or any simulation result resampled from its region; they drive modulation, grading, infill and lattice density | `unit.field_channels`: written and read back bit for bit; resampling a simulation result keeps the integral of a conserved quantity within 1e-6 relative; a channel follows its brick when the band moves | C15.2 |
| C15.9 Implicit infill | Infill by intersecting an implicit function (a TPMS, a lattice, any field) with a part's interior: the part's shell of a set wall thickness united with the infill inside it; wall thickness and infill density from fields | `unit.field_infill`: wall thickness measured from the field within 0.05 h; infill volume fraction within 2e-3 of the lattice's own far from the wall; the result is one connected solid when the infill is connected | C15.3 |
| C15.10 Additive-manufacturing outputs and checks | Overhang-angle analysis from the field's normals against a build direction, with the critical angle from the process profile ([ISO/ASTM 52910:2018](docs/standards.md#iso-astm-52910), [ISO/ASTM 52911](docs/standards.md#iso-astm-52911) Part 1 for laser powder bed fusion of metals), shown as a colour map with text and a list of areas; minimum wall and gap; trapped powder (enclosed voids with no escape path); slice stacks (closed contours per layer at the layer thickness) written in the common layer and contour slice formats that powder-bed machines read; watertight meshes; 3MF ([3MF Core 1.4.0](docs/standards.md#3mf)) with the Beam Lattice extension (lattices as beams, not triangles) and the Volumetric extension for graded data | `unit.am_checks`: overhang area of a sphere and of a tilted plate against the analytic area within 1 %; trapped voids found on fixtures with and without escape holes; the slice contour of a sphere at each layer within 0.05 h of the analytic radius; extracted meshes watertight and manifold; 3MF output valid against the specification's schemas and read back with the same beams and radii | C15.2, C15.3 |
| C15.11 Headless batch generation | `hem-cli model run --sweep` and MCP `model_batch`: many variants without the app, queued on the GPU, each with its inputs, outputs, checks and a content hash; the results feed the Phase 13 design-space explorer | `integration.model_batch`: 100 variants through the CLI and through MCP give identical outputs and hashes; a re-run gives the same hashes (C15.22); a failed variant is reported and the batch continues | C15.1 |
| C15.12 Domain model templates | Heat exchangers (straight, helical, counter-flow, TPMS-cored), rocket combustion chambers and nozzles with regenerative cooling channels, electric motors and actuators (stator, rotor, windings, cooling jacket), wheels and compliant structures; each a model type with inputs, checks and a validation case | `validation.model_templates`: each template's geometric outputs against its inputs exactly (channel count, area ratio, slot count); each template's physics output against a full-resolution HEM run of the same geometry and, where one exists, the analytic or published reference listed in its docs page, with the tolerance stated there | C15.1, C15.14 |
| C15.13 Sparse volume import and export | Read and write sparse volume grids (distance and field channels, transforms, metadata) in an open sparse volume-grid format, with the size and count limits and fuzzing of every reader (Phase 14) | `unit.volume_io`: round trip bit for bit; reference files written elsewhere read with the expected values; `fuzz_volume` fuzz target with a corpus | C15.2 |
| C15.14 Physics in the loop | A model runs HEM's modules (EM, heat, fluids, structures, particles) on its own result in the same document, through cell volume fractions and cut cells, and iterates to targets written as goals ("add cooling channels until the wall stays below 600 K", "pressure drop below 50 kPa") within a budget of runs; every run is kept and comparable; each result carries its verification and validation report per [ASME V&V 20-2009 (R2021)](docs/standards.md#vv-20) (grid convergence index where requested) | `integration.model_physics_loop`: the cooling-channel template on a reduced chamber adds channels until the peak wall temperature is below the target, stops with the count recorded, gives the identical run history when repeated, and its report has the GCI of the final run | C15.1, C15.12, Phases 2, 4 and 5 |
| C15.15 Differentiable geometry and adjoint physics | Derivatives of the field with respect to model parameters (forward mode through the node trees, normal velocity of the surface on the zero level), combined with the adjoint solvers of Phase 13 into gradients of performance with respect to whole-model parameters, for gradient-based optimisation | `unit.field_grad`: field derivatives against central differences in binary64 within 1e-6 relative; `validation.model_adjoint`: objective gradients against central finite differences within 1e-2 relative for three parameters each on a heat and a structural case | C15.2, Phase 13 adjoint methods |
| C15.16 Hybrid kernel | Field to exact B-rep: a sharp-feature surface ([Lorensen and Cline 1987; Ju et al. 2002](docs/standards.md#isosurface-extraction)), recognised analytic faces (plane, cylinder, cone, sphere, torus) fitted, free-form regions fitted as NURBS, all within a stated distance tolerance; B-rep to field by exact distance to the faces; generated faces carry persistent names ([Kripac 1997](docs/standards.md#persistent-naming)) so mates, dimensions and drawings (Phase C3b) attach and survive regeneration | `unit.hybrid`: a box minus a cylinder becomes seven analytic faces with dimensions within 0.01 h of the inputs; the two-sided distance between B-rep and field below the tolerance on every fixture; field to B-rep to field keeps face count and names | C15.2, C1 stage 2 |
| C15.17 Lattice homogenisation | Unit-cell problems with periodic boundary conditions ([Bensoussan et al. 1978; Hassani and Hinton 1998](docs/standards.md#homogenisation)) on the Phase 5 (stiffness tensor), Phase 2 (conductivity) and Phase 4 (permeability) solvers; effective anisotropic materials tabulated over cell type and volume fraction, used for lattice regions so whole lattice parts simulate at coarse resolution | `validation.lattice_homog`: effective moduli follow the stretching- and bending-dominated scaling of [Gibson and Ashby 1997](docs/standards.md#cellular-solids) at low density; a bar of 8 × 2 × 2 cells in tension: homogenised end displacement within 3 % of the full-resolution run; effective conductivity within 1 % and permeability within 5 % of full-resolution runs; compression against published data measured per [ISO 13314:2011](docs/standards.md#iso-13314) with the published scatter as the band | C15.3, Phases 2, 4 and 5 |
| C15.18 Manufacturing simulation and compensation | Layer-by-layer thermal and stress simulation of the build (Phase 2 heat, Phase 5 thermal stress) at part scale; predicted distortion pre-compensated in the geometry by moving the field against the displacement, repeated until within tolerance; support generation (lines, blocks, trees, lattice supports) from the overhang analysis; build-orientation optimisation over support volume, overhang area, build height and predicted distortion | `validation.am_distortion`: the deflection of the 2018 benchmark bridge structure after partial removal from the plate against the published measurement ([Levine et al. 2020](docs/standards.md#am-bench)) within its stated uncertainty; compensation reduces the predicted peak deviation at least fivefold in two iterations on that case; the orientation optimiser finds the known best orientation of fixtures | C15.10, Phases 2 and 5 |
| C15.19 Requirements-driven models | Model inputs and outputs linked to requirements written per [ISO/IEC/IEEE 29148:2018](docs/standards.md#iso-29148) in the project's requirement records (Phase C14b), checked live; design rationale recorded per feature (why it exists, which requirement it serves, who added it and when) and exported with the review package | `unit.model_reqs`: a requirement linked to an output turns failing when an input change breaks it and passing when fixed; rationale survives regeneration and appears in the export | C15.1, Phase C14b |
| C15.20 Multi-objective and uncertainty-aware design | Pareto fronts ([Deb et al. 2002](docs/standards.md#nsga-ii)) over model inputs; robustness to tolerances and material scatter by sampling (Phase 13 uncertainty quantification); design of experiments ([ISO 3534-3](docs/standards.md#iso-3534-3)) on model inputs; all shown in the design-space explorer | `validation.model_moo`: a two-objective test problem with a known analytic front reached within a generational distance of 1e-3; mean and variance of a linear output under Gaussian inputs against the analytic values within the sampling error | C15.11, Phase 13 |
| C15.21 The agent as model author | MCP tools to create model types, add and link nodes, set inputs, run, read checks and rationale; every step an operator in the one history, shown in the node editor and undoable | `integration.mcp_model_author`: an MCP session builds the helical heat exchanger template from an empty document and its outputs equal the shipped template's; undo removes each step in order | C15.1, C0.2 |
| C15.22 Reproducibility | Deterministic generation: fixed reduction orders, no floating-point atomics in results, counter-based random numbers keyed by seed and node id; same inputs, HEM version and backend give bit-identical fields, meshes and results; across backends within the GPU-vs-CPU tolerances, with the CPU reference bit-identical on every platform; provenance (model type and version, inputs, HEM version, adapter, content hashes) stored in the `.hem` project | `unit.model_determinism`: two runs hash equal; `.hem` round trip keeps the provenance; the CPU reference hash is equal on every CI platform | C15.1 |
| C15.23 Model libraries | Local libraries of model types (folders and `.hem` libraries) with search, versions, pinning, update and compare, fully offline; online sharing is in "Networked and account features (last)" (Phase 15) | `unit.model_library`: install, pin, update and compare a model type with no network | C15.1 |
| C15.24 Cross-domain integration | The combustion chamber template end to end in one document and one undo history: requirements, geometry (sparse field with a lattice-cored jacket), heat and fluid runs in the loop, print checks and distortion compensation, B-rep with a drawing, 3MF out | `integration.eng_model_chain` in CI at reduced size | C15.14–C15.19 |

**Everything through MCP, for every item.** Each item's operators, options, inputs and outputs,
results, checks and reports are reachable through MCP by the same operator registry and option
schema as the app: parity is generated, not written by hand, and the CI parity checks
(`unit.option_parity`, `unit.operator_parity`) cover every new operator and option set. What
each item adds to MCP:

| Item | Reachable through MCP |
| --- | --- |
| C15.1 | Create, edit, version and pin model types; set inputs; run a model (`op_call`, `model_run`); read outputs, checks and the regeneration report |
| C15.2 | Every kernel operation as an operator and a node (evaluate, booleans, offset, shell, blend, fillet, re-distance, sample, fill, extract); field settings (voxel size, band, memory budget); field statistics and the smallest resolved feature |
| C15.3 | Lattice and triply periodic surface nodes with all cell, grading and conformal options; volume fraction and beam count results |
| C15.4 | Tiling and quasi-crystal generators with their options; the resulting curves, point sets and lattices |
| C15.5 | Sweeps with every frame rule; the frames themselves as readable data |
| C15.6 | Modulation by constant, expression, point list or field on any scalar input |
| C15.7 | Every base shape, its dimensions and mate connectors |
| C15.8 | Field channels: create, write, read, resample from a simulation result |
| C15.9 | Infill operations, wall thickness and density fields; measured wall and density |
| C15.10 | Overhang, minimum-wall, gap and trapped-powder analyses with their results; slice stack, mesh and 3MF export as operators returning files as resources |
| C15.11 | Headless batches (`model_batch`) with variant tables, progress events, per-variant outputs, checks and hashes |
| C15.12 | Every template as a model type, with its inputs, checks and validation report |
| C15.13 | Sparse volume import and export with the size limits reported |
| C15.14 | Goals, run budgets and loop control; every iteration's inputs, runs, results and V&V report |
| C15.15 | Gradients of any objective with respect to model parameters; field derivatives |
| C15.16 | Field to B-rep and back, the tolerance option, the deviation report and the generated face names |
| C15.17 | Unit-cell homogenisation runs and the homogenised property tables; the comparison with full-resolution runs |
| C15.18 | Print simulation, distortion results, compensation iterations and the compensated geometry; support generation and build-orientation optimisation with their scores |
| C15.19 | Requirement links of model inputs and outputs, live check status, and design rationale records (read and write) |
| C15.20 | Pareto, uncertainty and design-of-experiments studies on model inputs, with their tables and fronts |
| C15.21 | The authoring tools themselves: create model types, add and link nodes, run, read checks and rationale, undo |
| C15.22 | Provenance and content hashes of every output; a re-run-and-compare tool |
| C15.23 | Local library search, install, pin, update and compare |

MCP acceptance tests, one per group, run in CI on the software adapters and use MCP only (no
app, no C API):

- `integration.mcp_eng_model`: builds a sample engineering model from an empty document (a
  swept, modulated pipe manifold with a gyroid-infilled body), sets inputs, evaluates it, reads
  outputs and checks, changes an input, regenerates, undoes; results equal a direct C API run
  (C15.1, C15.5–C15.7, C15.9);
- `integration.mcp_field_ops`: every kernel, lattice, pattern and channel operation and volume
  import and export through `op_call`, compared with direct runs (C15.2–C15.4, C15.8, C15.13);
- `integration.mcp_am`: manufacturing checks, slice and 3MF export, print simulation,
  compensation, supports and orientation, with results read back (C15.10, C15.18);
- `integration.mcp_physics_opt`: a physics-in-the-loop iteration, a gradient, a homogenised
  property table, a Pareto study and an uncertainty study, all started and read through MCP
  (C15.14, C15.15, C15.17, C15.20);
- `integration.mcp_batch_library`: a headless batch with hashes, provenance comparison, template
  runs, and library install, pin and update (C15.11, C15.12, C15.22, C15.23);
- `integration.mcp_reqs_authoring`: requirement links, live checks and rationale written and
  read, and the C15.21 authoring session (C15.19, C15.21).

Order: C15.1 and C15.2 follow C1.8 and C0.6 in suite track B; C15.3–C15.10 and C15.13 follow
C15.2; C15.11, C15.21 and C15.22 follow C15.1; C15.14, C15.17 and C15.18 need the heat, fluid
and structures modules (shipped); C15.15 needs the Phase 13 adjoint solvers; C15.16 needs C1
stage 2; C15.19 needs Phase C14b; C15.24 closes the set.

#### Engineering models in every domain (owner decision, 2026-12-20)

Owner decision, 2026-12-20: engineering models are a **cross-cutting principle**, not a CAD
feature. In every field HEM covers, engineering knowledge is captured as **generators**: model
types (item C15.1) that create a design from requirements, check it with HEM's own physics, and
regenerate it when a requirement, an input or a check result changes. They are built from the
same pieces everywhere: the one node system and the feature language (Phase C0 items C0.4 and
C0.6, Phase C14 scripting), the one operator registry and option schema, the field geometry
kernel where geometry is volumetric (item C15.2) and the exact kernels of Phases C1 and C5 where
it is not, the optimisers and uncertainty studies of Phase 13, and MCP
([MCP 2026-07-28](docs/standards.md#mcp)) with the same parity as the app. A generator in one
domain can feed a generator in another (Phase 13b). Generators are local; where a generator can
use live supplier data (real parts in stock), that path is in "Networked and account features
(last)" (Phase 15) and the local component library (Phase C5c) is used until then.

Every generator item below meets the same bar as items C15.1–C15.24: one pull request each, UI
and MCP parity, docs, a CHANGELOG entry, tests with stated tolerances that are never loosened,
and each generated design carries its checks, its assumptions and validity limits (Phase 13b
item 13b.7) and its verification and validation report per
[ASME V&V 20-2009 (R2021)](docs/standards.md#vv-20). Requirement IDs go into
docs/requirements.md with the tests when an item is built; the test names below are the planned
ones.

**Electronics and boards (Phases C4, C5 and C5c).**

| Item | Content | Acceptance tests | Base |
| --- | --- | --- | --- |
| C15.25 Power-stage generator | From specifications (input range, output voltage and current, ripple, transient step, efficiency, area, cost) the generator chooses a topology (buck, boost, buck-boost, flyback and the other common converter families, or a linear regulator where dissipation allows), computes component values from the published design equations ([Erickson and Maksimović 2020](docs/standards.md#power-electronics)), selects parts from the local component library (Phase C5c) with derating, and lays out the stage with loop-area, copper-width ([IPC-2152](docs/standards.md#ipc-2152)) and placement rules; with the networked phase it can pick real parts in stock instead | `validation.gen_power_stage`: on fixture specifications the chosen topology matches the expected one for each input-output range; inductor and capacitor values equal the analytic design equations to binary64 rounding; the Phase C4 switching simulation (periodic operating point) meets the ripple and efficiency targets, with the ripple within 5 % of the analytic value; the hot-loop area and every trace width meet the layout rules; no part runs above its derated rating | C15.1, Phases C4, C5 and C5c |
| C15.26 Filter, matching-network, regulator-bias and clock-tree generators | Lumped and distributed filters (Butterworth, Chebyshev, elliptic, Bessel; low-pass, high-pass, band-pass, band-stop) from masks; matching networks (L, π, T, stubs, multi-section transformers) from load data or measured S-parameter files ([Kurokawa 1965](docs/standards.md#s-parameters)); low-dropout regulators and transistor bias networks from operating points; board clock trees (fan-out buffers, terminations, matched delays from the stack-up's propagation speed); each from the textbook synthesis procedures ([Pozar 2012](docs/standards.md#microwave-engineering)) and then checked in circuit and field simulation | `validation.gen_filters`: prototype element values equal the tabulated ladder coefficients for orders 1–10; the simulated response meets its mask; a matching network's reflection at the design frequency below 1e-3 and its bandwidth within the Bode–Fano limit; a regulator's phase margin at least 45° in the Phase C4 AC analysis; a clock tree's skew from the field solver's delays within its budget | C15.1, Phases C4 and C5 |
| C15.27 Physics-in-the-loop board layout | Placement and routing generators that run the board's physics on each candidate: junction temperatures from Phase 2 ([JEDEC JESD51](docs/standards.md#jedec-jesd51) package models), signal-integrity eye openings against the link's mask ([JEDEC JESD79](docs/standards.md#jedec-ddr)), power-integrity IR drop and PDN impedance, and EMC pre-checks of radiated emissions against the limits of [CISPR 32:2015+AMD1:2019](docs/standards.md#cispr-32) with the uncertainty of a pre-check stated; each check a goal of the C15.14 loop | `integration.gen_board_loop`: a fixture board whose first placement fails a temperature, an eye and an IR-drop goal is changed by the generator until all three pass within a run budget; the run history is identical on a repeat; each final check agrees with a full-resolution run within its stated tolerance | C15.14, Phases 2 and C5 |
| C15.28 Gradient optimisation of RF structures | Antennas, matching networks, filters and impedance tapers optimised with gradients from the adjoint FDTD of Phase 13 through the field kernel (item C15.15) and the board geometry ([Lalau-Keraly et al. 2013](docs/standards.md#em-inverse-design)) | `validation.gen_rf_adjoint`: objective gradients against central finite differences within 1e-2 relative for three parameters each on a patch antenna and a stepped filter; an optimised impedance taper's reflection within 0.5 dB of the [Klopfenstein 1956](docs/standards.md#klopfenstein-taper) optimum for the same length and band | C15.15, Phase 13 adjoint methods |
| C15.29 Free-form and topology-optimised copper and antennas | Density and level-set topology optimisation ([Bendsøe and Sigmund 2003](docs/standards.md#topology-optimisation)) of copper layers, antennas and shields with manufacturing constraints from the stack-up (minimum width and gap, annular ring, no islands) | `validation.gen_topo_copper`: a topology-optimised antenna meets its matching band (reflection below −10 dB) in a full-resolution run at twice the grid density; every output passes DRC; the result regenerates identically from the same seed | C15.28, Phase C5 rules |
| C15.30 Periodic electromagnetic structures | Metamaterials ([Smith et al. 2000](docs/standards.md#metamaterials)), frequency-selective surfaces ([Munk 2000](docs/standards.md#frequency-selective-surfaces)), electromagnetic band-gap structures ([Sievenpiper et al. 1999](docs/standards.md#ebg)) and via fences, from a unit-cell library and from targets (pass band, stop band, isolation), with periodic (Floquet) unit-cell runs and band diagrams | `validation.gen_periodic_em`: a mushroom surface's band-gap centre within 5 % of the published lumped estimate and of a full-array run; a dipole frequency-selective surface's resonance within 2 % of a full-array run; a via fence's isolation within 1 dB of a full-wave run of the whole board | C15.1, C15.3, Phase 0 FDTD |
| C15.31 Aperiodic antenna arrays | Element positions from random, non-uniform and aperiodic-tiling layouts (item C15.4), which suppress the grating lobes of periodic arrays at large spacings ([Lo 1964; Pierro et al. 2005](docs/standards.md#aperiodic-arrays)); thinning and position optimisation for peak side-lobe level, beam width and scan range, with mutual coupling from the FDTD solver | `validation.gen_aperiodic_array`: at a mean spacing of 2 wavelengths, a periodic array shows its grating lobe and the aperiodic layouts show none above their stated side-lobe level; the side-lobe statistics of random layouts agree with the published theory over 1000 seeds; patterns of the array factor and of the full FDTD run agree per [IEEE Std 1597.1-2022](docs/standards.md#cem-validation) FSV | C15.4, Phase 0 far field |
| C15.32 Graded structures | Tapered lines (exponential, triangular, Klopfenstein) and graded via density and copper weight driven by a field (item C15.8), such as current density or temperature | `unit.gen_graded`: an exponential taper's impedance profile equals the analytic one within 0.5 %; graded vias keep every via's current within the [IPC-2152](docs/standards.md#ipc-2152) limit for the set temperature rise on a fixture plane | C15.6, C15.8, Phase C5 |
| C15.33 Requirement-traced component values | Every generated component value links to the equation that produced it and the requirement it serves (item C15.19); a changed requirement recomputes the value and re-runs the affected checks | `unit.gen_traced_values`: a changed ripple requirement changes the inductor value by the analytic ratio, its trace names the equation and the requirement, and the checks that depend on it are marked out of date then re-run | C15.19, C15.25 |
| C15.34 Topology and part exploration | Batches (item C15.11) over topologies, parts and layouts with multi-objective ranking ([Deb et al. 2002](docs/standards.md#nsga-ii)) on efficiency, cost, area, temperature and emissions, shown in the design-space explorer | `integration.gen_explore`: a 200-variant power-stage batch gives the same Pareto set through the app, the CLI and MCP; on a fixture with a known front the set matches it exactly | C15.11, C15.20, C15.25 |
| C15.35 Agent-authored generators | The C15.21 authoring tools used to write new generators in any domain (node graphs or scripts), with tests and validity limits written alongside; a generated generator is an ordinary versioned model type | `integration.mcp_gen_author`: an MCP session writes the C15.25 buck path from an empty document; its outputs equal the shipped generator's on the fixtures; undo removes each step in order | C15.21, C15.25 |

**Chips (Phase C5d).**

| Item | Content | Acceptance tests | Base |
| --- | --- | --- | --- |
| C15.36 Parameterised analogue cells and layout generators | Current mirrors, differential pairs, cascodes, resistor and capacitor arrays, bias cells and other common analogue building blocks as model types: sizing from specifications (gain, bandwidth, offset, noise, area) on the level 5 compact models, and layout with common-centroid and interdigitated matching, dummies and guard rings, checked by DRC, LVS and post-layout simulation | `validation.gen_analog_cells`: on the test process kit each generated cell passes DRC and LVS; matched devices share their centroid exactly (in database units); post-layout simulation meets the specification; Monte Carlo offset within 10 % of the area-scaled estimate ([Pelgrom et al. 1989](docs/standards.md#mos-matching)) from the kit's mismatch data | C15.1, Phase C5d |

**Other domains.**

| Item | Content | Acceptance tests | Base |
| --- | --- | --- | --- |
| C15.37 Heat and flow generators | Heat sinks (plate, pin and lattice fins), cold plates, manifolds and lattice heat exchangers from targets (thermal resistance, pressure drop, flow, envelope, mass), with conjugate heat transfer in the loop | `validation.gen_thermal`: a straight fin's heat rate within 1 % of the analytic fin solution with tip convection ([Bergman et al. 2017](docs/standards.md#heat-transfer-textbook)); a generated plate-fin heat sink meets its thermal-resistance target in a full-resolution Phase 2/4 run; a manifold's outlet flows within 5 % of each other when uniformity is the goal | C15.12, C15.14, Phases 2 and 4 |
| C15.38 Acoustic generators | Metamaterial and resonator absorbers, mufflers (expansion chambers, resonators, perforated elements) and room treatment from targets (absorption band, transmission loss, reverberation time) | `validation.gen_acoustic`: a Helmholtz resonator's resonance and an expansion chamber's transmission loss within 2 % and 0.5 dB of the analytic plane-wave results ([Munjal 2014](docs/standards.md#ducts-and-mufflers)); a treated room's reverberation time from the Phase 3 solver within the [ISO 3382-1:2009](docs/standards.md#reverberation-time) just-noticeable difference of its target, with absorbers characterised per [ISO 354:2003](docs/standards.md#sound-absorption) | C15.1, Phase 3 |
| C15.39 Optical generators | Metasurfaces (phase profiles from unit-cell libraries) ([Yu et al. 2011](docs/standards.md#metamaterials)), inverse-designed photonic devices ([Molesky et al. 2018](docs/standards.md#em-inverse-design)) and lens stacks from focal length, field and aberration targets | `validation.gen_optics`: a metalens's focal length within 1 % of its design and its spot within 10 % of the diffraction limit in an FDTD run; an inverse-designed splitter's transmission within 2 % of the published device; a lens stack's paraxial focal length equal to the matrix-optics result to binary64 rounding | C15.28, Phase 8d |
| C15.40 Structural generators | Compliant mechanisms and crash structures (crush tubes, crash boxes, lattice energy absorbers) from motion, force and energy targets | `validation.gen_structures`: the compliant force-inverter benchmark ([Sigmund 1997](docs/standards.md#compliant-mechanisms)) reaches the published output displacement within 5 %; a square tube's mean crushing force within 15 % of the published theory ([Wierzbicki and Abramowicz 1983](docs/standards.md#crash-structures)) | C15.29, Phase 5 |
| C15.41 Chemistry generators | Reactor channels, mixers and catalyst lattices from conversion, residence time and pressure-drop targets | `validation.gen_reactors`: a first-order reaction in a generated plug-flow channel reaches the analytic conversion 1 − exp(−kτ) within 1 % ([Levenspiel 1999](docs/standards.md#reaction-engineering)); a channel's laminar pressure drop within 1 % of the analytic Poiseuille value | C15.3, C15.14, Phases 4 and 8 |
| C15.42 World generators | Antenna placement and coverage-optimised networks over terrain, buildings and weather, from coverage, capacity and exposure targets | `validation.gen_coverage`: on a fixture with a known optimal placement the generator finds it; path loss of each link within the stated tolerance of the ITU-R methods ([ITU-R P.525-5](docs/standards.md#itu-r-propagation) and the others of Phase 7.5) | C15.11, Phase 7 |
| C15.43 Procedural content | The same graphs make content assets (buildings, props, vegetation, terrain features, cables) with levels of detail, so an engineering generator and a content generator share nodes | `unit.gen_content`: a generated asset hashes the same on a re-run (item C15.22); every level of detail is watertight where the asset is closed; the same node used in an engineering and a content graph gives the same geometry | C15.2, Phase C6 |
| C15.44 Cross-domain integration | A power stage generated from specifications (C15.25) on a generated board layout (C15.27) heats a generated heat sink (C15.37) in its enclosure; the heat sink's mass and the board's emissions are requirements; changing the output current regenerates all three | `integration.gen_every_domain` in CI at reduced size, through the app and through MCP only, with identical results | C15.25, C15.27, C15.37 |

**Everything through MCP.** Every generator is a model type, so the C15.1 tools (`op_call`,
`model_run`, `model_batch`) create, run and read it, and the parity checks
(`unit.option_parity`, `unit.operator_parity`) cover every new option and operator. What each
group adds:

| Items | Reachable through MCP |
| --- | --- |
| C15.25, C15.26 | Specifications, topology choice and its reasons, computed values with their equations, part choices with derating, layout rules and every check |
| C15.27 | Goals, run budgets, each iteration's placement, temperatures, eyes, IR drops and emission estimates |
| C15.28–C15.32 | Objectives, gradients, unit-cell runs and band diagrams, array layouts and patterns, graded fields |
| C15.33, C15.34 | Requirement traces of values; batch tables and Pareto sets |
| C15.35 | The generator authoring session |
| C15.36 | Cell specifications, sizing, layouts and their DRC, LVS and simulation results |
| C15.37–C15.43 | Each generator's targets, outputs, checks and validation report |

MCP acceptance tests, run in CI on the software adapters with MCP only:
`integration.mcp_gen_electronics` (C15.25–C15.34), `integration.mcp_gen_author` (C15.35),
`integration.mcp_gen_chip` (C15.36) and `integration.mcp_gen_domains` (C15.37–C15.43); each
compares its results with a direct C API run.

Order: C15.25, C15.26 and C15.33 follow C15.1 and the Phase C4 simulator; C15.27 follows
C15.14 and Phase C5; C15.28–C15.32 follow C15.15 and the Phase 13 adjoint FDTD; C15.34 and
C15.35 follow C15.11 and C15.21; C15.36 follows Phase C5d's analogue layout; C15.37–C15.43
follow their physics phases; C15.44 closes the set.

### Later packs (listed so nothing is forgotten)

Architecture/BIM (walls, floors, roofs, stairs, IFC exchange), enclosure and plastic-part design
helpers, FPGA synthesis flows, firmware/embedded co-simulation with
the circuit simulator, product rendering configurators, game-ready export (LODs, lightmaps,
collision meshes), VR/AR review. (Cable and harness design moved to Phase C5b, and chip layout
with the whole integrated-circuit flow to Phase C5d.)

### MCP for the whole suite (no rate limits)

- Every operator and every property of the document is an MCP tool or resource, generated from the operator registry and option schema; there is **no rate limiting or throttling** of tool calls.
- Generic tools: query the document graph, get/set any property by path, create/delete/duplicate/link any entity, call any operator with parameters, batch many calls atomically (transactions with undo), subscribe to document/simulation events (streamed notifications), paginate any large answer instead of capping it, transfer large binary data (meshes, textures, images, caches, renders) as resources or files instead of inline JSON.
- Viewport and render tools: set cameras, take screenshots of any editor or window, render frames/animations, read pixels.
- Concurrency and size limits stay only where they protect the machine (memory exhaustion, malformed input, disk); they are configurable (flags/env), raised to generous defaults, and reported in the server's capabilities so agents can plan around them. The local token and localhost binding stay on by default for security.
- MCP parity tests in CI: every operator and every schema property reachable and round-trippable through MCP.

---

## Part D—Robotics and autonomous systems

A robot is CAD (its body), electronics (its boards, motors and batteries), physics (its dynamics, contacts, sensors' physics) and software (its controller), so HEM can model all of it in one document.

### Phase D1—Robot modelling and dynamics

- Robot description: links, joints (revolute, prismatic, spherical, universal, planar, fixed, continuous, mimic), limits, transmissions; built from the CAD assembly (Phase C3) or imported from standard open robot description formats (URDF, SDF, MJCF).
- Kinematics: forward/inverse kinematics (analytic where available, numerical damped least squares, redundancy resolution), workspace and reachability maps, singularity analysis, Jacobians.
- Dynamics: articulated-body algorithms (Featherstone) on CPU/GPU, closed loops, friction models, compliant and rigid contacts (shared with Phase 5 rigid bodies), soft robots (FEM/MPM, Phase 5/6), cables and tendons, deformable grippers.
- Actuators: DC/BLDC/stepper motors and servos with electrical models (coupled to the circuit simulator, Phase C4: drivers, PWM, current limits, back-EMF, heating to Phase 2), hydraulics and pneumatics (fluid lines), series elastic actuators, gearboxes with backlash and efficiency, batteries (electrochemical/thermal models).
- Vehicles: wheeled (tyre models, suspension), tracked, legged, aerial (multirotor and fixed-wing with aerodynamics from Phase 4 or reduced models), marine (hydrodynamics, buoyancy), space (orbital mechanics from Phase 8c, thrusters, reaction wheels, any environment from Phase 7.0—a rover on Mars, a lander on the Moon).

### Phase D2—Sensors (simulated with real physics)

- Cameras (RGB, depth, stereo, event cameras) through the renderer and the optics module (lens distortion, noise, rolling shutter, motion blur); thermal cameras from Phase 2 temperatures; LiDAR and time-of-flight through GPU ray tracing with material reflectance; radar through HEM's EM solvers or ray-based radar models; ultrasound/sonar through the acoustics module; IMU (accelerometer/gyro with bias, noise, temperature drift), GNSS (with the environment's ionosphere/multipath), magnetometer (with the environment's magnetic field), encoders, force/torque, tactile skins, proximity, barometers, microphones.
- Sensor noise models and calibration targets; ground truth outputs (segmentation, depth, poses, bounding boxes) for training data generation.

### Phase D3—Control, planning, autonomy and learning

- Controllers: PID, cascaded loops, state-space/LQR, MPC, impedance/admittance, whole-body control; block-diagram controller editor (node-based) with code export (C).
- Motion planning: sampling planners (RRT*, PRM), trajectory optimisation, collision checking on GPU, grasp planning, navigation (maps, localisation, SLAM test benches).
- Learning: GPU-parallel environments (thousands of robots at once) with a reinforcement-learning interface (Python, Gym-style), domain randomisation over materials, lighting, physics and environments, synthetic data generation.
- Integration: a middleware bridge for common robot software stacks (as a plugin, out of process), software-in-the-loop and hardware-in-the-loop (real controllers over serial/CAN/network), firmware co-simulation with the circuit simulator, real-time mode with deterministic stepping.
- Multi-robot and swarms, human models (biomechanics: skeletons, muscles, ergonomics) for collaborative robots and exoskeletons.
- Validation: analytic pendulum/double pendulum, published rigid-body benchmark trajectories, motor models vs datasheet curves, sensor models vs reference data.
- Standards followed: ASME V&V 10-2019 for the mechanics, credibility reporting per [NASA-STD-7009B](docs/standards.md#nasa-7009).

---

## Part E—Film, video and media production

From a single high-poly model or character to a finished, physically accurate film: modelling (C6–C8), characters (C7, C10 and E1), physics-driven animation (C11 and the physics modules), rendering (C9), and editorial, colour, sound and delivery (E2–E4).

### Phase E1—Characters and creatures

- Character creation: base meshes and topology tools, high-poly sculpting (C7), retopology, UDIM texturing (C8), skin/eye/hair shading (subsurface scattering, layered skin, eye refraction), hair and fur grooming and dynamics, clothing with simulation (cloth on GPU), wrinkles.
- Rigging for performance: facial rigs (blend shapes + joints, corrective shapes, facial action units), body rigs with IK/FK switching, muscle and flesh simulation (FEM soft tissue, Phase 5), skin sliding, jiggle, crowds with instanced variations and behaviours.
- Performance capture: body and facial motion capture import, retargeting, cleanup, lip-sync from audio.

### Phase E2—Film production pipeline

- Story to shot: script/beat boards, storyboards (2D drawing, C12), animatics, previs, layout, shot and sequence management (frame ranges, handles, cameras, versions), asset tracking, notes and review/approval with annotations on frames.
- Physically accurate filmmaking: real camera bodies and lenses (sensor sizes, focal lengths, aperture, focus breathing, bokeh), exposure and lighting in physical units (lux, candela, EV), physical sky/sun for any date, place or planet (Phase 7.0), every simulation (fluids, fire, destruction, cloth, hair, rigid bodies, crowds) run by the validated physics modules with art-directable controls on top.
- Render management: render layers/passes, render farm through the job runner (Phase 9), deterministic re-renders, caching, progress and cost tracking.
- Stereo 3D, VR/360 cameras, high-frame-rate, HDR rendering and delivery.

### Phase E3—Professional video editing

- **Editing**: multi-track timeline with unlimited video and audio tracks; insert/overwrite/replace/fit-to-fill/append edits; ripple, roll, slip, slide and trim modes with dynamic trimming; three- and four-point editing; source/record monitors; markers and notes; nested sequences/compound clips; adjustment layers; multicam editing with sync by timecode/audio/markers; track locking, targeting, sync locks; JKL shuttling; keyboard-driven editing.
- **Media management**: bins and smart bins, metadata and search, proxies and optimised media, relinking, consolidation, conform from interchange lists (EDL, XML/OTIO-style timelines), timecode, reel names, frame-rate and resolution mixing, 8K and beyond, 10/12/16-bit and float pipelines, variable-frame-rate handling.
- **Effects and motion graphics**: transitions, speed changes and speed ramps, optical-flow retiming and frame interpolation, stabilisation, transforms with keyframes, crop/pan/zoom, picture-in-picture, blend modes, masks and rotoscoping (with tracking from C12), keying (chroma, luma, difference, 3D keyer), titles and animated text, shapes, motion-graphics templates, particles, lens effects, film grain, glow, blur, sharpen, noise reduction (temporal/spatial), object removal, beauty/retouch tools, 3D titles and 3D layers composited with HEM renders.
- **Colour grading**: colour-managed pipeline (scene-referred, ACES-style transforms, display transforms for SDR/HDR10/HLG/Dolby-class targets as open specs allow), primary correction (lift/gamma/gain, offset, colour wheels, log wheels, temperature/tint, contrast/pivot), curves (custom, hue-vs-hue/sat/lum, lum-vs-sat), qualifiers (HSL, 3D), power windows with tracking, node-based grading with serial/parallel/layer nodes, LUT import/export, colour matching between shots, shot grouping, grade versions and stills gallery, HDR grading tools, scopes (waveform, parade, vectorscope, histogram, CIE chromaticity) with false-colour and gamut warnings.
- **Audio post**: multi-track audio editing with clip gain, fades, crossfades; mixer with buses, sends, groups, VCA-style faders, automation; EQ, dynamics (compressor, limiter, gate, de-esser), reverb (including physical room acoustics from Phase 3), noise reduction, dialogue cleanup, pitch/time stretching, loudness metering and normalisation to broadcast standards, surround and object-based (immersive) mixing, foley and sound-effect libraries, ADR/voice recording, audio plugins through the plugin SDK.
- **Captions and accessibility**: subtitles/captions editing, import/export of standard caption formats, burn-in, audio description tracks.
- **Delivery**: render queue with presets, image sequences (EXR, DPX, TIFF, PNG), royalty-free codecs built in (AV1, VP9, FFV1, uncompressed), system codecs where the OS provides them (hardware H.264/HEVC/ProRes-class encode/decode through the platform's media frameworks), audio formats (WAV, FLAC, and compressed formats where the platform provides them), digital-cinema packages where specs are open, multiple deliverables per timeline, burn-ins, watermarking, smart rendering, background rendering, GPU-accelerated decode/encode where available.
- **Collaboration**: multi-user projects with bin and timeline locking, shared review links (within the user's own infrastructure), change history.

### Phase E4—2D, publishing and print outputs

- 2D vector design and layout (from C12) extended for posters, packaging, labels and technical sheets; print-ready PDF with colour profiles; image editing with layers and masks for textures, matte paintings and thumbnails.

---

## Part F—Plugin platform (anyone can extend HEM)

### Phase F1—Plugin SDK

- A **stable C ABI** (versioned, backward compatible within a major version) with headers, CMake package and examples, in the SDK archive that every release already ships.
- Plugin types: physics modules (Phase 1.3 interface, with WGSL kernels), coupling strategies, operators/commands, node types (geometry, shading, compositing, simulation, controller), importers/exporters and file formats, brushes and tools, renderers and render passes, viewport overlays, UI panels/editors and workspaces, robot drivers and sensors, video effects/transitions/generators and codecs, audio effects, material and asset libraries, environment presets, validation suites, MCP tools.
- **Everything a plugin adds is automatically available in the app and through MCP**, because plugins register through the same option schema and operator registry as built-in features (the parity rule applies to plugins too).
- Languages: C (native, fastest), WGSL for GPU kernels, Lua and Python for scripts and lighter plugins; other languages through the C ABI.

### Phase F2—Safety, distribution and tooling

- Isolation: plugins declare capabilities (files, network, GPU, processes); optional out-of-process hosting for untrusted plugins with a crash barrier; GPU resource budgets; signed plugin packages; a clear warning before enabling unsigned ones.
- Distribution: a plugin manager in the app (install, update, enable/disable, per-project plugin sets), a registry format with versions and dependencies, offline installs.
- Developer tooling: project templates, a plugin CI template (build and test on GitHub Actions for all platforms), hot reload during development, debugging and profiling views (GPU timings per kernel), documentation generator from the option schema, a validation kit so physics plugins can prove their accuracy the same way built-in modules do.
- Compatibility tests in HEM's own CI against a set of sample plugins, so a release never silently breaks the ecosystem.

---

## Phase 15—Releases & roadmap

SemVer stays 1.x as long as nothing breaks (everything here is additive).

Shipped (each in [CHANGELOG.md](CHANGELOG.md)):

| Release | Content |
| --- | --- |
| 1.5 | Phase 0 GPU speed (dispatch fusion, DFT decimation, tiling, several GPUs) and the Phase 1 core: the world engine, scene format v2, world checkpoints, the shared numerics library; the Phase C0 base (option schema, operators and undo, entities with aspects), context menus and the command palette |
| 1.6 | Phase 2 heat and thermodynamics (conduction, radiation exchange, phase change, equations of state), EM inside the world, Phase 3 acoustics, every world setting editable in the app |
| 1.7 | Phase 4 fluids, first part (lattice Boltzmann, the projection solver, heat and scalars); screen readers on every platform, the validation report, the standards registry, requirements and traceability, the SBOM ([ECMA-424 2nd ed. (CycloneDX 1.7)](docs/standards.md#cyclonedx)) |
| 1.8 | The whole app interface for agents over MCP (`app_ui_tree`, `app_ui_act`); 1.8.1–1.8.4 fixes and high-density display tests |
| 1.9 | The Harc design system ([Harc Design System](docs/standards.md#harc-design)): tokens, rimless adaptive glass, adaptive size, the timeline row |
| 1.10 | Phase 4 fluids, second part (compressible flow, the projection solver on the GPU); Phase 11b `.hem` projects, first part (save, resume bit for bit, replay, autosave) |
| 1.11 | Phase 5 structures: elastic waves, statics and thermal stress, modal analysis, rigid-body dynamics |
| 1.12 | Phase 12f Apple Silicon speed (items 1–13, results in Phase 12f); `.hem` files open from Finder, Explorer and Linux file managers; fixes (non-ASCII paths on Windows, UTF-8 names in scenes, view tab names) |
| 1.13 | Phase 6 particle methods, first part (the shared particle foundation 6.1, Monte Carlo collisions of charged particles with a gas 6.2, droplets and aerosols 6.4, permanent particle ids); Phase 12.1 3D navigation (gizmo, orthographic view, frame selected, ground grid, view keys); Phase 12f items 14 (material-ID packing) and 15 (photon workload); Phase 12g project capabilities, the Capabilities page, New project and the tools registry; Part C track B foundations (operator metadata and parity C0.1, stable ids C0.3, the dependency graph C0.4, snapping C0.5, kernel predicates and curves C1.1–C1.2, expressions with units C1.3, implicit geometry C1.8); the field catalogue; measurement uncertainty after the [JCGM 100:2008 (GUM)](docs/standards.md#gum); the focus-mode and mesh-path security fixes |

Planned:

| Release | Content |
| --- | --- |
| 1.14 | Phase 6 particle methods, second part (granular material by DEM 6.5, SPH for splashing liquids 6.6, secondary electron emission and gas breakdown); Phase 7 world layer, first part (energy budget across every coupling, validity limits, couplings found from the fields); Part C track B (sketches, datums and variables, the constraint solver, sketch editing operators, custom features, signed distance fields on the GPU, the Sketch view with its usability, direct manipulation and smoothness work); Phase 12g left-panel tabs, the Tools tab and layout in the top bar; MCP 2026-07-28. Phase 14d hardening follows |
| next | Phase 7 world layer and world-scale propagation |
| after | Phase 7.0 environments and celestial bodies, Phase 8c gravity, Phase 8d optics, Phase 8e quantum/atomic/subatomic |
| then | Phase 9b: stop on convergence, out-of-core streaming, pause/resume and the run queue first |
| after the design preview | Phase 12c items 1–4 (one timeline for any axis, interface as a client of the engine, design tokens by role, huge scenes) with Phase 12d (modular, fast and reliable) as the base; the rest of Phase 11b; Phase 12b items 1–2 (outliner and inspector, viewport layers) with Phase 14b option-schema docs and Phase 14c checks |
| when hardware allows | Phase 12f Windows and Linux speed round (on hold until a Windows or Linux machine with a real GPU is available) |
| later | Phases 8, 9–13 by priority; Phase 13b cross-domain design alongside them (13b.1, 13b.2, 13b.6 and 13b.7 first, since the rest build on them); 2.0 only if a breaking change becomes unavoidable |

Parallel tracks (the user's choice is to keep Part C a parallel track; track B started on 2026-12-19, the others are not started):

| Track | Content |
| --- | --- |
| suite track A | C6–C9: polygon modelling, sculpting, UVs/texturing/materials, rendering |
| suite track B | C1–C3: CAD kernel, sketcher, parametric parts, assemblies, drawings, CAM/3D printing; started 2026-12-19 with the rest of C0 and C1 ([docs/suite/cad.md](docs/suite/cad.md)); then the computational engineering models and field geometry kernel of Phase C15 (items C15.1–C15.24, owner decision 2026-12-20), and the generators in every domain (items C15.25–C15.44) as their physics and design phases arrive |
| suite track C | C4–C5: schematics, circuit simulation, PCB layout and verification with HEM's EM/thermal solvers; then C5b and C5c; then C5d integrated circuits (RTL to signoff and mask data first, on the C4 simulator and the existing EM, heat and stress modules; device, process and atomistic levels as Phases 8b and 8e arrive). All of C5d is local except its optional quantum-computer backend, which is in "Networked and account features (last)" below |
| suite track D | C10–C14: rigging/animation, VFX simulation, compositing/2D/tracking, assets, collaboration |
| robotics track | D1–D3, after Phase 5 (bodies) and C3 (assemblies); sensors grow with rendering, optics, acoustics and EM |
| film track | E1–E4, after C6–C11; video editing (E3) can start early since it depends mostly on C0 |
| plugin track | F1 builds on the module and operator interfaces (versioned for plugins since 1.6); F2 follows once third parties use it |

### Networked and account features (last)

Owner decision, 2026-12-19: HEM is local first. Everything works on one machine, offline, with
no account, and every feature that needs a network or an account is scheduled **last**, after
all the local features. Project management, tasks, requirements, branches, compare and merge,
reviews (as local records), releases and change management are built first in local form, for
one person and the local agent over MCP (Phase 12g, and the local parts of Phase C14 and of
the release, change and requirements management and the sharing and access phases that follow
it).

Built last, in this order of need:

- cloud storage and sync of projects (local first, sync when online);
- real-time multi-user editing, presence and follow mode;
- sharing, permissions and share links;
- accounts, sign-in, single sign-on, user provisioning and the audit log;
- notifications to other people (mentions, assignments, review requests);
- the web API and webhooks;
- PLM, ERP and issue-tracker connectors;
- access from a browser, phones and tablets;
- live supply-chain data (price, stock, lifecycle) for components, and generators that pick real
  parts in stock with it (Phase C15, item C15.25; the local component library comes first);
- online asset libraries (Phase C13);
- online sharing of computational engineering model libraries (Phase C15, item C15.23; local
  libraries come first);
- live connections from a design to measured data for digital twins (Phase 13b, item 13b.8;
  calibration from local files comes first), and online life-cycle inventory data (item 13b.5;
  local libraries come first);
- the optional quantum-computer backend for selected quantum-chemistry and materials
  calculations (Phase C5d), which reaches a quantum computer through a network service.

These are the networked items of Phase C14 and of the sharing and access phase after it; they
belong here, not to the release of their phase. The local data model is built so they can be
added later without breaking files: stable ids for every item (Phase C0 item C0.3) and one
operation-based history (C0.2), which sync and merge build on. No local feature may need any of
them, and no UI asks for an account or a network for local work (DESIGN.md, principle 8).

Each release: version bump PR, CHANGELOG, tag, all platforms built and packaged in CI, then checked on real hardware.

Size: the physics tracks, the suite tracks, robotics, film and plugins can proceed in parallel once Phase 1 and C0 exist; each suite track is a multi-year product on its own (the CAD geometry kernel in particular), delivered in useful increments. Phase 0 is days; Phase 1 is the largest single structural change (weeks); each physics phase is weeks to months to reach *validated* quality. The order above puts the cheapest, most-reusable steps first (core → heat → acoustics reuse FDTD machinery) and the largest (fluids, world layer) after the numerics they depend on exist.

---

## Critical files (where the work lands)

- Existing, to be wrapped/reused: `src/fdtd/fdtd_gpu.c`, `src/fdtd/fdtd_setup.c`, `shaders/fdtd.wgsl`, `src/fdtd/gpu_reduce.c`, `shaders/reduce.wgsl`, `src/gpu/gpu_context.c`, `src/gpu/readback.c`, `src/platform/pool.c`, `src/scene/scene.c`, `src/scene/scene_json.c`, `include/hem/scene.h` (`HemMaterial.reserved`), `include/hem/solver.h`, `src/api/solver.c`, `src/io/out_vti.c`, `src/app/volume.c`, `src/app/view3d.c`, `src/mcp/tools_*.c`.
- New (suite): `src/doc/` (document model, operators, undo, dependency graph), `src/cad/` (kernel, sketcher, features, assemblies, drawings, CAM), `src/eda/` (schematic, SPICE, board, rules, outputs), `src/dcc/` (mesh, sculpt, uv, paint, shading, render, rig, anim, compositor, tracking), `src/field/` (the sparse field geometry kernel, Phase C15), `src/robotics/` (description, kinematics, dynamics, sensors, control, planning, learning), `src/media/` (editing, colour, audio, codecs, delivery), `src/plugin/` (SDK, host, isolation, registry), `shaders/render/`, `docs/suite/*.md` (the first is `docs/suite/cad.md`).
- New: `src/world/` (world, regions, registry, coupler, scheduler, checkpoint), `src/numerics/` (+ `shaders/numerics/*.wgsl`), one directory per module (`src/heat/`, `src/acoustics/`, `src/fluid/`, `src/struct/`, `src/particles/`, `src/env/`, `src/prop/`, `src/chem/`), `include/hem/world.h`, `docs/physics/*.md`, `examples/world/*.json`, `tests/validation/<module>/`.

## Verification (applies to every phase)

- All work on GitHub Actions: build on macOS arm64/x64, Windows, Linux gcc/clang; unit + GPU (lavapipe, WARP) + validation suites; sanitizers/TSan/static analysis; bench workflow for speed numbers.
- Phase 1 gate: every existing test bit-identical after the EM module wrap.
- Each physics phase gate: its validation list passes within stated tolerances, energy budget closes, GPU matches CPU reference, example scenes render correctly in CI screenshots (reviewed before merge).
- Each release: installed from the published packages, versions and signatures checked, behaviour confirmed on real hardware.
