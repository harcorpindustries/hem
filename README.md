<p align="center">
  <img src="assets/brand/hem_banner.png" alt="HEM: Holonomic Estimation Machine. Powered by Harcorp." width="100%">
</p>

# HEM: Holonomic Estimation Machine

*by [Harcorp Industries](https://harcorp.ai)*

**A GPU world engine**: physics simulation, CAD, electronics design, robotics, 3D content
creation and film/video production in one tool, written in pure C11 ([ISO/IEC 9899:2011 (C11)](docs/standards.md#c-language)) on [WebGPU](https://www.w3.org/TR/webgpu/) (wgpu-native).
Runs on macOS (Metal), Windows (D3D12 / Vulkan) and Linux (Vulkan). Today HEM is a complete
GPU 3D FDTD electromagnetic simulator; the rest is on the roadmap in [PLAN.md](PLAN.md).
It is one universal tool, not a bundle: every object can be designed, wired, simulated, animated, rendered and manufactured in the same document, and every feature is open both to people in the app and to AI agents through MCP ([MCP 2026-07-28](docs/standards.md#mcp)).

> Status: stable 1.x releases. The C API and the scene format (schema version 1) only grow
> within 1.x; nothing is removed or changed incompatibly. See [CHANGELOG.md](CHANGELOG.md).

## Features

- **Electromagnetics:** 3D FDTD (Yee) on GPU compute shaders, with a multithreaded CPU reference
  solver; CPML ([Roden and Gedney 2000](docs/standards.md#cpml)) absorbing boundaries; PEC,
  lossy and dispersive (Drude / Lorentz / Debye) materials; conformal curved surfaces, thin
  wires and sheets; STL meshes.
- **Excitations and outputs:** point sources, plane waves (TFSF), lumped ports; probes,
  frequency-domain monitors, near-to-far-field
  ([IEEE Std 145-2025](docs/standards.md#far-field)) and radar cross-section
  ([IEEE Std 686-2024](docs/standards.md#rcs)), S-parameters
  ([Kurokawa 1965](docs/standards.md#s-parameters); Touchstone,
  [Touchstone 2.1](docs/standards.md#touchstone)), VTK
  ([Kitware VTK file formats](docs/standards.md#vtk)) export.
- **Particles:** charged particles (particle-in-cell,
  [Birdsall and Langdon](docs/standards.md#pic)) that move in the fields and drive them back:
  electron beams, plasmas, space-charge-limited
  ([Child 1911, Langmuir 1913](docs/standards.md#child-langmuir)) emission; photon detectors
  that turn field energy flux into photon counts.
- **App:** live slices, a 3D scene view with the field as a volume (cloud and isosurfaces),
  far-field and S-parameter plots, timeline replay, trackpad gestures, resizable panels.
- **Automation:** headless CLI, a C API and SDK, and an MCP server for agents.
- **Coming next (physics):** heat transfer, acoustics, fluids, structures, gravity, optics,
  quantum and atomic physics, and environments for any world (Earth, Mars, the Moon or a
  custom one), coupled in one scene.
- **Coming next (design suite):** parametric CAD (sketches, features, assemblies, engineering drawings and blueprints with GD&T,
  CAM), electronics (schematics, circuit simulation, PCB layout checked with HEM's own field
  and thermal solvers), and 3D content creation (modelling, sculpting, UVs and texture
  painting, materials, rendering, rigging, animation, VFX, compositing).
- **Coming next (2D and images):** SVG, PDF, DXF and image import that feeds CAD sketches, board art, textures, reliefs, stencils, cutting paths and physics patterns, plus bitmap-to-vector tracing.
- **Coming next (robotics, film, plugins):** robots modelled, wired and simulated with
  physically accurate sensors and controllers; characters and physically accurate films with
  professional editing, colour grading and audio; 3D printing and stencils; and a stable plugin
  SDK so any developer can extend HEM. See [PLAN.md](PLAN.md).

## Components

| Component | Description |
| --- | --- |
| `hem_core` | Core library: scene model, FDTD solver on GPU compute (WGSL), I/O |
| `hem` | Interactive desktop application with live field visualization: slices, a 3D scene view with the field as a volume (cloud and isosurfaces), far field, S-parameters, photons and particles |
| `hem-cli` | Headless runner for batch simulations and automation; writes probes, monitors, photons and charged-particle totals (`particles.csv`, with collision totals when the particles collide with a gas and the released electrons with secondary emission, and `collected.csv`; with secondary emission also `emission.csv` and a printed breakdown verdict); tunes the GPU's workgroup shapes (`hem-cli gpu-tune`), saves, inspects and exports `.hem` projects with their mesh files embedded (`hem-cli project`), stops a run to resume it later bit for bit (`--stop-at`, `--save-project`, `--resume`, `--autosave`), records a field plane while it runs (`--record`), runs a quick look at 16-bit field precision (`--precision preview`), and exports a project's recording as pictures or values (`project export-recording`) |
| `hem-mcp` | MCP server: AI agents build, run and analyse simulations ([docs/mcp.md](docs/mcp.md)) |

`hem-cli` reads numbers strictly: `--steps 10k`, `--until 1h` or a value out of range is refused
with a message instead of being read as 10 steps or 1 s, and a file it writes is checked when
it is closed, so a full disk is reported. The same holds for `hem-cli validate`.
A scene or project may name mesh files only in its own folder: `hem-cli` refuses any other
path, naming it, unless the command has `--allow-outside-meshes`
([docs/scene-format.md](docs/scene-format.md#security)).
While `hem-cli` `run`, `world`, `sparams` or `validate` goes, the Mac stays awake and out of
App Nap and Windows stays out of idle sleep, so a long run in a terminal left alone keeps its
speed ([architecture](docs/architecture.md)).

`hem-cli world` runs a scene's multiphysics world and takes each module's options on the
command line: `--heat`, `--acoustics`, `--fluid`, `--struct` and `--lagrangian KEY=VALUE`,
checked against the module's options, with `--st-device` and `--st-probes FILE.csv` for
structures and `--lg-device` and `--lg-csv FILE.csv` for particles (the CSV ([RFC 4180](docs/standards.md#csv)) has each
particle's position, velocity, for SPH ([Monaghan 2005](docs/standards.md#sph)) liquids its density and pressure and for grains their
radius and angular velocity; a report of each module is printed after the run, with the energy
budget of every module and every coupling, the drag of droplets on their carrier, the material point method's
([Sulsky et al. 1994](docs/standards.md#mpm)) step limit, plastic strain and stress when it has
material points, the SPH step and density error, the grains' sub-steps, contacts and energy
budget and, for a modal analysis, how its solves were made: a banded factorisation or conjugate
gradients; `hem-cli --help` lists every flag).

## C API

`#include <hem/hem.h>` gives the whole API: the scene model (`hem/scene.h`) and the solver
(`hem/solver.h`). `hem-cli` is built from these headers alone.

```c
#include <hem/hem.h>

HemScene scene;
char err[256];
if (hem_scene_load_json("examples/plane_wave_sphere.json", &scene, err, sizeof err) != 0) {
    fprintf(stderr, "%s\n", err);
    return 1;
}
HemSolverOptions opt;
hem_solver_options_init(&opt); /* GPU when available, else the CPU reference solver */
HemSolver *sv = hem_solver_create(&scene, &opt, err, sizeof err);
hem_scene_free(&scene); /* the solver keeps no reference to the scene */

hem_solver_run(sv, NULL, NULL);
double rcs[3];
hem_solver_rcs(sv, 0, 3.14159265358979, 0.0, rcs); /* backscatter, first frequency */
hem_solver_write_probes_csv(sv, "probes.csv");
hem_solver_destroy(sv);
```

The solver also steps in chunks (`hem_solver_step`), reads fields, probes, DFT planes and port
voltages, and writes VTK files. `hem_sparams_run` runs a full S-parameter sweep. Scenes can
also carry charged particles (electron beams, plasmas) that move in the fields and drive them
back (`hem_solver_particle_stats`, `hem_solver_read_particles`).

Each release has an SDK archive (`hem-sdk-…`) with the shared library, the headers and a
CMake package:

```cmake
find_package(hem 1 REQUIRED)   # -DCMAKE_PREFIX_PATH=/path/to/hem-sdk
target_link_libraries(my_tool PRIVATE hem::hem)
```

The library exports only the `hem_*` functions declared in the headers. Inside this source
tree, link `hem_core` to use the same API as a static library.

## Validation and standards

Every solver is checked against analytical or published reference results before it ships, and
the checks follow the procedure of published standards wherever one exists:

- **Electromagnetics:** [IEEE Std 1597.1-2022](docs/standards.md#cem-validation), with
  Feature Selective Validation (FSV) for comparing curves;
  [IEEE Std 1597.2-2010](docs/standards.md#cem-benchmarks) (now inactive-reserved) as a
  catalogue of canonical problems; the code-verification tests of
  [IEC/IEEE 62704-1:2026](docs/standards.md#sar) where they fit.
- **Heat and fluids:** [ASME V&V 20-2009 (R2021)](docs/standards.md#vv-20) (comparison error E
  and validation uncertainty u_val, reported as E ± u_val), with the grid convergence index of
  [Celik et al. 2008](docs/standards.md#gci).
- **Water and steam:** IAPWS-IF97 ([IAPWS R7-97(2012)](docs/standards.md#iapws-if97)), against
  its published verification tables.
- **Room acoustics:** [ISO 3382-1:2009](docs/standards.md#reverberation-time) and
  ISO 3382-2:2008 for the decay parameters, [IEC 61260-1:2014](docs/standards.md#octave-bands)
  for the octave and third-octave bands.
- **Process:** [IEEE Std 1012-2024](docs/standards.md#vv-process) for planning the verification
  and validation and tracing each requirement to its tests.

A nightly workflow (`.github/workflows/validation.yml`) runs the validation cases on standard
GitHub-hosted runners and publishes a report (Markdown, HTML and
[JSON](docs/standards.md#json)) as a workflow artifact;
how each case is run and judged is in [docs/validation.md](docs/validation.md). Run it
yourself with `hem-cli validate` (`--list` names each case's standard, `--quick` runs the
cases that take seconds, `--gpu` runs the cases that have a GPU path on the GPU, `--verbose`
prints every check, FSV result and convergence study). The same cases run from the app (Help ▸
Validation report) and through MCP (`validation_list`, `validation_run`). Every term with
a standard behind it is defined, with its edition, in [docs/standards.md](docs/standards.md).

No body certifies simulation software, and HEM claims no certification or compliance: it
follows the procedures above and publishes the results. GPU tests in CI run on software adapters
(lavapipe on Linux, WARP on Windows, the virtual GPU of hosted macOS runners); runs on real GPU
hardware are not yet part of the report.

## Roadmap

HEM is becoming a GPU world engine: coupled physics from quantum and atomic scales up to
planets and the universe (electromagnetics, heat and thermodynamics, acoustics, fluids,
structures, particle methods, chemistry, gravity, optics, and environments for any celestial
body), plus a full design suite (CAD, electronics, 3D modelling, sculpting, texturing,
rendering and animation), robotics, film and video production, and a plugin platform, all
on the same document, with everything editable by people and by AI agents through MCP. The full plan, phase by phase, is in
[PLAN.md](PLAN.md).

| Release | Content |
| --- | --- |
| 0.1–0.6 | Bootstrap, FDTD core, CPML, GUI, materials and plane waves, dispersive media, far field, S-parameters |
| 0.7–0.14 | App redesign, scene editing, far-field and S-parameter views, STL meshes, conformal metal, 3D view |
| 1.0–1.1 | Installable packages, stable C API and SDK, MCP server and in-app agent link |
| 1.2 | Charged particles (PIC) and photon detectors, SI units ([SI Brochure 9th ed.](docs/standards.md#si-units)), resizable panels |
| 1.3 | Volume view: field clouds and isosurfaces |
| 1.4 | Trackpad gestures, faster CPU and GPU solvers, idle power saving, stricter CI |
| 1.5 (next) | GPU speed: fewer dispatches per step, DFT decimation, shared-memory tiling, multi-GPU |
| 1.6 | Multiphysics core: world, regions, field registry, coupling, checkpoints, scene v2 |
| 1.6 (with core) | Document model, operator registry and workspaces for the design suite |
| 1.7 and later | Physics: heat, acoustics, fluids, structures, particle methods, environments for any celestial body, gravity, optics, quantum and atomic scales. Design suite: CAD, electronics, 3D content creation. Robotics, film and video, plugins ([PLAN.md](PLAN.md)) |

## Install

Download a package from the [releases](https://github.com/harcorpindustries/hem/releases)
page:

- **macOS:** open the `.dmg` and drag HEM to Applications. Finder then opens `.hem`
  projects in HEM.
- **Windows:** run the `-setup.exe`. It installs for the current user, adds HEM to the
  Start menu and opens `.hem` projects in HEM (the uninstaller removes that again).
- **Linux:** `chmod +x` the `.AppImage` and run it. For the menu entry and `.hem` files in
  the file manager, let your AppImage integration tool add it, or unpack the `.tar.gz` and
  run `./install-desktop.sh` in it.

A double click on a `.hem` file opens it in HEM, in the HEM that runs on macOS and Windows
([docs/hem-format.md](docs/hem-format.md#how-the-operating-system-recognises-a-hem-file)).
Folder and file names in any script work on every system, also on the command line of
`hem`, `hem-cli` and `hem-mcp` on Windows (10 version 1903 or later).

Each package also includes `hem-cli`, `hem-mcp` and the example scenes. See `packaging/README.md` for
the unsigned-build prompts.

## Building

Requirements: CMake ≥ 3.24, a C11 compiler (Clang, GCC or MSVC). Dependencies
(wgpu-native, GLFW, stb) are fetched at configure time.

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release
```

Linux additionally needs X11/Wayland development packages and a Vulkan driver.

## Development

- Documentation index, by what you are doing (tutorials, how-to guides, reference,
  explanation): [docs/README.md](docs/README.md).
- Branching: GitHub Flow. Short-lived `feat/`, `fix/`, `perf/`, `refactor/`,
  `docs/`, `ci/`, `chore/` branches, squash-merged into `main` via pull request.
- Commits and PR titles follow [Conventional Commits](https://www.conventionalcommits.org/) ([Conventional Commits 1.0.0](docs/standards.md#conventional-commits)).
- Versions follow [Semantic Versioning 2.0.0](https://semver.org/); see `CHANGELOG.md`.
- All builds and tests run on GitHub Actions.
- UI design rules (palette, radii, type, components, motion) are in `DESIGN.md`.
- C code follows the SEI CERT C ([SEI CERT C (2016)](docs/standards.md#sei-cert-c)) rules that CI checks, with MISRA C ([MISRA C:2025](docs/standards.md#misra-c)) as guidance; the
  editions, checks and recorded exceptions are in
  [docs/coding-standard.md](docs/coding-standard.md).
- Every change updates its docs and `CHANGELOG.md`, and cites standards on first use; see
  [CONTRIBUTING.md](CONTRIBUTING.md).

## License

Proprietary. Copyright (c) 2026 Harcorp Industries. All rights reserved.
The source is visible for viewing and evaluation only and is **not** licensed
for use, modification or redistribution. See [LICENSE](LICENSE) and
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
