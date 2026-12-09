<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/brand/harcorp_wordmark.png">
    <img alt="Harcorp Industries" src="assets/brand/harcorp_wordmark_dark.png" width="360">
  </picture>
</p>

# HEM

*by [Harcorp Industries](https://harcorp.ai)*

**GPU-accelerated 3D FDTD electromagnetic simulator**, growing into a **GPU multiphysics
world engine**, written in pure C11 on [WebGPU](https://www.w3.org/TR/webgpu/)
(wgpu-native). Runs on macOS (Metal), Windows (D3D12 / Vulkan) and Linux (Vulkan).

> Status: stable 1.x releases. The C API and the scene format (schema version 1) only grow
> within 1.x; nothing is removed or changed incompatibly. See [CHANGELOG.md](CHANGELOG.md).

## Features

- **Electromagnetics:** 3D FDTD (Yee) on GPU compute shaders, with a multithreaded CPU
  reference solver; CPML absorbing boundaries; PEC, lossy and dispersive
  (Drude / Lorentz / Debye) materials; conformal curved surfaces, thin wires and sheets;
  STL meshes.
- **Excitations and outputs:** point sources, plane waves (TFSF), lumped ports; probes,
  frequency-domain monitors, near-to-far-field and radar cross-section, S-parameters
  (Touchstone), VTK export.
- **Particles:** charged particles (particle-in-cell) that move in the fields and drive them
  back: electron beams, plasmas, space-charge-limited emission; photon detectors that turn
  field energy flux into photon counts.
- **App:** live slices, a 3D scene view with the field as a volume (cloud and isosurfaces),
  far-field and S-parameter plots, timeline replay, trackpad gestures, resizable panels.
- **Automation:** headless CLI, a C API and SDK, and an MCP server for agents.
- **Coming next:** heat transfer, acoustics, fluids, structures and a real-world environment
  layer, coupled in one scene. See [PLAN.md](PLAN.md).

## Components

| Component  | Description |
|------------|-------------|
| `hem_core` | Core library: scene model, FDTD solver on GPU compute (WGSL), I/O |
| `hem`      | Interactive desktop application with live field visualization: slices, a 3D scene view with the field as a volume (cloud and isosurfaces), far field, S-parameters, photons and particles |
| `hem-cli`  | Headless runner for batch simulations and automation; writes probes, monitors, photons and charged-particle totals (`particles.csv`, `collected.csv`) |
| `hem-mcp`  | MCP server: AI agents build, run and analyse simulations ([docs/mcp.md](docs/mcp.md)) |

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

## Roadmap

HEM is becoming a GPU multiphysics world engine: electromagnetics, heat and
thermodynamics, acoustics, fluids (air and water), structures, particle methods,
chemistry, and an environment layer with terrain, weather and world-scale radio
propagation, all coupled in one scene. The full plan, phase by phase, is in
[PLAN.md](PLAN.md).

| Release | Content |
|---------|---------|
| 0.1–0.6 | Bootstrap, FDTD core, CPML, GUI, materials and plane waves, dispersive media, far field, S-parameters |
| 0.7–0.14 | App redesign, scene editing, far-field and S-parameter views, STL meshes, conformal metal, 3D view |
| 1.0–1.1 | Installable packages, stable C API and SDK, MCP server and in-app agent link |
| 1.2 | Charged particles (PIC) and photon detectors, SI units, resizable panels |
| 1.3 | Volume view: field clouds and isosurfaces |
| 1.4 | Trackpad gestures, faster CPU and GPU solvers, idle power saving, stricter CI |
| 1.5 (next) | GPU speed: fewer dispatches per step, DFT decimation, shared-memory tiling, multi-GPU |
| 1.6 | Multiphysics core: world, regions, field registry, coupling, checkpoints, scene v2 |
| 1.7 and later | Heat, acoustics, fluids, structures, particle methods, environment layer ([PLAN.md](PLAN.md)) |

## Install

Download a package from the [releases](https://github.com/harcorpindustries/hem/releases)
page:

- **macOS:** open the `.dmg` and drag HEM to Applications.
- **Windows:** run the `-setup.exe`. It installs for the current user and adds HEM to the
  Start menu.
- **Linux:** `chmod +x` the `.AppImage` and run it.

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

- Branching: GitHub Flow. Short-lived `feat/`, `fix/`, `perf/`, `refactor/`,
  `docs/`, `ci/`, `chore/` branches, squash-merged into `main` via pull request.
- Commits and PR titles follow [Conventional Commits](https://www.conventionalcommits.org/).
- Versions follow [Semantic Versioning](https://semver.org/); see `CHANGELOG.md`.
- All builds and tests run on GitHub Actions.
- UI design rules (palette, radii, type, components, motion) are in `DESIGN.md`.

## License

Proprietary. Copyright (c) 2026 Harcorp Industries. All rights reserved.
The source is visible for viewing and evaluation only and is **not** licensed
for use, modification or redistribution. See [LICENSE](LICENSE) and
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
