# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog 1.1.0](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning 2.0.0](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Changed

- CI on the self-hosted machines: `tools/runner/check-tools.sh` lists every tool the workflows
  need on a machine and marks the missing ones in one go; the runner groups also admit the
  branch `ci/self-test`, so a fix can run on the machines before it merges
  (docs/self-hosted-ci.md, "Checking a machine"). `setup-wsl.sh` installs Node.js for the
  docs lint, and `setup-windows.ps1` installs PowerShell 7 and the
  Visual Studio 2026 Build Tools, the version on GitHub's `windows-latest` (2022 raised warnings
  that 2026 does not, and the build treats warnings as errors).
- CI on the self-hosted machines: the prebuilt-dependency caches get their own keys there
  (`self-deps-…`), since a `build/_deps` restored from a GitHub-hosted runner names that
  runner's paths and stops CMake; `setup-windows.ps1` installs 7-Zip and gives jobs a PATH with
  Git's `bash` first (`System32\bash.exe` is the WSL launcher), and `setup-wsl.sh` installs
  `clang-format-18` and `unzip` (docs/self-hosted-ci.md).
- GPU on Windows: Direct3D 12 compiles shaders with DXC instead of FXC. HEM now ships DXC's
  `dxcompiler.dll` (DirectX Shader Compiler 1.10.2611, checked against its SHA-256) beside
  `hem.exe`, `hem-cli.exe`, `hem-mcp.exe`, the tests and the SDK's `hem.dll`, and points wgpu
  at it. Without it wgpu fell back to FXC, whose compile time per pipeline made every GPU test
  about five times slower on Direct3D 12 than on Vulkan on the same GPU. On an RTX 4090 the
  GPU tests now take 499 s on Direct3D 12 instead of 1481 s (Vulkan: 284 s), and
  `gpu.lagrangian` 83 s instead of 771 s. The subgroup
  reductions stay off on Direct3D 12, since DXC rejects wgpu 29's HLSL for the `subgroup_id`
  and `num_subgroups` built-ins. D3D12 GPUs now get the 16-bit preview precision; Direct3D 12's
  software adapter (WARP) offers 16-bit floats with DXC too, but HEM does not use them there:
  its 16-bit arithmetic put `gpu.f16_preview`'s probes 3.1e-2 from the full precision, against
  2.7e-3 on an RTX 4090 (D3D12 and Vulkan) and on Metal. The log
  names the compiler (`gpu: shaders compiled with DXC`); `HEM_GPU_DX12_COMPILER=fxc` forces
  FXC to compare (docs/architecture.md, "Direct3D 12's shader compiler").
- CI: a manual start of any workflow that checks `CI_RUNNERS` takes a `runners` input (`hosted`
  or `self`), so the self-hosted machines can run the full CI from main while the variable stays
  unset for pull requests (docs/self-hosted-ci.md, "Trying the self-hosted machines by hand").
- CI: with `CI_RUNNERS=self`, the workflows no longer install packages (`apt-get`, and
  `choco` for the installer compiler): the self-hosted machines have them preinstalled, since
  their runner accounts have no admin rights. The pinned Python tools install into a per-job
  virtual environment there (`.github/actions/self-venv`). `setup-wsl.sh` installs every
  package the workflows use, `setup-windows.ps1` adds Inno Setup, and the new
  `tools/runner/setup-mac.sh` sets up the Mac runner `hem-mac` (docs/self-hosted-ci.md).
  Hosted runs are unchanged.
- CI: one repository variable, `CI_RUNNERS`, moves every workflow between GitHub-hosted and
  self-hosted runners (docs/self-hosted-ci.md). Unset, every job runs where it did; `self`
  sends Linux jobs to WSL on the RTX 4090 PC, Windows jobs to the same PC and macOS jobs to
  the project's Apple Silicon Mac, where the x86_64 macOS jobs still build x86_64 and run
  under Rosetta. Check names don't change. The fuzzing and supply-chain score workflows stay
  hosted.
- CI: a pull request that changes only the RTX 4090 runner's files (`gpu-4090.yml`,
  `tools/runner/`, `tools/gpu_adapter_check.py`) skips the hosted build and test matrix, as a
  docs-only change does. That matrix never runs those files, so it only added about three hours.

### Fixed

- Packaging, macOS: `make_app.sh` tries `hdiutil create` up to five times and the release check
  retries `hdiutil detach`, since both fail now and then with "Resource busy" on CI runners.
- Build: the pinned single-file dependencies (`hem_download` in `cmake/HemDeps.cmake`) are tried
  up to four times, 5, 15 and 45 s apart, and their SHA-256 is checked after the transfer. A
  single HTTP error from the file host failed the configure, which broke CI jobs four times on
  2026-12-25.
- Fluids: natural convection with the projection solver on the GPU went to NaN on NVIDIA GPUs
  under DX12 and Vulkan (RTX 4090; Ra 1e5 against de Vahl Davis). The van Leer limiter guarded
  its ratio with `dd == 0.0`, and a temperature tail spreading into still fluid makes `dd`
  subnormal, which those drivers flush to zero in the division but not in the comparison. The
  limiter and the conjugate gradients' step lengths now treat anything below the smallest
  normal float as zero (docs/numerics.md, "Subnormal numbers on the GPU").
- Tests: `unit.radius_cap` reads the sources as UTF-8. It used the platform's default
  encoding, so on Windows with Python 3.12 (cp1252) it failed on the non-ASCII characters in
  `src/app`; found on the RTX 4090 runner.
- CI: the build matrix's build step runs at most 4 jobs at a time, like the sanitizer jobs.
  Without a number, `--parallel` gives make an unlimited `-j`; after a ccache miss the
  linux-clang runner linked dozens of tests at once, ran out of memory and was shut down.
- The real-GPU runner (docs/gpu-runner.md): the Windows job's bash steps ran System32's
  `bash.exe`, the WSL launcher, and failed before building; a cmd step now puts Git's bash
  first on PATH (PowerShell scripts are blocked by the runner account's policy, and a custom
  shell can't name a path that has a space in it). Both 4090 jobs build without
  warnings-as-errors: the PC's MSVC 19.44 flags C4127 and C4200 where the hosted image's
  doesn't, and the hosted builds still gate warnings. Test, validation and benchmark steps
  no longer run after a failed build, where they had reported a pass on a missing build.
  They also no longer depend on each other: one failing unit test had skipped the DX12 GPU
  tests. Both runners register with the organization (only organization runners can join the
  `gpu-4090` group). `setup-windows.ps1` creates the runner account without the LocalAccounts
  module and turns on Windows time sync (a clock minutes off makes GitHub refuse the runner's
  sign-in). `setup-wsl.sh` installs pkg-config (GLFW's Wayland build needs it; the hosted images have it), unpacks the runner as root, names it through `RUNNER_NAME`, and
  installs Mesa's Direct3D 12 Vulkan driver, so WSL's Vulkan uses the GPU, not a CPU renderer.
- The compressible-flow shader failed to build on the OpenGL backend: two names, `gl` and
  `gr`, were renamed to `gcl` and `gcr`, since the GLSL translation turned `gl` into `gl_1`, and
  GLSL reserves the `gl_` prefix. Found on the RTX 4090 in WSL2, where wgpu reaches the GPU
  through OpenGL on Direct3D 12.
- The real-GPU validation suite runs 8 tests at a time. Run one at a time, the CPU-only cases
  (argon swarm, Paschen [Paschen 1889, Lieberman and Lichtenberg 2005](docs/standards.md#paschen),
  DEM pile [Cundall and Strack 1979](docs/standards.md#dem)) took over two hours of the job; the WSL job also reports the
  OpenGL adapter beside Vulkan.

## [1.14.0] - 2026-12-24

### Added

- Tests on a real GPU (docs/gpu-runner.md): `gpu-4090.yml` runs the unit, GPU and validation
  tests and the benchmarks on an RTX 4090, under Windows (DX12 and Vulkan) and Linux in WSL2,
  on pushes to main, nightly and by hand. `tools/gpu_adapter_check.py` fails a run that gets a
  software adapter. The runner never takes pull requests, sits in a runner group only this
  workflow on main may use, and runs as an unprivileged user without secrets. Setup scripts:
  `tools/runner/setup-windows.ps1` and `tools/runner/setup-wsl.sh`.
- Granular material (PLAN.md 6.5, docs/physics/particles.md "Granular material (6.5)"): particle
  species of method `dem` are grains, spheres with Hertz–Mindlin contacts
  ([Cundall and Strack 1979](docs/standards.md#dem)): a Hertz normal force with a dashpot whose
  damping ratio is solved from the restitution asked for, a Mindlin tangential spring limited by
  Coulomb friction ([Stewart 2000](docs/standards.md#rigid-contact)), an elastic-plastic rolling resistance torque
  ([Johnson 1985, Tsuji et al. 1992, Ai et al. 2011](docs/standards.md#dem-contact)), and
  angular velocities. Grains touch each other, the region's reflecting faces and a ground plane
  or disc, with their own wall material; each keeps the history of up to 12 contacts by its
  partner's id, so the CPU and the GPU find, order and keep contacts alike, and the two sides of
  a contact are equal and opposite to the bit (one GPU thread per grain, no atomics). Sub-steps
  of the module's `time_step` from the Hertz contact time and the Rayleigh time; velocity Verlet ([Andersen 1983](docs/standards.md#rattle));
  size spread per source; fluid drag and buoyancy as for droplets, joining the implicit two-way
  exchange; an energy budget (kinetic, rotational, potential, elastic, losses to damping and to
  friction, the drag's work) in the report. Options in the app, MCP ([MCP 2026-07-28](docs/standards.md#mcp)) and on the command line;
  `lagrangian_report` gives contacts, coordination number, overlaps and the budget; the app
  colours grains by rotation or by contacts. Validation: normal impacts against Johnson's Hertz
  contact time and the restitution, a sphere on an incline against the sliding, rolling and
  rolling-resistance thresholds, settling in water against the terminal velocity ([Stokes 1851, Schiller and Naumann 1933](docs/standards.md#stokes-drag)), the energy
  budget, a funnel-poured pile measured as [ISO 4324:1977](docs/standards.md#angle-of-repose)
  does against the measured angle of repose of glass beads
  ([Elekes and Parteli 2021](docs/standards.md#repose-glass-beads); `nightly.dem_pile`), on the
  CPU and the GPU (`unit.dem`, `gpu.lagrangian`). Examples `particles_sand_pile.json` and
  `particles_sand_settling.json`. Requirements REQ-PART-040 to REQ-PART-049.

- Secondary electron emission and gas breakdown for charged particles (PLAN.md 6.3):
  `particles.secondary_emission` rules release electrons where a species hits a metal object,
  a material or a PEC wall, with a constant yield (the gamma of Townsend breakdown,
  [Paschen 1889, Lieberman and Lichtenberg 2005](docs/standards.md#paschen)), the
  energy-dependent Ar⁺ fits for practical and clean cathodes
  ([Phelps and Petrović 1999](docs/standards.md#argon-see)) or the electron-impact yield
  ([Vaughan 1989](docs/standards.md#vaughan)), and a Maxwellian-flux or
  [Chung–Everhart](docs/standards.md#chung-everhart) energy with cosine-law directions, on the
  CPU and the GPU (a new pass, `shaders/pic_see.wgsl`), with the current of each electron's
  start so the discrete Gauss law holds. Impacts and released electrons per surface and
  species (`hem_solver_emission`, the `particles` MCP tool, `emission.csv` of `hem-cli run`);
  a breakdown judgement from the growth of the particle count and of the ionisation and
  emission rates (`hem_breakdown_analyse`, the MCP `particles` tool's `breakdown`, printed by
  `hem-cli run`). Editable in the app's particle settings and through MCP
  ([MCP 2026-07-28](docs/standards.md#mcp)). Validated by the
  Paschen curve of argon against the Townsend–Paschen curve from the code's own Townsend
  coefficient and against the measured curve
  ([Lisovskiy et al. 2000](docs/standards.md#argon-paschen-data)) with FSV
  ([IEEE Std 1597.1-2022](docs/standards.md#cem-validation))
  (`validation.paschen.cpu`, `unit.see`, `unit.pic_backends`, `gpu.pic`): V_b within 2 to 18 %
  of the measurements, Townsend's criterion with the gap's own multiplication and escape share
  holds at every V_b; FSV grades the curve Poor (GDM 0.615, the requirement asks 0.4), a known
  limitation of the constant yield (PLAN.md 6.3b). Emitted electrons take permanent ids.
- Sketches, datums and variables in the document (PLAN.md C1.5, docs/suite/cad.md,
  docs/scene-format.md "Version 3"): the `variables`, `datums` and `sketches` sections, every
  item, entity and constraint with an id and a name and references stored by id, checked by the
  loader with messages naming the item. Variables are expressions with units; datums are planes
  (fixed, offset from a plane, through three points), axes, points and coordinate systems,
  optionally in a world frame; sketches hold points, lines, arcs, circles, ellipses and splines
  with geometric constraints and dimensions whose values are expressions, driving or driven.
  A document with any of them is written with `schema_version` 3; others exactly as before.
- Design operators (`src/cad/sketch_ops.c`, capability Modelling): `variable.set` / `.remove`,
  `datum.add` / `.update` / `.remove`, `sketch.create`, `.remove`, `.rename`, `.set_plane`,
  `.add_entity`, `.add_polyline`, `.add_rectangle`, `.remove_entity`, `.move_point`, `.drag`,
  `.set_construction`, `.constrain`, `.remove_constraint`, `.set_dimension` and `.solve`, each
  one undo step. Every operator leaves the document solved: the sketches it changed and those
  that use a variable whose value changed (through the dependency graph) are solved again; a
  conflicting constraint is kept with the solve report naming it and the geometry unchanged.
- [MCP 2026-07-28](docs/standards.md#mcp): `sketch_get` (a sketch with its solve report,
  constraints with names and values as text, and curves tessellated in the plane and the world)
  and `design_get` (variables with values, datums with their frames, sketches with their state);
  the design operators through `op_call` and `batch`.
- The app: a Design group in the scene tree (Variables, Datums, Sketches), their pages in
  Properties (expressions with units, the sketch's state in words, Show free points, the
  constraints and dimensions with conflicting and redundant ones named, the geometry), and the
  design tools ranked by relevance to the selection, with their parameters in the panel
  (DESIGN.md, "Sketcher").
- The Sketch view (DESIGN.md, "Sketcher"): Edit sketch opens the sketch looking straight at
  its plane, with a grid, pan and zoom; drawing tools (point, line, polyline, arc, circle,
  ellipse, spline, rectangle, construction) with snapping whose snaps become constraints;
  constraint glyphs and dimension lines; picking, dragging points with the solver, keys for
  every tool and constraint; Finish sketch returns to the previous view. The 3D view draws
  sketches as curves on their planes. Tests `gui.sketcher` and `gui.agent_sketcher_*`.
- Sketcher usability (DESIGN.md, "Sketcher"; the owner's Main, Conflict and Shortcuts
  mockups): the Sketch view has a toolbar on glass, with the drawing tools in a rail at the left
  and the constraints, Dimension, Edit (trim, extend, split, offset, mirror, fillet, chamfer,
  pattern), Undo, Redo and Finish sketch in a bar along the top. Each button has a vector icon,
  a tooltip with its key and how to use it, a disabled state that says what to select, and a
  name for screen readers; at narrow sizes the constraints fold into a menu. A hint line gives
  the tool's step and keys. Value fields beside the pointer take exact lengths, angles, widths
  and radii (typed lengths become dimensions). Constraints are icon badges that name
  themselves and light their curves on hover. Geometry is drawn in the state colours, with a
  legend that gives the count left to define. A conflict card lists the clashing constraints
  with Remove. Dimension adds the dimension that fits the picks; a double click edits a
  dimension's value in place. The view has its own keys (L, P, R, C, A, D, T, O, M, ? for the
  shortcut sheet). [MCP 2026-07-28](docs/standards.md#mcp) `app_control` `view` takes
  `sketch_tool`, `sketch_click`, `sketch_keys` and `sketch_type`, and the state gives
  `view.sketch_view` (tool, hint, selection, typed values, menu, status, degrees of freedom,
  clashing constraints). Tests `gui.agent_sketch_toolbar` and `gui.agent_sketch_toolbar_narrow`.
- Sketcher direct manipulation and smoothness (DESIGN.md, "Sketcher"): drag points and curves
  within their remaining freedom (`sketch.drag` takes a curve as `entity`); box selection
  (left to right: inside; right to left: crossing; Shift adds); a right-click menu with what
  fits the selection; a grid switch (G); a first-use tip shown once; the Tools tab in the
  toolbar's groups (Draw, Constrain with what fits first, Edit). While a sketch is open the
  run keeps to the drag's frame budget and the Simulation panel says so; a slow drag solve lets
  frames pass with the last good shape ("Solving..."). The toolbar is before the canvas in the
  Tab order, and the canvas describes the sketch. [MCP 2026-07-28](docs/standards.md#mcp)
  `app_control` `view` takes `sketch_box` (with `sketch_add`), `sketch_context`, `sketch_grid`
  and `sketch_tip`; `view.sketch_view` adds `run_slowed`, `grid`, `tip_shown`, `solving` and
  `solve_ms`. Tests `gui.agent_sketch_direct`, `gui.agent_sketch_smooth`,
  `gui.agent_sketch_a11y`, `gui.agent_sketch_a11y_narrow` and `unit.a11y` (the state colours'
  contrast).
- Sketch editing operators: `sketch.trim`, `sketch.extend`, `sketch.split`, `sketch.offset`,
  `sketch.mirror`, `sketch.fillet`, `sketch.chamfer` and `sketch.pattern` wrap the sketch
  editing library as undoable document steps for the app and agents alike. Kept geometry keeps
  its id, new geometry records its `origin`, and each result lists what was made and removed
  and every constraint the edit removed, with the reason. Tests `unit.cad_doc` and
  `unit.operator_parity`.
- Starting a sketch is easy to find (DESIGN.md, "Sketcher"): while Modelling is on the Sketch
  tab is always there, and with no sketch open its view shows the Start a sketch card (the XY,
  YZ and XZ planes, and the sketches with their state and Edit); Insert > New sketch (also in
  the Scene panel's Insert list and the command search); a dashed New sketch row under the
  sketches in the Design group; the Tools tab's New sketch opens what it made; turning
  Modelling on opens the Design group. All of them run `sketch.create`. [MCP 2026-07-28](docs/standards.md#mcp)
  `app_control` `view` takes `sketch` (open one by name or id, `""` finishes it),
  `sketch_zoom` and `sketch_centre`, and `mode` `sketch`; the state gives `view.sketch`,
  `view.sketch_zoom`, `view.sketch_centre`, `frame_ms` and `frame_ms_max`. Test
  `gui.agent_sketch_start`.
- Tests: `unit.cad_doc` (every operator undoes exactly, a batch is one step, a variable change
  solves only the sketches that use it, the loader's refusals, versions, examples, `.hem` round
  trip, [MCP 2026-07-28](docs/standards.md#mcp)), and the design sets and operators in `unit.option_parity` and
  `unit.operator_parity`; requirements REQ-CAD-001 to REQ-CAD-006.

- The world's energy budget covers every coupling (docs/world.md, "Energy bookkeeping"): each
  coupling with what it carries (energy, a state or an environment quantity) and its energy
  sent, received and not covered by the destination; each module's stored change since setup
  and the energy it received from and sent to couplings; and the energy no coupling accounts
  for, which a cross-domain test (EM to heat to EM and structures, a reference source to a
  store on a misaligned grid) holds below 1e-6 of what moved. The budget's start is saved in
  the checkpoint. MCP ([MCP 2026-07-28](docs/standards.md#mcp)) `world_status` and
  `hem-cli world` report it.
- Smoothed particle hydrodynamics for splashing liquids (PLAN.md Phase 6.6;
  docs/physics/particles.md): `lagrangian` species methods `sph` (a weakly compressible liquid,
  [Monaghan 2005](docs/standards.md#sph)) and `sph_boundary` (fixed wall particles whose
  density follows the liquid). Wendland C2 kernel, Tait equation of state with a reference
  sound speed (automatic: ten times the fastest speed the sources reach), continuity or
  summation density, Monaghan's artificial viscosity, density diffusion with its hydrostatic
  part taken out, gravity, two or three dimensions. Neighbours come from the shared sorted
  cell ranges in a fixed order, so CPU and GPU sums are reproducible; each `time_step` is split
  into equal sub-steps within the acoustic and force limits. Density and pressure travel with
  every particle through the sort, the frames and the checkpoint as side arrays after the
  material points' (blob version 5; versions 1 to 4 still load into modules without sph
  species), and frames gain density and pressure as their last two channels. Options `sph_spacing`, `sph_smoothing`, `sph_sound_speed`, `sph_viscosity`,
  `sph_density_diffusion`, `sph_density`, `sph_dimensions`, `sph_courant`; sources gain
  `fill` `lattice` and `spacing` for liquid columns and walls. MCP ([MCP 2026-07-28](docs/standards.md#mcp)) `lagrangian_report` has an
  `sph` object (step, sub-steps, Mach number, density error, pressure range) and
  `lagrangian_particles` and `lagrangian_frames` give density and pressure; `hem-cli world`
  prints the SPH report and writes density and pressure to `--lg-csv`; the app colours
  particles by pressure (Display > Particles, `particle_color` `pressure`). The methods come
  after `mpm` in the method list, and a lattice source of an sph species takes the
  module's `sph_spacing` on an axis given no `spacing`. Validated against
  the hydrostatic pressure of a still tank and the dam break of
  [Martin and Moyce 1952](docs/standards.md#dam-break) by FSV
  ([IEEE Std 1597.1-2022](docs/standards.md#cem-validation)); example
  `examples/world/particles_dam_break.json`; requirements REQ-PART-020 to REQ-PART-029; tests
  `unit.lagrangian_sph`, `unit.cli_lagrangian_sph`, SPH cases in `gpu.lagrangian` and
  `unit.mcp_lagrangian`.
- Custom features (PLAN.md C0.6, docs/scene-format.md "feature_types and features"): a
  document can define its own operators in `feature_types`, each with parameters written in
  the same JSON ([RFC 8259](docs/standards.md#json)) schema language as the built-in option sets (checked the same way) and a body
  that is a node graph reading parameters and document values and writing values into the
  document. Calls are kept in `features` and evaluated again in dependency order whenever an
  operator changes the document, a cycle refused. MCP ([MCP 2026-07-28](docs/standards.md#mcp)) `op_list` and `options_schema` (with
  `scene`) describe them and `op_call` runs them; in the app they are listed under World >
  Feature types and Features, where a call's parameters are edited like any other option.
  Bodies are node graphs only; script bodies wait for a licence-checked choice of language.
  Tested by `unit.custom_feature`.
- The left panel's tabs and the Tools tab (PLAN.md Phase 12g items 12g.5 and 12g.6; DESIGN.md
  "One tool, not a bundle", rule B): **Project** (the scene tree) and **Tools**, the tab kept in
  `prefs.txt`. The Tools tab lists the tools for what is selected ("1 object selected": its
  physics set-ups, rename, remove; nothing selected: the ways to create), each with its one
  line and shortcut, then Your recent (this session), Favourites (pinned, kept in
  `prefs.txt`) and All tools by category, folded. Picking a tool opens its settings in the
  panel, filled from the selection, with OK and Cancel (Enter and Esc); never a dialog over the
  view. The command search finds every tool, those of a capability that is off with "Turn on
  X to use this". Interactive tools (the Sketcher's) register a hook (`HemAppTool`).
  `hem --keymap-check` fails when a tool's shortcut clashes with a menu key. The generic list
  and property edits (`item.update`, `item.remove`, `item.duplicate`, `property.set`,
  `property.unset`) are internal now: agents and the inspector use them, the Tools tab does not
  list them. MCP ([MCP 2026-07-28](docs/standards.md#mcp)):
  `app_control` `layout` `side_tab`; the state's `panels.side_tab` and `tool`.
  `gui.tools_panel`, `gui.keymap_clash`.
- Layout in the top bar (PLAN.md Phase 12g item 12g.8; DESIGN.md "One tool, not a bundle",
  rule C.1): workspaces as layout presets, Simulate, Model and Results, offered as the
  project's capabilities allow, and layouts of one's own saved by name (Save current layout,
  Remove), kept in `prefs.txt`. A layout arranges the panels, the left panel's tab and the
  view, and never changes the document. MCP: `app_control` `layout` `preset`, `save_as`,
  `remove`; the state's `panels.layout`, `presets` and `yours`. `unit.layout_presets`,
  `gui.layout_presets`.
- CAD sketch editing operations (PLAN.md Phase C1.6, docs/suite/cad.md): `src/cad/sketch_edit.c`
  trims, extends and splits curves, offsets chains of lines and arcs (arcs or extended lines at
  the corners), mirrors (optionally with symmetric constraints), moves, rotates, scales and
  copies, makes linear and circular patterns, fillets and chamfers corners, and builds
  polylines, rectangles, slots and regular polygons with the constraints they imply. Kept
  pieces keep their ids and new pieces record their origin (persistent naming,
  [Kripac 1997](docs/standards.md#persistent-naming)); constraints that still hold survive and
  the ones removed are reported with the reason. A refused operation leaves the sketch
  unchanged and says why. Tested by `unit.cad_edit`, timed by `bench.cad`.
- Validity limits (docs/world.md): every physics model has a model card (assumptions, limits,
  standards, validation evidence), and HEM warns when a scene or a world leaves a limit, with
  the numbers and the model to use instead: lumped ports longer than a tenth of the
  wavelength, an unresolved skin depth, a plasma's Debye length and plasma period, cells per
  sound or shear wavelength, linear acoustics past 1 % of rho c^2, flow past Mach 0.3, the
  Boussinesq range, strain past 0.01 and stress past yield, temperatures past boiling or a
  property table. In the app under the pre-run checks; through MCP
  ([MCP 2026-07-28](docs/standards.md#mcp)) as `model_card` and `validity_check`.
- Signed distance fields on the GPU in a sparse narrow band (PLAN.md Phase C1.8, the start of
  C15.2, docs/suite/cad.md): `src/cad/sdf_gpu.c` and `shaders/sdf.wgsl` evaluate field trees
  only in 8³-cell bricks near the surface. Each brick holds the distance plus extra scalar or
  vector channels. Unions, intersections, subtractions, smooth blends, offsets and shells make
  new grids and never fail on coincident surfaces or zero thickness. Cell volume fractions
  mean the same as on the CPU. Positions are relative to the grid's origin, so precision does
  not depend on where the grid sits. The CPU code stays the reference and the fallback; offset
  and shell nodes were added to it. Tested against it on the CI software adapters
  (`gpu.cad_sdf`, `unit.cad_sdf_program`).
- Couplings found, not only declared (docs/world.md): HEM reads a scene and finds where its
  physics interact. Two modules that are on and share an object, one publishing a heat source
  the other reads (EM losses or particle impacts into heat), are wired when the world is built;
  couplings whose importance depends on size (heat into temperature-dependent EM materials,
  thermal stress, the speed of sound, conjugate heat transfer with a flow) are proposed with an
  estimate in words (absorbed power, temperature rise, property change, stress against yield
  strength); an interaction that needs a module that is off is suggested ("Turn on Heat") and
  never turned on by itself. Each shows under the pre-run checks with its button and **Not
  now** (remembered in `world.dismissed` until the estimate changes by an order of magnitude;
  `world.auto_couplings: false` wires nothing by itself), and through MCP
  ([MCP 2026-07-28](docs/standards.md#mcp)) as `coupling_advice`, `coupling_apply` and
  `coupling_dismiss`, one undo step each.
- CAD sketch constraint solver (PLAN.md Phase C1.4, docs/suite/cad.md): `src/cad/sketch.c`
  and `src/cad/solver.c` hold a 2D sketch (points, lines, arcs, circles, ellipses, splines)
  with 14 geometric constraints (coincident, point on curve, horizontal, vertical, parallel,
  perpendicular, collinear, tangent, curvature (G2), concentric, equal, symmetric, midpoint,
  fix) and 8 dimensions (distance, horizontal and vertical distance, length, radius, diameter,
  angle, arc length; driving or driven), and solve it with exact derivatives, minimum-norm
  Gauss–Newton steps and Levenberg–Marquardt damping
  ([Levenberg 1944, Marquardt 1963, Moré 1978](docs/standards.md#levenberg-marquardt)), part by
  independent part. The solver reports the degrees of freedom left (in total and per entity),
  redundant constraints, and the constraints in conflict, and leaves the geometry as it was
  when it cannot solve. Tested on a library of reference sketches (`unit.cad_solver`), timed
  by `bench.cad`.

### Changed

- CI: the RTX 4090 workflow's manual start can run chosen tests (a ctest `-R` pattern) on
  chosen backends, to compare one failure across DX12, Vulkan and OpenGL on the same GPU.
  It can also build a branch of this repository instead of main (the `ref` input), to try a
  fix on the real GPU before it merges; forks and pull requests still never run there.
- Fuzz build image (docs/testing.md, "Fuzzing"): the pinned base builder moves to its
  current digest (3559aac); the fuzz targets and their sanitizers are unchanged.
- Particle checkpoints are version 6 (the grains, and frames of 11 channels: angular speed and
  contacts added); versions 1 to 5 still load into modules without grains. Particle ids stay
  below 2139095024 (the ids grains reserve for walls lie above). The particle CSV ([RFC 4180](docs/standards.md#csv)) of
  `hem-cli world --lg-csv` gains radius and angular velocity columns.

### Fixed

- The Sketch view no longer hangs zoomed far in or with huge or tiny geometry: dashed lines
  are clipped to the view and their dashes counted and capped, the grid checks its range
  before converting it, curves are drawn no finer than a millionth of their size, the
  solver's angle wrap is in closed form (a loop never ended for infinite or huge angles),
  and tessellation and curve lengths stop at a bounded number of pieces
  (`HEM_CURVE2_TESS_MAX`). Tests `unit.cad_solver`, `unit.cad_curves` and
  `gui.agent_sketch_extremes` (no frame over 250 ms at zoom 1e-3 to 1e12 px/m, geometry
  1e6 m away and 1e-9 m small).
- A scene tree group header or a Tools tab row scrolled out of view stays in the accessibility
  tree (marked off screen), so screen readers and agents can still find, open and fold or pick
  it, as scene tree rows could already. Test `gui.agent_sketch_start_narrow`.
- Long polylines and polygons are drawn whole. The exact shapes' path records held 1024
  points and silently cut longer paths, so a circle of radius 1e6 m zoomed in on (about 1300
  points) was drawn only in part, and a closed path past the cap was left open. A long path
  now goes in records of up to 1024 points that each start on the point the one before ended
  on, so the round-capped segments join as before; a closed path still comes back to its
  first point; a long filled polygon is cut into fans that share their spokes, with only its
  own first and last spokes drawn as outline. Nuklear's own polylines and polygons are read
  from their points with no 2048-point copy, and S-parameter
  ([Kurokawa 1965](docs/standards.md#s-parameters)) traces draw every frequency
  instead of the first 2048 (the accessible table still lists the first 2048). A frame that
  pushes more shapes than their 2 MiB ring holds before it is converted now leaves the extra
  shapes out and counts them, where it used to write over shapes not drawn yet. Tests
  `unit.ui_drawdata` (2500-point open, closed and filled paths drawn whole and joined, a full
  ring) and `gui.agent_sketch_extremes` (the state's `curve_points`: every tessellated point
  of the huge circle drawn).

## [1.13.0] - 2026-12-20

### Added

- Field catalogue (docs/world.md, "Field catalogue"): every field a module publishes or needs
  names one quantity (temperature, heat source density, displacement, velocity, stress,
  pressure, density, electric field, current density, species concentration and the rest),
  with its SI unit ([SI Brochure 9th ed.](docs/standards.md#si-units)), components and defining
  standard ([ISO 80000-1:2022](docs/standards.md#iso-80000-1)), so any module's output is described like
  any other's input. Coupling ends and field reads may use the quantity's name
  (`heat.temperature` for `heat.T`); the registry reports each field's quantity
  (`hem_world_field_quantity`, MCP ([MCP 2026-07-28](docs/standards.md#mcp)) `world_fields`),
  and the MCP tool `field_catalogue` lists
  the quantities and every module kind's ports.
- The time-harmonic electromagnetic module also publishes the RMS electric field `e_rms` (V/m)
  and the RMS loss current density `j_rms` (A/m²), checked against the transfer-matrix
  standing wave in front of a lossy slab within 3 % of the incident field.
- `examples/world/particles_spray_air.json`: a dense mist sprayed into a small chamber of air,
  two-way coupled, on the lattice Boltzmann and projection solvers (smoke tests
  `unit.cli_spray_air_lbm`, `unit.cli_spray_air_projection`); docs/physics/particles.md gives what
  else limits a dense spray (the fluid's resolution, Mach and Courant limits) and what stopped the
  6.4 air and water trials. Requirements REQ-PART-014 and REQ-PART-015.

- `hem_solver_rcs_many` in the C API: the radar cross-section ([IEEE Std 686-2024](docs/standards.md#rcs)) in many directions at once,
  equal to `hem_solver_rcs` per direction to about 1e-13 relative and much faster
  (`unit.api`).
- 3D view navigation (DESIGN.md, "3D view navigation"): a navigation gizmo at the top right of
  the 3D view, drawn bare on the view: the X, Y and Z axes turning with the camera to filled
  +X, +Y, +Z circles with their letters and hollow −X, −Y, −Z circles, the nearer on top, each
  with a dark halo so it keeps 3:1 over a bright field. Click a circle to look along that axis
  from that side; click the side already looked from to see it from the opposite side; drag
  the gizmo to orbit. The camera eases there, at once under reduce motion. Right-handed axes,
  Z up ([ISO 80000-2:2019](docs/standards.md#iso-80000-2)): front is −Y.
- Under the gizmo, one glass column of icon buttons: Perspective / Orthographic, Frame all,
  Frame selected, then X-ray, Slice and Volume (a popover with the volume's four modes). Every
  one is named for screen readers, at least 24 px, in Tab order after the gizmo's circles,
  with a tooltip giving its key.
- CAD kernel, first piece (PLAN.md Phase C1.1, docs/suite/cad.md): exact geometric
  predicates `orient2d`, `orient3d`, `incircle` and `insphere` (`src/cad/predicates.c`). A
  floating-point filter with a proven error bound decides almost every call; near-degenerate
  inputs are decided exactly with floating-point expansions
  ([Shewchuk 1997](docs/standards.md#robust-predicates)), so collinear, coplanar, cocircular
  and cospherical points give exactly zero and a point one ulp off gives the right side.
  Checked against an independent big-integer evaluation (`unit.cad_predicates`); timed by
  `bench.cad`.
- CAD kernel, curves (PLAN.md Phase C1.2, docs/suite/cad.md): line segments, arcs and
  circles, ellipses and elliptic arcs, and NURBS curves of any degree up to 15 with weights
  ([Piegl and Tiller 1997](docs/standards.md#nurbs)), in `src/cad/curve2d.c` and
  `src/cad/nurbs.c`: evaluation with derivatives, curvature, length, exact boxes, closest
  point, split and trim, intersections (segments decided exactly, tangencies counted once,
  overlaps reported as a stretch), offsets (exact for lines and arcs, within a tolerance
  otherwise), tessellation within chord and angle tolerances, knot insertion and removal,
  degree elevation, and conics as exact rational curves. Tested by `unit.cad_curves`, timed
  by `bench.cad`.
- An orthographic projection for the 3D view: picking, the slice, the volume's ray marching,
  the shading and the boxes all work in it; saved in projects (`camera.projection`).
- Frame selected: the object, source or probe selected fills the 3D view.
- The document's dependency graph (PLAN.md Phase C0.4, docs/architecture.md, "One dependency
  graph"): `src/doc/graph.c` builds a graph of a scene's items from the option schema's
  references (regions to objects, modules to regions, frames to parents, couplings and outputs
  to modules, objects to materials), orders it, names any cycle along its edges, and gives the
  items downstream of a change, each once, in order. It also evaluates node graphs with typed
  sockets (number, vector, curve, sketch, body, mesh, field, list), re-running only the nodes
  that changed and what depends on them. Tested by `unit.graph`.
- Expressions with units for the CAD track (PLAN.md Phase C1.3, docs/suite/cad.md):
  `src/cad/expr.c` evaluates text such as `width / 2 + 3 mm` or `atan2(h, w)` to SI units with
  its dimension checked ([SI Brochure 9th ed.](docs/standards.md#si-units)) ("at 5: cannot add an angle to a length"), with functions, limits on
  length and nesting, and refusal of every non-finite result; and evaluates a list of
  variables in dependency order, naming any cycle. Tested by `unit.cad_expr`, fuzzed by
  `fuzz_expr`. The document's `variables` section follows with sketches (C1.5).
- A ground grid on the XY plane at the domain's floor, with the X axis red and the Y axis
  green, fading with distance; its spacing follows the zoom in 1-2-5 steps and is shown in
  the corner label. View > Ground grid, Alt+G; kept in `prefs.txt`.
- Snapping for every editor that places geometry (PLAN.md Phase C0.5, docs/suite/cad.md):
  `src/cad/snap.c` finds, for a pointer position and a reach, the end point, intersection,
  midpoint, centre, quadrant, tangent, perpendicular, line extension, nearest point,
  horizontal or vertical alignment or grid node to snap to, by a priority order that can be
  changed and with each kind able to be turned off. The Sketcher uses it first; the 3D view's
  handles and measure tool will use the same call (`unit.cad_snap`).
- A corner label at the bottom left of the 3D view: the view's name and projection ("Top ·
  Orthographic", "User view · Perspective") and the grid's spacing.
- Operator metadata and parity (PLAN.md Phase C0.1, docs/suite/cad.md): every operator
  now has a project capability (Core, Modelling, Electronics, Drawings, Project management,
  each physics, World, Generate, Content), a category, an undo label, a default shortcut,
  flags and a rule for when it is relevant to the selection. MCP ([MCP 2026-07-28](docs/standards.md#mcp)) `op_list` returns them, the list of
  capabilities, and, given a `selection`, which operators are relevant to it (as the app's
  Tools tab will list them); `op_call` records its undo step under the operator's label. The
  core can refuse operators of a capability that is turned off and count each operator run for
  Recent tools. `unit.operator_parity` checks the registry and that every operator gives the
  same result through MCP as when called directly.
- File > New project…: "What are you making?" (PLAN.md Phase 12g item 12g.4; DESIGN.md "One
  tool, not a bundle", rule A.6): an empty scene, or a kind of project (antenna, electronics
  cooling, flow, structure, room acoustics, particle beam, product design), each with the
  capabilities it turns on named; Create opens an empty project with exactly those on. MCP
  ([MCP 2026-07-28](docs/standards.md#mcp)): `app_control` `new_project` with `template`.
  `hem --sheet new_project`. `gui.new_project`, `gui.smoke_new_project`.
- The Capabilities page (PLAN.md Phase 12g item 12g.4; mock-up **Capabilities**): File >
  Project capabilities… opens a page over the working area with every capability as a switch
  and its one line (and "Used by this project."), Apply a template (antenna, electronics
  cooling, flow, structure, room acoustics, particle beam, product design), and suggestions
  from what the design holds (materials with thermal, mechanical, fluid or acoustic properties;
  a part under a load) with **Turn on X** and **Not now**. Nothing turns on by itself; a
  dismissal is kept in the project (`capabilities.dismissed`) until its reason changes. MCP:
  `capabilities_get` lists `suggestions` and `templates`; operators
  `project.capability.dismiss` and `project.template.apply`; `app_control` `layout`
  `capabilities_page`. `unit.capability_suggest`, `gui.capabilities_page`.
- Project capabilities (PLAN.md Phase 12g items 12g.1 to 12g.3; DESIGN.md "One tool, not a
  bundle"): a project shows only what it uses. Each project has a set of capabilities
  (Modelling, Electronics, Drawings, Project management, each physics, World, Generate,
  Content), kept in the scene (`capabilities`, docs/scene-format.md) and in `.hem` projects.
  File > Capabilities turns one on or off in one undo step; nothing is deleted. While one is
  off, its view tabs (Far field ([IEEE Std 145-2025](docs/standards.md#far-field)) and
  S-parameters ([Kurokawa 1965](docs/standards.md#s-parameters)) with Electromagnetics, Photons with Particles,
  Sound, Flow, Structures), scene-tree groups, menu items, Insert rows and shortcut hints are
  gone; the command search (Cmd/Ctrl+K) still lists its commands, dimmed, with "Turn on Fluids
  to use this", and choosing one turns it on and runs it. Existing scenes and projects open
  with the capabilities their contents use, so nothing disappears. MCP
  ([MCP 2026-07-28](docs/standards.md#mcp)): `capabilities_get`,
  `op_call project.capability.set`, operators of a capability that is off refused with its
  name, and `app_control` `search` (the command search, with `run`); the app's state lists the
  capabilities and `view.available`. `hem --capabilities all|none|ID,...` sets them at the
  start, and `--view` turns its view's capability on. `unit.capabilities`,
  `gui.capabilities_mcp`, `gui.capability_off`, `gui.search_disabled_tool`.
- The tools registry (PLAN.md Phase 12g item 12g.6, docs/suite/cad.md "Operators"), the base
  of the app's Tools tab: selection kinds (what a selected path is: object, material, region,
  ...; each domain adds its own), the selection kinds each operator applies to, the tools for a
  selection, all tools by category, a tool search that also lists the tools of a capability that
  is off ("Turn on Heat to use this"), and a check that no two shortcuts clash within a
  context. MCP `op_list` gives each operator's `applies_to` kinds, the list of selection kinds,
  and for a `selection` its kind and title. `unit.tools_context` and `unit.keymap_clash`.
- Stable ids for design items (PLAN.md Phase C0.3, docs/suite/cad.md): 16 hex digits minted
  from the document's `ids` section (a random seed and a counter), never changed or reused, so
  references survive renames and copies edited apart do not collide. Paths in MCP
  ([MCP 2026-07-28](docs/standards.md#mcp)) and the
  operators find list items by id as well as by name or index. `HemScene` keeps the document's
  design sections in `design` (in place of a reserved slot; the struct's size is unchanged),
  so they round-trip through the app's history and `.hem` files. Documents without design
  items are written exactly as before (`unit.doc_ids`).
- Projects can keep their undo history (`history.json`, docs/hem-format.md): Settings >
  Projects > Keep the undo history when saving, or `project_save` with `history` true; off by
  default, so a shared project holds none of your past edits. The project reopens with its
  undo steps when they lead exactly to the saved scene; otherwise it opens without them, with
  a warning. Projects without it open as before.
- Keys for the 3D view: Alt+1 / 3 / 7 (or keypad 1 / 3 / 7) look from the front, right and
  top, with Cmd/Ctrl from the back, left and bottom; Alt+5 (keypad 5) perspective or
  orthographic; Home frame all; Shift+F (keypad .) frame the selection. View > Look from,
  Orthographic, Frame selected and Ground grid have them too.
- Implicit geometry, first part (PLAN.md Phase C1.8, docs/suite/cad.md): signed distance
  fields in `src/cad/sdf.c`: spheres, boxes, cylinders, tori, closed sketch profiles (with
  holes) extruded or revolved, and sharp or smooth union, intersection and subtraction, with
  each simulation cell's volume fraction for filling grids. Tested against closed forms and
  analytic volumes (`unit.cad_sdf`), timed by `bench.cad`.
- [MCP 2026-07-28](docs/standards.md#mcp): `app_control` `view` takes `look_from`, `projection`, `frame`, `grid` and
  `show_slice`, and the state has `view.camera`.
- Tests: `unit.cam3d`, `gui.gizmo_*` (a scripted pointer on the gizmo and the column at 1x,
  narrow, 200 % and 2x), `gui.agent_view3d` (the agent link), screenshots `smoke_3d_top_ortho`,
  `smoke_3d_narrow`, `smoke_3d_2x`, `smoke_3d_volume_menu`.
- A `photons` reference workload in `bench_workloads`: the double slit (`examples/double_slit.json`)
  runs on the GPU with its photon detector, then the detector's CPU stages are timed one by one
  (DFT readback, flux map, sampling 10⁶ and 10⁷ events, histogram, CSV ([RFC 4180](docs/standards.md#csv)) export), each with the
  median, minimum and maximum of the repeated runs and a digest of its output
  (docs/testing.md, "Reference workloads").
- Particles on the world engine (PLAN.md Phase 6.1, the shared foundation of the particle
  methods; docs/physics/particles.md): a new module kind, `lagrangian`, holds particles of
  several species in one store (binary32 ([IEEE 754-2019](docs/standards.md#ieee-754)), positions relative to the region's origin, 32-bit
  ids). Species are `tracer` (follows a coupled carrier velocity such as a fluid's `u`, by the
  midpoint rule) or `ballistic` (a point mass under standard or the environment's gravity, by
  kick-drift-kick); sources fill a box or a point at the start and feed it at a rate, with a
  velocity and a uniform spread; faces absorb, reflect or wrap particles. Every step the store
  is sorted by cell with a stable radix sort and gathered into that order, so neighbours sit
  together and the order is the same on the CPU and the GPU; random numbers are Philox keyed by
  each particle's id ([Salmon et al. 2011](docs/standards.md#philox)), so a seed gives the same
  run on any device. The module publishes `number_density`, `mass_density`,
  `volume_fraction` and `velocity` on its cells, keeps the count budget (injected = held +
  removed + dropped), mass, momentum and energy, records frames for replay, and checkpoints
  bit for bit, so `.hem` projects resume and replay it. CPU and GPU (`device` auto, cpu, gpu;
  `shaders/particles.wgsl`).
- `lagrangian.setup` (one undo step: a particle module on an object or region, a flow's
  velocity coupled in with `carrier_from`) and the MCP ([MCP 2026-07-28](docs/standards.md#mcp))
  tools `lagrangian_setup`, `lagrangian_report`, `lagrangian_particles` and
  `lagrangian_frames`; `hem-cli world --lagrangian KEY=VALUE`, `--lg-device` and
  `--lg-csv FILE.csv`.
- One particle renderer in the 3D view for charged particles and particle modules: colour by
  energy (speed), species or particle; Display > Particles follows the latest frame or steps
  through the recorded ones, the legend lists each module's frame, and the agent link takes
  `particle_color` `id` and `particle_frame`.
- The shared GPU numerics scan part of their integer scratch in place
  (`hem_gpu_num_scan_scratch`), which the particles' radix sort is built on.
- Examples `examples/world/particles_hopper.json` and
  `examples/world/particles_cavity_tracers.json`; requirements REQ-PART-001 to REQ-PART-004;
  tests `unit.lagrangian`, `gpu.lagrangian`, `unit.mcp_lagrangian`, `unit.cli_lagrangian`.
- The Monte Carlo collision engine for charged particles (PLAN.md 6.2, first part; not yet
  wired into the particle-in-cell ([Birdsall and Langdon](docs/standards.md#pic)) solver): the null-collision method
  ([Vahedi and Surendra 1995](docs/standards.md#mcc)) with electron elastic, excitation and
  ionisation and ion isotropic and charge-exchange collisions against a background gas, and a
  reader for LXCat text files ([Pitchford et al. 2017](docs/standards.md#lxcat)); verified by
  `unit.mcc`. HEM bundles no LXCat data (its terms do not allow redistribution).
- Charged particles collide with a background gas (PLAN.md 6.2; docs/physics/particles.md):
  `particles.collisions` sets a uniform gas (name, pressure or density, temperature, atom
  mass, seed) and one set of processes per charged species, electrons (elastic, excitation,
  ionisation) or ions (isotropic elastic, charge exchange), with the built-in argon
  cross-sections or an LXCat file you supply. The null-collision Monte Carlo method
  ([Vahedi and Surendra 1995](docs/standards.md#mcc)) runs after every push on the CPU (threaded,
  the same result for any thread count) and on the GPU (`shaders/pic_mcc.wgsl`), with
  [Philox](docs/standards.md#philox) numbers keyed by particle and step. Ionisation makes an
  electron and an ion at the electron's place (counted as dropped when the store is full);
  the heat given to the gas and the energy spent on excitation and ionisation are tallied and
  kept in checkpoints. The built-in argon set is tabulated from Phelps's analytic fits
  ([Phelps, unpublished (JILA compilation)](docs/standards.md#phelps-argon)); HEM bundles no LXCat data. Editors
  in the particle settings, MCP (`particles` reports collisions per species and process) and
  `particles.csv` columns in `hem-cli run`. Validated by `unit.pic_backends` and `gpu.pic`
  (elastic cooling, budgets, GPU against CPU) and the nightly
  `validation.argon_swarm.cpu` (drift velocity against
  [Nakamura and Kurachi 1988](docs/standards.md#argon-swarm), compared as a curve by FSV,
  [IEEE Std 1597.1-2022](docs/standards.md#cem-validation)); requirements REQ-PIC-004
  and REQ-PIC-005.
- Droplets and aerosols (PLAN.md Phase 6.4; docs/physics/particles.md): the `lagrangian`
  module's method `droplet`, an inertial sphere dragged towards the carrier velocity with
  Stokes or Schiller–Naumann drag ([Stokes 1851, Schiller and Naumann 1933](docs/standards.md#stokes-drag); species `drag`), gravity and
  buoyancy; the carrier's density and viscosity from `carrier_density` and
  `carrier_viscosity` (dry air by default, [NIST SRD](docs/standards.md#nist-data)) or a coupled `carrier_density` field (a
  flow's `rho`). An exact exponential integrator, stable for any relaxation time against the
  step, on the CPU and the GPU. Two-way coupling: the module publishes `force_density`
  (N/m³), each window's drag summed per cell in the sorted order, and the fluid's lattice
  Boltzmann and projection solvers take it through a coupling into the new
  `fluid.force_density` input, so droplets and fluid together keep their momentum.
- `lagrangian.setup` and MCP `lagrangian_setup` take `density_from` and `force_to`;
  `lagrangian_report` gives droplet species their drag law, relaxation time and settling
  velocity, and the carrier's drag force and impulse; `fluid_report` gives the fluid's
  momentum and the coupled force; `hem-cli world` prints the drag force and impulse.
- Example `examples/world/particles_spray.json`; requirements REQ-PART-010 to REQ-PART-013;
  tests in `unit.lagrangian`, `gpu.lagrangian`, `unit.mcp_lagrangian` and
  `unit.cli_droplets`.
- Charged particles carry a permanent id, unique for the run (`src/fdtd/pic_id.h`; the
  momentum's fourth word on the GPU), handed out by one counter in the same order on every run
  and on both devices; `hem_solver_read_particle_ids` reads them. The collisions' random
  numbers are keyed by it, so a run with collisions repeats bit for bit on the GPU even when
  particles are made and removed, and the CPU and the GPU give the same particles the same ids
  and random streams. A run that would make more than 4,261,412,864 particles stops with an
  error. Runs without collisions are bit-identical to before (the new `pic_diode` reference
  workload's digest); checkpoints saved before load with ids by slot.
- PLAN.md Phase 6 split into items 6.1 to 6.8 with their validation cases; the standards
  registry gains the references Phase 6 cites.
- Measurement uncertainty after the GUM ([JCGM 100:2008 (GUM)](docs/standards.md#gum)) and
  [NIST TN 1297 (1994)](docs/standards.md#nist-tn-1297), inside the
  [ASME V&V 20-2009 (R2021)](docs/standards.md#vv-20) framework: docs/validation.md
  ("Measurement uncertainty") defines standard uncertainty, Type A and Type B evaluation, the
  combined standard uncertainty and the expanded uncertainty with coverage factor k = 2, how
  u_num, u_input and u_D are evaluated, and the format every validation result uses. The report
  (Markdown, HTML, JSON ([RFC 8259](docs/standards.md#json))) and the MCP `validation_run` result now give the expanded
  U_val = 2 u_val and `k` beside u_val, and whether |E| ≤ U_val. The doc lists the cases whose
  uncertainty statement is incomplete (for example `fluid.cavity`'s reference uncertainty,
  single-resolution cases, the two-stream growth rate, and the swarm and SPH ([Monaghan 2005](docs/standards.md#sph)) cases in open pull
  requests). Both guides are in the report's standards table.
- The material point method (PLAN.md Phase 6.7; docs/physics/particles.md): `lagrangian`
  species of method `mpm` are continua of material points moved by MLS-MPM with affine
  (APIC) transfers and quadratic B-splines on the module's region grid ([Sulsky et al.
  1994](docs/standards.md#mpm)). Each node gathers its points from the 27 cells around it in
  the sorted order of the store (no floating-point atomics: the same sums on the CPU and the
  GPU). Materials (`model`): `neo_hookean`, `sand` (Drucker–Prager return mapping with
  `friction_angle`, the cone matched in triaxial compression or plane strain (`cone`), and
  the volume correction of Tampubolon et al. 2017) and `snow` (critical compression and stretch with hardening), from
  `youngs_modulus` and `poisson_ratio`. Each point carries its deformation gradient, affine
  matrix, volume and plastic state through the sort, the frames and the checkpoint (blob
  version 4; versions 1 to 3 still load). Faces take `mpm_wall` (`separate`, `slip`, `sticky`) with Coulomb `friction`;
  the step is at most `mpm_cfl` cells per crossing of the fastest elastic wave
  (`time_step` becomes an upper bound).
- Sources fill a box on a `lattice` (`fill`, `spacing`): one particle at the centre of each
  lattice cell, which gives each material point its volume.
- MCP `lagrangian_report` gains the mpm fields (step limit, wave speed, CFL number, plastic
  strain, von Mises stress, pressure, `J`); `lagrangian_particles` and `lagrangian_frames`
  gain plastic strain and stress columns; the app colours particles by plastic strain or
  stress (Display > Particles; `app_control` `particle_color` `plastic_strain`, `stress`);
  `hem-cli world` prints the mpm report.
- Validation of the material point method: an elastic column against the exact period and
  static sag of a fixed-free bar; plane sand column collapse at aspect ratios 0.5 and 3
  against the run-out and height scaling laws of [Lube et al.
  2005](docs/standards.md#column-collapse) on stated grids, with the grid and aspect-ratio
  study in docs/physics/particles.md (the run-out depends on the grid, about 20 % per halving,
  and no single friction angle fits every aspect ratio, so the tests are pinned to their grids;
  the μ(I) rheology ([Jop et al. 2006](docs/standards.md#mu-i-rheology)) is planned as PLAN.md
  6.7b); exact mass; GPU against CPU; restarts bit for bit.
  Example `examples/world/particles_sand_column.json`; requirements REQ-PART-030 to
  REQ-PART-039; tests `unit.mpm`, `unit.mpm_full` (nightly), `gpu.lagrangian`,
  `unit.mcp_lagrangian`, `unit.cli_sand_column`.

### Changed

- Droplets two-way coupled to a fluid ([Stokes 1851, Schiller and Naumann 1933](docs/standards.md#stokes-drag)) now step implicitly with it: each cell's droplets and
  fluid relax together exactly over every step (the exact two-phase solution for droplets of one
  relaxation time, at any mass loading and any step against the relaxation time), each droplet
  follows the fluid's resulting velocity with its own relaxation time, and the fluid takes minus
  their drag impulses, so momentum is kept exactly; sub-steps see the fluid as the exchange has
  left it. Stable at any mass loading (the explicit exchange of 6.4 overshot once a cell's droplets
  outweighed its fluid). CPU and GPU, deterministic. `lagrangian_report` gives the exchange.
- The projection solver adds a coupled force density by forward Euler outside its Adams-Bashforth
  extrapolation, so a force that changes from window to window delivers exactly its impulse.

- The far-field ([IEEE Std 145-2025](docs/standards.md#far-field)) transform runs in batches in the app and over [MCP 2026-07-28](docs/standards.md#mcp) (`hem_nf2ff_rcs_many`,
  complex matrix products, Accelerate on macOS): the app's far-field view batches each cut
  within its 10 ms a frame, and the MCP `far_field` tool's points and backscatter are one
  batch. Apple M3 Pro, the view's 1456 directions on an 85³ box: 1.36 s to 0.12 s with
  Accelerate, 0.85 s with the portable loop (1.6x). The values are the same (the view's dBsm
  floats identical, `unit.nf2ff`).
- The view tabs moved to the top left of the view, in every view; the top-right corner stays
  free (in 3D for the gizmo). The field header sits right of them, the results views' titles
  too.
- The 3D view's toolbar row is gone: its Fit and X, Y, Z buttons are the column's Frame all
  and the gizmo, and its X-ray, Slice and Volume are the column's last three buttons. Fit (F)
  in 3D now frames the domain from the same direction instead of going back to the first
  view.
- One undo history for the app and MCP ([MCP 2026-07-28](docs/standards.md#mcp)) (PLAN.md C0.2, docs/suite/cad.md
  "History"): each step now keeps the change (a pair of JSON ([RFC 8259](docs/standards.md#json)) merge patches), its label, the
  operator calls that made it, where it came from, when, and the step it follows, instead of
  a copy of the whole scene. Edit > Undo and Redo name the step ("Undo Set world end time",
  "Redo Add object plate"). The app's limit of 100 steps is replaced by a memory budget,
  Settings > Projects > Undo memory (256 MiB by default; MCP `app_control` action `history`
  `budget_bytes`; hem-mcp `--max-history`): past it the oldest steps are folded away. A
  one-value edit costs 238 bytes instead of a whole copy of the scene (986 to 1586 bytes on
  the examples measured). An agent's edit of the app's
  scene is a step of the app's own history under its operator's label, and MCP `undo` on the
  app's scene undoes it there. MCP `history` returns each step's label, id, parent, time,
  site, operators and size, and the bytes held against the budget.
- The Focus on the working area button moved from beside the view tabs to the right end of
  the timeline bar, after Live and a divider. Views without the bar reach it from View > Focus
  on the working area and Cmd/Ctrl+Shift+F.
- The 3D view's background is plain dark: the screen-fixed dot grid stays in the slice and
  the other views, and the 3D view has its ground grid instead.
- `--more3d` is now `--volume-menu`; new screenshot flags `--ortho` and `--look +x..-z`.
- The FDTD solver packs its per-node material indices on the GPU with only as many bits as
  the scene's coefficient entries need (1, 2, 5 or 8 bits per index; 8 to 1 nodes per 32-bit
  word), so a scene with up to four entries takes 26 bytes per node for E, H and the indices
  instead of 32 (19 % less), and up to 32 entries 28 bytes. Results are bit-identical: every
  kernel, the field energy, the slice view and the timeline recording unpack the same indices,
  and checkpoints, `.hem` projects and recordings keep their formats (`gpu.mat_pack`,
  `unit.mat_pack`; every `bench_workloads` and `bench_gpu` digest unchanged). On an Apple M3 Pro
  `fdtd_large` runs 4.9 % faster and `fdtd_demo` 3.1 % (medians of alternated runs; the other
  cases within their noise), and a 31.9 M-node run's peak memory fell from 1700 MB to 1350 MB
  (docs/numerics.md "Material indices on the GPU").
- Nothing over the view but the content (PLAN.md Phase 12g item 12g.7; DESIGN.md "One tool,
  not a bundle", rule B): the slice's header (plane, position, field, range) and its hint line
  no longer sit at the view's top; the plane, field, range and zoom are the corner label at the
  bottom left, as in the 3D view, and the gestures are in Help > Keyboard shortcuts and the
  command search (Navigate). The layout checks (`--layout-out`) list the texts drawn over the
  view; `gui.view_clear` checks them in the slice and the 3D view at 75, 100 and 200 %.
- Photon detectors are faster on the CPU, with the same results: for the same seed the
  events, histogram counts and CSV ([RFC 4180](docs/standards.md#csv)) bytes are those of
  1.12. Sampling uses a guide table and splits large requests over the CPU's threads in fixed
  blocks (each event's random draws depend only on its index), the histogram counts on several
  threads, and the CSV export formats its lines on several threads with a fast exact `%.9g`.
  On an Apple M3 Pro (`bench_workloads photons`, medians of five alternating rounds): 10⁷
  events sampled in 83 ms instead of 1340 ms, their histogram in 7.5 ms instead of 32.5 ms,
  and their CSV export in 0.85 s instead of 18.6 s (docs/numerics.md, "Photon detectors:
  sampling and export").
- The playback bar, as the layout canvas has it: the scrubber's thumb is 18 px (was 12), the
  bar spans the field view's whole width, and the colour bar sits on its own solid chip above
  the bar at the right (in 3D with the volume's title on it), the same at every width. The
  slice is fitted above the chip. `gui.timeline_button_*` check every frame that the bar spans
  the view and the chip is above it; `gui.smoke_timeline_row*` close-ups take the chip in.
- Physical constants: the Stefan–Boltzmann constant (`HEAT_SIGMA`) and the molar gas constant
  (`HEM_R_UNIVERSAL`) now cite [CODATA 2022](docs/standards.md#codata); their values are exact
  in the 2019 SI and did not change. The heat validation case and a wall-heating test used the
  previous adjustment's μ₀ and electron mass and now take the CODATA 2022 values from
  `include/hem/scene.h`. A new check, `tools/check_constants.py` (run by the Docs workflow),
  fails on any citation of an older CODATA adjustment and on any value of one that changed.
- The standards registry gains CODATA 2022 and NIST SP 330 ([NIST SP 330 (2019)](docs/standards.md#nist-sp-330)), the NIST edition of the SI
  Brochure, next to [NIST SP 811 (2008)](docs/standards.md#nist-sp-811). Citations of NIST reference data name the database
  (NIST Chemistry WebBook, SRD 69), its update date and when it was read; docs/conformance.md
  lists each use, with the gaps found (water values that differ slightly from today's
  WebBook, critical constants not re-checked, a droplet carrier viscosity without a recorded
  source).

### Fixed

- A run with frames over 50 ms got a second frame drawn after each of them on macOS, so slow
  frames got slower under load: the tick that keeps a run going while a menu of the menu bar
  is open (DESIGN.md, "Frames during system loops") counted the time since the loop last
  started a frame, which a slow frame alone passes, and on macOS it fires in every wait for
  events. It now acts only once the loop has been inside one wait for 50 ms. Test:
  `gui.frame_profile_modal` (`hem --perf-run 2 --frame-profile --modal-tick-probe`: every
  frame over 50 ms, the tick fired in every wait; 0 frames drawn by it), and the frame
  profile lists the tick's frames.
- View > Flow, View > Structures, the 3D view's Orthographic, Frame selected and Ground grid,
  and the other menu items numbered past 100, did nothing when picked from the menus or the
  command search: their numbers ran into the Open recent range. The ranges now start above
  them, and a build-time check keeps them apart (`gui.menu_actions`).
- Opening a modal structures scene held the app for a minute or more: the module finds the
  modes when it is set up, and each of the subspace iteration's ([Bathe and Wilson 1972](docs/standards.md#subspace-iteration)) solves with `K + s M` ran
  conjugate gradients, thousands of iterations on a thin plate. The app's Structures example
  (`examples/world/struct_plate_modes.json`) took 88 s to open on an Apple M3 Pro, and
  `gui.agent_struct` under the coverage build took up to 240 s to start its agent link. Bodies
  whose band fits (at most 128 MB, 2e10 operations) now factor `K + s M` once (banded
  Cholesky) and solve directly: the plate's modes take 1.1 s instead of 51.6 s, the same
  frequencies to 1e-8 relative (`unit.struct_static` `test_modes_direct`, which also checks
  the factorisation is used). [MCP 2026-07-28](docs/standards.md#mcp) `struct_report` gives `modal.linear_solver`
  (`banded_cholesky` or `pcg`).
- On macOS the app's accessibility tree had no menu bar, since the menus are in the system
  menu bar: agents (`app_ui_tree` `root: "menu"`) and tree readers found no File menu there,
  unlike on Windows and Linux. The tree now has the same **Menus** bar on every platform,
  File to Help; a title used through it (`app_ui_act` `click`) opens its menu in the window
  with the same rows. Test: `gui.agent_ui_tree` checks every title and opens File >
  Settings through the tree on every platform.
- View > Full screen could make the app hang on macOS: it used a monitor mode that switched
  the display's video mode (a display reconfiguration, seconds long, and a Retina display
  dropped to a 1x mode). On macOS full screen is now the system's own, as the window's
  green button does, and the View menu follows it; elsewhere the window takes its monitor at
  the current video mode, so no mode switch happens.
- The Probes plot drew its traces as broken dashes in full screen: each pixel column drew its
  samples' range and a 1 px slanted join to the next column's middle, and joins that thin
  dropped out when the frame was shown at another scale. Each column now reaches where the
  trace left the column before (still every sample's least and greatest kept), so the trace
  is one unbroken stroke of column bars at every width and scale (`unit.plot_cols`).
- The Focus on the working area button could vanish from the end of the playback bar, leaving
  the divider before empty space: with Recorded plane shown (another plane of a paused run)
  and everything else fitting, the row had one control more than the 12 it was laid out for,
  and Nuklear put the button on a row of its own under the bar, out of sight. In focus mode
  that took away the way out on screen. The row now has room for all of them.
- The Slice slider (Display) follows the pointer: its knob tracks the pointer while dragged
  and the plane is the cell nearest to it. Before, the slider moved by whole cells only once
  the pointer was a cell's width from the knob, so the knob trailed and jumped, most on the
  planes with more cells (the demo's XZ and YZ, 141 cells, against XY's 81: off the pointer's
  cell in 109 and 94 of 116 frames of a scripted drag, XY in 72; now 0 on every plane).
- Dragging the Slice slider during a run no longer hides the playback bar for the whole drag:
  the recording keeps to its plane while the slider is held and starts again on the new plane
  when it is let go (before, it started again at every cell and the bar was off in 115 of 116
  frames; now 0).
- Focus on the working area: leaving it always shows the panels again. In 1.12.0, anything
  that saved the preferences while the mode was on (changing the 3D volume, a splitter, the
  interface size, ...) wrote the hidden panels to `prefs.txt`, so the next launch started
  with every panel hidden and the mode off; the maximise button then went in and out of the
  mode with nothing to bring back, and only View > Reset layout showed the panels. Now
  `prefs.txt` keeps the panels' states from before the mode, and leaving the mode opens the
  panels when every one was hidden (which also mends a `prefs.txt` already written so).
  Opening a project while in the mode now takes the project's panels as they are saved.
- `gui.live_resize` failed on a Mac whose test window was covered by other windows ("no frame
  reached the screen"). It was not a resize bug: macOS refuses the drawables of a window it
  cannot see, so a covered window presented nothing and the test had nothing to check (on CI
  and on an uncovered 120 Hz Retina display it passes). The resize run's window now floats
  above others, as the frame profile's does; with an opaque window over the screen it
  presents 61 frames, where before it presented none. The layout file (`--layout-out`) says
  whether the window floats, and the test checks it; a failure says how many drawables were
  refused.
- Cmd/Ctrl shortcuts (Cmd/Ctrl+Shift+F, Cmd/Ctrl+K, ...), the function keys (F1, Shift+F10,
  F11) and the Menu key did nothing while the pointer rested over a panel, the view or a
  button (on macOS too: the system menu bar hands its shortcuts to the same handler), so
  Cmd/Ctrl+Shift+F could not leave the mode with the pointer still on the button; they now
  work wherever the pointer is. Plain keys still act only away from the controls.

### Security

- Mesh paths in scene files and projects are confined to the document's own folder
  ([CWE-22](docs/standards.md#cwe) path traversal, CWE-59 link following, CWE-200 exposure).
  Before, a scene or project from someone else could name any file on the computer (an
  absolute path, `..`, or a link leading out of its folder); HEM read it as a mesh, and Save
  (which embeds mesh files by default) copied its bytes into the project, so sharing the
  project shared the file. Now a mesh path from a document is followed only when, resolved
  with every link (`realpath`, `GetFinalPathNameByHandleW` on Windows), it lies in the
  document's folder or below it, or is one of a project's embedded meshes (their cached copies
  are checked against their SHA-256). Any other file is "outside":
  - the app asks "Load mesh files from outside the folder?", naming the document and each
    resolved path; **Don't load** is the default (Enter, Esc) and opens the document without
    those mesh objects, with a notice and the paths in the log; **Load once** loads them for
    that open only (nothing is remembered, and no setting allows them always);
  - `hem-cli` (`run`, `sparams`, `world`, `project save` and `export-scene`) refuses with an
    error naming each file, unless the command has `--allow-outside-meshes`;
  - MCP ([MCP 2026-07-28](docs/standards.md#mcp)) `scene_open`, `project_open` and `app_control`'s `open` refuse likewise unless the call
    has `allow_outside_meshes: true` (also in the option set `op.project.open`, shared with
    the app's File > Open); `--root` still bounds every path;
  - `hem_scene_load_json` (SDK) refuses them; `hem_scene_parse_json` of text the caller
    trusts is unchanged.
  Paths the user picks (Insert > Mesh) are not limited. Saving embeds only mesh files this
  session loaded with permission; any other path in a scene's text fails the save instead of
  being copied.
- Mesh files must be regular files: a device (`/dev/zero`, `NUL`), a pipe, a socket or a
  folder is refused at once, wherever the path comes from, and is never waited on. The size
  limits are unchanged.
- docs/scene-format.md and docs/hem-format.md have a "Security" section: no executable
  content, digests give integrity but not authenticity (projects are not signed or
  encrypted), the mesh-path rule, and what a shared project carries.
- Developer verification after [NISTIR 8397 (2021)](docs/standards.md#nistir-8397):
  docs/secure-development.md maps each of its eleven techniques to the workflows and tests
  that do it. Its two real gaps are closed: a written threat model (docs/threat-model.md:
  assets, trust boundaries for the file parsers, the MCP server, the agent link, document
  paths and the build, threats and mitigations with their code and tests, and the plan for
  plug-ins), and a committed-secrets scan in CI (`tools/check_secrets.py`, the `secrets` job:
  private keys, fixed-shape tokens, passwords in URLs and random-looking values assigned to
  secret-like names, over every tracked file on every change and over the history on pushes
  to `main`). It found no secret in the tree or the history.
- docs/ai-risk.md maps the MCP server and the app's agent link to the NIST AI Risk Management
  Framework ([NIST AI 100-1 (AI RMF 1.0)](docs/standards.md#ai-rmf)) and its Generative AI
  Profile ([NIST AI 600-1 (2024)](docs/standards.md#genai-profile)): what agents can change,
  capability gates, limits, locking, undo, the log, confirmations, and the gaps (no read-only
  mode, no persistent audit record, overwrites not confirmed by HEM itself). HEM trains no
  model, so [NIST SP 800-218A (2024)](docs/standards.md#ssdf-ai) does not apply.

## [1.12.0] - 2026-12-19

### Added

- Reference benchmark workloads (PLAN.md Phase 12e item 1, used by the Phase 12f speed work):
  `bench_workloads` runs the demo scene, a large FDTD grid, heat (implicit and explicit),
  room acoustics and a lid-driven fluid cavity on the GPU and prints steps/s, Mcell/s and a
  digest of the results; the bench workflow compares them with the base branch
  (docs/testing.md, "Reference workloads").
- GPU workgroup tuning: the first FDTD run on each GPU and driver (in the app, a worker thread
  at start, so nothing waits) times the field updates in up to 14 workgroup shapes on a
  throw-away box (two to five seconds) and keeps the fastest in `gpu-tuning.json` in the
  settings folder; later runs read it. Every shape gives bit-identical results (tested).
  Software adapters keep the built-in 8 x 8 x 4. `HEM_GPU_TUNE=0|auto|force` controls it;
  `hem-cli gpu-tune [--show|--forget] [--json]`, the MCP
  ([MCP 2026-07-28](docs/standards.md#mcp)) tool `gpu_tune` and Settings > Device show the
  shape in use and tune again. On an Apple M3 Pro (Metal) tuning takes 2.6 s and keeps
  32 x 8 x 1: `bench_gpu` runs `box` 28 % and `rcs` 21 % faster (best of three rounds each,
  bit-identical digests); `plasma`, which the particles dominate, is unchanged.
- Preview precision (opt-in; full 32-bit precision stays the default): `solver.precision:
  "preview"` in the scene (the app's Grid and time page, MCP
  ([MCP 2026-07-28](docs/standards.md#mcp)) `scene_patch` / `prop_set`, `hem-cli run
  --precision preview`, `HemScene.field_precision`) keeps the GPU solver's E and H in 16-bit
  floats (binary16 of [IEEE 754-2019](docs/standards.md#ieee-754), H stored as 256 H) where
  the GPU has 16-bit floats, for a quick look; never for results or validation. Used only
  where a test shows the accuracy holds, fields driven by plane waves (against full precision:
  0.1 % of the fields, 0.3 % at a probe, 0.02 % on a DFT monitor); scenes with current
  sources, lumped ports or particles run at full precision with a warning. On an Apple M3 Pro
  a 3.3 M-node plane-wave run is 18 to 22 % faster. `HemSolverInfo.field_precision` and the
  MCP job's `solver.precision` report what ran; saved runs keep 32-bit fields either way. Full
  precision is bit-identical to before. `bench_gpu` has a new case `pw` and
  `HEM_BENCH_PRECISION=preview`; the `bench` workflow reports it.
- Opening from the file manager: the operating system knows `.hem` project files
  ([docs/hem-format.md](docs/hem-format.md#how-the-operating-system-recognises-a-hem-file)), so a
  double click in Finder, Explorer or a Linux file manager, Open With > HEM, or a file dropped
  on HEM's Dock icon opens it in HEM, through File > Open's code (the "Save changes?" question
  first, the same checks of untrusted files). macOS: `HEM.app` exports the Uniform Type
  Identifier ([Apple Uniform Type Identifiers](docs/standards.md#uti)) `com.harcorpindustries.hem.project`
  and owns it (JSON ([RFC 8259](docs/standards.md#json)) scenes only as an alternate handler), with a document icon; the
  open-documents event is taken at launch and while HEM runs. Windows: the installer registers
  the ProgID ([Microsoft File Types and ProgIDs](docs/standards.md#progid)) `HEM.Project` with
  its icon and Open verb and removes it on uninstall; a second launch with a file hands it to
  the HEM that runs. Linux: the Shared MIME-info ([Shared MIME-info 0.21](docs/standards.md#shared-mime-info))
  type `application/vnd.harcorp.hem` (an unregistered vendor-tree name after
  [RFC 6838](docs/standards.md#media-types)) and `MimeType` in the desktop entry
  ([Desktop Entry Specification 1.5](docs/standards.md#desktop-entry)); the `.tar.gz` gains
  `install-desktop.sh`, and the AppImage carries the type for integration tools. Tests
  `unit.open_docs` and `gui.open_document`, and package checks in the release workflow.
- `hem --perf-run S --frame-profile` logs where a drawn frame's time goes (input, the solver's
  submission, the UI build, the wait for the solver, `prepare_frame`, encoding, submit,
  present, occluded frames); `--frame-profile-sync` also times each frame's own GPU work. A
  measuring flag, not a setting ([DESIGN.md](DESIGN.md#motion), "Where a frame's time goes").
- Benchmark `bench_metal` (macOS, ctest `bench.metal`): the FDTD field updates in hand-written
  Metal Shading Language against the WGSL solver on the same Metal device, with every result
  compared bit for bit. On an Apple M3 Pro the MSL kernels gave the same results and were no
  faster on grids up to 6 M nodes (under 3%); wgpu-native v29 does not expose a buffer's
  `MTLBuffer`, so HEM keeps WGSL as its only GPU path. Findings and options in
  [docs/metal-kernels.md](docs/metal-kernels.md).

### Changed

- Speed on Apple silicon (PLAN.md Phase 12f items 7 and 8). While a run goes (in the app, a
  `hem-cli` `run`, `world`, `sparams` or `validate`, an MCP ([MCP 2026-07-28](docs/standards.md#mcp)) job, `world_run` or
  `world_step`, or `hem_solver_run`), HEM holds a user-initiated `NSProcessInfo` activity on
  macOS, so the process is not put into App Nap and the Mac does not sleep while idle, and a
  power request on Windows; it ends when the run stops. The GPU device also gets the adapter's uniform-buffer and workgroup-size
  limits, as it already got its buffer limits. Results do not change. Raising the worker
  threads to `QOS_CLASS_USER_INITIATED` (item 9) was measured and left out, since it was not
  faster ([architecture](docs/architecture.md)). Tests `unit.activity`, `gpu.limits` and
  `gui.run_activity`.
- GPU readbacks on unified memory (Apple Silicon, other integrated GPUs, software adapters):
  results the CPU reads synchronously (fields, slices, checkpoints, `.hem` saves, the world
  modules' downloads) are read in place instead of through a staging copy, where wgpu-native
  offers mappable storage buffers. On an M3 Pro all of E and H come back in about half the
  time and a y or z slice in about 1/100 of it; the data is the same bits
  ([docs/architecture.md](docs/architecture.md#gpu-and-deployment-view)).
- `HEM_FIELD_WG` takes shapes up to the GPU's own workgroup limits (was 256 threads).
- GPU reductions use subgroup operations where the GPU has them (the WebGPU subgroups feature:
  Apple GPUs through Metal, most Vulkan GPUs): the FDTD field and kinetic energy, the sums,
  sums of squares and dot products of the shared numerics (the conjugate gradients' scalars)
  and the compressible solver's fastest wave. Each subgroup adds its values in registers and
  one thread adds the subgroups' sums in a fixed order, instead of a tree through workgroup
  memory. Results stay within the existing tolerances (tested on both paths);
  `HEM_GPU_SUBGROUPS=0` keeps the workgroup-memory path. On an Apple M3 Pro (Metal):
  the FDTD field energy of a 3.3 M-node grid 43 % faster (352 to 502 sums per second), a sum
  of 16 M floats read back 1.8x faster (10.6 to 5.9 ms) and Poisson conjugate gradients on
  128^3 nodes 4 % faster (349 to 362 iterations per second); `bench_numerics` (new, label
  `bench`) measures both paths.
- The app draws at most 30 frames a second while a run goes on and nothing else changes on
  screen, on a display that refreshes faster, and spends the time on solver steps; any input
  (keys, typing, clicks, scrolling, the pointer moving) still draws at once, at the display's
  rate. On an M3 Pro this ran 1.6 to 2.0 times as many steps a second
  ([DESIGN.md](DESIGN.md#motion), "Frame pacing during a run").
- Speed: on macOS the CPU FFTs (the source spectra that choose the DFT decimation and the
  auralisation's convolution) run on vDSP from Apple's Accelerate framework, 7 to 21 times
  faster than the portable transform on an Apple M3 Pro; auralising a 30 s recording takes 0.42 s instead of
  2.1 s. Other systems keep the portable transform, now with its twiddle factors computed once
  per stage (same results, bit for bit). The CMake option `HEM_ACCELERATE` turns it off.
- Speed: the far-field ([IEEE Std 145-2025](docs/standards.md#far-field)) CSV ([RFC 4180](docs/standards.md#csv)) export (`farfield.csv` of `hem-cli run`, the MCP ([MCP 2026-07-28](docs/standards.md#mcp)) `far_field` tool's
  `file`, `hem_solver_write_far_field_csv`) transforms all directions of a frequency at once as complex
  matrix products (`cblas_zgemm` from Accelerate on macOS, a plain loop elsewhere): 5.5 times
  faster for an eight-frequency sphere scene on an Apple M3 Pro (2.5 s to 0.46 s); the values
  agree with the one-direction transform to about 1e-13.
- Heat on the GPU: the temperatures stay on the GPU between steps and come back only when
  something reads them (a coupling, a view, a probe, the energy budget, a checkpoint), and
  explicit steps are queued on the GPU without waiting for each other; the source power and
  the explicit stable step are no longer worked out again in every step. Results are the same
  bits ([docs/physics/heat.md](docs/physics/heat.md#cpu-and-gpu)).
- A run goes on at full speed while HEM's window is covered, on another Space or minimised:
  the loop no longer waits 16 ms each turn while the solver runs at auto speed. On an M3 Pro
  with the window minimised the demo scene ran 3.7 times as many steps a second
  ([DESIGN.md](DESIGN.md#motion), "A hidden window").
- Auto speed times the solver's steps alone (one turn in 16) instead of from their
  submission, which counted the frame drawn before them, and keeps the fraction of its
  smoothing: it no longer holds a run at one step a frame when the frame's drawing is slow
  ([DESIGN.md](DESIGN.md#motion), "Auto speed").

### Fixed

- Windows: a path with characters outside the legacy code page (a Chinese folder name, an
  emoji) given on the command line, as Explorer does for a double-clicked `.hem` file, arrived
  as question marks and did not open. `hem`, `hem-cli` and `hem-mcp` now read the command line
  in UTF-16 ([RFC 2781](docs/standards.md#utf-16)) and convert it to UTF-8, carry a manifest
  that makes UTF-8 their process code page ([Microsoft UTF-8 code page](docs/standards.md#utf8-code-page);
  Windows 10 version 1903 or later), and a second launch hands its path to the running HEM in
  UTF-16. Tests `unit.cmdline_utf8` and non-ASCII paths in `gui.open_document`.
- Scenes: a material name in a script of two to four bytes per character (Chinese, Cyrillic,
  an emoji) that was longer than a name holds was cut inside a character, so the scene was
  saved with bytes that are not UTF-8 ([RFC 3629](docs/standards.md#utf-8)), objects could no
  longer find their material, and two long names that differ only at their ends were saved as
  the same name and the file did not load again. Names are now cut between characters (also
  object, source, probe, monitor, port, species and scene names, and the names of duplicated
  items), references to a material or a species are cut the same way, names that are equal
  once cut are reported as duplicates on load, and a scene file that is not UTF-8 is refused
  with the offset of the first bad byte instead of being read and written back damaged
  (docs/scene-format.md). Test `unit.scene` (`test_utf8`) and `unit.review`.
- The view switch over the viewport (Slice, 3D, Far field ([IEEE Std
  145-2025](docs/standards.md#far-field)), S-parameters ([Kurokawa
  1965](docs/standards.md#s-parameters)), Photons, Sound, Flow, Structures) no longer shortens
  its names to "Far", "S-par.", "Phot." and "Struct." when the view is narrow: each tab is as
  wide as its name, the eight fit one row at the default window size (1x and Retina), and a
  narrower view wraps them into two rows of four (DESIGN.md, "Results views"). Test
  `gui.view_tabs`; `hidpi_layout.py` and `hidpi_mac.py` check the names too.

## [1.11.0] - 2026-12-18

### Added

- Structural mechanics, part 1: the `struct` world module solves elastic waves on the
  staggered velocity-stress grid ([Virieux 1986](docs/standards.md#velocity-stress)) (seismic
  waves in the ground, ultrasound in parts, vibration): every solid the scene paints on its grid,
  void elsewhere (free surfaces with no meshing), free, fixed, symmetry and CPML ([Roden and Gedney 2000](docs/standards.md#cpml),
  [Komatitsch and Martin 2007](docs/standards.md#elastic-cpml)) faces, constant-Q attenuation
  from the materials' loss factors by standard linear solids
  ([Emmerich and Korn 1987](docs/standards.md#constant-q)), point forces, explosions, moment
  tensors, transducers and plane waves with the shared signals, receivers recording velocity
  and displacement, an energy budget exact to round-off, checkpoints bit for bit, and the same
  scheme on the GPU in single precision. It publishes `u`, `v`, `stress` and `von_mises`, so
  deformation reaches every other module through a coupling. Validated in CI against
  [Lamb's problem](docs/standards.md#lamb-problem) (a wavenumber-integral reference, elastic
  and Q = 50), plane P waves (speed and attenuation) and the constant-Q fit
  (docs/physics/structures.md). Examples: a buried explosion under a sediment basin and
  ultrasonic testing of a steel block with a flaw.
- Structural mechanics, part 2: the `struct` module's `static` and `modal` analyses. Statics
  by voxel finite elements on the scene's own cells (bricks with
  [incompatible modes](docs/standards.md#incompatible-modes), so they bend exactly) solved
  matrix-free by conjugate gradients on the CPU and the GPU: fixed and symmetry faces, held
  objects, point forces, pressures and tractions, self-weight (standard or the environment's
  gravity), and thermal expansion from a coupled temperature (`heat.T`), solved again whenever
  it changes, with an exact energy bookkeeping of the loads' and the expansion's work; a new
  `yield_ratio` field. Modal analysis by [subspace iteration](docs/standards.md#subspace-iteration)
  gives the lowest natural frequencies, mode shapes, participation factors and effective masses.
  Validated against Timoshenko beam theory (a cantilever), [Leissa 1969](docs/standards.md#beam-plate-theory)
  (clamped plate modes), the thermal expansion of a bar, self-weight, and a heated cantilever
  bent by a heat module through a coupling.
- App: the **Structures** view (View ▸ Structures, `--view structures`) shows the `struct`
  module's results on a plane of cells: the displacement or a component, the von Mises stress,
  a stress component or the yield ratio, with a colour bar in its unit, on the deformed shape
  with an automatic or typed magnification over the undeformed plane; a side bar with the
  module's report (analysis, energy, steps or solves, the largest displacement and von Mises
  stress) and a modal analysis's natural frequencies; a **Mode** picker that sets the scene's
  `mode_shown`, so the mode shown is undone like any edit and the module redraws it without
  solving again (`sm_module_show_mode`); a plane export (`_struct.csv`). Every control is in
  the accessibility tree and the same settings are on the agent link (`app_control` view
  `struct_quantity`, `struct_axis`, `struct_position`, `struct_range`, `struct_deformed`,
  `struct_magnification`, `struct_mode`; `view.structures` in the state; `window_open` mode
  `structures`). Examples: a steel bracket with a hole under a tip load, and the modes of a
  clamped plate.
- Structures in the CLI and over MCP: the `struct.setup` operator (one undo step: a
  structures module on an object or region, with `temperature_from` coupling `heat.T` in for
  thermal stress), the [MCP 2026-07-28](docs/standards.md#mcp) tools `struct_setup`, `struct_report`, `struct_series`,
  `struct_slice` and `struct_modes` (paged, with modal frequencies, participation factors and
  effective masses, and the mode shown), and `hem-cli world` flags `--struct KEY=VALUE`,
  `--st-device` and `--st-probes FILE.csv` with a report after the run. Examples: a steel
  bracket bolted to a wall under load and self-weight, and its natural frequencies.
- Rigid-body dynamics: the `rigid` world module moves scene objects as rigid bodies, with
  mass, centre of mass and inertia from their shape and density (exact for boxes, spheres and
  cylinders, summed over the region's cells for meshes, or given), fixed and kinematic bodies,
  gravity from the environment, a [velocity Verlet](docs/standards.md#rattle) step with the
  rotation by the [DLM splitting](docs/standards.md#rigid-splitting) (angular momentum kept
  exactly), ball and hinge joints held at every step, contacts against a ground plane and
  between spheres, boxes and cylinders with a
  [coefficient of restitution](docs/standards.md#rigid-contact) and Coulomb friction, and
  forces and torques from a force density (N/m³) another module couples in. It publishes
  `body_id` and `velocity` on its region's cells, records each body's motion and energy, keeps an
  energy budget and checkpoints bit for bit; every option is in the shared schema
  (`module.rigid`, `rigid.body`, `rigid.joint`), and the MCP ([MCP 2026-07-28](docs/standards.md#mcp)) tools `rigid_report` and
  `rigid_series` give the bodies, joints, energy budget and each body's motion. Validated in CI against a projectile's
  parabola, a hinged and a ball-jointed pendulum (small-amplitude period and the
  [complete elliptic integral](docs/standards.md#elliptic-integrals)), free tops (the
  [Dzhanibekov](docs/standards.md#tennis-racket) flip, a symmetric top's precession), bounce
  heights, sliding friction, a resting stack and colliding spheres (docs/physics/rigid.md).
  Example: `examples/world/rigid_playground.json`.
- Shared numerics: matrix-free preconditioned conjugate gradients for operators a module
  supplies, on the CPU (`numerics/krylov.h`) and the GPU (`hem_gpu_pcg_*`).
- Materials v2 mechanical group: `loss_factor` and `shear_loss_factor` (damping `1/Q`); the
  library gains `structural_steel` (Eurocode ([EN 1993-1-1:2005](docs/standards.md#eurocodes))
  design values), mechanical properties of glass and concrete, and loss factors, every value
  with its source.

### Changed

- Glass does not sample glass: the panels of the window's own layer blur what is under the
  layer (the field, the 3D view, the background), not the glass panel beside them, as Apple's
  materials do; menus, sheets and other floating layers still blur everything under them. The
  whole layer then shares one copy of the frame: on an M3 Pro at Retina resolution the demo
  scene's frame took about half the time ([DESIGN.md](DESIGN.md#how-hem-draws-glass), "Glass
  does not sample glass").
- Glass containers whose blurs read nothing drawn by the ones before them are blurred together
  from one copy of the frame, in one pass per step instead of one per container: the same
  picture to the bit, with fewer passes. On an M3 Pro at Retina resolution the demo scene's
  frame took about a third less GPU time ([DESIGN.md](DESIGN.md#how-hem-draws-glass)).
- The source signals (pulses, tones, sweeps, noise, WAV ([RIFF WAVE 1991](docs/standards.md#wav))) move from the acoustics module to the
  shared numerics (`src/numerics/signal.c`), so every wave module uses the same ones.

## [1.10.0] - 2026-12-17

### Added

- Validation report: fluid cases (`hem-cli validate --case fluid.`, the app's Validation report
  and MCP ([MCP 2026-07-28](docs/standards.md#mcp)) `validation_run`): Sod's shock tube against the exact Riemann solution
  ([Toro 2009](docs/standards.md#compressible-flow)) at the quick level, and at the full
  (nightly) level the lid-driven cavity by projection against Ghia et al. (1982) with its grid
  convergence index and E against u_val
  ([ASME V&V 20-2009 (R2021)](docs/standards.md#vv-20)), and natural convection against de Vahl Davis (1983);
  each on the CPU or, with `--gpu`, the GPU.

- Fluid: `solver: compressible` (Phase 4.3), the compressible Euler and Navier-Stokes
  equations of an ideal gas by finite volumes: MUSCL with van Leer, minmod or MC limiters, or
  WENO5 reconstruction; HLLC, HLL or Rusanov fluxes; SSP Runge-Kutta of third or second order
  on a step from the waves ([Toro 2009](docs/standards.md#compressible-flow)). The gas comes from
  the thermodynamics library (the environment's mixture or an ideal-gas material); walls,
  symmetry faces, subsonic and supersonic inlets and outlets, moving and heated walls, coupled
  walls, bodies, forces, probes, planes, scalars, sources and checkpoints as for the other
  solvers; new options `equations`, `reconstruction`, `limiter`, `riemann`,
  `time_integration`, `pressure` in `initial`; a `name.mach` field, a Mach number quantity in
  the Flow view and a `compressible` block in `fluid_report`. It runs on the CPU (double
  precision) and on the GPU (single precision, the same dimensionless algorithm; `gpu.fluid_comp`
  checks it against the CPU, Sod on the GPU, conservation and checkpoints). Validated in
  `unit.fluid_comp`:
  Sod's shock tube against the exact Riemann solution, observed orders of MUSCL and WENO5, the
  speed of sound in air against the thermodynamics library, compressible Couette flow and
  conservation to 1e-12. Examples `examples/world/fluid_shock_tube.json` and
  `fluid_blast.json`. Requirements REQ-FLD-005 and REQ-FLD-006.

- Numerics: multigrid-preconditioned conjugate gradients for masked variable-coefficient
  7-point operators (`hem_stencil7_mgpcg`, `hem_gpu_stencil_mgpcg`): coarse levels by Galerkin
  aggregation, so bodies and holes are masked exactly on every level; singular (pure Neumann)
  operators solved orthogonally to the constants; the GPU runs the CPU's levels and cycle with
  every scalar on the GPU. The projection solver's pressure uses it (it was its own copy).
- Fluid: the projection solver runs on the GPU (`device: gpu`, or `auto` from 32768 cells),
  kernel for kernel the CPU reference, with heat, scalars, records and checkpoints; the
  pressure is solved as a correction of the step before's. `gpu.fluid_proj` checks it against
  the CPU, the cavity against Ghia et al. (1982) and natural convection at Ra 1e5 against
  de Vahl Davis (1983) on the GPU, and checkpoints bit for bit (REQ-FLD-004).
- Fluid: the projection solver (`solver: projection`, Phase 4.2) carries heat and passive
  scalars by finite volumes, with Boussinesq buoyancy from the environment's gravity, the same
  wall, inlet and outlet conditions, sources, initial conditions and coupled walls (conjugate
  heat transfer with a heat module) as the lattice Boltzmann solver; each face's flux leaves
  one cell and enters the next, so heat and scalars are conserved to round-off. New option
  `advection` (`van_leer`, limited and bounded, or `central`); the time step keeps the
  explicit diffusion limit of the largest diffusivity. Validated per
  [ASME V&V 20-2009 (R2021)](docs/standards.md#vv-20) (terms:
  [ASME VVUQ 1-2022](docs/standards.md#vv-terminology)) in `unit.fluid_proj_heat`: plane
  Couette flow, conduction, a puff's moments and bounds, sources, natural convection against
  de Vahl Davis (1983) at Ra 1e3 and 1e4 (on Mars), the lattice Boltzmann solver on the same
  cavity, a copper plate in a heat module heating the cavity, flow past a cylinder at Re 100
  (Strouhal number and drag) and checkpoints bit for bit. Each fluid region picks its solver:
  `examples/world/fluid_convection_two_solvers.json` runs both side by side
  (`unit.cli_fluid_two_solvers`). Requirements REQ-FLD-001 to REQ-FLD-003.
- The timeline gets a loop and markers. I and O set the loop's in and out point at the frame
  on screen (Shift clears them); playback then goes round the loop. M adds a marker and
  Shift+M removes it; Up and Down go to the previous and next one. On the track the loop is
  the track twice as thick between two white ticks and a marker is a white diamond above it,
  so shape, not colour, tells them apart ([WCAG 2.2](docs/standards.md#wcag) 1.4.1). Every
  command is in the bar's new **Loop and markers** button (keyboard and screen-reader
  reachable), the timeline's context menu, Simulation > Loop and markers and Go to marker, and
  the command palette. MCP ([MCP 2026-07-28](docs/standards.md#mcp)) `timeline_seek` takes
  `loop_in`, `loop_out`, `clear_loop`, `add_marker`, `remove_marker`, `clear_markers` and
  `marker`, and the state reports `timeline.loop` and `timeline.markers`. New tests
  `unit.timeline_marks` and `gui.smoke_timeline_row_marks`.
- The welcome screen sits on glass over a bright, slow background: three soft lights drifting
  on 32, 40 and 36 s cycles and two faint ripples on a 20 s cycle, as in the approved
  mock-ups. Nothing flashes ([WCAG 2.2](docs/standards.md#wcag) 2.3.1: no point changes by a
  tenth of its luminance within a third of a second), and the page's adaptive glass tint keeps
  its text at 4.5:1 over every frame (1.4.3); `unit.welcome_bg` checks both. It holds still
  under Reduce Motion, while HEM's window is in the background, with glass drawn solid, or when
  paused with the page's **Pause background** button (2.2.2), Settings > Appearance > Moving
  welcome background, or MCP ([MCP 2026-07-28](docs/standards.md#mcp)) `app_control` view
  `welcome_motion`; the state's `view.welcome_background` says `moving`, `still` or `hidden`.
  While it is the only thing moving, the app draws 15 frames a second and no more, and goes
  idle as before once it is still. New tests `gui.smoke_start_glass`,
  `gui.smoke_start_reduced`, `gui.idle_welcome` and `gui.idle_welcome_reduced`.
- The `.hem` project container (Phase 11b, first part): a versioned header, chunks compressed
  with Zstandard ([RFC 8878](docs/standards.md#zstd)) and checked by SHA-256
  ([FIPS 180-4](docs/standards.md#sha2)), binary32 ([IEEE 754-2019](docs/standards.md#ieee-754))
  arrays byte-shuffled before compression, and a JSON ([RFC 8259](docs/standards.md#json))
  manifest found from a fixed trailer, so a large file opens without reading its chunks. The
  reader treats every file as untrusted (size and count limits, every offset, name and digest
  checked, non-finite values refused) and says which format and HEM a newer file needs; the
  writer saves through a `.part` file that is flushed, read back and checked before it
  replaces the target. Specified in [docs/hem-format.md](docs/hem-format.md) with the media
  type `application/vnd.harcorp.hem` ([RFC 6838](docs/standards.md#media-types)); tested by
  `unit.hemfile` and the new `hemfile` fuzz target. Zstandard 1.6.0 (BSD-3-Clause) joins the
  pinned dependencies.
- Projects: File > Save and Save as… (Cmd/Ctrl+S, Cmd/Ctrl+Shift+S) write a `.hem` project
  with the scene and its materials, the view settings (view, slice, 3D camera, volume, run
  speed, particles, Flow and Sound views, selection, hidden objects) and the workspace layout
  (columns, panels, focus, view and panel windows); File > Open… takes a project or a scene
  file, and a project reopens as it was left. A scene opened from `.json` is still saved to
  its own file by Save, and File > Export > Scene (.json)… writes the scene alone. The same
  in `hem-cli project save | info | export-scene` (and `run`, `sparams` and `world` take a
  project) and in MCP ([MCP 2026-07-28](docs/standards.md#mcp)) `project_save`,
  `project_open` and `project_info` (`scene_open` opens projects too; on the app's scene
  they act through the app, also as `app_control` actions). The parameters of Save and Open
  are the option sets `op.project.save` and `op.project.open`, from which MCP's input
  schemas are now made, and a project's settings and layout are checked against
  `project.settings` and `project.layout`. New tests `unit.project`, `unit.project_app` and
  `unit.cli_project`.
- Resume a run bit for bit: a project keeps the run's state (Save's `run`, on by default),
  losslessly; opening it brings the run back paused where it stopped, and it then goes on
  exactly as a run that never stopped. This covers the time-domain solver on the CPU, the GPU
  and several GPUs (fields, absorbing layers, plane waves, dispersive materials, ports,
  monitors, probes, charged particles and their random-number state) and every world module
  (em, heat, acoustics, fluid, particles, source, relaxation). `hem-cli run --stop-at K
  --save-project F.hem` and `run F.hem --resume`, `hem-cli world --save-project / --resume`,
  and MCP ([MCP 2026-07-28](docs/standards.md#mcp)) `project_save` with `job` or `world` and
  `project_open` with mode `resume` (a paused job for `job_continue`, an open world). A
  changed scene, another backend or a part that does not fit is refused with the reason.
  New tests `unit.resume`, `gpu.resume` and `unit.cli_resume` run N steps against K, save,
  reopen and N - K, and compare bit for bit.
- Replay without running again: a project keeps the run's recording (the timeline's frames,
  all six field components on the recorded plane, and every probe). Opening it loads the
  recording into the timeline; MCP `project_open` mode `replay` plays it. Recordings are
  exact by default; Settings > Projects (and `project_save`'s `recording_error_e` and
  `recording_error_h`) can keep them within an absolute error bound per field, stored with
  every frame (the container's new `quant` filter) and shown above the colour bar, in MCP
  answers and in exported files; never for the run or the probes. New: Settings >
  Projects (keep the run, keep the recording, recording precision), MCP
  `project_recording`, and `hem-cli project export-recording` (PNG ([PNG 3rd ed. (W3C 2025)](docs/standards.md#png)) or CSV ([RFC 4180](docs/standards.md#csv)) frames, probes,
  recording.json). Tests `unit.project`, `unit.hemfile` (bounded round trip) and
  `unit.cli_export_recording`.
- Autosave and crash recovery: Settings > Projects > Autosave (off, or every 1 to 15
  minutes; 5 by default) keeps a copy of changed work, its run included, in the recovery
  folder, one per running HEM beside a lock with its process id. After a session that did
  not close, the next start asks "Recover unsaved work?" (Recover, Discard, Not now); the
  recovered work is unsaved and belongs to its own file. MCP
  ([MCP 2026-07-28](docs/standards.md#mcp)) `project_autosave` and `project_recovery` (app
  link), `app_control` actions `autosave` and `recovery`, and `hem-cli run --autosave MIN`
  (the project is saved as the run goes). Tests `unit.recovery` and `unit.cli_resume`.
- The welcome screen's recent projects say what each is, read from its manifest alone: its
  title and its run's state ("Not run", "Paused at step 400 of 1000", "Done", "Failed: …"),
  and offer one click back into it: Resume (the run goes on), Replay (the recording plays)
  and Open, each named with the project's title for screen readers. MCP `project_recent` (app
  link) and the `app_control` action `recent` list the same, with the actions each offers.
- Recording outside the app: `hem-cli run --record x|y|z:POS[:FRAMES]` (with
  `--record-error-e`, `--record-error-h`) and MCP `run`'s `record` keep a field plane in the
  project they save; each frame is compressed on a worker thread while the run goes on.
- The recording budget before a run: frames, plane, GPU memory and about the saved size,
  under Run above the pre-run checks.
- Portable projects: mesh files are embedded in the project by default (Settings > Projects >
  Mesh files, `project_save`'s `meshes`, `hem-cli project save --reference-meshes` to name
  their paths instead), written on opening to a cache under their SHA-256 digest; the scene's
  digest names each mesh by its contents, so a project moved to another machine still
  resumes its run.

### Changed

- Glass is much cheaper on software rasterizers (lavapipe, WARP): each container's blur passes
  are drawn only over the texels it reaches instead of the whole frame at every level, giving
  the same texels inside it (`unit.glass_region`), and the UI shader keeps each primitive's
  code short. The screenshots are unchanged.
- Every colour, radius, size, stroke width, opacity and type size the app draws is now a
  design token named for its role (PLAN.md Phase 12c item 3): about 1 000 numbers in
  `src/app` became tokens of the Harc scales or of the new `src/app/theme_roles.h` (sheet,
  card, plot, bar and column sizes, `HEM_UI_STROKE_*`, `HEM_A_*` opacities, the plots' and the
  3D view's data colours), with their values unchanged, so no pixel moves. The token check
  `unit.ui_tokens` (`tests/lint/ui_tokens.py`) is now a gate with no baseline: a colour,
  size, radius, stroke, opacity or type size written as a number in `src/app` fails it, as
  does a float `#define` in a source file, and `unit.ui_tokens_self_test` checks the check.
  Presentation follows [ISO 9241-112:2025](docs/standards.md#iso-9241-112) and
  [ISO 9241-125:2017](docs/standards.md#iso-9241-125).
- CI: the ClusterFuzzLite build image (`.clusterfuzzlite/Dockerfile`) moves to the current
  OSS-Fuzz base builder, still pinned by its SHA-256 digest.

### Fixed

- GPU solver: the heat charged particles carry into metal is summed in 64-bit fixed point with
  integer atomics (it was a float added by compare-and-swap, whose result depended on the
  order threads arrived in), so a run with particles heating a wall repeats and resumes bit for
  bit; the resume test found it.

## [1.9.0] - 2026-12-16

### Added

- The timeline row gains previous and next frame buttons around Play (now the white primary),
  **Go to** with a typed step, and **Speed** (0.25x, 1x, 4x, 16x, 30 fps, 60 fps); Shift with
  Left and Right steps ten frames, and J, K and L step back, pause and play. MCP ([MCP 2026-07-28](docs/standards.md#mcp))
  `timeline_seek` takes `step`, `speed` and `play`.
- Settings > Appearance: interface size, glass (Auto, On, Off), glass transparency (a slider
  that only biases the adaptive tint, never under 4.5:1), increase contrast, reduce motion and
  the refraction bend, with a live preview of glass over a sample gradient. Each is saved in the
  prefs, is a named control for screen readers and is read and set over MCP
  ([MCP 2026-07-28](docs/standards.md#mcp)): `glass_transparency` and `refraction_bend` join
  the `app_control` view action. The glass and motion settings move here from Display, and
  the interface size from General.
- Adaptive glass tint: each frame the glass renderer reads the brightest backdrop under every
  container (the largest channel of its blurred backdrop, never a mean) and takes the lightest
  black tint, from Harc's 60 % to 82 %, that keeps label and label-2 text at 4.5:1
  ([WCAG 2.2](docs/standards.md#wcag) 1.4.3) over it. More tint comes at once; less eases in
  over about 150 ms, at once under Reduce Motion. `unit.contrast` proves the tint over every
  backdrop; new screenshots `smoke_glass_field`, `smoke_glass_3d` and `smoke_glass_dark`.
- Adaptive size: text and controls are sized for the screen. Auto (the new default) starts
  from the system's display scale and fine-tunes it within -20 % and +25 % so the body text's
  capitals are about 21 minutes of arc tall at 600 mm
  ([ISO 9241-303:2011](docs/standards.md#iso-9241-303)), from the monitor's physical size,
  and keeps the system's scale when the monitor reports none or an implausible one. A chosen
  size now runs from 75 % to 200 %; whichever, the capital stays at 16 minutes of arc or more
  and a row at the 24 CSS px target size or more ([WCAG 2.2](docs/standards.md#wcag) 2.5.8).
  Moving the window to another monitor re-sizes it. Cmd/Ctrl+0 goes back to Auto; the MCP
  ([MCP 2026-07-28](docs/standards.md#mcp)) view action takes `interface_size_auto` and
  reports `view.display_size`. The layout follows the window's width with hysteresis:
  compact windows close the side columns to drawers, wide ones put Simulation beside Probes.
  `HEM_SCREEN` simulates a monitor; new tests `unit.ui_scale`, `gui.smoke_screen_*` and
  `gui.a11y_size_*` (13 in laptop, 24, 27 and 32 in displays); requirements REQ-UI-008 and
  REQ-UI-009. Prefs that had the old default 100 % read as Auto.

- Components in the Harc Design System's form
  ([Harc Design System](docs/standards.md#harc-design)): destructive buttons (Reset, Delete,
  Don't save, Cancel sweep, Stop) are red-filled `#D70015` with white text from the start
  (5.38:1); the selected scene-tree row and the selected segment are white with black text,
  so a selection is a fill change, never a colour alone
  ([WCAG 2.2](docs/standards.md#wcag) 1.4.1, 1.4.11); status tags and notes show a mark next
  to their words (a red disc with a cross for errors, an orange triangle for warnings, a
  white check mark for OK and ready); links are white and underlined; a setting that is on
  in the command palette shows a white check mark. Switches and segmented controls move on
  Harc's spring (0.28 s, cubic-bezier(.32,.72,0,1)); under Reduce Motion every change is
  instant and the running status stops pulsing.

- Glass: menus, context menus, sheets, dialogs, combo lists and the view tabs over the
  viewport are glass, the Harc Design System's material
  ([Harc Design System](docs/standards.md#harc-design)): the backdrop blurred (12 px over
  static chrome, with a refraction bend inside the edge; 28 px and no bend over the live field
  or 3D view), tinted 82 % black and lifted by a 10 % white fill, with no rim, edge or
  outline. Floating layers get Harc's two-layer drop shadow. Text on glass keeps to label and
  label-2, so it stays 4.5:1 over any backdrop ([WCAG 2.2](docs/standards.md#wcag) 1.4.3);
  dimmer text steps up and status colours get a solid patch. The system's Reduce
  Transparency and Increase Contrast make glass solid, and Reduce Motion removes the bend
  ([EN 301 549 V4.1.1](docs/standards.md#en-301-549) clause 11.7), read on macOS, Windows
  and Linux (GNOME). Settings > Appearance has each as follow the system, on or off, the MCP
  ([MCP 2026-07-28](docs/standards.md#mcp)) `app_control` view action reads and sets them,
  and `--reduce-transparency`, `--increase-contrast` and `--reduce-motion` force one for a
  run. Every glass size (blur, bend, shadow, patches) scales with the display and the
  interface size, and combo lists stay inside the window. New tests:
  `gui.smoke_menu_solid`, `gui.smoke_about_solid`, menus, Settings and About at 1024 × 640 and
  at 1920 × 1080 at 1x and 2x (`gui.smoke_*_small`, `_fhd`, `_fhd2x`), Settings at 200 % text,
  and the keyboard walk at those sizes (`gui.a11y_small`, `_fhd`, `_fhd2x`, `_small_200`); new
  requirements REQ-UI-006 (no rims) and REQ-UI-007 (glass follows the display settings).

### Changed

- No corner is rounder than 8 px at 1x (scaled with the interface size): panels, glass, menus,
  sheets and dialogs drop from 12 px to 8 px, and a circle larger than that, such as a big
  slider knob, is drawn as a square with 8 px corners. Only status dots and small round marks
  stay round. A user exception to the Harc design system's 12 px radii, held by the tokens,
  the renderer and a new lint (`unit.radius_cap`).
- Switches, slider handles, round buttons, icons and every other shape are drawn as exact vector
  shapes: each is one quad whose shader works out its edge from the shape's distance, so
  nothing shows facets at large sizes on high-density screens. Text keeps its glyph atlas.
  Icons are vector paths at any size. The glass has the same corners as the shapes on it.
- The view fills the window, and the header, the side columns and the log float over it as
  live glass, as the timeline does. Fit, the axis views, the first view and the slice frame
  the part the panels leave clear, so nothing starts under a panel; input over a panel goes to
  it and anywhere else to the view. The probe plot keeps its solid well. Glass Off, Increase
  Contrast and Reduce Transparency draw the panels solid. A coloured value on glass (a probe's
  reading) sits wholly in its solid box, the box's edge on the chart's, and the probe plot's
  grid and traces keep inside its rounded corners. The welcome screen has no header
  bar: its brand line and controls sit on the page.
- Interface size: 100 % is again the size the system gives apps, exactly HEM 1.8's, and the
  default; the size is a slider from 75 % to 200 % in 5 % steps with its value shown
  ([WCAG 2.2](docs/standards.md#wcag) 1.4.4), and Cmd/Ctrl+= and - move it 5 % and Cmd/Ctrl+0
  goes back to 100 %. While the slider is dragged the layout follows at once and the fonts are
  baked again on release. Sizing text from the monitor's physical size is now an option,
  "Comfortable for this screen", off by default (MCP `interface_size_comfortable` in place of
  `interface_size_auto`). A size the screen can't fit is held at the largest that fits: the
  slider ends there and the setting, the notice and the log say so. Sizes under the physical
  floor are no longer raised to it outside the comfortable mode, so 75 %, 100 % and 125 % are
  three sizes on a high-density laptop too. After the slider was dragged, every control in the Settings sheet stopped
  answering until it was closed and opened again (the size's notice left the sheet read-only);
  the sheet now always takes the input, and Cmd/Ctrl + and - work with it open.
- Timeline: one glass row on the 4 px grid, everything centred on it: Play, the scrubber (the
  remaining width), then the step and the time right-aligned in fixed monospace widths so
  the digits don't jitter, then Live; 8 px within a group and 16 px between groups. The
  scrubber has one 4 px track with the played part in white. The colour bar beside it is
  centred on the same row. A narrow row drops the step, then the time, before anything
  overlaps. New close-up screenshots `smoke_timeline_row`, `_review` and `_narrow`.
- Smoother Slice slider during a run: while a control is dragged, the solver keeps to 4 ms of
  steps per frame at its measured rate, so the frame stays near 16 ms (the results are the
  same; only the pace changes, and it comes back on release), and the slice follows the slider
  in the same frame instead of the next. `gui.slice_drag` times a scripted drag during a run
  and fails when the drag's 95th-percentile frame time is over 33 ms and 1.5 times the
  undisturbed run's.
- Combos: the large solid triangle at the end of every combo (Field, Colour map, the interface
  size, Insert and the others) is a small chevron in label-2, the size of the panel headers'
  chevrons and scaled with the interface (6.62:1 on the control fill,
  [WCAG 2.2](docs/standards.md#wcag) 1.4.11); the Insert list is glass like the other combo
  lists.
- Design: the app now draws with the Harc Design System tokens
  ([Harc Design System](docs/standards.md#harc-design)). `src/app/theme_tokens.h` is generated
  from `docs/design/harc-tokens.json` by `tools/design_tokens.py`, and CI checks it is in
  step and recomputes every contrast number in the map. The chrome is monochrome: neutral
  greys (`#0B0B0D`, `#15151A`, `#1C1C1F`), white text at three levels, a white primary
  button with black text and white selected tabs; warnings are orange `#FF9F0A` and errors red
  `#FF453A`; there is no green. Text and value fields and switch, slider and progress tracks
  are a 40 % white fill (3:1 against the panel, WCAG ([WCAG 2.2](docs/standards.md#wcag))
  1.4.11) with no rim. Controls have 8 px corners, panels, menus and dialogs 12 px. The focus
  ring is 3 px of 70 % white, 2 px outside the control. Menus, sheets and dialogs are the
  solid raised surface with no outline, and the menu separators, the About sheet's rule and
  the colour bars' frames are gone. `unit.contrast` checks every text, surface and non-text
  pair of the map, including glass over a white backdrop; `unit.colormap_cvd` checks the
  white, orange and red semantic set; the new `unit.no_rims` fails a rim, border or outline
  on glass, switches or controls.
- Design (planned): HEM's interface is to move to the company's house design system, the
  Harc Design System ([Harc Design System](docs/standards.md#harc-design)), in the approved
  18-point form. This change documents the target only; the app still draws with the current
  values. `docs/design/harc-tokens.json` (schema 2) maps every Harc token HEM uses to its HEM
  token, with the current and new values, the value drawn, a decision (`harc`,
  `harc-adjusted`, `hem-kept` or `retired`), its reason and standard, and every contrast
  check ([WCAG 2.2](docs/standards.md#wcag)) for every text and surface pair, including glass
  over a white backdrop. The chrome becomes monochrome (white primary with black text, no
  green), status colours are red and orange only, always with an icon and words, links are
  white and underlined, and nothing has a rim or border: a 3:1 boundary is a solid fill.
  DESIGN.md's "Harc Design System (planned)" section gives the rules, the glass material and
  its five rules, the OS preference fallbacks
  ([EN 301 549 V4.1.1](docs/standards.md#en-301-549) clause 11.7) and the contrast tables.
  The standards registry gains the Harc Design System entry.

### Fixed

- After a run, the playback bar no longer disappears when the slice shows another plane than
  the recorded one: it is shown whenever there is a recording, in the slice and the 3D view, and
  offers **Recorded plane** (also Simulation > Show recorded plane and MCP `timeline_seek`
  `recorded_plane`) to go back to it.
- The 3D view's bar no longer runs over the Simulation panel when the view is narrow: it is
  clipped to the view, moves Fit and X, Y, Z into a More menu when short of room, then shows
  its switches without their words (names and tooltips kept). The accessibility walk now fails
  if any control reaches out of its own area.
- The 3D view's bar (X-ray, Slice, the volume, Fit, X, Y, Z) is on adaptive glass, so its
  labels stay readable over a bright plate close up.
- The 3D view's navigation hint no longer runs over the volume's colour-bar labels: the colour
  bar sits in the timeline's band as on the slice, and the hint line is gone, so the view keeps
  that space; the gestures are in Help > Keyboard shortcuts and the command palette, under
  Navigate. A GUI check fails if two labels on the 3D view overlap.

## [1.8.4] - 2026-12-16

### Added

- Tests on high-density displays. CI now checks the layout of the main window, the welcome
  screen and the Settings sheet on a 2x Wayland display (Weston nested in Xvfb), on X11 at 200 %
  and 150 % and on Windows at 150 % and 175 % (the most a CI runner's display allows): the framebuffer matches the window size and
  scale, the interface takes the display's scale, and nothing lies outside the window.
  `hem --layout-out` also reports the platform, the window size, the content scale, the
  display's work area and, on macOS, the window's backing scale and the layer's
  `contentsScale`. `tests/gui/hidpi_mac.py` checks that those two agree; it runs on macOS
  CI and by hand on a Retina Mac before each release, which would have caught the 1.8.2
  regression.

### Fixed

- App: a run no longer pauses while a menu of the menu bar is open, a window is moved or an
  open or save panel is up (while a window's edge is dragged it still waits, so the picture
  follows the edge). The system runs its own event loop then, and
  the frame loop that steps the solver waited for it; a timer that loop runs too (macOS: a
  run-loop timer in the common modes; Windows: a window timer, acted on only inside those loops) now steps the solver and draws
  the frame while the loop is held. `gui.modal_run` holds the loop during a run (on macOS with
  the Simulation menu open) and checks the solver went on.

## [1.8.3] - 2026-12-15

### Fixed

- macOS: windows on a Retina display show at their real size again. 1.8.2 pinned each frame to
  the window's top left without telling the layer the display's pixel density, so the whole
  interface showed at double size and was cut off at the right and bottom. The window's
  CAMetalLayer now keeps `contentsScale` equal to the window's backing scale, also when the
  window moves between displays.

## [1.8.2] - 2026-12-15 [YANKED]

Withdrawn: on Retina displays the interface shows at double size and is cut off. Use 1.8.1 or
the next release.

### Fixed

- App: dragging a window's edge no longer squeezes or stretches the picture until the mouse
  is let go. On macOS and Windows the system runs its own event loop during the drag, so the
  frame loop drew nothing and macOS scaled the last frame to the new size. Every window now
  has GLFW's framebuffer-size and window-refresh callbacks, which configure the surface at
  the new framebuffer size and draw a whole frame at once: the UI and the view, laid out for
  that size. These frames never nest, never step the solver, and skip a minimised window.
  On macOS the Metal layer keeps old pixels at the top left instead of scaling them, and
  presents in step with the window's edge while it is dragged. Tests: `unit.live_resize`
  covers the rules. `gui.live_resize` drags the window through four sizes with the new
  `hem --resize-test`. It checks that every frame has the framebuffer's size, that no frame
  nests, and that the last frame's layout equals a fresh launch at that size (`--layout-out`,
  screenshots `smoke_resize_<W>x<H>.png`).

## [1.8.1] - 2026-12-15

### Fixed

- App: a scene with thousands of point sources (a Rodin coil of 2638) no longer garbles the
  slice view. The UI was drawn with 16-bit vertex indices, so once a frame passed 65 535
  vertices the indices wrapped and joined unrelated vertices into large stray triangles and
  stripes. It's now drawn with 32-bit indices. Each frame's `nk_convert` result is
  checked, and the vertex and index buffers are capped at the device's largest buffer. A
  frame that doesn't fit is drawn only as far as it fits, with one warning in the log, and
  never as garbage.
- App: the slice view draws sources and probes only on the plane or one cell from it.
  Those further off are faint dots with no name, at most one per few pixels. A marker's
  name is drawn only where it covers no other label, and the axis caption, header and
  colour bar always stay clear. With more than 40 markers on the plane there are no names,
  and the pointer readout names the marker under the pointer. Probe rings use 12 segments
  instead of 22, and all markers reach the GPU in one draw call. The 3D view already drew
  its markers as part of the scene's mesh with no names, and is unchanged. Tests:
  `gui.smoke_many_sources` opens the coil in 3D, switches to the slice and checks with
  the new `hem --draw-check` that no frame's draw data overflows and no labels overlap
  (screenshot `smoke_many_sources.png`); `unit.ui_drawdata` converts 2638 markers past
  65 535 vertices with every index in range.

## [1.8.0] - 2026-12-14

### Added

- MCP ([MCP 2026-07-28](docs/standards.md#mcp)): the whole app interface for agents, through
  its accessibility tree (the tree screen readers get through
  [AccessKit 0.24.0](docs/standards.md#accesskit)). On the app's agent link, `app_ui_tree`
  returns the tree as JSON ([RFC 8259](docs/standards.md#json)): every panel, sheet, menu and
  control with a stable id, role, name, value, description, states, actions and bounds in
  logical pixels, the same facts [WCAG 2.2](docs/standards.md#wcag) SC 4.1.2 asks for. It
  starts from any node or a named panel (`scene`, `simulation`, `log`, `menu`, `sheet`,
  `view`, ...) or a view window, filters to what is visible, focused, interactive or changed
  since a revision, and answers with a summary within stated caps that says how to page.
  `app_ui_act` clicks, focuses, sets a value, steps, opens, closes or scrolls to one node
  through the screen reader's own action path, and returns its new state; a stale id, a
  disabled control, a control behind an open dialog and anything while the app asks the user
  a question are refused with the reason. The resource `hem://ui/tree` tells subscribers when
  the tree changes (at most four times a second). The tree is built while an agent reads it,
  also with screen-reader support off, and not at all otherwise. A password-like field's
  value and the link's token are never returned. Docs: docs/mcp.md "The UI tree",
  docs/accessibility.md "The tree for agents", and the how-to guide "Drive the app through its
  UI tree". Tests: `unit.a11y_json`, `unit.mcp_ui`, `gui.agent_ui_tree` and
  `gui.agent_ui_tree_env`; the MCP fuzz target gains the new tools' argument shapes.
- App: the log scale's range field in the Simulation panel has a name for screen readers
  ("Log scale range").

### Changed

- Branding: HEM's Harcorp logo is now the HARCORP wordmark alone, with no INDUSTRIES line and
  no Harcorp symbol, in the welcome screen's header (16 px tall), the About sheet (24 px), the
  README banner and the social card (24 px after "POWERED BY"). The artwork's vector source,
  `assets/brand/harcorp_wordmark.svg`, is in the repository; `packaging/make_wordmark.py`
  rasterises it the same way on every machine, and CI fails if the committed images differ
  from it by a single pixel. HARCORP is as tall as before or taller, and screen readers name
  the image "Harcorp", the word it shows (WCAG 2.2 SC 2.5.3, Label in Name). The one-line
  and stacked INDUSTRIES lockups and the Harcorp symbol images are removed. The company's
  name stays "Harcorp Industries" in text: the credit line, the copyright, the window title,
  `--version`, the licence and the package metadata.
- Branding: the HARCORP wordmark is responsive in the app. The welcome header's wordmark
  grows with the window (16 logical px tall up to 1280 px wide, 20 from 1600); both places
  follow the display scale and the interface size, and are baked again at the exact pixel
  size whenever that changes. When room is short the padding shrinks first, and the wordmark
  never goes under 16 logical px: it is left out rather than clipped. `hem --brand-check`
  checks its size, room and overlap on the last frame, and CI runs it from the smallest
  window to 3840 × 2160, at 200 % and 300 % and at 200 % interface size (new `gui.brand_*`
  tests and the unit test `unit.brand_fit`).

### Fixed

- App (found by the UI tree's end-to-end test, `gui.agent_ui_tree`): a button, card or link that the pointer was not over was marked disabled for screen
  readers and ignored their press, and Space or Enter on it with the focus ring did nothing
  (Nuklear's "read-only" widget state only means the pointer is elsewhere). Only a disabled
  widget is disabled now, so a screen reader, the keyboard and `app_ui_act` can press any
  button, such as the Close button of Settings.

## [1.7.1] - 2026-12-14

### Added

- Docs: organised by reader need after Diátaxis ([Diátaxis](docs/standards.md#diataxis)):
  an index (`docs/README.md`), two tutorials (a first simulation in the app, a first agent
  session), and how-to guides (export S-parameters ([Kurokawa 1965](docs/standards.md#s-parameters)), run a world scene headless, verify a
  release). PLAN.md carries each requirement's ID where it comes from, and the
  traceability check now also fails when a requirement is missing from the plan.
- Fuzzing ([OpenSSF Scorecard](docs/standards.md#openssf-scorecard) Fuzzing check):
  ClusterFuzzLite runs libFuzzer targets for the parsers of outside input: scene documents,
  STL meshes, WAV ([RIFF WAVE 1991](docs/standards.md#wav)) files, world checkpoints,
  MCP ([MCP 2026-07-28](docs/standards.md#mcp)) messages
  ([JSON-RPC 2.0](docs/standards.md#json-rpc)) and number parsing. They run with
  AddressSanitizer and UndefinedBehaviorSanitizer, about five minutes per target on every pull
  request that changes code (`cflite_pr.yml`) and an hour daily with corpus pruning and a
  coverage report (`cflite_batch.yml`). Each target also replays its seeds and the inputs that
  once crashed as the unit test `fuzz.<target>` (`tests/fuzz/`, docs/testing.md "Fuzzing").

### Changed

- Standards registry: the MCP ([MCP 2026-07-28](docs/standards.md#mcp)) entry moves to
  revision 2026-07-28, which hem-mcp serves alongside the handshake revisions; citations in
  the docs follow (released changelog sections keep the revision they shipped with).
- CI: markdownlint now checks every rule except line length and emphasis style, and Vale
  fails a pull request on error-level findings (Google developer documentation style, with
  HEM's house-style exceptions recorded in `.vale.ini`). Every document was brought in
  line: blank lines around headings, lists and tables, spaced table rows, fence
  languages, unspaced em dashes, and "for example" instead of "e.g.".

### Fixed

- Branding: the Harcorp Industries wordmark is readable everywhere it appears. The welcome
  screen's header, the About sheet, the README banner and the social card now use a
  one-line lockup (HARCORP, then INDUSTRIES on its baseline at half its height, in the
  artwork's own letters, from the new `packaging/make_wordmark.py`). INDUSTRIES was 1.5 to
  4 px tall; it's now 8 px in the header, 10 px in About and 12 px on the banner and card,
  character height after ISO 9241-303 ([ISO 9241-303:2011](docs/standards.md#iso-9241-303)).
  The header no longer dims it, the app bakes the mark and the wordmark at the exact pixel
  size for the display scale (sharp at 100 % to 300 %, and again when the scale changes), and
  screen readers read the lockup as one image named "Harcorp Industries". CI adds
  screenshots of the welcome screen and About at 200 % and checks the lockup against its
  script. `assets/brand/README.md` gives the minimum size of each lockup and which goes where;
  the unused 48 px stacked wordmark is removed.

Found by the new fuzzers; each crashing input is a regression file under
`tests/fuzz/regressions/`.

- WAV reading: a data chunk whose length field exceeds the file no longer reserves that much
  memory up front (up to 4 GiB); the buffer grows with what is read. 64-bit float samples
  beyond the 32-bit float range read as 0 instead of infinity.
- Checkpoints: a heat or acoustics state (and, by the same check, fluid, electromagnetics and
  particles) whose step or solve counts are not whole numbers in range is refused; converting
  them was undefined behaviour.
- STL meshes: a mesh with infinite or NaN vertices no longer converts an infinite ray
  coordinate to a grid index (undefined behaviour) when voxelised.
- Scenes: a far-field ([IEEE Std 145-2025](docs/standards.md#far-field)) or monitor
  frequency too large for a double (read as infinity) is refused; it was accepted and then
  saved as `null`, which does not load.
- Scenes: a physics entry giving `name`, `kind` or `region` twice is saved with one copy, so the
  saved scene loads again (it was refused before).
- Scenes: a photon detector whose `min` or `max` is beyond the 32-bit float range
  (±3.4 × 10³⁸ m) is refused. It became infinite in the detector's rectangle and was
  saved in a form that did not load again. Scenes built through the API are checked the same
  way.
- App: Help > About HEM (and About in the macOS app menu) shows its **Close** button again.
  The sheet laid the button out in a second layout space, which starts below the first one
  (as tall as the window), so the button was off the screen and only Esc or another sheet
  closed it. The harcorp.ai link and Close now share one layout space, like every other
  sheet.
- App: a click on the dimmed backdrop outside the card closes About HEM, Keyboard shortcuts
  and Find a command, as platform interface guidelines
  ([Apple HIG, Fluent 2, GNOME HIG](docs/standards.md#platform-hig)) close informational
  surfaces. Settings, the validation report and the Open / Save as path prompt still need
  Close, Cancel or Esc.
- App: Tab in the Open / Save as path prompt moves from the text field to its buttons
  instead of staying in the field, and the field is in the sheet's Tab order.
- App: the Validation report sheet is a named modal dialog for screen readers, like the
  other sheets, and keeps the keyboard focus inside its card.
- App: the slice view's axis length ("Y ^ 140 mm") no longer sits under the dim hint line
  ("drag or two-finger scroll to pan") when the slice reaches up beside the header; it moves
  below the header's lines.
- App: the slice view's pointer readout stays wholly inside the view (at 200 % its left part
  was cut off) and keeps clear of the view's labels: it moves to another side of the pointer
  instead of covering the axis lengths, the header or the colour bar.
- App: empty states (the Probes panel's "No probes", the Sound and Flow views) end their
  lines with an ellipsis in a narrow panel instead of being cut off at both edges, and the
  Sound view's last time label ends at the plot's right edge instead of running out of the
  view.
- App: the keyboard focus ring of a control at the edge of its panel (the Log panel's
  collapse button at 200 %) is drawn whole instead of being cut off by the panel's edge.
- Tests: `hem --a11y-test` (`gui.a11y` and the other accessibility runs) opens every sheet,
  not only Settings: About HEM, Keyboard shortcuts, Validation report, both path prompts and
  Find a command. Each must have every control wholly on the screen, a Close or Cancel button
  that Tab reaches (the command palette: a search field with the cursor), and close with Esc
  with the focus back where it was; failures name the [WCAG 2.2](docs/standards.md#wcag)
  success criterion. It also fails when two labels drawn on a view cover each other, when a
  focus ring is cut off by its panel's edge, and when the "Discard this run?" dialog has no
  Cancel button that Tab reaches.

<!-- Released sections below are kept exactly as released (Keep a Changelog), including
     their older Markdown layout. -->
<!-- markdownlint-disable MD022 MD032 MD034 -->

## [1.7.0] - 2026-12-14

### Added

- CI: on Linux the screen-reader tree is read back over AT-SPI
  ([NSAccessibility, UI Automation, AT-SPI](docs/standards.md#platform-accessibility-api)) from
  another process
  (`tools/atspi_readback.py`, pyatspi on a test session's accessibility bus): roles, names and
  states, as Orca sees them. `hem --a11y-adapter-test hold` keeps the test window up for it.
- Screen readers: views and panels opened in a window of their own have their own
  accessibility tree and adapter (`gui.a11y_window` checks a 3D view window's tree).
- Accessibility: the focus ring reaches every control wholly in view; the Probes panel sizes its
  plot for its 24 px legend rows, so the log-scale switch no longer ends 2 px below the panel's
  edge. `gui.a11y` checks WCAG 2.2 SC 2.4.12 Focus Not Obscured (Enhanced, AAA) at every Tab
  stop, above the 2.4.11 baseline.
- Screen readers: plots and pictures in words (WCAG 2.2 SC 1.1.1). Every plot (probe signals,
  charged particles, far field ([IEEE Std 145-2025](docs/standards.md#far-field)),
  S-parameters ([Kurokawa 1965](docs/standards.md#s-parameters)), the Sound view, photon
  hits) names its series,
  axes with units, ranges and peaks, with its data as a table under it; the 3D view says its
  objects, field and slice, volume and camera; the Flow plane and the photon detector are
  described; side-bar numbers are read out. The probe plot's legend swatches show and hide
  their traces from the keyboard too (24 px targets in the Tab order).
- Screen readers: every text field (names, paths, the command search, values) reports its text,
  caret and selection, and takes a value a screen reader sets (`hem_ui_edit()`).
- Docs: `docs/accessibility.md` covers keyboard use, interface size and screen readers: what
  they are told, and what is not covered yet. DESIGN.md maps screen-reader support to
  [WCAG 2.2](docs/standards.md#wcag) SC 4.1.2, ISO 9241-171:2025 and EN 301 549 V4.1.1
  clause 11. THIRD_PARTY_NOTICES lists [AccessKit 0.24.0](docs/standards.md#accesskit) with
  its licences and checksums.
- Linux: Orca reads HEM through AT-SPI on the accessibility bus
  ([NSAccessibility, UI Automation, AT-SPI](docs/standards.md#platform-accessibility-api)), by
  way of [AccessKit 0.24.0](docs/standards.md#accesskit). The adapter waits until the
  desktop's accessibility is on. CI checks the tree is published on a test session's bus.
- Windows: Narrator, NVDA and JAWS read HEM through UI Automation
  ([NSAccessibility, UI Automation, AT-SPI](docs/standards.md#platform-accessibility-api)), by
  way of the subclassing adapter of [AccessKit 0.24.0](docs/standards.md#accesskit) on the
  main window. CI asks the window for its UI Automation provider.
- macOS: VoiceOver reads HEM through the system's accessibility interface
  ([NSAccessibility, UI Automation, AT-SPI](docs/standards.md#platform-accessibility-api)),
  by way of the subclassing adapter of [AccessKit 0.24.0](docs/standards.md#accesskit) on the
  main window's content view. CI asks the content view for its accessibility tree as
  VoiceOver does.
- App: an accessibility tree for screen readers. Every control adds a node with its role,
  name, value and state; it is linked to its place in the Tab order and its actions (press,
  focus, set a value, step it, open or close). Panels, dialogs, headings, read-outs and
  status messages are included, and the field view is described in words. Screen-reader
  actions come back to the same controls. It is handed to the system through
  [AccessKit 0.24.0](docs/standards.md#accesskit), loaded at run time from beside the app: without the library the app warns and runs
  on. It is on by default; Settings > General > Screen reader support, `--no-screen-reader`
  or `HEM_SCREEN_READER=0` turn it off. `unit.a11y_tree` and the 4.1.2 checks in `gui.a11y`
  test it, and `hem --a11y-adapter-test` starts the platform adapter on every CI runner.
- SBOM ([ECMA-424 2nd ed. (CycloneDX 1.7)](docs/standards.md#cyclonedx)):
  `tools/make_sbom.py` lists [AccessKit 0.24.0](docs/standards.md#accesskit) (accesskit-c,
  `(MIT OR Apache-2.0) AND BSD-3-Clause`, with its release archive's SHA-256 read from
  `cmake/AccessKit.cmake`).
- Validation report everywhere:
  - The app has Help ▸ Validation report. It shows each case with its standard and latest result. "Run quick checks" runs the quick level in the background and writes the report to the settings folder.
  - Two new MCP ([MCP 2025-11-25](docs/standards.md#mcp)) tools: `validation_list` lists the cases, standards and editions; `validation_run` runs cases and returns the results as JSON ([RFC 8259](docs/standards.md#json)), and can also write the report.
  - `hem-cli validate --gpu` runs the cases that have a GPU path.
  - A nightly workflow, `.github/workflows/validation.yml`, also runs on demand on standard GitHub-hosted runners. It runs the authoritative validation ctests and the full report on the CPU and on lavapipe on Linux, and the quick level on Windows and macOS. It uploads the reports as artifacts and posts a pass/fail table to the job summary.
  - `docs/validation.md` gains an IEEE Std 1012-2024 traceability table (integrity level 2).
- Validation report, electromagnetics cases following IEEE Std 1597.1-2022 (FSV on every curve), the canonical problems of IEEE Std 1597.2-2010 and the FDTD code verification of IEC/IEEE 62704-1:2026 (code verification in the sense of [ASME V&V 20-2009 (R2021)](docs/standards.md#vv-20)):
  - Every EM validation ctest as a report case: the PEC cavity, dielectric sphere RCS ([IEEE Std 686-2024](docs/standards.md#rcs)) against Mie, Fresnel, the Hertzian dipole, CPML ([Roden and Gedney 2000](docs/standards.md#cpml)), Drude/Lorentz/Debye media, the Dallenbach absorber, resistive and PEC sheets, lumped-port S-parameters ([Kurokawa 1965](docs/standards.md#s-parameters); magnitude and phase), the thin wire, conformal PEC and DFT decimation, each with the ctest's scene and tolerance.
  - New: PEC sphere RCS (conformal) against the PEC Mie series, and a 900 MHz plane wave into a lossy tissue half-space comparing |E(z)| and local SAR(z) ([IEC/IEEE 62704-1:2026](docs/standards.md#sar)) with a tolerance derived from the Yee scheme's exact discrete dispersion.
  - Grid convergence (GCI, observed order, E ± u_val; [Celik et al. 2008](docs/standards.md#gci)) for the cavity, Fresnel, the spheres, the tissue half-space and conformal PEC.
  - `hem-cli validate --verbose` prints every check, FSV result and study.
- Validation report, heat-transfer cases, following [ASME V&V 20-2009 (R2021)](docs/standards.md#vv-20) (terms: [ASME VVUQ 1-2022](docs/standards.md#vv-terminology)):
  - Code verification ([ASME V&V 20-2009 (R2021)](docs/standards.md#vv-20)) by the observed order ([Celik et al. 2008](docs/standards.md#gci)) against exact solutions: the erfc slab and steady anisotropic 3-D conduction.
  - Grid convergence index (Celik et al. 2008) and E ± u_val for: the slab, the 3-D cube, the Stefan problem, concentric-sphere radiation, and microwave heating (EM to heat).
  - Contact resistance, with the profile compared by FSV ([IEEE Std 1597.1-2022](docs/standards.md#cem-validation)).
  - Gray parallel plates, and the energy budget for all three time schemes.
- Docs: registry entries for the screen-reader work: [WCAG 3.0 (Working Draft)](docs/standards.md#wcag-3)
  (tracked, not followed), [WCAG2ICT (W3C Group Note)](docs/standards.md#wcag2ict), the
  platform accessibility interfaces ([NSAccessibility, UI Automation, AT-SPI](docs/standards.md#platform-accessibility-api))
  and [AccessKit 0.24.0](docs/standards.md#accesskit).
- Validation report, acoustics cases:
  - ISO 3382-1 measures (EDT ([ISO 3382-1:2009](docs/standards.md#edt)), T20 ([ISO 3382-1:2009](docs/standards.md#reverberation-time)), T30, C80 ([ISO 3382-1:2009](docs/standards.md#clarity)), D50 ([ISO 3382-1:2009](docs/standards.md#definition-d50)), centre time ([ISO 3382-1:2009](docs/standards.md#centre-time)), and the Schroeder curve by FSV ([IEEE Std 1597.1-2022](docs/standards.md#cem-validation))) on synthetic decays with known answers.
  - IEC 61260-1:2014 base-ten band frequencies, with the octave and one-third-octave filter attenuation curves and effective bandwidth (reported).
  - Sabine and Eyring ([Sabine 1922, Eyring 1930](docs/standards.md#sabine-eyring)) and the ISO 354 absorption area.
  - Room modes on three grids, with the observed order ([Celik et al. 2008](docs/standards.md#gci)) and GCI.
  - A reverberant room against Eyring (ISO 3382-2:2008).
- Validation report (Phase 14): a registry of validation cases (`src/validation`, cases under
  `tests/validation/cases`), each naming the standard and clause whose procedure it follows,
  its reference with citation, the quantity, the tolerance and where it comes from, and the
  grids. Metrics: Feature Selective Validation (ADM, FDM, GDM, confidence histograms, GRADE and
  SPREAD; IEEE Std 1597.1-2022), the grid convergence index with the observed order and the
  extrapolated value (Celik et al. 2008, ASME V&V 20-2009 (R2021); terms: [ASME VVUQ 1-2022](docs/standards.md#vv-terminology)), relative and absolute
  errors, and validation comparisons E and u_val. The report is written as Markdown, a
  self-contained HTML page with SVG plots, and JSON ([RFC 8259](docs/standards.md#json)). `hem-cli validate [--case ID]
  [--report DIR] [--quick] [--gpu] [--list]` runs it. First cases: IAPWS-IF97 ([IAPWS R7-97(2012)](docs/standards.md#iapws-if97))
  verification tables, ice sublimation (R14-08(2011)), Peng-Robinson ([Peng and Robinson 1976](docs/standards.md#peng-robinson)) and psychrometrics ([ASHRAE Fundamentals ch. 1](docs/standards.md#psychrometrics)). The
  ctest results stay the authoritative pass/fail. See [docs/validation.md](docs/validation.md).
- `docs/conformance.md`: an audit of file formats, quantities and physics models against the
  current editions of their standards (Touchstone 2.1, IEEE 145-2025, IEC/IEEE 62704-1:2026,
  CODATA 2022, ISO 80000, VTK ([Kitware VTK file formats](docs/standards.md#vtk)), RIFF/WAVE
  ([RIFF WAVE 1991](docs/standards.md#wav)), RFC 4180, PNG ([PNG 3rd ed. (W3C
  2025)](docs/standards.md#png)), IAPWS, ASHRAE), with the status and fix of each gap.
- Docs upkeep: `CONTRIBUTING.md` records the rules (latest standards everywhere, docs kept up
  to date). A second `docs.yml` job, `tools/check_docs_updated.py`, fails a pull request that
  changes a module's code without its doc (map in `tools/docs_map.json`) and a CHANGELOG
  `[Unreleased]` entry; the `no-docs` label with a `no-docs:` reason line is the escape hatch
  for refactors. A monthly workflow, `standards-review.yml`, opens or updates a "Standards
  review" issue listing registry entries due for a check. The pull request template gains the
  docs, standards and changelog checklist.
- Docs: a standards registry, `docs/standards.md`, gives each technical term its standard (or
  the defining paper where none exists), edition, status, last-checked date and a one-line
  definition. README, PLAN, DESIGN, the docs and this changelog cite it on each term's first
  use; the README gains a "Validation and standards" section and PLAN names the standard and
  edition each phase's validation follows. `tools/check_citations.py`, run by the new
  `docs.yml` workflow, checks the first uses in every changed Markdown file.
- Fluid: `solver: projection`, incompressible flow on a staggered (MAC) grid with the pressure
  from a masked multigrid-preconditioned conjugate-gradient solve (Galerkin coarse levels, so
  walls and bodies are exact Neumann boundaries on every level). Same boundaries, probes,
  planes, forces, fields and budgets as the lattice Boltzmann solver; options `cfl`,
  `pressure_tolerance`, `pressure_iterations`; MCP ([MCP 2025-11-25](docs/standards.md#mcp)) `fluid_report` reports the pressure
  iterations, residual and divergence. Verified and validated per ASME V&V 20-2009 (R2021) (terms: [ASME VVUQ 1-2022](docs/standards.md#vv-terminology)):
  observed orders of the Poisson solve and of Poiseuille flow, the cavity at Re 100 against
  Ghia with its grid convergence index ([Celik et al. 2008](docs/standards.md#gci)), and against the lattice Boltzmann cavity
  (`unit.fluid_proj`).
- App: a **Flow** view (View ▸ Flow, `--view flow`): the scene's world runs and its fluid
  module shows on a plane of cells (speed, velocity components, pressure, vorticity, density,
  temperature, Lighthill's source, heat into walls or a scalar) with velocity arrows, bodies in
  grey, a colour bar, a hover readout and a side bar with Reynolds and Mach numbers, Cd, Cl and
  the Strouhal number of each force, flow rates and the mass drift; the context menu picks the
  quantity and plane and exports it (.csv). Agents: `app_control` view mode `flow` with
  `flow_quantity`, `flow_axis`, `flow_position`, `flow_arrows`, `flow_range`; `window_open`
  mode `flow`. Window titles name the Sound and Flow views.
- Fluid flow with heat and scalars (Phase 4, docs/physics/fluids.md): `thermal: boussinesq`
  carries and conducts the temperature on a D3Q7 lattice beside the flow's (a double
  distribution) and drives the flow by Boussinesq buoyancy with the environment's gravity at
  each cell (Mars and the Moon need nothing else); `thermal: passive` carries it without
  buoyancy. Walls insulated, at a temperature, with a heat flux, or coupled: a coupling into
  `name.wall_temperature` (a heat module's `T`) and the published `name.wall_heat` (W/m^3 in the
  solid cells, exactly the heat that crossed) give conjugate heat transfer both ways. Up to
  eight passive scalars (smoke, humidity, pollutants) with diffusivities, wall and inlet
  values, and sources of heat or scalars over objects, boxes or points; initial temperature
  gradients, seeded noise, and initial conditions over objects or boxes; turbulent Prandtl and
  Schmidt numbers with LES; thermal properties from the materials and, for the environment's
  gas, the thermodynamics library; a new `expansion` key in a material's `fluid` group (water's
  in the library). Lighthill's aeroacoustic source `name.lighthill` (Pa/m^2) as the hook for
  acoustics. Validated in CI: conduction profiles, a puff's moments in uniform flow, sources,
  natural convection against de Vahl Davis (1983) at Ra 1e3, 1e4 (on Mars) and 1e5 (GPU), the
  onset of Rayleigh-Benard convection near Ra 1708, and a heat module's copper plate heating the
  cavity (conjugate heat transfer) to de Vahl Davis's Nusselt number. Example:
  `examples/world/fluid_heated_plate.json`.
- CI: a Docs lint workflow (`.github/workflows/docs-lint.yml`). markdownlint checks Markdown
  (CommonMark ([CommonMark 0.31.2](docs/standards.md#commonmark)) and GitHub Flavored Markdown), Vale reports prose against the Google developer
  documentation style guide, lychee checks links inside the repository on every pull request
  and external links weekly, and `tools/check_pr_title.py` checks that PR titles follow
  Conventional Commits 1.0.0. Pull requests check the Markdown files they change.
- App accessibility checks: `gui.a11y` and `gui.a11y_size` (`hem --a11y-test`) walk the window,
  the Settings sheet and a dialog with Tab and check them against WCAG 2.2 success criteria
  (1.4.1, 1.4.4, 2.1.1, 2.1.2, 2.4.3, 2.4.7, 2.4.11, 2.5.8), at 100 % and at a 200 %
  interface size; `unit.a11y` checks the focus ring and state contrast (1.4.11, 2.4.13), the
  target-size and order rules and the interface-size steps. DESIGN.md has a new
  "Accessibility" section that maps each criterion to its test.
- App: **Interface size** (View > Interface size, Settings > General, Cmd/Ctrl+= and
  Cmd/Ctrl+-, Cmd/Ctrl+0 for 100 %): text and controls together from 100 % to 200 % in 25 %
  steps, kept with the settings. Agents set it with `app_control` view `interface_size`.
- Fluid flow (Phase 4, docs/physics/fluids.md): the `fluid` module of the world engine solves
  flow by the lattice Boltzmann method on a region's grid, on the CPU in double precision and on
  the GPU in single precision, kernel for kernel: D3Q19 and D3Q27
  lattices; BGK, TRT and regularised collisions; Smagorinsky and WALE large-eddy turbulence;
  distributions stored as deviations from equilibrium. Walls half way between cells or, on the
  surfaces of bodies, at their exact place on every link (Bouzidi); sliding walls and spinning
  bodies; velocity inlets (uniform or parabolic, ramped), pressure outlets, zero-gradient
  outflow, symmetry and periodic faces; a log-law wall function that is exactly a no-slip wall
  in the viscous sublayer. The time step comes from the velocity scale and a target Mach
  number, and under-resolved or too fast set-ups are refused with a message that says what to
  change; a run that becomes unstable stops with the time and speed. Fluids are the materials'
  `fluid` groups and the environment's ambient gas, so the wind on Mars needs only the
  environment. Forces on bodies by momentum exchange with drag and lift coefficients and the
  Strouhal number, probes, flow rates through planes, mass and energy budgets, and checkpoints
  that continue bit for bit. Fields `u`, `p`, `rho` and `vorticity`. Every option is in the
  option schema (`module.fluid`, `fluid.boundary`, `fluid.force`, `fluid.probe`, `fluid.plane`).
  Validated in CI against plane Poiseuille and Couette flow, curved walls against the
  staircase, Hagen-Poiseuille in an inlet-outlet duct, the momentum and energy balances, mass
  conservation, the lid-driven cavity at Re 100 (Ghia et al. 1982), flow past a cylinder at
  Re 100 (Strouhal number and drag), and the GPU against the CPU. Examples:
  `examples/world/fluid_cylinder.json`, `fluid_cavity.json`, `fluid_mars_wind.json`.
- Thermodynamics: viscosity and thermal conductivity ([ISO 80000-5:2019](docs/standards.md#thermodynamic-quantities)) of gases by Sutherland's law
  (`hem_gas_transport`) and of gas mixtures by Wilke's rule, with the mixture's molar mass and
  heat capacities (`hem_gas_mixture`).
- Particle-in-cell ([Birdsall and Langdon](docs/standards.md#pic)) check: the growth rate of the cold two-stream instability against the
  cold-fluid dispersion relation (G = wp / (2 sqrt 2) at the fastest-growing k; Birdsall &
  Langdon, Plasma Physics via Computer Simulation, 1991), from an exact eigenmode load.
- Heat from charged particles: the particle-in-cell solver sums the kinetic energy that
  particles carry into metal objects and PEC walls at the nearest grid node, on the CPU and on
  the GPU (`hem_solver_read_wall_heat`). A new world module kind, `particles`, samples the
  scene's beams, plasmas and emitters over a window and publishes that heat as `wall_heat`
  (W/m³) to couple into heat. Its options (`settle_time`, `average_time`, `device`) are in the
  schema, so the inspector and MCP ([MCP 2025-11-25](docs/standards.md#mcp)) edit them like any module's.
- Surface heat sources: a heat source with `"distribution": "surface"` heats the surface of
  an object, a material or the region by area, with a total `power` (W) or a `flux` (W/m²).
  It covers the faces to other objects and materials too, so it can also model a heating
  film between two bodies. Curved surfaces count their true area. Editable in the inspector
  and through MCP like every heat option.
- `hem_solver_accumulate_e2` and `hem_solver_read_e2`: time sums of `E²` at every E node,
  added after each step. On one GPU a kernel adds them on the device (Kahan-compensated
  floats) and they come back once; on the CPU and on several GPUs they are kept on the host
  in double precision. The `em` module averages its absorbed power with them, so a GPU solve
  no longer reads the whole field back on every step of the averaging window.
- Docs: `docs/requirements.md` gives each requirement an ID (`REQ-<area>-<nnn>`), a "shall"
  statement, its PLAN.md source and how it is verified, traced to the tests (ISO/IEC/IEEE
  29148 ([ISO/IEC/IEEE 29148:2018](docs/standards.md#iso-29148)):2018); `tools/check_traceability.py` checks in CI (`traceability.yml`) that every
  named test exists. `docs/testing.md` is the test plan and per-module test design
  (ISO/IEC/IEEE 29119 parts 1 to 4). `docs/architecture.md` gains an architecture
  description after ISO/IEC/IEEE 42010:2022: stakeholders and concerns, viewpoints, and
  module, runtime, GPU and interface views as Mermaid diagrams.
- CI: a coverage workflow (`coverage.yml`) measures line, branch and function coverage of
  `src/` with gcov and gcovr over the unit, GPU and GUI tests, and publishes the summary and
  an HTML report (report only).
- Standards registry: 41 entries for the software-engineering, security, documentation and
  user-interface standards HEM follows, in three new sections of `docs/standards.md`. Where
  HEM does not follow the newest edition, the entry says why (for example, the C language
  entry explains staying on C11 ([ISO/IEC 9899:2011 (C11)](docs/standards.md#c-language))).
- `CONTRIBUTING.md` maps the process onto
  [ISO/IEC/IEEE 12207:2017](docs/standards.md#iso-12207) and lists the product-quality
  checklist of [ISO/IEC 25010:2023](docs/standards.md#iso-25010); the pull request template
  asks for it. `docs/doc-plan.md` is the documentation plan: audiences, structure, writing
  rules and the review checklist
  ([ISO/IEC/IEEE 26511:2018](docs/standards.md#iso-26511),
  [ISO/IEC/IEEE 26513:2017](docs/standards.md#iso-26513),
  [ISO/IEC/IEEE 26514:2022](docs/standards.md#iso-26514)).
- App and MCP: the **Cividis** ([viridis (2015), cividis (Nuñez et al. 2018)](docs/standards.md#colormaps)) colour map (Nuñez, Anderton and Renslow 2018). It reads the
  same for every kind of colour vision. It is in Display ▸ Colour map, in the settings
  sheet, and in the `colormap` argument of `app_control` and the MCP picture tools
  (`"cividis"`).
- CI: `unit.colormap_cvd` simulates protanopia, deuteranopia and tritanopia (Machado et al.
  2009) and checks the colour maps and the trace and species colours with CIEDE2000
  (CIE 015:2018). `tests/gui/cvd_screens.py` simulates the same on the gui-smoke screenshots,
  adds the results to the screenshot artifact, and fails if two colours of the same meaning
  come too close on screen.
- Releases carry a software bill of materials (`hem-vX.Y.Z-sbom.cdx.json`, CycloneDX ([ECMA-424 2nd ed. (CycloneDX 1.7)](docs/standards.md#cyclonedx)) 1.7 /
  ECMA-424 2nd edition) generated from the pinned dependencies by `tools/make_sbom.py`, plus
  build provenance and an SBOM attestation signed through GitHub artifact attestations
  (`gh attestation verify <file> --repo harcorpindustries/hem`). `sbom.yml` checks the SBOM
  against the CycloneDX schema whenever a dependency pin changes.
- `SECURITY.md` (supported versions, private reporting, verifying a release) and
  `docs/secure-development.md`, which maps HEM's process to NIST SP 800-218 (SSDF 1.1).
- CI: the OpenSSF Scorecard workflow (weekly and on pushes to `main`) and Dependabot updates
  for GitHub Actions.
- MCP: protocol revision 2026-07-28, served next to the handshake revisions (2025-11-25 and
  earlier), request by request. Requests carry their revision and client capabilities in
  `_meta`. Added: `server/discover`; `resultType` and the server's identity on every result;
  `ttlMs` and `cacheScope` on list and read results; log messages only for requests that ask
  for them with `io.modelcontextprotocol/logLevel`; `subscriptions/listen`, which streams
  resource updates tagged with the subscription id over stdio and over HTTP (HTTP had no way
  to deliver them before); the new error codes (`-32022` unsupported version with the
  supported list, `-32602` for a missing resource). Over HTTP the `MCP-Protocol-Version`,
  `Mcp-Method` and `Mcp-Name` headers are checked against the body (`400`, `-32020`),
  unknown methods get `404`, and closing a stream cancels its request. See `docs/mcp.md`.
- Tests: `unit.mcp_modern` checks the 2026-07-28 flow and that every tool's `inputSchema`
  and every option set's schema is valid JSON ([RFC 8259](docs/standards.md#json)) Schema 2020-12. The MCP smoke test covers the
  new HTTP headers, statuses and listen streams.
- DESIGN.md: a "Human-centred design" section, following the procedure of ISO 9241-210:2019
  and ISO 9241-11:2018. It holds the context of use, four personas (an agent among them), the
  key tasks, and measurable usability goals such as time to first simulation, with their CI
  proxies. It also has the ISO 9241-110:2020 interaction review checklist for every UI pull
  request, an audit of the current UI against the seven principles (ten findings, eight
  fixed in their own pull requests), and the editions of every UI standard followed.
- `CONTRIBUTING.md` gains "Branching and releases": [GitHub Flow](docs/standards.md#github-flow)
  with trunk-based practice, branch names after
  [Conventional Branch 1.1.0](docs/standards.md#conventional-branch) (and how HEM differs),
  release tags, stacked pull requests, and the rulesets that protect `main` and release tags.
  A new `branch-name.yml` workflow runs `tools/check_branch_name.py` on every pull request;
  Dependabot branches are exempt. The registry gains Conventional Branch, GitHub Flow and
  trunk-based development.

### Changed

- CI: every Python tool a workflow installs is pinned to exact versions with the SHA-256 of
  each file (`.github/requirements/*.txt`, compiled from `*.in` by the new `pip-lock`
  workflow) and installed with `pip install --require-hashes`; Dependabot updates them. This
  closes the OpenSSF Scorecard ([OpenSSF Scorecard](docs/standards.md#openssf-scorecard))
  pinned-dependencies findings for `pip install`.
- The citation check reads only the `[Unreleased]` section of `CHANGELOG.md`: released
  sections are frozen, so a new registry term never asks for an edit to them.
- Release notes: relative links in a version's changelog section now point at the tagged tree,
  so the citations work on the release page.
- CI: the `analyze` job checks the C code against the SEI CERT C ([SEI CERT C (2016)](docs/standards.md#sei-cert-c)) Coding Standard (clang-tidy
  `cert-*`; the checks in `tools/cert_gate.txt` fail the job). A new `misra.yml` workflow
  reports MISRA C:2012 ([MISRA C:2025](docs/standards.md#misra-c)) findings from the cppcheck add-on as guidance, with CWE ids ranked by
  the 2025 CWE Top 25: the C files a pull request changes, and all of `src/` nightly. `docs/coding-standard.md` gives the
  editions, why HEM stays on C11, and each deviation with its reason.
- Code: integer loop counters where a float counter could stall or skip (the 3D view's TF/SF
  outline, S-parameter ([Kurokawa 1965](docs/standards.md#s-parameters)) grid lines, the CLI's room-acoustics bands, and the Sound view's
  frequency decades, which would never end for a spectrum starting at 0 Hz); value comparisons
  instead of `memcmp` for the volume settings and the 3D view's framed box.
- Physical constants follow the CODATA 2022 recommended values (NIST, 2024): `HEM_MU0` (and
  so `HEM_EPS0`), `HEM_ME`, `HEM_MP` and `HEM_AMU` move from the 2018 values (relative changes
  below 2e-9); `c`, `e` and `h` stay exact as defined in the SI (9th edition, 2019).
- Touchstone export (`.sNp` from the app, `hem-cli sparams`, MCP `export` and
  `hem_sparams_write_touchstone`) follows the IBIS Open Forum Touchstone 2.1 (2024) file rules
  with version 2.0 keywords: `[Version]`, `[Number of Ports]`, `[Two-Port Data Order] 21_12`,
  `[Number of Frequencies]`, `[Network Data]`, `[End]`, frequencies in increasing order, and
  `[Reference]` for ports with different impedances (these were refused before).
- App: numbers on screen follow ISO 80000-1:2022 and the SI Brochure (9th edition): the
  minus sign instead of a hyphen, a space before `%`, powers of ten as `× 10⁻³` instead of
  `e-3`, and field values with an SI prefix (`±1.200 mV/m`) in the field header, the colour
  bar, the cursor readout and the probe legend. The photons, sound and results views, the
  S-parameter ([Kurokawa 1965](docs/standards.md#s-parameters)) readout and the scene tree use the same helpers (`hem_format_si_signed`,
  `hem_format_fixed`, `hem_format_sci`, `hem_format_number` in `src/io/si_units.h`). A typed
  value may start with the minus sign. CI checks the app's format strings
  (`unit.units_on_screen`).
- App and MCP: **Auto** now shows magnitudes in viridis, which is perceptually uniform and
  keeps its order for colour-vision deficiency ([Machado et al. 2009](docs/standards.md#cvd-simulation)). It was the night-vision green ramp before;
  signed components keep the cyan–amber diverging map. The photons view and the particle and
  photon density pictures of the MCP tools also use viridis. Night vision is still a choice.
- App: the third trace colour is sky blue `#7FC8FF` instead of cyan, which tritanopes could
  not tell from the first trace. Particle species use the Okabe–Ito palette, whose colours
  stay apart for every kind of colour vision.
- App: the menus follow each platform's conventions (Apple HIG, Microsoft Fluent 2 ([Apple HIG, Fluent 2, GNOME HIG](docs/standards.md#platform-hig)), GNOME
  HIG):
  - items that ask for more end in the ellipsis character (Open…, Save as…, Settings…);
  - on Windows the last File item is Exit (Alt+F4) and Redo shows Ctrl+Y;
  - on macOS Full screen shows Ctrl+Cmd+F;
  - the keyboard shortcuts list matches.
  The labels per platform are in one place (`src/app/keys.h`). A greyed-out menu item says
  why ("Open a scene first", "Not during a port sweep") while the pointer is on it.
- App: type sizes and the derived tones are design tokens in `src/app/theme.h`
  (`HEM_TYPE_*`; `HEM_COL_WELL`, `HEM_COL_GRID` and the others), following ISO 9241-112:2025
  and ISO 9241-125:2017. CI checks that the app's drawing code uses them (`unit.ui_tokens`):
  no font size as a number, and no new hex colour outside `theme.h`. Literal sizes are
  reported. The unused chamfered button and corner-bracket helpers of the first, tactical
  style are removed.
- Builds use hardening flags (OpenSSF Compiler Options Hardening Guide): stack protector,
  `_FORTIFY_SOURCE=3` in optimised builds, stack-clash and control-flow protection, full
  RELRO and no executable stack on Linux, `/guard:cf` on MSVC. `-DHEM_HARDEN=OFF` turns them
  off; sanitizer builds leave them out.
- CI: every GitHub Action is on its latest release (Node.js 24 runtimes) and pinned by commit
  SHA, and workflow tokens are read-only by default; only the release job can write, sign and
  publish. `download-artifact` now fails on a digest mismatch.
- CI: `gpu.heat` runs one case of each kind on every pull request (`--fast`); the full set
  (every scheme, the erfc slab, explicit phase change, concentric spheres) is `gpu.heat_full`,
  run nightly by `.github/workflows/nightly.yml`.
- CI: ready for the GitHub merge queue. `ci.yml` and `docs.yml` also run on `merge_group`, and
  every required check reports under its usual name there. A first `changes` job diffs the
  pull request (or merge group) against its base. When only docs changed (Markdown, `docs/`,
  brand images, issue templates, licences), the builds, sanitizers and analysers are skipped
  and the required checks still pass. Files the build embeds or installs
  (`docs/scene-format.md`, `docs/mcp.md`, the four app brand images, `LICENSE`,
  `THIRD_PARTY_NOTICES.md`) count as code. Pushes to `main` always run everything. The build,
  sanitize and tsan jobs compile through ccache 4.14.3 on Linux, macOS and Windows (MSVC with
  `/Z7`). Each job's cache holds at most 500 MB, and `main` keeps only its newest entry per
  job. `build (macos-x64)` is not run in the merge queue.

### Fixed

- CI: the `pip-lock` check compares the pins, markers and hashes of each requirements file
  (`tools/requirements_equal.py`) instead of its exact text, so Dependabot's layout of the
  same pins passes. `coverage.txt` gets back the Windows-only `colorama` pin that the
  Pillow 13 update dropped.
- MCP over HTTP: the first connections could start the log clock (`hem_clock_seconds`) at
  the same time, a data race that stopped the server under ThreadSanitizer and could drop a
  request. The clock now starts exactly once (`hem_once`). `unit.core` reproduces the race
  deterministically, and the MCP smoke test now prints the server's log and exit status when
  it fails.
- `--ui-size` and the preferences' `ui_size` are read strictly (SEI CERT C ERR34-C): text
  that is not a whole number from 100 to 200 is refused or, in the preferences, ignored.
- CI: the colour-vision check of the GUI screenshots is skipped with the build when a pull
  request changes only documentation; it failed those pull requests because nothing was
  checked out.
- Fluid: the CPU reference's lattice neighbour step now does its multiplication in `long`,
  so CodeQL rule `cpp/integer-multiplication-cast-to-long` (CWE-190, integer overflow) no
  longer flags it. The values were always -1, 0 or 1, so results do not change.
- Validation report: plot ticks come from integer tick counts (SEI CERT C FLP30-C), so a
  rounding step can no longer add or drop a tick; `hem-cli validate` checks the date it
  writes into the report (ERR33-C).
- Acoustics: the octave and one-third-octave band filters of the room-acoustics measures
  (ISO 3382-1:2009) now meet the class 1 acceptance limits of IEC 61260-1:2014. They were a
  second-order high- and low-pass pair run forwards and backwards, which failed the limits: at
  1 kHz the octave filter was 10.3 dB down one octave away (the limit is 16.6 dB) and the
  one-third-octave filter only 1.7 dB down one band away, passing 3.06 times the energy of its
  band (+4.86 dB). They are now a sixth-order Butterworth band-pass run forwards and backwards,
  3 dB down at the band edges, with an effective bandwidth within 0.05 dB of nominal; a unit
  test scores every limit frequency.
- WAV ([RIFF WAVE 1991](docs/standards.md#wav)) export follows the Microsoft RIFF/WAVE rules (Multimedia Programming Interface and Data
- Numbers given on the command line (`hem-cli run` and `world`, `hem-mcp`, the app), in the
  `HEM_GPUS`, `HEM_HALO` and `HEM_FIELD_WG` variables, in the preferences file and in
  `hem://job/N` and `hem://world/N` resources are read strictly: text that is not a number,
  trailing characters (`--steps 10k`), values out of range, NaN and infinity are refused with
  a message instead of becoming 0 or a part of the number (SEI CERT C ERR34-C). A damaged
  preferences line keeps its default instead of setting a NaN panel width or volume setting.
  `hem-cli world --ac-fraction` takes 1 or 3 only.
- Files written by `hem-cli world` (probe CSVs), the app's far-field ([IEEE Std 145-2025](docs/standards.md#far-field)) export and the
  preferences are checked when they are closed, so a full disk is reported instead of a
  "written" message (ERR33-C). The screen recording stops with a message when `ffmpeg` stops
  taking frames.
- The MCP HTTP server answers a request whose request line cannot be read with 400 Bad
  Request. Reading a scene, an STL mesh or a WAV file checks each seek.
- Option schemas: a key shared by several options appears once in `required` (JSON Schema ([JSON Schema 2020-12](docs/standards.md#json-schema))
  2020-12 needs the names there to be unique).
- WAV export follows the Microsoft RIFF/WAVE rules (Multimedia Programming Interface and Data
  Specifications 1.0, 1991, and the WAVE_FORMAT_EXTENSIBLE note): 32-bit float files carry
  `cbSize` and a `fact` chunk, and files with more than two channels use
  WAVE_FORMAT_EXTENSIBLE.
- Acoustics: octave and third-octave bands are base-ten bands (IEC 61260-1:2014): exact
  mid-band frequencies 1000 G^(x/b) Hz with G = 10^(3/10) and edges at G^(-+1/(2b)), named by
  their nominal (ISO 266) frequencies. They were base-two bands centred on the nominal
  frequency (125 Hz instead of 125.89 Hz). Room metrics and the MCP `acoustics_room` tool report
  the exact `midband` beside the nominal centre.
- Keyboard: Tab, Space and Enter work in the Settings, shortcuts, about and path sheets and in
  the "Save changes?" and "Discard this run?" dialogs; they used to reach only Esc. The panels
  behind a sheet or menu keep their place in the Tab order without showing the ring, and the
  ring is back on the same control when the sheet closes.
- Keyboard: the start screen's buttons, example and recent-file cards and links take the focus
  (Tab, Space, Enter); before, only Esc worked there.
- Keyboard: a control the ring reaches outside its panel's visible area scrolls into view, and
  scene-tree rows scrolled out of view keep their place in the Tab order (they were skipped).
- Tab order follows reading order: the top bar, the left column, the working area from top
  to bottom (the timeline after the view's tabs), the right column, the log.
- The selected scene-tree row has an accent bar at its left edge; the row tones alone were
  less than 3:1 apart.
- The Keyboard shortcuts list scrolls with the arrow and page keys.
- Keyboard: scene-tree group headers open and close from the keyboard, and section buttons
  and fold chevrons keep their place in the Tab order when scrolled away.
- At a large interface size the Range and Scale rows of the Simulation panel put their value
  on a row of its own instead of cutting the switch's label.
- Keyboard: the log scale's dB range in the Simulation panel is a quantity field ("60 dB")
  that Tab reaches; it was a drag field the keyboard could not get to.
- Keyboard: Tab, Space, Enter and Esc for the focus ring were ignored while the pointer was
  over a panel; now only a text field with the cursor keeps them.
- Errors in the Scene panel, the world's error notice and the warnings and errors shown as
  notices from the log start with "Error:" or "Warning:", so colour is not the only sign.

### Security

- CI: Pillow moves from 11.3.0 to 13.0.0 and gcovr from 8.8 to 8.9 in the hash-pinned
  requirements of CI's Python tools (`.github/requirements/`), fixing the Pillow advisories
  GitHub reported for them (5 critical, 36 high). Every job that installs them runs Python
  3.12 (Pillow 13 needs 3.11 or later). The screenshot colour-vision check no longer passes
  a mode to `Image.fromarray`, which Pillow 13 restricts. The tools are pinned for the
  OpenSSF Scorecard ([OpenSSF Scorecard](docs/standards.md#openssf-scorecard)) check.

## [1.6.0] - 2026-12-10

### Added

- App: the scene's world (acoustics, heat and other world modules) runs in the app (Simulation
  ▸ Run world, Rebuild world; a few windows per frame within a time budget), and a **Sound**
  view shows an acoustics probe's pressure over time and its spectrum with the room acoustics
  per octave (EDT, T30, C80, D50;
  [ISO 3382-1:2009](docs/standards.md#reverberation-time)); its context menu picks the probe and what is shown, and
  exports the series (.csv), what the probe hears (.wav) and the room acoustics (.csv), also
  in File ▸ Export. `--view sound` starts in it with the world running. Agents reach the same
  through the app link: `app_control` action `world` (run, pause, rebuild) and view mode
  `sound`, and `window_open` with mode `sound`.
- Acoustics tools (Phase 3): room acoustics from impulse responses ([ISO 3382-1:2009](docs/standards.md#reverberation-time): octave and
  third-octave bands ([IEC 61260-1:2014](docs/standards.md#octave-bands)), Schroeder decay, EDT, T20, T30, C50, C80, D50, centre time; Sabine and
  Eyring ([Sabine 1922, Eyring 1930](docs/standards.md#sabine-eyring)) with Paris' random-incidence absorption, [ISO 354:2003](docs/standards.md#sound-absorption)) and auralisation (band-limited resampling,
  convolution with a dry recording, WAV ([RIFF WAVE 1991](docs/standards.md#wav)) out). The `acoustics.setup` operator gives an object or
  region acoustics in one undo step and couples a temperature (`heat.T`) into it. MCP ([MCP 2025-11-25](docs/standards.md#mcp)) tools
  `acoustics_setup`, `acoustics_report`, `acoustics_probe` (series and spectra, paged),
  `acoustics_map` (paged), `acoustics_room` and `acoustics_auralise`; recordings a source plays
  are read through the MCP path rules. `hem-cli world` takes `--acoustics KEY=VALUE`,
  `--ac-device`, `--ac-probes`, `--ac-room`, `--ac-fraction`, `--ac-wav`, `--ac-dry` and
  `--ac-rate`. Validated in CI: a reverberant room against Eyring's formula, the metrics against
  closed forms, auralisation against known signals.
- Acoustics (Phase 3, docs/physics/acoustics.md): the `acoustics` module of the world engine
  solves linear acoustics on a region's grid with the staggered pressure-velocity leapfrog of
  the electromagnetic solver: each material's speed of sound, density and attenuation, and
  frequency-dependent attenuation from relaxation processes (new `relaxation_frequency`,
  `relaxation_strength` and `absorption` keys in the `acoustic` material group), with ISO 9613-1
  air absorption ([ISO 9613-1:1993](docs/standards.md#air-absorption)) on request. Gases follow the gas law at each cell's temperature, which comes
  from a coupling (`heat.T`), the environment or a fixed value, and the ambient medium is the
  environment's composition, pressure and temperature, so a Mars atmosphere needs nothing else.
  Rigid, soft, impedance (mass-spring-damper), absorption-coefficient, CFS-CPML, symmetry and
  periodic boundaries on the region's faces and on walls (per object or material); monopole,
  dipole, piston, plane and pressure sources with gaussian, ricker, sine, tone-burst, chirp,
  impulse, noise and WAV signals; probes, DFT and level maps, and `p`, `v`, `p_rms` and `spl`
  fields. The CPU path runs in double precision and the GPU path in single precision, kernel for
  kernel; both close the energy budget to round-off and checkpoint bit for bit. Every option is
  in the option schema (`module.acoustics`, `acoustics.boundary`, `acoustics.source`,
  `acoustics.probe`, `acoustics.monitor`). Validated in CI against a point source in free field,
  rectangular room modes, plane-wave reflection from impedance walls, a Helmholtz resonator,
  relaxation and ISO 9613-1 absorption, the speed of sound on Mars, the energy budget and the
  GPU against the CPU; a heated region (a heat module coupled through `c(T)`) shifts a room
  mode by the predicted amount. Examples: `examples/world/acoustics_room.json`,
  `acoustics_mars.json`, `acoustics_heated_duct.json`.
- App: every panel says why it is empty and what to do, with one look for empty, loading and
  error states (`hem_ui_state`): the probe plot (no scene, not built, no probes, recording, no
  signal yet), the 3D view and the Scene panel without a scene, and the log; the results views
  use it too, the far field ([IEEE Std 145-2025](docs/standards.md#far-field)) and the S-parameter ([Kurokawa 1965](docs/standards.md#s-parameters)) sweep showing that they are working.
- App: number and text fields and every choice are in the keyboard focus order: Tab reaches
  them, Space or Enter puts the cursor in a field or moves a choice to its next item. Each
  window has its own focus ring, so Tab in one window never moves another's.
- CI: `unit.contrast` checks that every text colour of the theme is at least WCAG AA (4.5:1)
  on every surface.
- Heat transfer (Phase 2.1, docs/physics/heat.md): the `heat` module of the world engine
  solves `rho cp dT/dt = div(k grad T) + Q` on a region's grid, built from the scene's objects
  and the `thermal` groups of their materials (library materials included, with properties
  against temperature). Explicit, backward Euler, Crank–Nicolson and steady-state schemes;
  anisotropic conductivity, harmonic-mean interfaces and contact resistances between objects
  or materials; fixed temperature, heat flux, convection, radiation, combined, symmetry and
  periodic boundaries on the faces of the region and on body surfaces; volumetric sources on
  objects, materials or the region, and a coupled `source` field. Ambient and sky
  temperatures come from the scene's environment. The CPU path runs in double precision, the
  GPU path in single precision on `T - T0`; both keep the energy budget with compensated sums
  and checkpoint bit for bit. Every option is in the option schema (`module.heat`,
  `heat.boundary`, `heat.source`, `heat.contact`, `heat.anisotropy`), so MCP and the scene
  loader check and edit them. Validated in CI against the erfc slab, a steady 3D series
  solution with anisotropy, a composite wall with contact resistance, radiation to a sink,
  the energy budget, checkpoints and the GPU against the CPU. Examples:
  `examples/world/heat_board.json`, `examples/world/heat_mars_plate.json`.
- Heat tools for people, agents and scripts: the document operator `heat.setup` gives an
  object (a region that follows its bounds) or a region a heat module with its options and
  couples another module's power density into it, as one undo step; MCP tools `heat_setup`,
  `heat_report` (temperatures, source and boundary power, the energy budget and the last solve
  of each heat module) and `heat_probe` (temperatures at any number of points, paged).
  `hem-cli world scene.json` runs any world from the command line: `--until`, `--window`,
  `--set PATH=VALUE` for any scene property (checked against its option), `--heat KEY=VALUE`,
  `--heat-scheme`, `--heat-device`, `--ambient`, `--probe FIELD@X,Y,Z` series to CSV ([RFC 4180](docs/standards.md#csv)), and
  `--save-checkpoint` / `--load-checkpoint` to stop and resume. New public calls:
  `hem_world_build`, `hem_world_module_count`, `hem_world_module_name`, `hem_world_field_at`
  and `hem_scene_json_set`.
- Electromagnetics in the world engine: the `em` module runs the scene's continuous-wave
  sources on the FDTD solver to a periodic state and publishes the cycle-averaged absorbed
  power density `em.loss_density` (`½ (σ + ω ε0 ε'') |E|²`, conductivity and dispersive
  losses) on the domain's cells. Coupled into `heat.source` it heats bodies; with `heat.T`
  coupled back, materials listed in its `dependence` take eps_r and sigma at their objects'
  temperature and the fields are solved again as it moves (a quasi-static loop; Picard
  coupling also works). Validated against the transfer-matrix absorption of a lossy slab and
  the resulting temperature rise; a cross-domain test drives it all through entity
  operators: the entity's material sets the EM loss, the loss heats it, and its temperature
  changes its permittivity ([IEC 80000-6:2022](docs/standards.md#em-quantities)) and conductivity. Options in the schema (`module.em`,
  `em.dependence`).
- Radiation between surfaces: boundary faces of type `exchange` form gray diffuse
  enclosures with view factors from deterministic Monte Carlo ray casting through the
  region's cells (periodic axes wrap; energy-conserving irradiation; cut-cell areas and true
  normals on curved bodies) and a radiosity solve before
  every step; validated with infinite parallel plates and concentric spheres. Options
  `exchange_rays` and `exchange_seed`.
- Radiation exchange: the view factors' rays are cast on the GPU when the heat module runs
  there (the same counter-based rays as the CPU), and the radiosity follows on the CPU.
- Phase change in heat conduction: materials with a melting point and a latent heat of
  fusion melt and solidify by the enthalpy method with a mushy zone (explicit, and Newton
  with enthalpy correction for the implicit schemes); validated against the Stefan problem,
  with the latent heat in the energy budget. Options `phase_change` and `mushy_range`. It runs
  on the GPU as well as the CPU (explicit, backward Euler and Crank-Nicolson).
- Shared numerics: variable-coefficient 7-point operators and their Jacobi-preconditioned
  conjugate-gradient solver on the CPU (`numerics/stencil.h`) and the GPU
  (`hem_gpu_stencil_*`), and physics modules' own kernels in the numerics command stream.
- World: a module kind can prepare its configuration from the scene for its region's grid;
  module kinds can keep their option sets with their code (joined into the one registry of
  `src/schema/`). Heat options apply only where they mean something: the solver tolerances to
  the implicit schemes, Newton's to the steady state, the explicit safety factor to explicit
  stepping, and each boundary value to its boundary type. The app edits lists of entries (a
  heat module's boundaries, sources, contacts, anisotropy) with add and remove, and property
  paths reach into them (`physics/heat/boundaries/0/h`).
- App: context menus in every window: a view window's slice, 3D view and result plots (far
  field, S-parameters and photons: their exports and the working area's views), and a panel's
  own window (with Put back in the main window). The rows are the same commands as the menus,
  the command palette and the agent tools; "at the pointer" commands act where that window was
  clicked.
- Thermodynamics (Phase 2.5, docs/physics/thermo.md): equations of state as functions every
  module can call — ideal gas, Peng–Robinson ([Peng and Robinson 1976](docs/standards.md#peng-robinson)) real gas (with departure functions for
  enthalpy, entropy, heat capacities and speed of sound), incompressible liquids, and water
  and steam by IAPWS-IF97 ([IAPWS R7-97(2012)](docs/standards.md#iapws-if97)) (regions 1, 2 and 4, matching the release's verification tables
  to their nine digits) — with presets for air, nitrogen, oxygen, argon, carbon dioxide,
  methane, hydrogen, helium and water; ice sublimation (IAPWS 2011); and moist air:
  humidity ratio ([ASHRAE Fundamentals ch. 1](docs/standards.md#psychrometrics)), relative humidity, dew and frost point, thermodynamic wet bulb, enthalpy and
  density (ASHRAE). MCP tools `thermo_state` and `psychrometrics`.
- App: every setting of the world model is now editable in the app. The scene tree has a
  **World** group: World (run length, window, time axis), Environment (gravity, ambient medium,
  radiation, magnetic field), and the Frames, Regions, Physics, Couplings and Outputs lists
  with Add and Remove. Materials show their thermal, fluid, mechanical, acoustic and phase
  change properties (single values or temperature tables), and objects show their frame. Every
  change goes through the same document operators MCP uses, is checked by the scene loader
  (a refused change says why and changes nothing) and is one undo step.
- Options that apply only in some contexts say so (`applies_when`: an output's axis and
  position only for slices, its point only for series). The app hides them where they do not
  apply; MCP `prop_set` refuses them with the reason; whole entries and patches still load and
  their replies carry `warnings` naming each ignored key with the same reason.
- A material's density is one value shared by its groups (`shared` in `options_schema`): it is
  now written in every group present instead of only the first; setting it in any group sets
  it in all and removing it from any group removes it from all, each as one undo step, so it
  reads back where it was set. The app says which groups share it ("Shared with Thermal,
  Acoustic"). Older files load unchanged.
- CI: `unit.option_parity` checks that every registered option is reachable from the app and
  from MCP. For settings kept as JSON ([RFC 8259](docs/standards.md#json)), the app's inspector and MCP `prop_set` must accept or
  refuse each value alike and give the same scene; struct-bound options are read back with
  `prop_get` and set again with `prop_set`.

### Changed

- App: each window has its own state (`HemWindow`: surface, UI, fonts, views, camera, layout,
  input) instead of having its state swapped in and out of the app's while it is drawn; every
  window shares one document, selection, undo history and run, so an edit or an undo in any
  window shows in all of them at once. **Open windows ▸** starts with **Main window**.

- World engine: the module interface is versioned for plugins. `HemModuleClass` starts with
  `abi_version` and `struct_size` (`HEM_MODULE_CLASS_HEADER`); a class built for another major
  version is refused with a message naming both versions, and `hem_world_module_abi()` reports
  this build's version. Callbacks are appended within a major version: the world copies each
  class as far as its `struct_size` goes and reads the rest as NULL, so the class need not
  outlive the world. `create` returns 0 or -1 with a message and hands back the state, which
  may now be NULL for a module without state.

- One option schema: the scene item sets (`src/schema`) and the world model's sets
  (`src/world/options`) are one module, `src/schema/`, with one option type and one registry.
  Options carry a label and help for people, struct binding for the app's item editors, and
  references, nested sets, defaults and flags (animatable, read-only, advanced) for the world.
  Saved scenes are unchanged.
- MCP: `options_schema` lists every option set (scene items, materials and their physical
  groups, the world model and the operators' parameters), each with `location`, `bound`, a JSON
  schema that includes nested sets, and its options with labels, defaults and flags. The
  previous fields (`id`, `title`, `json`, `schema`) are still there. `world_schema` reads the
  same registry and so now also lists the scene item sets.

### Fixed

- Fluid: the energy budget counts the compression (acoustic) energy, so it closes in
  transient flow too, not only in steady flow (`compression_energy` in the report, MCP
  `fluid_report` and `hem-cli world`).
- Fluid: the pressure outlet no longer blows up when vortices leave through it near tau 1/2
  (the cylinder example at Re 117 and Mach 0.1 did after about 22 D / U with the regularised
  and BGK collisions). Anti-bounce-back reflected the outgoing non-equilibrium back in; the
  outlet now takes the stable zero-gradient outflow's populations and moves the whole cell,
  every direction alike, to the outlet's density, and pressure and outflow faces take a
  `sponge`: an absorbing layer where the relaxation time rises towards 1 at the face. The
  example is back at Re 117 and Mach 0.1, with BGK (stable to its 90 s end); at that tau the
  regularised collision still goes unstable in the wake and TRT at the inlet (documented).
- App: dim text and the alert red meet WCAG AA on a selected or hovered row too (they were
  4.0:1 and 3.9:1 there); dim text is #8B9791, alert red #FF5D54.
- App: an edit dragged or typed in a view window or a panel's own window becomes one undo
  step, as in the main window (the undo step was taken from the main window's state only).
- No mutable statics left in the core and the MCP server: the CRC-32 table of world
  checkpoints is a constant table instead of one filled on first use, the material library's
  names come from a table generated at build time from `data/materials/library.json` instead of
  a cache filled on first use, and the MCP server's send lock belongs to each server instead of
  the process (two servers in one process no longer share it, and it is freed with the server).

## [1.5.0] - 2026-12-10

### Added

- Entities with aspects (docs/architecture.md): a scene object carries its shape, material
  (with its physical property groups), frame, and a **physics aspect**: regions with
  `entity` follow the object's bounds, so editing the object reshapes the simulation grid and
  undoing the edit restores it. New operators `entity.physics.attach`, `entity.physics.detach`,
  `entity.rename` and `entity.remove` keep every reference whole. The MCP tool `entity_get`
  shows an object with all its aspects. One time axis: `world.playback_rate` and
  `world.time_offset` map simulation time to animation and timeline time. A cross-domain CI
  test edits shape, material and physics through operators, undoes them, and checks that the
  scene and the world validate again after every step.
- App: commands at a place, in the menus, the palette, the context menus and the agent link:
  **Rename** (F2: the cursor goes to the Name field in Properties), **Hide** (H) / **Isolate** (I) /
  **Show all** objects in the 3D view (a view setting kept with the preferences, not in the
  scene), **Probe at the pointer**, **Cut across here** and **Slice through the selection**,
  **Copy value at the pointer** and **Copy probe values**, **Replay from the start** and
  **Back to live**, the log's **Copy line**, **Copy all** and **Clear**, and **Collapse** for
  each panel. New agent tools in the app: `view_visibility`, `slice_set`, `probe_add_at`,
  `timeline_seek`, `log_get`, `log_clear` and `panel_set`, and for the view windows
  `window_open`, `window_close` and `window_list`; the app's state lists the hidden objects,
  the panels and the open windows. `app_control` also takes `speed`, `layout`, `apply`,
  `revert`, and `effects` / `scroll_zoom` in `view`. The app's log is thread-safe (the UI
  reads a snapshot; Clear no longer races with lines from other threads).
- App: **context menus**. A right click (two-finger click or Control + click on macOS,
  Shift+F10 or the Menu key) opens a short menu of what is under the pointer: the working
  area (Duplicate and Delete for the selection, Insert, Fit view, the view and the field
  display), a scene tree row, the probe plot (exports), the timeline (run, step, reset) and
  the other panels (the layout). Every item is a command of the menus, built from the same
  model, with its shortcut; in 3D the right click selects the object first. A right drag
  still pans.
- App (macOS): the menus are in the **system menu bar** at the top of the screen instead of
  the window: HEM (About, Settings, Services, Hide, Quit), File, Edit, Insert, Simulation, View,
  Display, Agent, Window (Minimize, Zoom, Bring All to Front) and Help with the system's
  search field. They hold the same items as the in-window menus with their shortcuts, check
  marks and enabled state, rebuilt each time a menu opens; key presses still go to the app's
  own keyboard handler, so each shortcut acts once and not while a text field has focus.
  The top bar keeps the mark, the name and the readouts. `HEM_INWINDOW_MENU=1` keeps the
  menus in the window. Windows and Linux keep the in-window menus.
- Branding: the Harcorp Industries mark and wordmark in the welcome screen's header and in
  About (with "HEM by Harcorp Industries", the copyright and a link to https://harcorp.ai);
  the window title reads "scene — HEM — Harcorp Industries" (a dot while there are unsaved
  changes); `hem`, `hem-cli` and `hem-mcp --version` add a credit line; the MCP server's
  title is "HEM by Harcorp Industries" with the site; Windows executables carry a version
  resource (company, product, copyright); the installer, the macOS Info.plist and the Linux
  desktop entry name the company. The images are embedded at build time and decoded with
  stb_image (pinned by SHA-256 like stb_image_write).
- MCP: `options_schema` lists every scene item's and setting's options as JSON schema (the
  description the app's editors are drawn from), all of them or one set by id.
- App: **Find a command** (Cmd/Ctrl+K, or Help > Find a command): type part of any command's
  name and run it with Enter. Every item of every menu and submenu is listed with its menu
  path and shortcut, and settings that are on are marked.
- App: an **Insert** menu with everything a scene can hold, grouped under Geometry, Sources,
  Measurement, Materials and Charged particles (it was Edit > Add). The Scene panel's
  button is now **Insert** and shows the same groups.
- App: a **Display** menu for how the field is drawn: the slice plane, the field component,
  the colour map, the range and scale, the overlays, particles and the 3D volume (they were
  part of the View menu, which now holds the working-area views, the panels and the
  navigation setting). Long menus are grouped under dim captions.
- App: an **Edited** tag next to the run state in the top bar while the scene has unsaved
  or unapplied changes; its tooltip says which and the key that deals with them.
- App: the Simulation panel's **Grid** and **Display** sections fold (click the title or its
  chevron); the folded state is kept between sessions.
- Numerics: a shared GPU numerics library for the coming physics modules (`src/numerics/`,
  `shaders/numerics/linalg.wgsl`, docs/numerics.md): sums and dot products, exclusive scans and
  stream compaction, Philox random numbers identical on the CPU and GPU, and Poisson solves
  (Jacobi, conjugate gradients, geometric multigrid) with a double-precision CPU reference.
  Internal; not part of the SDK yet.
- World engine core (experimental, `include/hem/world.h`, docs/world.md): regions with their own
  grids, physics modules behind a table of callbacks, fields with SI units ([SI Brochure 9th ed.](docs/standards.md#si-units)) checked at both ends,
  couplings between regions (trilinear or integral-keeping conservative transfers, on the CPU and
  the GPU), a multi-rate scheduler with sub-cycling, direct, time-averaged and Picard-iterated
  couplings, and energy bookkeeping per coupling and per module.
- World checkpoints (`hem_world_save` / `hem_world_load`): one versioned file with a CRC-32 on
  the header and every chunk; a restored world continues bit for bit, and damaged, truncated or
  mismatched files are refused without touching the world.
- Scene format version 2 (docs/scene-format.md): material properties for heat, fluids,
  structures, acoustics and phase change (constants or tables against temperature), a built-in
  material library in which every value names its source (`"library": "copper"`), and the world
  block (regions, physics, couplings, outputs). Version 1 files load unchanged and scenes that use
  nothing new still save as version 1.
- MCP parity for the world model: one declarative option schema per setting group and module kind
  (`src/world/options.c`: type, unit, range, default, meaning), read by the scene loader and the
  MCP tools alike; `world_schema`, `material_physics`, `material_library` (built-in and session
  libraries), the version 2 lists in `item_add` / `item_update` / `item_remove`, and worlds built
  from a scene (`world_open`, `world_step`, `world_run`, `world_status` with the energy budget,
  `world_fields`, `world_field_read`, `world_checkpoint`, `world_close`). Two reference module
  kinds, `source` and `relaxation`, run in the world now. A CI test sets every option of every
  schema through MCP and checks every stored key has a schema.
- World engine anywhere and at any scale: a tree of reference frames (fixed, rotating, moving,
  East-North-Up on an ellipsoid) with time-dependent transforms, regions and objects placed in
  frames, double-precision positions with a floating origin per region for the GPU, per-module
  unit scales converted at couplings, and an environment (gravity uniform or point mass with J2,
  ambient pressure, temperature, density and composition, radiation, magnetic field uniform or
  dipole) that modules read through the field registry. Scene keys `frames`, `environment`,
  `regions[].frame`, `objects[].frame`, `physics[].units`; MCP `world_frames`,
  `world_environment`, the `frames` list and the option sets for all of it.
- Option schemas describe any entity: new `reference` (to a frame, region, ...) and `array`
  types, and `animatable`, `readonly` and `advanced` flags, published by `world_schema`; frame,
  region and environment references use them, and the moving parts of frames, the environment
  and the source module are marked animatable.
- MCP: every safety limit (calls in progress, jobs, file size, worlds, windows, library,
  subscriptions, page size, HTTP connections, body size and read time-out) is configurable with
  a flag or a `HEM_MCP_*` environment variable, has a generous default and is reported in the
  `initialize` capabilities; there is no rate limiting. Long answers are paged with cursors
  instead of cut off (`tools/list`, `world_field_read`, photon hits). `resources/subscribe` on
  scenes, jobs and worlds sends `notifications/resources/updated`; `hem://job/{id}` and
  `hem://world/{id}` are new resources.
- Operators and undo: every scene edit is a named operator (`src/doc/`: `scene.patch`, `item.*`,
  `property.set` / `unset`, `material.physics`) with typed parameters from the option schema, and
  a step in a per-scene undo history kept as JSON merge patches. MCP: `op_list`, `op_call`,
  `batch` (all or nothing, one undo step), `prop_get` / `prop_set` (any property by path, checked
  against its option), `undo`, `redo`, `history`; the existing edit tools go through the
  operators and are undoable.

- App: every option of the scene format can now be edited in the app. New editors for the
  plane wave, ports, the S-parameter sweep, field monitors, photon detectors, the far-field
  box, the boundaries of each face and the PML ([Roden and Gedney 2000](docs/standards.md#cpml)) settings, a material's dispersion terms
  (Lorentz, Drude, Debye), a waveform's delay, the run length as steps or as a time, and
  names. All of them can be inserted from Insert (and deleted or duplicated where that
  makes sense), and the scene tree lists them under Sources and Measurement.
- Option schema (`src/schema/options.h`): one description of every editable option (JSON
  key, label, help, type, unit, range). The app's editors are drawn from it, its help lines
  are the editors' tooltips, `hem_option_set_json_schema()` gives the same description as
  JSON schema for agents, and `unit.options` checks that every option reaches the scene
  file.
- App: **Settings** (File > Settings..., Cmd/Ctrl+,) gathers the app's settings by category:
  General, Navigation, Simulation, Display and Device.
- App: keyboard focus. Tab and Shift+Tab move a focus ring over buttons, switches, segmented
  controls and scene tree rows; Space or Enter activates it, Esc drops it.

- App: every option of the scene format can now be edited in the app. New editors for the
  plane wave, ports, the S-parameter sweep, field monitors, photon detectors, the far-field
  box, the boundaries of each face and the PML settings, a material's dispersion terms
  (Lorentz, Drude, Debye), a waveform's delay, the run length as steps or as a time, and
  names. All of them can be inserted from Insert (and deleted or duplicated where that
  makes sense), and the scene tree lists them under Sources and Measurement.
- Option schema (`src/schema/options.h`): one description of every editable option (JSON
  key, label, help, type, unit, range). The app's editors are drawn from it, its help lines
  are the editors' tooltips, `hem_option_set_json_schema()` gives the same description as
  JSON schema for agents, and `unit.options` checks that every option reaches the scene
  file.
- App: **Settings** (File > Settings..., Cmd/Ctrl+,) gathers the app's settings by category:
  General, Navigation, Simulation, Display and Device.
- App: **view windows** (View > Windows). A new view window is a second working area with
  its own view, plane and camera (a slice and the 3D view side by side, or a field and its
  far field); the Scene panel, the Simulation panel and the log can each move to a window of
  their own and back (the restore icon in the panel's title, the menu item, or closing the
  window). Every window keeps the theme, bakes its fonts for its own display and takes the
  mouse, trackpad and keys like the main window; open windows come back at the next start.
- App: keyboard focus. Tab and Shift+Tab move a focus ring over buttons, switches, segmented
  controls and scene tree rows; Space or Enter activates it, Esc drops it.

### Changed

- HEM's full name is **Holonomic Estimation Machine**: shown under HEM in About, in the README
  banner and on the repository's social card. A new `packaging/make_brand.py` renders the
  banner and the card (Inter, the lotus mark, "Powered by" Harcorp Industries) in CI.
- New HEM mark, the faceted lotus atom: eight solid diamond petals (the tips of four orbits)
  around a solid nucleus, white on a flat near-black tile. It replaces the wave mark in the
  top bar, the welcome screen and About, and the dipole app icon in every package
  (`packaging/make_icons.py`); SVG versions are in `assets/brand/` (`hem_icon.svg`,
  `hem_mark.svg`, `hem_mark_dark.svg`).
- GPU solver: fewer dispatches per step, with bit-identical results. The step counter moves on
  inside the H update instead of in a one-thread dispatch of its own, every DFT monitor is
  accumulated by a single dispatch (a far-field box alone had six), and probes and lumped-port
  voltages are recorded together. A plane wave with a far-field box and a monitor goes from 14
  dispatches per step to 7, a dipole in a CPML box from 4 to 3.
- DFT monitors, far-field faces and photon detectors accumulate every N steps instead of
  every step, on both solvers. N is chosen from the measured spectrum of the sources and
  the plane wave (everything within 120 dB of the peak) and the monitor frequencies, with
  the sampling rate at least twice the Nyquist rate of the DFT summand, and the sum hands
  over smoothly to every step near the end of the run, so fields that have not died away
  (static charge, ringing) are summed exactly too; particles and short runs keep N = 1. New scene key `time.dft_decimation` (`"auto"` or a number; 1 restores the old
  behaviour), `hem-cli run --dft-decimation`, `HemScene.dft_decimation` and
  `HemSolverInfo.dft_decimation` (both take reserved space; the ABI is unchanged).
- GPU solver: optional tiled field updates through workgroup memory (`HEM_GPU_TILING=1`,
  `HemSolverOptions.gpu_tiling`, `hem-cli run --gpu-tiling on`), bit-identical to the plain
  kernels. Off by default.
- Several GPUs: `hem-cli run --gpus N|all` (`HEM_GPUS`, `HemSolverOptions.gpu_count`) cuts
  the grid into slabs, one per GPU, with deep ghost layers swapped through the host every
  few steps (`--halo`, `HEM_HALO`; chosen from the swap latency by default). Bit-identical
  to one GPU. Particles need one GPU; lumped ports are never cut. Only useful on machines
  with more than one GPU.
- GPU benchmark: prints a digest of all results; the bench workflow reports whether a change
  left them bit-identical.
- App: one name per thing across menus, panels and tooltips: Scene panel and Simulation
  panel (not columns), Display (was Field view), Colour map (was Colours), Insert (was Add),
  Point source. The pre-run checks say **No issues** instead of "Ready", which the top bar
  uses for the run state (both said different things at once while running).
- App: the Properties title names the selected item ("Properties · sphere").
- App: Welcome screen is in the Help menu only (it was in File too).

## [1.4.1] - 2026-12-09

### Fixed

- App: a light tap on a trackpad (tap to click) now works everywhere. Buttons only saw a press
  when it lasted into the next frame, so a quick tap was often missed and a firm click was
  needed; every press and release now reaches the UI, one per frame.
- App: dragging the 3D view to orbit works while the volume view is on. Its colour bar is
  drawn in a window that covers the whole view, and that window was taken for a control, so
  the drag (and two-finger orbit) was ignored.
- App: a click acts where the pointer is at the moment of the press, not where it was when
  the last frame began.

## [1.4.0] - 2026-12-09

### Changed

- App: when nothing moves, the app waits for input instead of drawing 60 frames a second
  (it draws once a second for the clock, and any input or agent request wakes it at once),
  which saves battery and keeps the GPU cool. While a run moves, the solver's steps run on
  the GPU while the app builds the frame.
- Particles: the kinetic and field energies are summed on the GPU and the particles drawn
  are an even sample picked on the GPU, both read back asynchronously. The app no longer
  copies every particle back twice, five times a second, nor every field value once a
  second, and the field energy now shows on grids of any size. `hem_solver_particle_stats`
  on the GPU backend uses the same sums instead of reading every particle and field back.
- The CPU reference solver runs on all processor cores: the H and E updates are split over a
  thread pool by blocks of grid planes, and the cells away from the x faces and the x PML go
  through plain per-component loops that compilers vectorise. Fields are the same bit for
  bit whatever the thread count. `HEM_THREADS=N` sets the count (default: one per
  processor, up to 16, on grids of 65,536 nodes or more).
- Particles on the CPU: the push and the current deposit run in parallel (private current
  buffers summed in a fixed order), removal keeps the particles' order, and runs are
  reproducible for a given thread count.
- CPU plane-wave corrections visit only the nodes next to the TFSF faces, and the periodic
  copy only the boundary planes, instead of the whole box or grid.
- Far-field (RCS, [IEEE Std 686-2024](docs/standards.md#rcs)) evaluation computes the phase from per-axis tables instead of a cosine
  and a sine for every sample on the box, several times faster per direction.
- CI: an informational benchmark job times the CPU solver against the base revision.
- GPU solver: the particle current is summed in 64-bit fixed point with integer atomics
  instead of compare-and-swap float adds, so a particle run gives the same fields bit for bit
  every time, and the E update applies and clears it in the same pass (no extra pass over the
  grid). The held-voltage sum covers only the held region.
- GPU solver: the plane-wave corrections run over slabs around the faces of the box instead
  of its whole volume; DFT monitors and the far-field box use phasors computed on the host in
  double precision for each batch of steps (no trigonometry per cell, and the phase stays
  exact on long runs) and read each field component once for all frequencies; slice reads
  normal to x pack the plane on the GPU instead of copying the whole component; E and H come
  back in one transfer, and readbacks reuse one staging buffer.
- `HEM_FIELD_WG="x,y,z"` sets the workgroup shape of the field updates (for benchmarks), and
  `.github/workflows/bench.yml` times a CPML box, a plane-wave RCS run and a one-million
  particle plasma against a base ref.
- App: trackpad-friendly navigation. Two-finger scrolling pans the slice and orbits the 3D
  view (Shift: pans it), pinch zooms about the pointer (macOS; on Windows precision
  touchpads and with Cmd/Ctrl + scroll everywhere), dragging pans the slice, Shift or
  Option/Alt + drag pans the 3D view without a right button, scrolling over the timeline
  steps through the recording, and lists and menus scroll by the distance the fingers
  moved. On macOS a two-finger rotation turns the 3D view and a two-finger double tap fits
  it. A mouse wheel still zooms; View > Trackpad scroll zooms brings the old behaviour back
  for trackpads.
### Fixed

- MCP: a tool call keeps every job it looks up alive until it ends, so `job_close` running
  at the same time as `particles` (or any results call) no longer frees the job under it;
  `job_close` waits for those calls, and a closing job cannot be continued.
- Particles: an emission plane at the first node of a periodic axis read the field outside
  the grid (CPU) or the wrong field (GPU); the plane now needs a cell on both sides.
- Particles: `hem_solver_add_particles` skips positions or momenta that are not finite (one
  NaN particle used to spread NaN through the whole field).
- MCP and app: values from a diverged run (inf, NaN) no longer reach integer conversions in
  the phase-space, trace and photon pictures or the particle colour ramp.
- The 3D view rebuilds the volume's depth binding when its render targets are recreated.
- Labels cut to fit (menus, the About sheet, ellipsised text) no longer split a UTF-8
  character; `hem-cli` checks one more allocation; a run with no photons no longer reports
  "out of memory".
- Tests: `unit.si_units`, `unit.volume_map` and `unit.scale` were never run by CI (no
  label); configuring now fails for any test without a `unit`, `gpu` or `gui` label.

### Security

- CSV files (probes, particles, collected charge, photons) prefix cells that start with
  `=`, `+`, `-` or `@` with `'`, so spreadsheet programs do not run scene names as formulas.
- `--record` passes the video path to the shell quoted; Linux save dialogs no longer take a
  scene name starting with `-` as an option.
- MCP: `photons` lists at most 100,000 hits per answer, and `particle_trace` waits for a run
  slot like a job instead of each call holding its own solver; `app_control` `open` checks
  its path like every other tool.
- Every downloaded dependency (wgpu-native for each platform, GLFW, cJSON, stb, Nuklear and
  the fonts) is checked against a pinned SHA-256.
- CI: UBSan findings are fatal (including float-to-int overflow), the app runs under ASan and
  UBSan, and new jobs run ThreadSanitizer, cppcheck (blocking), clang-tidy and the MSVC code
  analyser (both reporting their findings as warnings).
- MCP: job status (state, progress, cancel) is read and written under consistent locks (a
  data race found by ThreadSanitizer).

## [1.3.0] - 2026-12-08

### Added

- App: the field as a volume in the 3D view. **Cloud** draws the field strength as a glowing,
  see-through cloud (emission and absorption, the slice's colour map and range); **Isosurface**
  draws surfaces where the field reaches a level in dB below the range, shaded, one or two
  levels (signed components: positive and negative lobes in their own colours); **Cloud and
  isosurface** combines them. Rays stop at solid objects, X-ray mode shows the volume through
  them, and the slice plane can stay on. View > Volume (3D) sets the threshold, opacity,
  levels and quality, the 3D toolbar and the **B** key switch the mode, and the settings are
  kept between sessions. The volume follows the live field each frame, sampling up to
  256 points per axis (8 M in all; larger grids are strided) and leaving the absorbing layers
  out unless they are shown. The agent link's `app_control` view action takes the same
  options.

## [1.2.0] - 2026-12-08

### Added

- MCP tools `particles` (totals now and over time, charge and current collected by each
  object, energy histogram in eV, phase space as numbers and a density picture, filtered by
  species and region) and `particle_trace` (follows up to 64 particles step by step, with a
  picture of the tracks), a `beam_study` prompt, and particle counts in scene summaries.
  The item tools edit `species` and `particle_sources`; `scene_patch` edits `particles`.
- `hem-cli run` writes `particles.csv` (totals over time with the charge each object
  collected) and `collected.csv` for scenes with particles, and `--particle-dump N` writes the
  particles every N steps to `particle_dump.csv`.

- Charged particles (particle-in-cell, [Birdsall and Langdon](docs/standards.md#pic)), CPU reference solver: `species` (electron, positron,
  proton or ion presets, or any charge and mass), `particle_sources` (beams through a disc
  and plasmas loaded with a Maxwellian distribution) and `particles` settings (store size,
  seed, uniform external E and B) in the scene format. Relativistic Boris push, linear-shape
  field interpolation from the Yee grid and Esirkepov charge-conserving current deposition
  feeding the E update; particles are absorbed by PEC objects (collected charge per object)
  and the boundary, and wrap on periodic axes. C API: `hem_scene_add_species`,
  `hem_scene_add_particle_source`, `hem_solver_particle_stats`,
  `hem_solver_collected_charge`, `hem_solver_read_particles`, `hem_solver_add_particles`.
  Pre-run checks for the plasma frequency, the Debye length and the particle store.
- Charged particles on the GPU: the push, the current deposit (compare-and-swap float
  atomics), absorption and injection run as compute kernels, with indirect dispatches sized
  on the GPU and freed slots reused without a compaction pass. The `auto` backend now picks
  the GPU for scenes with particles, and the app runs them.
- `emission` particle sources: space-charge-limited ([Child 1911, Langmuir 1913](docs/standards.md#child-langmuir)) emission from a plane (Child-Langmuir
  current in a planar diode, checked on the CPU and the GPU), and `particles.hold_voltage`:
  an ideal source between the end walls holds the `static_e` voltage across a diode.
- Photon detectors (light as particles): a monitor of type `photon_detector` records the
  energy flux of the wave through a plane at one frequency and draws detection events from
  it, each landing with probability proportional to the local flux (semi-classical; quantum
  states of light are not modelled). It reports the energy and the number of photons per
  hertz that crossed it.
  - App: a **Photons** view where the photons build up the pattern one by one, with a
    histogram against the curve the wave predicts, an intensity view and CSV export.
  - MCP: a `photons` tool (events, histogram with chi-square, picture, CSV).
  - `hem-cli run` writes `photons_<name>.csv` for each detector.
  - C API: `hem_solver_detector_info`, `hem_solver_read_detector_flux`,
    `hem_solver_detector_hits`, `hem_solver_write_photons_csv` and
    `HemSolverInfo.n_detectors`.
  - Example: `examples/double_slit.json`.
- Scenes at any scale down to 10 nm cells and up to optical frequencies: the app's editors
  take 1 pm to 10 km, 1 Hz to 100 PHz; pre-run checks, S-parameter and far-field labels
  use SI prefixes; imported STL meshes pick m, mm, µm, nm or pm to fit the domain. New
  example `nano_gold_sphere.json` (a 100 nm Drude gold sphere on 5 nm cells) and a test
  that the same scene at 1 mm and at 10 nm cells gives the same probe signals.
- App: Smooth field (View menu, on by default): the slice is interpolated between cells at
  the screen's full resolution and material outlines are drawn one screen pixel wide on the
  cell edges, crisp at any zoom; the 3D view's slice is interpolated too. The agent link's
  `app_control` view action takes `smooth`.
- App: a resizable layout. Every gap between panels is a splitter (resize cursor, double-click
  for the default size, limits so nothing collapses into nothing); Scene and Properties, and
  Simulation and Probes, are now separate panels with their own splitter; sizes and panel
  states are kept between launches and hold their meaning at any display scale.
- App: collapse a side column or the log to a thin strip (chevron in its title), hide them
  (View menu, Cmd/Ctrl+1, 2, 3), focus on the working area (Cmd/Ctrl+Shift+F, or the button
  beside the view tabs) and back, full screen (F11), and View > Reset layout.
- App: everything that can outgrow its area scrolls: each panel, the agent card, the
  keyboard shortcuts list and long menus at short window heights.

- App: charged particles in the app. Particles near the slice are drawn as points and all
  of them (up to 40,000) as small crosses in the 3D view, coloured by kinetic energy (with
  a legend in eV) or by species (View > Particles, also the slab around the slice); a
  Particles plot under the probes shows the count, kinetic and field energy over the run
  and the current each metal object collects. Species, particle sources (beam, plasma,
  cathode) and the particle settings appear in the scene tree, can be added (Edit > Add),
  edited with SI units (eV, A, T, V/m), duplicated and deleted with undo. The agent link's
  `app_control` view action takes `show_particles`, `particle_color` and `particle_slab`,
  and its state reports the particles. `hem --plane x|y|z` picks the slice for screenshots.
- Examples `electron_beam_cavity.json` (a bunched electron beam through a metal cavity) and
  `plasma_slab.json` (a dipole pulse on a warm plasma slab), also on the start screen.
- C API: `HEM_ITEM_SPECIES` and `HEM_ITEM_PARTICLE_SOURCE` for `hem_scene_item_count`,
  `hem_scene_remove_item` (a species in use can't be removed) and
  `hem_scene_duplicate_item`.

### Changed

- App: a menu bar (File, Edit, Simulation, View, Agent, Help) drawn the same on every
  system, with shortcuts, check marks, submenus and full keyboard use (Alt or F10, arrows,
  Enter, Esc). Opening, saving, undo and redo, exports, run speed, overlay toggles and the
  agent link moved from the panels into it; new: New scene (Cmd/Ctrl+N), Open recent,
  Examples, Export > Screenshot, Apply all fixes, showing and hiding panels, Duplicate
  (Cmd/Ctrl+D), Delete, Apply edits (Cmd/Ctrl+Enter), a keyboard shortcuts sheet (F1) and
  About HEM. Without a system file dialog, Open and Save as ask for a path in a sheet.
- App: the welcome screen has a header (mark, name, version, Open and Continue) and a
  footer (version, GPU, Show at startup, Keyboard shortcuts, Documentation, copyright).
- App: an alignment pass on a 4 px grid: one left edge and label column per panel, one
  baseline for labels and values, one height per row, ellipsis and tooltip for text that
  doesn't fit, a scene tree with a single text column, Field view on a label column, and
  viewport overlays on shared insets with the slice laid out clear of them (the timeline no
  longer covers the slice; "Steps/frame" is no longer clipped).
- App: lengths, times and frequencies are shown with automatic SI prefixes (pm to km, as to
  s, Hz to PHz) and property fields take typed values with units ("10 nm", "500 THz",
  "2.5e-8"); slice rulers pick a round tick spacing for any size.
- Particles that leave through a PEC domain face carry their charge onto the wall, so the
  grid no longer keeps the field of charge that vanished half a cell in front of it.

### Fixed

- App: the log no longer cuts its top line in half while it follows new lines.

## [1.1.1] - 2026-12-08

### Changed

- App: Run, Step and Reset apply pending edits first (as the agent link always did), and
  discarding a run that has taken steps asks first. Undo no longer rebuilds the grid by
  itself.
- App: dim text and the off toggle are brighter (WCAG AA contrast), check notes say
  "Error:" or "Warning:", and saves, exports, warnings and errors also show as a notice in
  the viewport.

### Fixed

- App: Save always writes the scene's own file; after a failed open it no longer overwrites
  the file that failed to load.
- App: the agent link cannot replace a scene with unsaved changes, and its edits wait while
  a confirmation is open.
- App: the display scale follows the monitor on Windows and Linux (HiDPI) and updates when
  the window moves to another monitor.
- App: buttons and toggles act only when the press started on them (an orbit drag that ended
  on Delete deleted the selection).
- App: editing is locked during an S-parameter sweep, the colour bar matches the Viridis
  colour map, and the view tabs, toolbars, agent card, timeline and status bar no longer
  overlap in narrow windows.

- GPU runs no longer fail silently: errors and a lost device reported by the GPU stop the run
  with the reason (`hem_solver_step` returns -1 and `hem_solver_error` says why; the app shows
  the error state), instead of returning zeros or stale fields.
- Every GPU buffer is checked against the device limits before a run, with a clear message,
  and large dispersive, conformal, plane-wave, source and probe kernels no longer exceed the
  workgroup limit per dispatch (65,535).
- Lorentz and Drude poles too fast for the time step (2π f dt ≥ 2) are refused with a
  message instead of blowing up to NaN.
- A lumped port on the high face of a periodic axis no longer gives NaN S-parameters, and
  ports outside the grid are refused.
- RCS at a far-field frequency the plane wave barely excites is an error rather than a huge
  or infinite number; the RCS CSV leaves such frequencies out with a warning.
- DFT monitors keep their phase accuracy on long runs (phase reduced to whole cycles on CPU
  and GPU).
- Touchstone ([Touchstone 2.1](docs/standards.md#touchstone)) files for 5 to 8 ports wrap at 4 pairs per line, as the format requires.
- CSV probe headers quote names that hold commas or quotes.
- Saving a scene refuses meshes built in memory (no file to refer to) and invalid material
  indices instead of writing a file that cannot be loaded.
- `hem_scene_validate` checks material and port counts and probe components;
  `hem_sparams_run` validates its scene; solver functions refuse a NULL solver or buffer,
  `hem_solver_node_position` returns NaN for an invalid node, and
  `hem_solver_monitor_info` sets an error message.
- A double free when memory runs out while building ports, and GPU readback callbacks that
  could write to freed memory after a timeout.

### Security

- `hem-mcp --http` makes up a token and requires it unless `--no-token` is given; tokens are
  compared in constant time, and the app's agent link no longer writes its token to the log
  (`HEM_AGENT_TOKEN` can set a fixed one).
- The HTTP transport refuses foreign `Host` headers (DNS rebinding), reads `Content-Length`
  when it is the last header, limits connections, times out idle clients and grows the
  request buffer as data arrives.
- Scene input is bounded: non-finite numbers are refused, and grids, run lengths, S-parameter
  points and PML cells have limits, so a malformed scene cannot overflow the grid size or the
  STL bins.
- MCP: example names cannot leave the examples folder, `--root` follows symbolic links and
  covers the mesh files a scene names, only regular files up to 256 MiB are read, and tool
  calls, kept jobs and result resolutions are capped.
- `hem-cli` turns folder separators in monitor names into `_` when naming output files.

## [1.1.0] - 2026-12-08

### Added

- `hem-mcp`: HEM as an MCP server for AI agents, written in C on the same core. Tools cover
  scenes (open, create, edit through the scene format, check and fix, save), runs and
  S-parameter sweeps as jobs (progress, pause at a step, continue, cancel), and results
  (probe and port signals, spectra, field slices as pictures and numbers, values at points
  and in 3D boxes, the material map of the grid, DFT monitors, radar cross-section with
  polarisations, S-parameters, export to CSV, VTI and Touchstone), input checks (waveforms,
  material permittivity over frequency, objects at points) and every solver option. Also
  resources (the scene format, a guide, examples, open scenes, result files) and prompts.
  Serves over stdio, or over HTTP on 127.0.0.1 with an optional token. No built-in limits
  on grid size, run length or returned data; `--root` restricts file access when wanted.
  Shipped in every package; `hem-mcp --print-config` prints a client configuration.

- C API: `hem_solver_read_slice` reads one grid plane of a field component; on the GPU it
  copies only that plane. `hem_solver_read_material_slice` gives the material of every node
  of a plane. `HemSolverOptions.gpu_api` chooses the graphics API (Vulkan, Metal, D3D12,
  OpenGL).
- App: **Agent** button. The app hosts the MCP server over HTTP on 127.0.0.1 (with a token)
  so an agent works on the open scene: each change is one undo step, and it can run, pause,
  step, sweep, undo, open scenes, replay the timeline, change the view and take screenshots
  while you watch. `hem --agent-port PORT` starts it at launch.

## [1.0.0-rc.2] - 2026-12-07

### Added

- Start screen: example scenes as cards with a short description, recent files, Open and
  a few tips. It opens at launch (it can be turned off) and from the new Home button in
  the Scene panel; Esc closes it. Recent files are remembered between sessions.
- Pre-run checks in the Simulation panel, each with a one-click fix:
  - nothing excites the fields (Add source);
  - cells too coarse for the highest frequency in use (refine the grid to about 12 cells
    per wavelength, never below what thin wires allow);
  - an object stops less than 3 cells short of the absorbing boundary (enlarge the domain);
  - the run ends before the pulse has crossed the domain (lengthen the run);
  - no probe or other output (Add probe).
  When all is well it shows "Ready" and the cells per wavelength.
- Undo and redo for scene edits (Cmd/Ctrl+Z, Cmd/Ctrl+Shift+Z, buttons in the Scene
  panel), up to 100 steps. Cmd/Ctrl+S saves.
- Unsaved changes: the title bar shows "(edited)", and quitting or opening another scene
  asks whether to save first.
- Timeline: the field view records the plane on screen while the solver runs, so the run
  can be replayed, scrubbed with a slider or stepped with Left / Right, like a video. The
  probe plot marks the replayed step. Recording stays on the GPU (up to 600 frames,
  256 MiB) and restarts when the plane changes.
- Example and validation: a metal-backed absorber layer (eps_r 4, 1 S/m, 5.25 mm) at normal
  incidence, checked against the transmission-line formula from 3 to 10 GHz. It replaces
  the Fresnel half-space on the start screen; that example is still in the folder.

### Changed

- Revert goes back to the last applied state instead of reloading the file.

### Fixed

- A box face lying exactly on a grid plane now always includes that plane's nodes. Before,
  rounding in the node positions could leave the plane outside, which made such a box half
  a cell thinner or shifted it.

## [1.0.0-rc.1] - 2026-12-07

Release candidate for 1.0.0. From this release the C API (`include/hem/`) and the scene
file format (`schema_version` 1) are stable: see `docs/api.md` for what 1.x keeps
compatible.

### Added

- Installable packages: `HEM.app` in a `.dmg` for macOS, an installer for Windows (per-user
  by default, with Start menu shortcuts) and an AppImage for Linux, all with a new
  application icon. Signing and notarization run when the signing secrets are configured
  (see `packaging/README.md`).
- Public solver API, `hem/solver.h`. It creates a solver from a scene on the GPU or the CPU
  reference solver, steps it or runs it with a progress callback that can stop the run, and
  reads probes, fields, DFT planes, port voltages and radar cross-section. It also writes
  CSV and VTK ([Kitware VTK file formats](docs/standards.md#vtk)) files, runs S-parameter sweeps and reports on the GPU device.
  `hem/hem.h` now includes the whole API.
- SDK: a shared library (`libhem.so`, `libhem.dylib` or `hem.dll`) that exports only the
  public API, with the headers and a CMake package (`find_package(hem)`, target
  `hem::hem`). Releases include it as `hem-sdk-<version>-<platform>`.
- Documentation: `docs/api.md` (C API, SDK and compatibility rules) and
  `docs/scene-format.md` (every key of the scene file).
- Every public struct ends with a `reserved` array, so fields can be added within 1.x
  without changing struct sizes. A new test fails if any public struct changes size.

### Changed

- Scene files are checked more strictly:
  - A key with the wrong JSON type is an error. Before, a number given for a name or a `1`
    given for `pec` counted as a missing key.
  - `schema_version` must be the integer 1.
  - Dispersion poles are range-checked.
  - The thin-wire radius limit is checked when the scene loads, not when the run starts.
- Saved scenes store mesh paths relative to the scene file when the mesh is in the same
  folder or below it, so a folder with a scene and its meshes can be moved.
- On Windows, `hem.exe` is a GUI application: no console window opens next to it.
- `hem-cli` uses only the public API.
- Exports fall back to the home folder when the scene's folder is read-only, for example
  the bundled examples inside an installed app.

## [0.14.0] - 2026-12-06

### Added

- 3D view (the **3D** tab, or press V). It shows every object, shaded by material and
  including STL meshes, thin wires and sheets, together with source, probe and port markers,
  the domain, PML, TF/SF and far-field boxes, and the live field slice drawn in place.
  - Drag to orbit, right-drag to pan, scroll to zoom, and press F to fit.
  - Click to select: ray casting against the exact shapes selects the object in the scene
    tree, where it can be edited.
  - X-ray mode makes the fills translucent, to see inside enclosures.
- `--tour DIR` plays a captioned, scripted tour over the bundled examples, and
  `--record FILE.mp4` writes every frame to an H.264 video at 30 fps through ffmpeg (no
  audio). Together they produce a reproducible demo video.

### Fixed

- Greek letters (θ, φ, Ω) rendered as "?" in the far-field legend and readouts: the font
  atlas now includes the Greek and general punctuation ranges.
- Thin-wire and sheet rows in the scene tree read past the type-label table.

## [0.13.0] - 2026-12-06

### Added

- Conformal PEC (Dey-Mittra): with `"conformal": true` in `domain`, curved metal (spheres,
  cylinders, STL meshes, unaligned boxes) is no longer staircased. Each H face cut by a PEC
  surface is updated from the contour integral over its open part, and edges that are only
  partly inside the metal are reopened. Faces with a tiny open area are raised to a floor
  that keeps the scheme stable at the scene's Courant factor; use a Courant factor of 0.5 or
  less for the best accuracy.
  It works the same way on the GPU (one sparse kernel after the H update) and the CPU reference.
- Conformal PEC toggle under *Grid and time* in the app, plus a log line with the number of
  cut faces.
- Validation `validation.conformal`: the TM101 and TE101 resonances of a spherical PEC cavity
  (20 cells per radius) against the analytic values. The error falls from -2.5 % / -1.8 %
  staircased to under 0.1 % conformal.
- Example `pec_sphere_conformal.json`.
- Thin wires (`"type": "wire"`, `start`, `end`, `radius` below half a cell), using an
  effective-medium sub-cell model that generalises Umashankar-Taflove. The wire's edges are
  PEC. The H circulating round it gets mu/w and the radial E leaving it gets eps*w, with
  w = (pi/2)/(ln(d/r) + 0.05) calibrated against the exact impedance of a coaxial line. This
  gives the line inductance and capacitance of the real radius. Scenes with thin wires run at
  a Courant factor of at most 0.95/sqrt(max(w, 1/w)); the time step is lowered automatically
  and the step count grows so the simulated time stays the same. Wires may meet at junctions,
  and lumped ports placed on a wire form its feed gap.
- Sheets (`"type": "sheet"`, a `min`/`max` rectangle that is flat along one axis): zero
  thickness PEC, or resistive with `sheet_resistance` in ohm per square.
- Add item → Thin wire / Sheet in the app, with editable start, end, radius and resistance.
- Validations `validation.thinwire` (impedance of a wire in a square tube vs 60 ln(R/r) at two
  radii, plus stability at 0.49 cells) and `validation.sheet` (reflection and transmission of
  resistive and PEC sheets).
- Example `thin_wire_dipole.json`: a half-wave dipole with an S11 sweep next to a 377 ohm
  sheet.

## [0.12.0] - 2026-12-06

### Added

- STL import: `"type": "mesh"` objects (binary or ASCII STL, `file` relative to the scene,
  `scale` to metres and `translate`). They are voxelised by ray casting with a binned
  acceleration grid. Closed meshes are required, and separate parts must not overlap.
- Add item → Mesh (STL)... in the app, with a native file picker. A new mesh is centred in the
  domain, millimetres are assumed for large files, and scale and offset are editable.
- Mesh C API: `hem_mesh_load_stl`, `hem_mesh_from_triangles`, `hem_mesh_contains`, and the
  retain / release functions.
- Example `stl_corner_reflector.json`: a trihedral corner reflector under plane-wave
  illumination with far-field RCS.

### Fixed

- The far-field transform no longer freezes the window after a run (about 8 s on the
  sphere example): it now runs across frames, and the Far field view shows its progress.

## [0.11.0] - 2026-12-06

### Added

- Results in the app: a Field / Far field / S-parameters switch on the viewport.
- Far-field view: polar bistatic RCS in two full planes per frequency, with peak, backscatter
  and forward values. The pattern is computed automatically when a run with a far-field box
  completes and can be exported as CSV.
- S-parameter view: an interactive sweep that drives each port in turn, |S| and phase plots,
  a Smith chart, a hover readout, and Touchstone / CSV export.
- Release packages now include the example scenes in `examples/`.
- `hem_sparams_alloc` / `hem_sparams_add_column` for drivers that run the per-port
  simulations themselves.

## [0.10.0] - 2026-12-06

### Added

- Add, duplicate and delete objects, sources, probes and materials from the Scene panel.
  New items get unique names and start at the domain centre.
- Native file pickers for Open and Save as: NSOpenPanel / NSSavePanel on macOS, the common
  file dialogs on Windows, and zenity or kdialog on Linux.
- Scene editing C API: `hem_scene_remove_item`, `hem_scene_duplicate_item`,
  `hem_scene_unique_name`, `hem_scene_item_count`.

## [0.9.0] - 2026-12-06

### Added

- Scene editing in the app: editable properties for grid and time, materials, objects,
  sources and probes, with Apply (rebuilds the grid) and Revert.
- Save the edited scene as JSON from the app, and the `hem_scene_to_json` /
  `hem_scene_save_json` C API (lossless round trip, unit-tested on every example).
- Export from the app: the current E/H fields as `.vti` and the probe time series as `.csv`.
- `DESIGN.md` documenting the minimal UI: palette, shape scale, typography, layout,
  components, motion and keyboard shortcuts.

## [0.8.0] - 2026-12-05

### Changed
- Minimal / flat UI redesign: Inter as the UI typeface (JetBrains Mono for numbers and the
  log), floating borderless panels with 8 px corners separated by spacing, quiet title-case
  section headings, icon-only Run / Step / Reset with tooltips, filled primary and tonal
  secondary buttons (6 px corners), rounded toggle switches, recessed segmented control,
  collapsible lists with counts, monospace value columns, status dot in a flat top bar and
  a rounded viewport card with a dot grid (scanlines and tactical brackets removed).

## [0.7.0] - 2026-12-05

### Changed
- Modernised UI: icon buttons in primary / secondary / danger styles with animated hover
  glow and press feedback, letter-spaced labels and a corner notch (corners still <= 3 px);
  segmented control for the slice plane; animated toggle switches instead of checkboxes;
  status tag with a pulsing dot in the HUD; cleaner section headers and roomier spacing.

## [0.6.0] - 2026-12-05

### Fixed
- Desktop app no longer exits when its window is hidden or covered on macOS (surface
  reports "occluded"); rendering pauses while the simulation keeps running.

### Added
- Dispersive materials via auxiliary differential equations: up to 4 Lorentz, Drude and
  Debye poles per material (`"poles"`, `"eps_inf"`), on GPU and CPU; only nodes inside
  dispersive materials carry polarisation state.
- `hem_material_eps()` evaluates the complex permittivity of any material.
- Validation: Drude, Lorentz and Debye half-spaces vs the exact complex Fresnel reflection.
- Near-to-far-field transform (`"far_field"` box around the TF/SF box): six face DFT
  monitors (tangential E, H centred on the face) and equivalent-current integration;
  `hem-cli run` writes bistatic RCS cuts to `farfield.csv` (phi = 0 / 90 deg, 1 deg steps).
- DFT monitors generalised to sub-rectangles and arbitrary E/H component sets; H samples use
  their true time (n + 1/2) dt.
- Validation: bistatic RCS of a dielectric sphere vs the Mie series (E- and H-plane).
- Lumped sheet ports (`"ports"`): Thevenin voltage source with internal resistance spread
  over a rectangle of edges, per-port GPU voltage reduction.
- S-parameters (`"sparams"` sweep, `hem-cli sparams`): one run per port, power-wave
  normalisation, Touchstone `.sNp` (RI) and CSV output.
- Validation: two shunt ports on a periodic parallel-plate line vs exact transmission-line
  theory (with the Yee dispersion relation), reciprocity and symmetry.

## [0.5.0] - 2026-12-05

### Added
- Periodic boundaries (`"periodic"` on both faces of an axis).
- Axis-aligned plane waves with a total-field/scattered-field box (`"plane_wave"`): any
  direction and polarisation, closed boxes or one-sided injection, exact 1-D incident grid.
- DFT plane monitors (`"monitors"`, type `dft_plane`, up to 8 frequencies) on GPU and CPU.
- VTK ImageData output: `hem-cli run --out-dir` writes monitors as `<name>.vti`,
  `--fields-vti` writes a full E/H snapshot (raw appended binary, ParaView-ready).
- Validation: plane wave on a dielectric half-space vs Fresnel |R| and |T| (3-9 GHz), TFSF
  leakage, DFT monitor consistency; GPU-vs-CPU checks for periodic + plane-wave scenes.
- GUI: plane wave listed under sources and the TF/SF box drawn on the slice.
- Examples: `fresnel_halfspace.json`, `plane_wave_sphere.json`.

## [0.4.0] - 2026-12-05

### Added
- Interactive desktop app (`hem`): tactical dark theme (pointy corners, radius <= 12 px,
  chamfered action buttons, corner brackets), embedded JetBrains Mono font, HiDPI aware.
- HUD status bar: run state lamp, step, simulated time, Mcell/s, GPU memory, adapter, UTC.
- Scene panel (materials, objects, sources, probes, properties), file loading by path or
  drag-and-drop, built-in demo scene.
- Simulation control: run/pause/step/reset, adaptive steps per frame, instability detection.
- Live field slice: GPU extraction to a colormapped texture (night vision, diverging,
  viridis) with material outlines, PML shading, auto range, zoom/pan, crosshair readout,
  source/probe markers and colour bar.
- Oscilloscope probe plot (min/max envelope, per-trace normalisation, log scale) and log panel.
- Non-blocking GPU readback for probe streaming and slice statistics.
- Logarithmic slice colour scale (40 dB default) with auto range that ignores the source cells.

## [0.3.0] - 2026-12-05

### Added
- CFS-CPML absorbing boundaries (Roden & Gedney) per face, added outside the user domain;
  configurable thickness, grading order, sigma factor, kappa_max and alpha_max (`"pml"`).
- Validation: CPML reflection vs a large reference domain (< -60 dB) and Hertzian dipole
  fields vs the exact time-domain solution at three radii.
- GPU-vs-CPU agreement test with CPML; example `examples/dipole_freespace.json`.

### Changed
- Scenes with `"cpml"` boundaries are now accepted (previously rejected).

### Fixed
- Probes and sources placed exactly halfway between two nodes now snap to the same node
  regardless of floating-point noise in the grid origin.

## [0.2.0] - 2026-12-05

### Added
- Scene model and JSON loader (schema v1): domain/grid, materials (eps_r, mu_r, sigma,
  sigma_m, PEC), box/sphere/cylinder objects, current sources with Gaussian, modulated
  Gaussian, Ricker and CW waveforms, field probes.
- 3D Yee FDTD solver on GPU compute (WGSL) with batched submission, plus a CPU reference
  implementation used for verification.
- PEC outer boundaries; per-component material voxelization with lossy E/H coefficients.
- `hem-cli run <scene.json>` writing probe time series to CSV (`--cpu`, `--steps`).
- Validation: PEC cavity resonances vs analytical and exact discrete Yee frequencies
  (CPU and GPU), GPU-vs-CPU field agreement test. Results are published to the CI summary.
- Example scenes: `examples/pec_cavity.json`, `examples/dielectric_sphere.json`.

## [0.1.0] - 2026-12-05

### Added
- Repository scaffolding, license and contribution conventions.
- CMake build (C11) with pinned prebuilt wgpu-native, GLFW and stb fetched at configure time.
- GPU context (instance, adapter, device) with software-adapter fallback for CI.
- `hem-cli` with `--version`, `--gpu-info` and a GPU compute self-test.
- `hem` desktop app: window, WebGPU surface on macOS/Windows/Linux (X11 + Wayland) and the
  tactical viewport backdrop; `--smoke-test` with offscreen PNG ([PNG 3rd ed. (W3C 2025)](docs/standards.md#png)) screenshot.
- CI on Linux (GCC, Clang), Windows (MSVC) and macOS (arm64, x64), sanitizers and format check.
- Release workflow: packaged binaries for Linux, Windows and macOS on version tags.

[Unreleased]: https://github.com/harcorpindustries/hem/compare/v1.14.0...HEAD
[1.14.0]: https://github.com/harcorpindustries/hem/compare/v1.13.0...v1.14.0
[1.13.0]: https://github.com/harcorpindustries/hem/compare/v1.12.0...v1.13.0
[1.12.0]: https://github.com/harcorpindustries/hem/compare/v1.11.0...v1.12.0
[1.11.0]: https://github.com/harcorpindustries/hem/compare/v1.10.0...v1.11.0
[1.10.0]: https://github.com/harcorpindustries/hem/compare/v1.9.0...v1.10.0
[1.9.0]: https://github.com/harcorpindustries/hem/compare/v1.8.4...v1.9.0
[1.8.4]: https://github.com/harcorpindustries/hem/compare/v1.8.3...v1.8.4
[1.8.3]: https://github.com/harcorpindustries/hem/compare/v1.8.2...v1.8.3
[1.8.2]: https://github.com/harcorpindustries/hem/compare/v1.8.1...v1.8.2
[1.8.1]: https://github.com/harcorpindustries/hem/compare/v1.8.0...v1.8.1
[1.8.0]: https://github.com/harcorpindustries/hem/compare/v1.7.1...v1.8.0
[1.7.1]: https://github.com/harcorpindustries/hem/compare/v1.7.0...v1.7.1
[1.7.0]: https://github.com/harcorpindustries/hem/compare/v1.6.0...v1.7.0
[1.6.0]: https://github.com/harcorpindustries/hem/compare/v1.5.0...v1.6.0
[1.5.0]: https://github.com/harcorpindustries/hem/compare/v1.4.1...v1.5.0
[1.4.1]: https://github.com/harcorpindustries/hem/compare/v1.4.0...v1.4.1
[1.4.0]: https://github.com/harcorpindustries/hem/compare/v1.3.0...v1.4.0
[1.3.0]: https://github.com/harcorpindustries/hem/compare/v1.2.0...v1.3.0
[1.2.0]: https://github.com/harcorpindustries/hem/compare/v1.1.1...v1.2.0
[1.1.1]: https://github.com/harcorpindustries/hem/compare/v1.1.0...v1.1.1
[1.1.0]: https://github.com/harcorpindustries/hem/compare/v1.0.0-rc.2...v1.1.0
[1.0.0-rc.2]: https://github.com/harcorpindustries/hem/compare/v1.0.0-rc.1...v1.0.0-rc.2
[1.0.0-rc.1]: https://github.com/harcorpindustries/hem/compare/v0.14.0...v1.0.0-rc.1
[0.14.0]: https://github.com/harcorpindustries/hem/compare/v0.13.0...v0.14.0
[0.13.0]: https://github.com/harcorpindustries/hem/compare/v0.12.0...v0.13.0
[0.12.0]: https://github.com/harcorpindustries/hem/compare/v0.11.0...v0.12.0
[0.11.0]: https://github.com/harcorpindustries/hem/compare/v0.10.0...v0.11.0
[0.10.0]: https://github.com/harcorpindustries/hem/compare/v0.9.0...v0.10.0
[0.9.0]: https://github.com/harcorpindustries/hem/compare/v0.8.0...v0.9.0
[0.8.0]: https://github.com/harcorpindustries/hem/compare/v0.7.0...v0.8.0
[0.7.0]: https://github.com/harcorpindustries/hem/compare/v0.6.0...v0.7.0
[0.6.0]: https://github.com/harcorpindustries/hem/compare/v0.5.0...v0.6.0
[0.5.0]: https://github.com/harcorpindustries/hem/compare/v0.4.0...v0.5.0
[0.4.0]: https://github.com/harcorpindustries/hem/compare/v0.3.0...v0.4.0
[0.3.0]: https://github.com/harcorpindustries/hem/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/harcorpindustries/hem/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/harcorpindustries/hem/releases/tag/v0.1.0
