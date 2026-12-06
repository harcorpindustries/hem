# HEM

**GPU-accelerated 3D FDTD electromagnetic simulator** written in pure C11 on
[WebGPU](https://www.w3.org/TR/webgpu/) (wgpu-native). Runs on macOS (Metal),
Windows (D3D12 / Vulkan) and Linux (Vulkan).

> Status: early development (pre-release). APIs and file formats will change.

## Components

| Component  | Description |
|------------|-------------|
| `hem_core` | Core library: scene model, FDTD solver on GPU compute (WGSL), I/O |
| `hem`      | Interactive desktop application with live field visualization |
| `hem-cli`  | Headless runner for batch simulations and automation |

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

Each package also includes `hem-cli` and the example scenes. See `packaging/README.md` for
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
