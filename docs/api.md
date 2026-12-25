# C API

The public API is the set of functions, types and macros declared in `include/hem/`:

| Header | Contents |
| --- | --- |
| `hem/hem.h` | Umbrella header (include this one), version, logging |
| `hem/scene.h` | Scene model: domain, materials, objects, sources, probes, monitors, ports; JSON ([RFC 8259](standards.md#json)) load and save; STL meshes |
| `hem/solver.h` | Solver: create from a scene, run, read results, write files; S-parameter ([Kurokawa 1965](standards.md#s-parameters)) sweeps; GPU device queries |
| `hem/export.h` | `HEM_API` linkage macro |
| `hem/version.h` | `HEM_VERSION_MAJOR`, `_MINOR`, `_PATCH`, `HEM_VERSION_STRING` (generated) |

Everything else in the source tree (`src/`) is internal and can change in any release.

## Using the SDK

Each release has an SDK archive per platform (`hem-sdk-<version>-<platform>`) with the shared
library, the headers and a CMake package:

```cmake
find_package(hem 1 REQUIRED)        # -DCMAKE_PREFIX_PATH=/path/to/hem-sdk
target_link_libraries(my_tool PRIVATE hem::hem)
```

| Platform | Library | Notes |
| --- | --- | --- |
| Linux | `lib/libhem.so` | needs a Vulkan driver at run time |
| macOS | `lib/libhem.dylib` | install name `@rpath/libhem.<major>.dylib` |
| Windows | `bin/hem.dll`, `lib/hem.lib` | ship `hem.dll` next to your executable |

The GPU backend (wgpu-native) is linked into the library; the library exports only the
`hem_*` functions declared in the headers.

Without CMake, add `include/` to the include path and link the library. Do not define
`HEM_STATIC` when using the shared library. Inside this source tree, the `hem_core` target is
the same API as a static library (it defines `HEM_STATIC` for you).

## Example

```c
#include <hem/hem.h>
#include <stdio.h>

static int progress(long done, long total, void *user) {
    (void)user;
    printf("\r%ld / %ld", done, total);
    return 0; /* non-zero stops the run */
}

int main(void) {
    char err[256];
    HemScene scene;
    if (hem_scene_load_json("plane_wave_sphere.json", &scene, err, sizeof err) != 0) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    HemSolver *sv = hem_solver_create(&scene, &opt, err, sizeof err);
    hem_scene_free(&scene);
    if (!sv) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    if (hem_solver_run(sv, progress, NULL) != 0) {
        fprintf(stderr, "%s\n", hem_solver_error(sv));
    }
    double rcs[3];
    if (hem_solver_rcs(sv, 0, 3.14159265358979, 0.0, rcs) == 0) {
        printf("\nbackscatter RCS %.3e m^2 at %.2f GHz\n", rcs[0],
               hem_solver_far_field_freq(sv, 0) * 1e-9);
    }
    hem_solver_destroy(sv);
    return 0;
}
```

Scenes can also be built in code: `hem_scene_init`, set the domain fields, then
`hem_scene_add_material`, `hem_scene_add_shape` and so on. Zero each item struct before
filling it in (`memset` or `= {0}`). The JSON format is described in
[scene-format.md](scene-format.md).

While `hem_solver_run` runs, it keeps the machine awake: on macOS the process holds a
user-initiated `NSProcessInfo` activity (no App Nap, no idle system sleep), on Windows a power
request; both end when the run returns. A program that steps with `hem_solver_step` itself
decides how to keep its machine awake ([architecture](architecture.md)).

## Conventions

- **Units.** SI throughout: metres, seconds, hertz, siemens per metre, ohms.
- **Errors.** Functions returning `int` give 0 on success and -1 on failure. Functions that
  create an object return NULL on failure. Where a function takes `char *err, size_t
  err_size`, the message is written there; solver functions keep the last message, available
  from `hem_solver_error`.
- **Ownership.** Each `*_create` / `*_run` that returns a pointer has a matching
  `*_destroy`. `hem_scene_init` pairs with `hem_scene_free`. A solver copies what it needs
  from the scene, so the scene can be freed or changed right after `hem_solver_create`.
  Meshes are reference counted (`hem_mesh_retain` / `hem_mesh_release`).
- **Scene files and mesh paths.** `hem_scene_load_json` treats the file as a document that may
  come from anyone: a mesh object's file must lie in the scene file's folder or below it, after
  every link is resolved, or the load fails with a message naming each such file
  ([CWE-22](standards.md#cwe); [docs/scene-format.md](scene-format.md#security)).
  `hem_scene_parse_json` takes text the caller trusts and resolves relative mesh paths against
  the working folder, unlimited. `hem_mesh_load_stl` reads regular files only (never a
  device or a pipe).
- **Buffers.** Read functions take the buffer and its size in elements and fail if it is too
  small; the size needed is stated next to each function.
- **Threads.** A solver, a scene and an S-parameter result must be used from one thread at a
  time. Separate objects can be used from separate threads. The log sink can be called from
  any thread that uses the library. `hem_clock_seconds` may be called from any thread,
  including several at once; the first call starts the clock.
- **GPU selection.** `HEM_BACKEND_AUTO` uses the GPU when one is available and falls back to
  the CPU reference solver. The environment variables `HEM_FORCE_FALLBACK_ADAPTER=1`,
  `HEM_GPU_BACKEND=vulkan|metal|dx12|gl` and `HEM_GPU_VALIDATION=1` are honoured. On Windows
  the SDK's `bin/` holds `dxcompiler.dll` beside `hem.dll`: ship them together, since
  Direct3D 12 compiles its shaders with that DXC (without it wgpu falls back to the much slower
  FXC; docs/architecture.md, "Direct3D 12's shader compiler").
- **CPU threads.** The CPU reference solver splits the field update (by blocks of grid
  planes) and the particle push and current deposit (by blocks of particles) over a thread
  pool owned by the solver. It uses one thread per processor, up to 16, on grids of
  65,536 nodes or more and on scenes with particles; `HEM_THREADS=N` sets the count
  (1 to 64) and then applies to every grid size. Fields do not depend on the thread count;
  with particles the current is summed in another order, so results agree to rounding and
  are reproducible for a given count.
- **Grid.** Field arrays cover the whole Yee grid, CPML ([Roden and Gedney 2000](standards.md#cpml)) layers included, with linear index
  `i + nx * (j + ny * k)`. `hem_solver_node_position` gives the position of each component's
  nodes (E components sit half a cell along their own axis, H components half a cell along
  the two others). `hem_solver_read_slice` reads one grid plane of a component without
  copying the whole grid from the GPU; `hem_solver_read_material_slice` shows which
  material each node of a plane got.
- **Charged particles.** A scene with particle species (`HemScene.particles`, see
  `hem_scene_add_species` and `hem_scene_add_particle_source`) runs on either backend; on
  the GPU the particles stay on the device and these calls read them back. During a run,
  `hem_solver_particle_stats` gives the particle count, kinetic and field energy and the
  charge that left the domain (and, with `particles.collisions`, the collisions,
  ionisations, heat given to the gas and energy spent on thresholds; with
  `particles.secondary_emission`, the electrons released),
  `hem_solver_collision_counts` the collisions of one species per process,
  `hem_solver_emission` the impacts and released electrons of one surface (an object, or a
  face of the domain after the objects) and species,
  `hem_solver_collected_charge` the charge each object absorbed, `hem_solver_read_particles` positions and momenta (gamma v), and
  `hem_solver_add_particles` places particles by hand. Each particle keeps a permanent id
  for its life, unique for the run and the same on both backends, which keys the collisions'
  random numbers: a run repeats bit for bit on either backend, and checkpoints keep the ids
  (older checkpoints load with ids by slot). `hem_solver_read_particle_ids` reads them in the
  order of `hem_solver_read_particles`. A run that would make more than 4,261,412,864
  particles stops with an error rather than reuse ids. `hem_breakdown_analyse` judges a
  series (a particle count, an ionisation or emission rate) as growing, steady or decaying
  from a fit of its logarithm over the later half: sustained exponential growth is
  breakdown.
- **Graphics API.** `HemSolverOptions.gpu_api` picks Vulkan, Metal, D3D12 or OpenGL
  (overriding `HEM_GPU_BACKEND`).
- **Tiled field updates.** `HemSolverOptions.gpu_tiling` (0 = `HEM_GPU_TILING`, default
  off; 1 = on; 2 = off) runs the GPU field updates through workgroup memory: each 8 x 8 x 4
  workgroup loads the other field over its tile and one layer of neighbours once, then
  updates from there. The results are bit-identical either way; whether it is faster depends
  on the GPU (`hem-cli run --gpu-tiling on|off` to compare).
- **Workgroup tuning.** The first GPU run on each GPU and driver times the field updates
  in up to 14 workgroup shapes (two to five seconds on a hardware GPU) and caches the fastest in
  `gpu-tuning.json` in the settings folder; later runs read it. Every shape gives
  bit-identical results. `HEM_GPU_TUNE=0` keeps the built-in 8 x 8 x 4, `HEM_GPU_TUNE=force`
  tunes again on each start, and `HEM_FIELD_WG="x,y,z"` sets a shape (benchmarks). Software
  adapters are not tuned. On an Apple M3 Pro (Metal) the tuner keeps 32 x 8 x 1, and
  `bench_gpu` runs `box` (3.3 M nodes) 28 % and `rcs` 21 % faster than with 8 x 8 x 4, with
  bit-identical results.

- **Preview precision.** `HemScene.field_precision` (`HEM_PRECISION_FULL`, the default, or
  `HEM_PRECISION_PREVIEW`; the scene's `solver.precision`) stores the GPU solver's E and H in
  16-bit floats where the GPU has them: faster, approximate, never for results or validation
  ([numerics.md](numerics.md#preview-precision)). `HemSolverInfo.field_precision` says which
  ran (full on a GPU without 16-bit floats and on the CPU).
- **Several GPUs.** `HemSolverOptions.gpu_count` (or `HEM_GPUS`) cuts the grid into slabs
  along its longest axis that is not periodic, one per GPU: N (the first N GPUs),
  `HEM_GPUS_ALL` / `all` (every GPU), or adapter numbers `i,j,...` in `HEM_GPUS`. Each slab
  also holds `gpu_halo` (`HEM_HALO`) layers of its neighbours, which are swapped through the
  host every `gpu_halo` steps; by default the depth balances the extra updates of those
  layers against the swap's latency. The results are bit-identical to one GPU: probes,
  ports and monitors are recorded by the GPU that owns them and put back together, so every
  read works as before (`HemSolverInfo.gpu_count`, `gpu_halo` report the split). Lumped
  ports never straddle a cut (the cuts move); scenes with particles need one GPU (a clear
  error). It only helps with more than one GPU: `-N` / `same:N` runs N devices on one GPU,
  which is for testing and slower than one device. The app always uses one GPU. From the
  command line: `hem-cli run scene.json --gpus N|all|same:N [--halo K]`.
  `HEM_GPUS`, `HEM_HALO` and `HEM_FIELD_WG` are read strictly: a value that is not a whole
  number in range (`2x`, `abc`) is refused with a message (`HEM_GPUS`) or ignored with a
  warning (`HEM_HALO`, `HEM_FIELD_WG`) instead of being read as part of a number.
- **DFT decimation.** Monitors accumulate every N steps; `HemScene.dft_decimation` (0 =
  auto, the default; 1 = every step) chooses N and `HemSolverInfo.dft_decimation` reports
  the N in use. See `time.dft_decimation` in [scene-format.md](scene-format.md#time).
- **Far field.** ([IEEE Std 145-2025](standards.md#far-field)) `hem_solver_rcs` transforms one direction at a time;
  `hem_solver_rcs_many` takes many directions (`theta[i]`, `phi[i]`, results in `out[3 i]` to
  `out[3 i + 2]`) in one batch, as `hem_solver_write_far_field_csv` does for each frequency's
  362 directions
  (complex matrix products, Apple's Accelerate on macOS), much faster. The two agree to about
  1e-13 relative ([numerics.md](numerics.md#far-field-transform)).

## Photon detectors

A monitor of type `HEM_MONITOR_PHOTON_DETECTOR` (scene format: `"photon_detector"`) records
the energy flux through a plane at one frequency. The solver reports how many there are in
`HemSolverInfo.n_detectors` (they are not counted in `n_monitors`), and:

| Function | Returns |
| --- | --- |
| `hem_solver_detector_info` | Name, plane, cell grid (`width` x `height` cells from `origin`, `cell` sizes), frequency, the scene's photon count and seed, the energy per hertz that crossed the detector so far and that energy in photons (`/ h f`). |
| `hem_solver_read_detector_flux` | Flux density along the normal at each cell centre, J/(m² Hz). |
| `hem_solver_detector_hits` | `n` detection events (positions in m along the two in-plane axes), drawn with probability proportional to the local flux; the same seed gives the same events. |
| `hem_solver_write_photons_csv` | The scene's events as CSV ([RFC 4180](standards.md#csv)). |

```c
HemDetectorInfo di;
if (hem_solver_detector_info(sv, 0, &di) == 0) {
    double *hits = malloc(2 * (size_t)di.photons * sizeof(double));
    if (hits && hem_solver_detector_hits(sv, 0, di.photons, di.seed, hits,
                                         2 * (size_t)di.photons) == 0) {
        /* hits[2 i], hits[2 i + 1]: where photon i landed */
    }
    free(hits);
}
```

The model is semi-classical: photons are random detection events drawn from the classical
wave's flux. See [the scene format](scene-format.md#photon_detector).

Large requests use several CPU threads: `hem_solver_detector_hits` and
`hem_solver_write_photons_csv` split 131 072 events or more into fixed blocks. The events, and
the CSV file's bytes, are the same whatever the thread count and the same as in 1.12 for the
same seed ([numerics](numerics.md#photon-detectors-sampling-and-export)).

## Compatibility

From 1.0.0 the API follows [Semantic Versioning 2.0.0](https://semver.org):

- **Within a major version** (1.x), a program built against an older 1.x release works
  with a newer 1.x library without recompiling (source and binary compatible):
  - functions are not removed and their signatures do not change;
  - enum values keep their numbers; new values may be added;
  - public structs keep their size and layout. New fields take the place of part of the
    trailing `reserved` array, and the value 0 always means the previous behaviour. This is
    why every struct must be zeroed before use.
  - the scene JSON `schema_version` stays 1. New optional keys may be added; files written
    by an older 1.x release load unchanged.
- **New features** come in minor releases (1.1, 1.2, ...). Code that uses them needs the
  newer library: check `HEM_VERSION_MINOR` at compile time or `hem_version_string()` at
  run time.
- **Breaking changes** need a new major version, with a new library SONAME and a new CMake
  package major version (`find_package(hem 1)` does not accept 2.x).

A run's state can be saved in a project file and resumed bit for bit with `hem-cli` and MCP ([MCP 2026-07-28](standards.md#mcp))
([docs/hem-format.md](hem-format.md)); the C API does not offer it yet.

Not covered: the contents of log messages, the exact numerical results (they can improve
between releases; the validation suite bounds the error), file output layout beyond the
documented columns, the GUI, and command-line output formatting.

The experimental world engine (`hem/world.h`, docs/world.md) is outside this guarantee. Its
field registry names each field's catalogue quantity (`hem_world_field_quantity`: "temperature",
"heat_source_density", ...), and `hem_world_find_field` accepts a quantity's name in place of a
module's own field name (`heat.temperature` for `heat.T`). Its energy budget covers every
coupling (`hem_world_coupling_energy`, `hem_world_module_energy`, `hem_world_energy`).

`HemWorldScene` gained `auto_couplings`, `n_dismissed` and `dismissed` (coupling detection,
docs/world.md) in place of two of its `reserved` doubles; zero keeps the coupler's default.

Example: `HemMaterialPhysics` gained `loss_factor` and `shear_loss_factor` (mechanical damping)
in place of two of its `reserved` doubles; zero means a perfectly elastic material, as before.
`HemScene` gained `design` (1.13) in place of one of its `reserved` doubles: the document's
design sections (`ids`, `variables`, `datums` and `sketches`) as JSON text, owned by the scene
and freed by `hem_scene_free`; NULL, as zero always was, means there are none. A scene with
`variables`, `datums` or `sketches` is written with `schema_version` 3
(`HEM_SCENE_SCHEMA_DESIGN`); `HEM_SCENE_SCHEMA_MAX` is now 3 and `HEM_SCENE_SCHEMA_WORLD` (2)
names the world model's version. Scenes without them are written as version 1 or 2, exactly as
before, so files older releases wrote load and save unchanged.

Limits fixed for 1.x: `HEM_NAME_MAX` (48), `HEM_MAX_MATERIALS` (255), `HEM_MAX_POLES` (4),
`HEM_MAX_DFT_FREQS` (8 per monitor), `HEM_MAX_PORTS` (8), `HEM_MAX_PHOTONS` (10,000,000
events per photon detector).
