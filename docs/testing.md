# Testing

This is HEM's test plan and test design. It follows the procedure of the ISO/IEC/IEEE 29119
series: part 1:2022 (concepts), part 2:2021 (test processes), part 3:2021 (test
documentation) and part 4:2021 (test techniques). Nobody certifies against it, and HEM
claims no certification. Requirements and the tests that verify them are traced in
[requirements.md](requirements.md). How the physics is validated against references is in
`docs/validation.md`, added with the validation framework.

## Test policy

- Every change reaches `main` through a pull request, and CI runs the tests on GitHub-hosted
  runners: Linux (gcc and clang), Windows (MSVC) and macOS (arm64 and x64). Nobody runs a
  test only on their own machine.
- A failing test blocks the merge. Tolerances and thresholds are never loosened to make a
  change pass; a wrong tolerance is fixed in its own pull request with the reason.
- Every GPU solver has a CPU reference, and the two are compared. CI uses a software GPU
  adapter where the runner has no GPU.
- Real GPU: `gpu-4090.yml` runs the unit, GPU and validation tests and the benchmarks on an
  RTX 4090 (Windows with DX12 and Vulkan, and Linux in WSL2), on pushes to main, nightly and by
  hand. It reports but doesn't gate merges ([gpu-runner.md](gpu-runner.md)).
- A bug fix comes with a test that fails without it.

## Test levels and types

| Level or type | What it covers | CTest label | Where it runs |
| --- | --- | --- | --- |
| Unit and component | Functions and modules on the CPU: scene loading, checks, operators, schema, numerics, the CAD kernel (exact predicates against a big-integer reference), CPU solvers, MCP ([MCP 2026-07-28](standards.md#mcp)) tool handlers | `unit` | Every build job and the sanitizer jobs |
| Integration | Modules coupled through the world runtime (EM to heat, heat to acoustics), the document with its operators and undo, CLI and MCP processes end to end | `unit` (process tests named `unit.cli_*`, `unit.mcp_smoke`) | Every build job |
| GPU | GPU solvers against their CPU references and analytic cases | `gpu` | Every build job with a GPU or the software adapter |
| System (GUI) | The app driven with scripted input under a virtual display: windows, menus, editors, shortcuts, screenshots | `gui` | `build (linux-gcc)`, `sanitize (app)` |
| Validation | Physics against analytic solutions, published benchmarks and standard procedures | `validation` (with `unit` or `gpu`), `nightly` | Every build job (fast set) and nightly (full set) |
| API and ABI | The installed SDK, its exported symbols and struct layouts | `unit.api`, `unit.abi`, SDK step | Every build job |
| Performance | CPU and GPU solver speed; the CAD kernel (`bench.cad`); frames drawn while idle and while a run is paced; on macOS, hand-written Metal kernels against the WGSL ones ([metal-kernels.md](metal-kernels.md)) | `bench`, `gui.perf_*`, `gui.idle`, `gui.run_pacing`, `gui.frame_profile` (`hem --perf-run S --frame-profile`: where a frame's time goes), `gui.frame_profile_modal` (frames over 50 ms get no extra frame from the modal tick) | `bench` job (informational); `bench.metal` by hand |
| Memory and thread safety | Address, undefined-behaviour and thread sanitizers over the unit, GPU and GUI tests | (all) | `sanitize`, `sanitize-app`, `tsan` |
| Fuzzing | The parsers of files and requests from outside (scenes, STL, WAV ([RIFF WAVE 1991](standards.md#wav)), checkpoints, `.hem` project files, MCP messages, numbers) under libFuzzer with the address and undefined-behaviour sanitizers; the inputs found are replayed as unit tests | `unit` (`fuzz.*`, replay) | ClusterFuzzLite on pull requests and daily ([Fuzzing](#fuzzing)) |
| Static analysis | clang-tidy, cppcheck, MSVC `/analyze` | | `analyze`, `analyze-msvc` |

## Entry and exit criteria

- **Entry**: the change builds with warnings as errors on every compiler, and clang-format
  reports no changes.
- **Exit**: every required check is green; new or changed behaviour has a test; coverage of
  the changed files did not fall without a stated reason (see [Coverage](#coverage)).

## Test design

The table lists, for each module, the test items, the 29119-4 techniques used to design the
cases, the test oracle (how a result is judged right) and the tests.

| Module | Test items | Techniques | Oracle | Tests |
| --- | --- | --- | --- | --- |
| Scene format and loader (`src/scene`) | JSON ([RFC 8259](standards.md#json)) parsing, defaults, references, version 1 and 2 scenes, every example | Equivalence partitioning (valid and invalid documents), boundary values (ranges from the schema), error guessing (dangling references, wrong types) | Loader accepts or refuses with the expected message; round trip is identity | `unit.scene`, `unit.scene_v2`, `unit.checks`, `unit.robust` |
| Option schema (`src/schema`) | Every option's type, unit, range and default; app and MCP reachability | Specification-based: each option is a test item; combinatorial over front ends | Same change in the app and through MCP gives the same document | `unit.options`, `unit.option_parity`, `unit.world_options` |
| Document and operators (`src/doc`) | Operators, history, batches, entity view, reference following | State transition (edit, undo, redo, batch), scenario | Document after undo equals document before; loader validates every result | `unit.doc`, `unit.entity`, `unit.history`, `unit.review` |
| Electromagnetics (`src/fdtd`) | Yee update, CPML ([Roden and Gedney 2000](standards.md#cpml)), sources, ports, monitors, NF2FF, RCS ([IEEE Std 686-2024](standards.md#rcs)), dispersive, conformal, thin wires, sheets | Analytic reference cases, metamorphic (GPU equals CPU; decimated equals full DFT) | Analytic solutions and published values within stated tolerances | `validation.*`, `unit.dft_decim`, `unit.decomp`, `gpu.vs_cpu`, `unit.mat_pack`, `gpu.mat_pack` |
| Charged particles (`src/fdtd/pic*`) | Pushers, deposition, emission, backends | Analytic reference (cyclotron, Child–Langmuir ([Child 1911, Langmuir 1913](standards.md#child-langmuir))), metamorphic (CPU threads equal GPU) | Analytic values; equal totals across backends | `unit.pic`, `unit.pic_threads`, `unit.pic_backends`, `gpu.pic` |
| Particles (`src/particles`) | Store, sources, tracer and ballistic motion, faces, radix sort and cell ranges, deposits, frames, checkpoints, CPU and GPU | Analytic reference (projectile, solid-body rotation), metamorphic (GPU equals CPU; restart equals continuous run), boundary values (a full store, particles on the faces), error guessing (damaged checkpoints) | Exact solutions; the same order and counts on both devices; the particle count budget | `unit.lagrangian`, `gpu.lagrangian`, `unit.mcp_lagrangian`, `unit.cli_lagrangian` |
| Heat (`src/heat`) | Conduction, sources, radiation, phase change, contact resistance | Analytic reference (erfc slab, steady 3D), boundary values, energy balance | Analytic solutions; energy budget closes | `unit.heat`, `gpu.heat`, `gpu.heat_full`, `unit.heat_em` |
| Acoustics (`src/acoustics`) | Wave propagation, impedance walls, room acoustics, auralisation | Analytic reference (room modes, Helmholtz resonator), standard procedures (ISO 3382-1, IEC 61260-1) | Analytic modes and standard-procedure values | `unit.acoustics`, `unit.acoustics_room`, `gpu.acoustics` |
| Thermodynamics (`src/thermo`) | Water and steam properties, moist air | Published verification values | IAPWS verification tables | `unit.thermo` |
| World runtime (`src/world`) | Regions, fields, couplings, sub-cycling, frames, checkpoints | Scenario, metamorphic (restart equals continuous run) | Restarted run equals the continuous run; units match | `unit.world`, `unit.frames`, `unit.checkpoint`, `unit.cli_world_resume` |
| GPU numerics and context (`src/numerics`, `src/gpu`) | Reductions, stencils, Poisson, random numbers, self-test; readbacks in place on unified memory | Metamorphic (GPU equals CPU; in place equals staged), boundary values (sizes, offsets not a multiple of 8 bytes) | CPU result; the staged readback | `gpu.numerics`, `gpu.reduce`, `gpu.selftest`, `gpu.readback`, `unit.numerics` |
| I/O and units (`src/io`) | CSV ([RFC 4180](standards.md#csv)), VTK ([Kitware VTK file formats](standards.md#vtk)), PNG ([PNG 3rd ed. (W3C 2025)](standards.md#png)), SI formatting, input queues | Equivalence partitioning, boundary values | Expected bytes or strings | `unit.si_units`, `unit.slice_image`, `unit.volume_map`, `unit.click_queue`, `unit.scroll_input` |
| C API and SDK (`include/hem`, `src/api`) | Exported functions, struct layouts | Interface testing, ABI snapshots | Declared exports; recorded layouts | `unit.api`, `unit.abi`, `gpu.api`, SDK step |
| CLI (`src/cli`) | Flags, outputs, refused inputs | Equivalence partitioning (valid and refused runs), scenario | Exit codes and output files | `unit.cli_*`, `gpu.cli_*` |
| MCP server (`src/mcp`) | Protocol, every tool, limits, paging, HTTP transport | Interface testing per tool, boundary values (limits), error guessing (malformed messages, fuzzing) | Expected JSON results and errors | `unit.mcp`, `unit.mcp_world`, `unit.mcp_acoustics`, `unit.mcp_limits`, `unit.mcp_doc`, `unit.mcp_smoke`, `unit.mcp_ui`, `fuzz.mcp` |
| App (`src/app`) | Windows, menus, editors, shortcuts, focus, contrast, views | Scenario (scripted sessions), use-case testing, checklist (DESIGN.md) | Screenshot and log checks; contrast ratios | `gui.*`, `unit.contrast`, `unit.design_tokens`, `unit.no_rims`, `unit.brand_fit`, `unit.menubar`, `unit.logbuf`, `unit.a11y_json`, `unit.ui_drawdata` |
| High-density displays (`src/app/main_app.c` `display_scale`, `src/platform/surface_glfw.c`) | Framebuffer, window size and UI scale on 2x, 1.75x and 1.5x displays; the macOS layer's `contentsScale` | Equivalence partitioning (platform: Cocoa, Win32, Wayland, X11; scale 1, 1.5, 1.75, 2), boundary values (the smallest window, 1024 x 640), scenario (main window, welcome screen, Settings sheet) | `--layout-out`: framebuffer == window x pixels per coordinate == requested size x scale; UI scale == the display's; every area and UI window inside the framebuffer; `contentsScale == backingScaleFactor`; screenshots the framebuffer's size | `gui.hidpi_layout`, CI steps "HiDPI displays", `tests/gui/hidpi_mac.py` ([HiDPI displays](#hidpi-displays)) |
| Files opened from the system (`src/platform/open_docs*.c`, the packages' file types) | The command line a file manager uses, the open queue, the Windows hand-over to the running HEM, macOS's open-documents event, the installers' registration | Equivalence partitioning (one path, options, several paths; a good and a damaged project), boundary values (the longest path taken, a full queue), scenario (launch to open a file; a file opened while HEM runs) | The project opened is the file given (the layout's `document`); a damaged file is refused; the second Windows launch exits after the hand-over; one HEM from the bundle on macOS; registry keys present after install and gone after uninstall | `unit.open_docs`, `gui.open_document`, CI steps "Open a .hem from the system", release check `packaging/windows/check_assoc.ps1` |
| Window resizing (`src/app/live_resize.c`, `src/platform/surface_glfw.c`) | Frames drawn from the resize callbacks: never nested, only in the loop's wait for events, not at 0 x 0, one frame per size | State transition (wait, frame, input handler), boundary values (0 x 0, the same size again), scenario (a scripted drag through four sizes) | Every presented frame has the framebuffer's size; no nested frame; the last frame's layout equals a fresh launch's at that size; the test's window floats above others (`floating` in `--layout-out`), so a covered window still presents; screenshots `smoke_resize_<W>x<H>.png` at the first and last sizes | `unit.live_resize`, `gui.live_resize` |
| Focus on the working area (`src/app/main_app.c` `hem_app_toggle_focus`, `src/app/prefs.c`) | In and out by the button at the end of the timeline bar, the View menu and Cmd/Ctrl+Shift+F; from every panel hidden; `prefs.txt` saved while in the mode; MCP `app_control` `layout` and the button through `app_ui_act` | State transition (out, in, out; each way twice), scenario (a scripted pointer on the button; the shortcut with the pointer over a control), equivalence partitioning (slice, 3D and a results view) | The mode changes on every toggle; in it every panel is hidden; out of it the panels are as before, or open when all were hidden; `prefs.txt` written in the mode keeps the panels' states | `gui.focus_toggle`, `gui.focus_toggle_3d`, `gui.focus_toggle_photons` (`hem --focus-toggle-test`), `gui.focus_toggle_mcp` |
| The Slice slider and the playback bar (`hem_ui_slider_cells` in `src/app/ui_widgets.c`, `timeline_bar` in `src/app/panels.c`, `timeline_capture` in `src/app/main_app.c`) | The slider follows a dragged pointer to the cell on every plane; the bar stays through a drag during a run; no plane drags slower than XY; the bar's last control is drawn inside it in every state | Equivalence partitioning (YZ, XZ, XY; slice and 3D; widths 900 to 2560; scales 1x, 1.5x, 2x), state transition (recorded plane, another plane, replaying, focus mode in and out), scenario (a scripted pointer holding the knob through a run) | 0 frames off the pointer's cell (one of the last three asked: input reaches the panels a frame or two later); 0 frames without the bar; XZ and YZ p95 within 2 x XY + 8 ms; the focus button's rectangle inside the bar's every frame | `gui.slice_drag_planes_slice`, `gui.slice_drag_planes_3d` (`hem --drag-slice-pointer`), `gui.timeline_button_*` (`hem --timeline-button-check`) |
| Full screen (`hem_app_toggle_fullscreen` in `src/app/main_app.c`, `hem_glfw_toggle_native_fullscreen` in `src/platform/surface_glfw.c`) | Entering and leaving full screen keeps frames coming; on macOS the system's full screen, elsewhere the monitor at its current mode | State transition (windowed, full screen, windowed; three rounds, the last in focus mode), equivalence partitioning (slice and 3D view) | Each change within 10 s of asking; 20 frames drawn at the new size before the next; the test's time limit catches a hang | `gui.fullscreen_slice`, `gui.fullscreen_3d` (`hem --fullscreen-test`) |
| The Probes plot's columns (`src/app/plot_cols.c`) | Min/max decimation of each trace to pixel columns at widths from 3 to 5120 | Equivalence partitioning (a ringing pulse, a slow sine, a step, a fast mix; a finished, a running and a just-started run), boundary values (fewer and more columns than samples) | Every column up to the last sample has a range; consecutive columns meet; each keeps its samples' least and greatest | `unit.plot_cols` |
| 3D view navigation (`src/app/cam3d.c`, `src/app/view3d.c`, `view3d_overlay` in `src/app/panels.c`) | The camera's axes at every pitch; the six axis views from both sides and their screen axes (right-handed, [ISO 80000-2:2019](standards.md#iso-80000-2), Z up); perspective and orthographic against the picking rays; the gizmo's layout, depth order and hit test; the grid's 1-2-5 spacing; the gizmo and its column by the pointer, the keyboard, a screen reader and MCP | Equivalence partitioning (six views, two projections; 1x, 2x, 75 % to 200 %, narrow), boundary values (pitch ±90°, the smallest gizmo, the column at its least height), state transition (a click on the view already looked from flips), scenario (a scripted pointer: click, flip, drag, Orthographic) | Every view and its name as specified; a projected point and the ray through its pixel agree to 1e-9 m; nearer ends drawn last and hit first; controls named, ≥ 24 px, in Tab order, inside the view and off the timeline | `unit.cam3d`, `gui.gizmo_*` (`hem --gizmo-test`), `gui.agent_view3d`, `gui.a11y_3d_*`, screenshots `gui.smoke_3d_top_ortho`, `gui.smoke_3d_narrow`, `gui.smoke_3d_2x`, `gui.smoke_3d_volume_menu` |

## Reference workloads (speed)

Every speed change is measured on the same scenes, run the same way (PLAN.md Phase 12e item 1
and Phase 12f). `tests/bench/bench_workloads.c` runs them through the public API on the GPU and
prints, per workload, steps per second and million cell updates per second (Mcell/s: cells
times steps over the timed seconds), then a digest of every field value at the end: two builds
with the same digest computed bit-identical results.

| Workload | Scene | Grid | Solver |
| --- | --- | --- | --- |
| `fdtd_demo` | `examples/demo_tactical.json` (the app's demo) | 121 x 121 x 61 nodes | FDTD, 300 steps |
| `fdtd_large` | `tests/bench/workloads/fdtd_large.json` | 193³ nodes | FDTD, 100 steps |
| `heat` | `tests/bench/workloads/heat.json` | 64 x 64 x 16 cells | heat, backward Euler (the default scheme), 100 steps |
| `heat_explicit` | `tests/bench/workloads/heat_explicit.json` | 128 x 128 x 32 cells | heat, explicit, one stable step per window, 50 windows |
| `acoustics` | `tests/bench/workloads/acoustics.json` | 120 x 100 x 60 cells | acoustics, 10 windows |
| `fluid_cavity` | `tests/bench/workloads/fluid_cavity.json` | 64³ cells | lattice Boltzmann, 10 windows |
| `pic_diode` | `tests/bench/workloads/pic_diode.json` | 33³ nodes, a space-charge-limited cathode, a 2 keV beam and a proton plasma | particle-in-cell ([Birdsall and Langdon](standards.md#pic)), 300 steps; its digest (the fields) covers the particles' current |
| `photons` | `examples/double_slit.json` (the double slit and its photon detector) | 300 x 4 x 240 cells (CPML included: 0.42 M nodes); detector 300 x 4 cells | FDTD, the scene's 2000 steps; then the detector's CPU stages, each timed on its own |

Each workload first runs untimed (shader compilation, first uploads), then the timed run is
repeated and the median printed. FDTD timing is bracketed by a slice read that waits for the
GPU; world timing covers whole synchronisation windows.

The `photons` workload prints one line per stage, in the same columns as the others (the third
column is the rate, higher is faster): `photons_run` (steps/s and Mcell/s of the FDTD run with
the detector), and in runs per second and million items per second `photons_dft` (the first
detector read after the run: the DFT readback from the GPU and one flux map),
`photons_flux` (the flux map alone), `photons_sample_1e6` and `photons_sample_1e7`
(`hem_solver_detector_hits` for 10⁶ and 10⁷ events), `photons_histogram` (60 bins over the
10⁷ events; in the source tree only, the histogram is not in the SDK) and
`photons_export_1e7` (`hem_solver_write_photons_csv` with 10⁷ events: sampling and writing).
Each prints the median with the minimum and maximum of the repeated runs, and a digest of what
the stage produced (fields, flux map, events, histogram counts, the CSV file's bytes), so a
faster build that gives the same digests gives the same results. `--scale` scales the event
counts but not the run, since the light must first reach the detector.

```sh
cmake --build build --target bench_workloads
HEM_CONFIG_DIR=/tmp/hem-bench build/tests/bench_workloads            # all, 3 runs each
build/tests/bench_workloads --repeat 5 fdtd_large heat               # some, 5 runs each
build/tests/bench_workloads --scale 0.1                               # a quick look
build/tests/bench_workloads --list
```

Against an installed SDK, from `tests/bench` (as `bench.yml` does), give the source tree with
`--root DIR` (or `HEM_BENCH_ROOT`). `.github/workflows/bench.yml` runs the workloads on this
ref and its base on the same runner, alternating, and lists steps/s, Mcell/s and whether the
digests match in the job summary (`gh workflow run bench.yml --ref <branch>`); `gpu.bench_workloads`
runs a few steps of each in every GPU job so the scenes keep loading.

A speed pull request states the machine, the workloads, the median before and after, and the
command; a change is kept only where it is faster. Other work on the same machine makes the
numbers noisy: compare runs made back to back, alternating the two builds, as `bench.yml` does.

## Coverage

`.github/workflows/coverage.yml` builds an instrumented copy with gcc's gcov and runs the
unit, GPU and GUI tests. gcovr reports line, branch and function coverage of `src/`. The
totals appear in the job summary and the full HTML report is the `coverage` artifact.
Coverage is a structural measure of how much of the code the tests reach (29119-4
statement, branch and decision coverage); it is not a target in itself. It is report only.

Baseline (2026-12-10, gcc 13, unit + GPU + GUI tests): lines 77.0 % (31 079 of 40 362),
functions 87.2 % (1 935 of 2 220), branches 59.9 % (17 095 of 28 542). A pull request that
lowers the coverage of the files it changes says why.

## Fuzzing

Fuzzing feeds the parsers generated inputs and watches for crashes, memory errors,
undefined behaviour, leaks and broken invariants (29119-4 error guessing, automated). The
targets live in `tests/fuzz/`; each is a libFuzzer entry point (`LLVMFuzzerTestOneInput`).

| Target | Parser | Seeds | Checks besides the sanitizers |
| --- | --- | --- | --- |
| `fuzz_scene` | Scene documents, version 1 and 2 (`hem_scene_parse_json`) | `examples/`, `examples/world/` | A scene that loads is written out and loads again |
| `fuzz_stl` | STL meshes, binary and ASCII (`hem_mesh_load_stl`, through a temporary file), then the voxeliser (`hem_mesh_contains`) at three scales | `examples/meshes/`, `corpus/stl/` | The triangle count matches |
| `fuzz_wav` | WAV files: PCM 8 to 32 bit, float 32 and 64 bit, `WAVE_FORMAT_EXTENSIBLE`, odd-sized chunks (`hem_wav_read`, `src/numerics/signal.c`, shared by the wave modules) | `corpus/wav/` | Every sample is finite; a refused file returns nothing |
| `fuzz_checkpoint` | World checkpoints and the heat and acoustics states in them (`hem_world_load_memory`), with the checksums recomputed so inputs get past them | `corpus/checkpoint/` (the world's own checkpoint, edited) | |
| `fuzz_hemfile` | `.hem` project files ([docs/hem-format.md](hem-format.md)): header, trailer, manifest, Zstandard ([RFC 8878](standards.md#zstd)) frames, the byte shuffle, digests and binary32 ([IEEE 754-2019](standards.md#ieee-754)) data (`hem_file_open_memory`, `hem_file_read`). Odd inputs are a chunk area and a manifest text that the target wraps in a real header and trailer, so they get past the manifest's digest | `corpus/hemfile/` | Every chunk of a file that opens is read under a 4 MiB limit |
| `fuzz_mcp` | MCP JSON-RPC ([JSON-RPC 2.0](standards.md#json-rpc)) messages, one per line, on a fresh server (`mcp_server_handle`): the handshake revisions and revision 2026-07-28, batches, malformed messages, resources, prompts and the session tools | `corpus/mcp/` | |
| `fuzz_parse_num` | Strict number parsing (`hem_parse_*`) | `corpus/parse_num/` | A value accepted is in range; a refused call leaves its output alone |
| `fuzz_expr` | Expressions with units and variables (`hem_expr_eval`, `hem_expr_names`, `hem_variables_eval`, `src/cad/expr.c`) typed into length and angle fields | `corpus/expr/`, `expr.dict` | A result is finite with a bounded dimension; an error names a position; listing names agrees with evaluation; a set of variables built from the input evaluates or is refused |

The MCP target calls only tools that answer from the session: scene editing, operators,
checks, schemas and lists. It leaves out the tools that start a simulation, use the GPU or
write files, and confines file paths to a scratch folder (the server's root). It also calls
`app_ui_tree` and reads `hem://ui/tree` with every argument shape (seeds `corpus/mcp/ui_tree`
and `ui_act`): with no app behind the server, as for `hem-mcp`, they must be refused the same
way whatever the arguments. `app_ui_act`, which acts on the app's window, stays out. The HTTP
transport (`src/mcp/http.c`) reads its requests from a socket, so it is not fuzzed; the
JSON-RPC handling behind it is.

How CI runs them:

- **Every build job** builds each target with `tests/fuzz/fuzz_main.c` instead of a fuzzing
  engine and replays its seeds and regression inputs as the unit test `fuzz.<target>`, under
  the sanitizers in the `sanitize` job.
- **Pull requests** that change code run `.github/workflows/cflite_pr.yml`: ClusterFuzzLite
  builds the targets with `.clusterfuzzlite/build.sh` (clang, libFuzzer, AddressSanitizer or
  UndefinedBehaviorSanitizer, also checking float to integer conversions) and fuzzes about
  five minutes per target and sanitizer. A crash fails the check.
- **Daily**, `.github/workflows/cflite_batch.yml` fuzzes an hour per sanitizer, prunes the
  corpus and makes a coverage report. The corpus, crashes and coverage are workflow
  artifacts; the pull request runs start from that corpus.

The fuzz build compiles the core library, the MCP library and cJSON with the fuzzer's
instrumentation. wgpu-native is linked but never started: no GPU is needed. Its image
(`.clusterfuzzlite/Dockerfile`) is the OSS-Fuzz base builder pinned by its SHA-256 digest,
with CMake from its release archive checked against its SHA-256; Dependabot proposes each new
digest as a pull request; the digest in use is the one in the Dockerfile's `FROM` line.

To fix a crash the fuzzers found:

1. Download the crash input from the failed run's artifacts and reproduce it: build as
   usual, then run `fuzz_<target> <input>` (the sanitize job's configuration shows the
   memory error or undefined behaviour).
2. Fix the cause in the parser, not in the target.
3. Add the input as `tests/fuzz/regressions/<target>/<what-it-found>` (for example
   `wav-data-larger-than-file`). The unit test `fuzz.<target>` replays it from then on, and
   the fuzzers start from it.

To add a target, write `tests/fuzz/fuzz_<name>.c` with `LLVMFuzzerTestOneInput`, add it with
`hem_fuzzer(<name> ...)` in `tests/fuzz/CMakeLists.txt`, put seeds in
`tests/fuzz/corpus/<name>/` and, when the format has keywords, a dictionary in
`tests/fuzz/<name>.dict`. `build.sh` picks it up.

## HiDPI displays

On a high-density display the framebuffer has more pixels than the window has screen
coordinates (macOS, Wayland) or the window itself grows with the display's scale (Windows,
X11, through `GLFW_SCALE_TO_MONITOR`). 1.8.2 shipped with the macOS layer's `contentsScale`
left at 1, so on Retina displays every frame showed at twice its size, cropped at the top
left; CI had only 1x displays and passed. These checks close that gap.

`tests/gui/hidpi_layout.py` launches the app three times (the main window with the demo
scene, the welcome screen, the Settings sheet) at 1024 x 640 logical pixels, the smallest
window the layout is made for, each with `--layout-out` and `--screenshot`, and fails unless:

- the GLFW platform is the one asked for, so a Wayland run cannot pass on X11;
- the content scale and the UI scale are the display's;
- framebuffer == window size x pixels per screen coordinate (the scale on macOS and
  Wayland, 1 on Windows and X11);
- framebuffer == 1024 x 640 x the UI scale, or, when that is larger than the display's work
  area, the window shrank to fit it;
- on macOS, the layer's `contentsScale` == the window's `backingScaleFactor`;
- every area of the layout and every UI window built in the frame lies inside the
  framebuffer, and the screenshot has the framebuffer's size.

| Where | Display | How the scale is set | Checks |
| --- | --- | --- | --- |
| `gui.hidpi_layout` in `build (linux-gcc)` | Xvfb, 1x | none | the UI scale follows the content scale (1) |
| `build (linux-gcc)`, `tests/gui/hidpi_linux.sh` | Weston 13 (pixman renderer) as a window in Xvfb (its X11 backend), Wayland | output scale 2 (`--scale=2`) | scale 2, platform `wayland` |
| `build (linux-gcc)`, `tests/gui/hidpi_linux.sh` | Xvfb, X11 | `Xft.dpi` 192 and 144 in the resource database, which GLFW reads as the content scale | scale 2 and 1.5, platform `x11` |
| `build (windows-msvc)` | The runner's display at 1920 x 1080, WARP | `.github/scripts/win_display_scale.ps1`: the display configuration API, as the Settings app sets the scale | 150 % and 175 %, platform `win32` |
| `build (macos-arm64)`, `tests/gui/hidpi_mac.py` | The runner's display, 1x | none | `contentsScale == backingScaleFactor`, platform `cocoa` |
| By hand before each release, `tests/gui/hidpi_mac.py --expect-scale 2` | A Retina display | the display | the same, at 2x |

GLFW 3.4 is built with both Wayland and X11 on Linux and chooses Wayland when
`XDG_SESSION_TYPE=wayland` and `WAYLAND_DISPLAY` are set; `hidpi_linux.sh` sets both and
unsets `DISPLAY`. Weston runs nested in Xvfb rather than on its headless backend because the
headless backend offers no seat, and GLFW 3.4 then crashes in `glfwInit` (it asks a NULL
`wl_seat` for its version); a desktop session always has a seat. The X11 runs start Xvfb
with `-noreset`, or it would reset when `xrdb` disconnects and drop `Xft.dpi` again. Windows cannot reach 200 % on a GitHub-hosted runner: the display offers
modes up to 1920 x 1080, where Windows allows 100 to 175 %, and a custom scale takes effect
only after signing out. 175 % is the highest scale checked there; Wayland and X11 cover 2x.
macOS runners have no Retina display, and macOS offers no way to give a window a backing
scale its display does not have, so the 2x check on macOS is the manual release step:

```sh
python3 tests/gui/hidpi_mac.py /path/to/HEM.app hidpi-out --expect-scale 2
```

Run it on a Retina Mac (the built-in display of any recent MacBook) against the build that
will be tagged, and tag only if it ends with "all checks passed"; CONTRIBUTING.md
("Branching and releases") lists it with the release steps. `--expect-scale 2` makes a run
on a 1x display fail instead of passing at 1x. The layouts and screenshots are in the
output folder; CI uploads its own as the `hidpi-<job>` artifacts.

## Test documentation

| 29119-3 document | Where it lives |
| --- | --- |
| Test policy and organisational test practices | This page, [Test policy](#test-policy) |
| Test plan | This page and the CI workflows in `.github/workflows/` |
| Test design and test case specifications | [Test design](#test-design) and the comments at the top of each test |
| Test procedure | `tests/CMakeLists.txt` (how each test runs) |
| Test data | `examples/`, `tests/data/`, `tests/fuzz/corpus/`, `tests/fuzz/regressions/` |
| Test environment | The runner matrix in `ci.yml`, with software GPU adapters |
| Test logs and incident reports | GitHub Actions logs and artifacts; GitHub issues |
| Test completion report | The PR's checks; the nightly validation report |
