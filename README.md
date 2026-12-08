# HEM

**GPU-accelerated 3D FDTD electromagnetic simulator** written in pure C11 on
[WebGPU](https://www.w3.org/TR/webgpu/) (wgpu-native). Runs on macOS (Metal),
Windows (D3D12 / Vulkan) and Linux (Vulkan).

> Status: early development (pre-release). APIs and file formats will change.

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

| Version | Milestone |
|---------|-----------|
| v0.1.0 | Bootstrap: cross-platform build, GPU device, window, CI |
| v0.2.0 | Core FDTD: Yee solver, PEC, point sources/probes, CLI, cavity validation |
| v0.3.0 | CPML absorbing boundaries, dipole validation |
| v0.4.0 | Interactive GUI: tactical theme, live slice viewport, plots |
| v0.5.0 | Materials, TFSF plane waves, DFT monitors, VTI export |
| v0.6.0 | Dispersive media, near-to-far-field, RCS, ports and S-parameters |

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
