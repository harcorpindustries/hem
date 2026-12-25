# Shared numerics

`src/numerics/` holds the numerical building blocks that the physics modules of the world
engine share: heat, pressure projection, electrostatics and particle methods all need the same
sums, scans, random numbers and linear solvers. Each piece has a CPU reference implementation,
and the GPU version is tested against it (`tests/unit/test_numerics.c`,
`tests/gpu/test_gpu_numerics.c`). These are internal interfaces, not part of the public SDK.

`hem_gpu_num_download` reads a buffer in place when the device has unified memory
(`HemGpu.direct_read`, [architecture](architecture.md#gpu-and-deployment-view)): the buffers
are made mappable and the readback maps the buffer itself instead of copying into a staging
buffer. Offsets that are not a multiple of 8 bytes, and other devices, take the staging copy.

| Piece | CPU | GPU (`shaders/numerics/linalg.wgsl`) |
| --- | --- | --- |
| Sums, sums of squares, dot products | plain loops | partial sums per 256-thread workgroup, added on the host in double precision (or on the GPU in a fixed order for solvers); within a workgroup through subgroup operations where the GPU has them ([Subgroup reductions](#subgroup-reductions)) |
| Exclusive prefix sum (u32), stream compaction to an index list | — | blocked scan, recursive over block sums; exact |
| The same scan in place on part of the integer scratch (`hem_gpu_num_scan_scratch`, recorded, nothing read back), and the scratch itself for a module's kernels (`hem_gpu_num_scratch`): the particles' stable radix sort by cell ([particles](physics/particles.md)) | `src/particles/particles_core.c` (the same passes) | one flag, scan and scatter per key bit; the same permutation as the CPU, bit for bit |
| Random numbers | `philox.h`: Philox4x32-10 ([Salmon et al. 2011](standards.md#philox)) | the same function; bit-identical words |
| Poisson operator `A = -Laplacian` (7-point, zero Dirichlet boundary) | `poisson.c` | matrix-free |
| Damped Jacobi, conjugate gradients, multigrid V(2,2) with red-black Gauss–Seidel | `poisson.c` (double) | `gpu_num.c` (float) |
| Variable-coefficient 7-point operator (per-cell diagonal, a weight per face, periodic axes) and Jacobi-preconditioned conjugate gradients | `stencil.c` (double) | `hem_gpu_stencil_*` (float; scalars stay on the GPU, one readback per ten iterations, restarted from the true residual when the recurrence drifts) |
| Source signals (pulses, tones, sweeps, noise, WAV ([RIFF WAVE 1991](standards.md#wav)) recordings) shared by the wave modules | `signal.c` | — |
| Multigrid-preconditioned conjugate gradients for the same operators: coarse levels by Galerkin aggregation of 2 x 2 x 2 cells, one V-cycle of damped Jacobi; masked cells and singular (pure Neumann) operators | `stencil_mg.c` (double) | `hem_gpu_stencil_multigrid`, `hem_gpu_stencil_mgpcg` (float; the cycle, the means and every scalar on the GPU, one readback per four iterations) |
| Matrix-free conjugate gradients for any symmetric positive definite operator a module supplies (an apply callback and a diagonal or own preconditioner): the voxel finite elements of structural statics | `krylov.c` (double) | `hem_gpu_pcg_*` (float; the operator recorded by the module's own kernels, scalars on the GPU, one readback per ten iterations, true-residual confirmation) |
| A module's own kernels in the same command stream (`hem_gpu_num_add_kernels`, `hem_gpu_num_run`), and their partial results read from the scalar buffer (`hem_gpu_num_read_scalars`: the compressible solver's fastest wave) | — | the shared parameter block and bindings |
| Far-field ([IEEE Std 145-2025](standards.md#far-field)) (near-to-far-field) sums over the six faces for many directions at once (`hem_nf2ff_rcs_many`) | `src/fdtd/nf2ff.c`: complex matrix products, `cblas_zgemm` from Accelerate on macOS, a plain loop elsewhere (see "Far-field transform" below) | — |
| Photon detector events (`hem_photon_sample`, `hem_photon_histogram`, `hem_photon_write_csv`): sampling with a guide table and counter-based blocks, threaded histogram and CSV ([RFC 4180](standards.md#csv)) formatting, bit-identical to the single-threaded versions | `src/fdtd/photons.c` (see "Photon detectors: sampling and export" below) | — |
| Complex FFT of 2^k points (`hem_fft`: source spectra for DFT decimation, auralisation) | `fft.c`: vDSP from Apple's Accelerate framework on macOS, a portable radix-2 transform elsewhere (see "FFT" below) | — |
| Queued steps: a stepper that reads nothing back submits each step (`hem_gpu_num_submit` gives the submit's index) and waits only for the step a few submits back (`hem_gpu_num_wait`), so the GPU always has the next step queued and the queue stays short | — | `wgpuQueueSubmitForIndex`, `wgpuDevicePoll` on that index |

## FFT

`hem_fft` (`src/numerics/fft.c`) transforms 2^k complex points in place, in split form (real and
imaginary parts in two arrays), forward with `exp(-2 pi i j k / n)` or inverse without scaling.
Two places use it: the spectrum of each source and of the plane wave that picks the DFT
decimation (`dft_decimation: "auto"` in [docs/scene-format.md](scene-format.md); one transform
of twice the run's length per source when a solver is made) and the convolution of a response
with a dry recording in auralisation ([docs/physics/acoustics.md](physics/acoustics.md); three
transforms).

- **macOS**: vDSP (`vDSP_fft_zipD`) from Apple's Accelerate framework, a system framework, so
  nothing is added to what HEM ships. Its plans are made on first use of each length and kept.
  The CMake option `HEM_ACCELERATE` (on by default) turns it off.
- **Everywhere else, and with `HEM_ACCELERATE=OFF`**: the portable iterative radix-2 transform
  with each stage's twiddle factors computed once from the angle. It gives the same bits as the
  transforms HEM used before (the auralisation's then computed its twiddles inside the
  butterfly loop, which made it several times slower but not different).

The two agree to rounding, not bit for bit. `unit.fft` checks the portable transform against a
direct DFT (to 1e-12), against the previous transform (bit for bit), and `hem_fft` against the
portable transform for every length from 1 to 2^20 (to 1e-12 of the largest value), with a
round trip. Timings on an Apple M3 Pro (`test_fft bench`, label `bench`; best of five, ms per
forward transform):

| Points | Portable | Accelerate | Speed-up |
| --- | --- | --- | --- |
| 2^10 | 0.106 | 0.014 | 7.5x |
| 2^14 | 3.87 | 0.269 | 14x |
| 2^18 | 147 | 9.9 | 15x |
| 2^20 | 834 | 44 | 19x |
| 2^22 | 3851 | 186 | 21x |

The first transform of a length also makes its plan (2^20: 119 ms instead of 44). Auralising a
2 s response with a 30 s dry recording at 48 kHz (three transforms of 2^21 points) went from
2146 ms to 418 ms; with a 5 s recording from 575 ms to 191 ms. What remains is the resampling.

## Far-field transform

The radar cross-section ([IEEE Std 686-2024](standards.md#rcs)) in a direction sums, over each face of the far-field box
([docs/scene-format.md](scene-format.md#far_field)),
the face's tangential E and H times the phase `exp(i k r . r')`. The phase separates over the
three axes, so for many directions at once the sum along a face's first axis is a complex matrix
product: the weighted fields (2 h x w: E over H) times the phases (w x directions).
`hem_nf2ff_rcs_many` does that in batches of 256 directions, with `cblas_zgemm` from Apple's
Accelerate framework on macOS and a plain loop elsewhere; the second axis and the face factor
follow per direction. The far-field CSV ([RFC 4180](standards.md#csv)) export (`hem_solver_write_far_field_csv`: `farfield.csv` of
`hem-cli run`, the MCP ([MCP 2026-07-28](standards.md#mcp)) `far_field` tool's `file`) runs each frequency's two cuts (362
directions) as one batch. The MCP `far_field` tool's points and backscatter go in one batch
through `hem_solver_rcs_many`. The app's far-field view batches each cut (91 directions):
the first batch is a whole cut, then each batch is as many directions as the frame's 10 ms
budget allows at the last batch's pace, at least 4. `hem_solver_rcs` keeps the one-direction
transform for a single direction.

`unit.nf2ff` checks the batched transform against the one-direction transform on a sphere
scene's box with random face data: the largest relative difference is about 1e-13 (limit
1e-9). Apple M3 Pro, 85 x 85 x 85 box, 362 directions at one frequency (`test_nf2ff bench`, best
of five): one at a time 315 ms; batched 28 ms with Accelerate (11x), 207 ms with the plain loop
(1.5x). Writing the CSV of the eight-frequency sphere scene of the GPU benchmark went from
2549 ms to 461 ms. The app's view (4 frequencies x 4 cuts x 91 directions on the same box, `test_nf2ff
bench`, best of five, two runs): one at a time 1350 to 1366 ms; a cut per batch 115 to 116 ms
with Accelerate (11.7x), 849 to 864 ms with the plain loop (1.6x). `unit.nf2ff` checks that
the view's dBsm values, stored as floats, are the same in all 1456 directions whether they are
transformed one at a time, a whole cut at a time or in runs of 4 or 13.

## Photon detectors: sampling and export

A photon detector ([scene format](scene-format.md#photon_detector)) turns its flux map into
detection events on the CPU (`src/fdtd/photons.c`). Three parts of that work were made faster
in 1.13 without changing a single output bit: for the same seed the events, the histogram
counts and the CSV ([RFC 4180](standards.md#csv)) file's bytes are those of 1.12.

- **Sampling.** Event `i` takes draws `3i + 1` (the cell), `3i + 2` and `3i + 3` (the
  position inside it) of one splitmix64 sequence. The generator's state after `m` draws is the
  seed's state plus `m` times its constant, so any event can start the sequence on its own: 131
  072 events or more are cut into fixed blocks of 65 536 that the CPU's threads take one at a
  time, and the result does not depend on which thread ran a block. The cell is still the
  first whose running sum of weights exceeds the first draw times the total; a guide table
  (one entry per cell: the first cell whose running sum exceeds `j` times the total over the
  table's size) narrows the search to the cells of one entry, both ends are checked against
  the draw, and when a check fails (rounding, a NaN) the full binary search runs, so the cell
  found is always the one the binary search over all cells finds. A Walker or Vose alias
  table would give O(1) draws too, but it maps a draw to a different cell, so the same seed
  would give other events; it is not used. The mapping to metres (`hem_solver_detector_hits`)
  is done in the same pass, with the same expression as before.
- **Histogram.** Each thread counts its share of the events; the counts are whole numbers,
  so adding them gives the same doubles as counting one by one.
- **CSV export.** The lines are formatted in blocks of 4096 into memory, on several threads,
  and written in order, instead of one `fprintf` per line. A number is formatted directly
  when one multiplication or division by an exact power of ten gives its nine significant
  digits with a single rounding and that rounding cannot change the ninth digit (the scaled
  value is not within 10⁻⁶ of a half); every other value (zero, infinities, NaN, very small or
  large exponents, values next to a half) goes through the C library's `snprintf("%.9g")`.
  `unit.photons` compares the two on 2 million values (random bit patterns, every decade,
  positions in metres, the neighbours of halves and powers of ten).

`unit.photons` checks the sampler, the histogram and the CSV writer against copies of the
1.12 functions (maps with dark cells, a single bright cell, NaN and infinite weights, a range
of 10²⁸⁰, long dark runs; counts on one thread and on several) and against digests recorded
with 1.12.

Measured with the `photons` reference workload (`bench_workloads --repeat 3 photons`,
[testing](testing.md#reference-workloads-speed)), 1.12 and this version alternating, five rounds
each, Apple M3 Pro (6 performance and 6 efficiency cores), Release build. A browser used 50 to
150 % of a core during the runs. The table gives the median of the five round medians, with
the range of the round medians:

| Stage | 1.12 | 1.13 | Change |
| --- | --- | --- | --- |
| Sampling 10⁶ events | 127 ms (123 to 138) | 11.2 ms (10.2 to 15.2) | 11x faster |
| Sampling 10⁷ events | 1340 ms (1284 to 1561) | 82.9 ms (78.8 to 101) | 16x faster |
| Histogram of 10⁷ events, 60 bins | 32.5 ms (31.4 to 33.1) | 7.5 ms (5.4 to 9.7) | 4.3x faster |
| CSV export of 10⁷ events (sampling and writing, 0.3 GB) | 18.6 s (18.2 to 19.1) | 0.85 s (0.75 to 0.89) | 22x faster |
| Flux map, 300 x 4 cells | 0.015 ms | 0.015 ms | unchanged |
| DFT readback and one flux map | 1.68 ms | 1.69 ms | unchanged |

Every digest of the workload (fields, flux map, events, histogram, CSV bytes) was equal in all
ten runs. The flux map was left as it is: 15 µs for this detector, about 13 ms for a
1000 x 1000 one at the same rate, small beside the DFT readback, so threads or Accelerate
would not pay. Writing one round of the CSV file while the next is formatted was also tried
and was not faster (medians 764, 627 and 762 ms against 742, 691 and 760 ms without it, three
alternating rounds), so it was removed.

## Subgroup reductions

A workgroup's sum (or maximum) is found in one of two ways, chosen when the shader is compiled
(`hem_gpu_shader_module` in `src/gpu/gpu_context.c`):

- **Workgroup memory** (every GPU): each thread writes its value, then a tree of eight steps
  with a barrier after each halves the values until one is left.
- **Subgroup operations** (GPUs that offer the WebGPU `subgroups` feature: Apple GPUs through
  Metal SIMD groups, most Vulkan GPUs; not D3D12, where wgpu 29's HLSL for the
  `subgroup_id` and `num_subgroups` built-ins does not compile): each subgroup (32 threads on Apple
  GPUs) adds its values in registers (`subgroupAdd`, `subgroupMax`), one value per subgroup
  goes to workgroup memory, and one thread adds those in a fixed order. One barrier instead of
  nine.

Each reduction shader holds both versions between marker comments; the device's features
decide which is compiled. `HEM_GPU_SUBGROUPS=0` keeps the workgroup-memory path. The order of
the additions differs between the two, so sums can differ in the last bits; maxima are equal.
Both paths are tested against the same CPU references and tolerances (`gpu.reduce`,
`gpu.numerics` and their `_workgroup` runs), and the tolerances are those of the
workgroup-memory path. The reductions that use it: the FDTD field and kinetic energy
(`shaders/reduce.wgsl`), sums, sums of squares and dot products of the shared numerics (the
conjugate gradients' scalars, `shaders/numerics/linalg.wgsl`) and the compressible solver's
fastest wave (`shaders/fluid_comp.wgsl`).

Measured with `tests/bench/bench_numerics.c` (`bench.numerics` and
`bench.numerics_workgroup`) on an Apple M3 Pro (Metal), best of three alternating rounds:

| Case | Workgroup memory | Subgroups | Change |
| --- | --- | --- | --- |
| FDTD field energy, 3.31 M nodes (sums per second) | 352 | 502 | +43 % |
| Sum of 16 M floats, result read back (ms) | 10.6 | 5.9 | 1.8x faster |
| Poisson conjugate gradients, 128^3 nodes, 200 iterations (iterations per second) | 349 | 362 | +4 % |

The conjugate gradients gain least: their stencil and vector updates, not the dot products,
take most of each iteration.

## Poisson solves

`A u = f` on the interior nodes of a box (`nx * ny * nz`, spacing `hx, hy, hz`), with `u = 0` on
the boundary. Node `(i, j, k)` is stored at `i + nx * (j + ny * k)`. Inhomogeneous boundary values
go into `f`.

- **Multigrid** coarsens by two in every axis, so sizes must be odd; `2^m - 1` coarsens all the
  way. Full-weighting restriction, trilinear prolongation, two red-black sweeps before and after
  each coarse correction, and enough sweeps on the coarsest level to solve it. A V-cycle reduces
  the residual by about an order of magnitude whatever the grid size.
- **Conjugate gradients** keep all scalars on the GPU (dot products are finished on the GPU in
  a fixed order) and read one number back every ten iterations. When the recurrence says the
  tolerance is met, the true residual is computed to confirm it.
- **Jacobi** is the simple reference.

The discrete solution converges to the analytic one at second order (the tests check that the
error falls by about four each time the spacing halves, on the CPU and on the GPU).

### Precision

The GPU works in single precision. The residual `f - A u` subtracts terms about `diag * |u|` in
size, where `diag = 2 (1/hx^2 + 1/hy^2 + 1/hz^2)`, so the relative residual that can be measured
stops near `1e-7 * diag * |u| / |f|`: about `1e-5` on a 15³ unit cube and `1e-4` on 63³. Multigrid
keeps improving the solution below that floor, so fine grids should be solved with a fixed number
of V-cycles rather than a tolerance below the floor. Modules that need more (long transient heat,
for example) store deviations from a reference value so the increments stay well inside float
precision.

### Subnormal numbers on the GPU

Some GPUs flush subnormal single-precision numbers (below about 1.2e-38) to zero in arithmetic
but still see them as nonzero in a comparison: NVIDIA under DX12 and Vulkan, measured on an
RTX 4090; Metal, OpenGL and the software adapters keep them. A division guarded with
`b == 0.0` can then divide by zero. Shaders guard a ratio with `abs(b) >= MIN_NORMAL`
(1.17549435e-38) instead, as the conjugate gradients' step lengths (`ratio()` in
`shaders/numerics/linalg.wgsl`) and the van Leer limiter (`shaders/fluid_proj.wgsl`) do.

## Variable-coefficient solves

`numerics/stencil.h` describes `A x = b` on a grid of cells by four numbers per cell: the
diagonal and the weights to the +1 neighbour along x, y and z (so the matrix is symmetric by
construction), with optional periodic axes and a factor on every weight. Implicit heat
conduction builds it from face conductances and capacities (docs/physics/heat.md); variable-
density pressure projection and electrostatics with a permittivity ([IEC 80000-6:2022](standards.md#em-quantities)) map take the same form.
The GPU solver reads the coefficients from a buffer the module owns and may rewrite between
solves, and solves into buffers the module fills and reads with its own kernels.

### Multigrid for masked operators

Jacobi-preconditioned conjugate gradients need more iterations the finer the grid. The pressure
of incompressible flow needs a solver whose iterations hardly grow: `hem_stencil7_mgpcg`
preconditions conjugate gradients with one multigrid V-cycle. Its levels are built once from the
operator (`hem_stencil7_mg_create`):

- **Galerkin aggregation**: each coarse cell is an aggregate of 2 x 2 x 2 fine cells, the
  restriction sums their residuals and the prolongation adds the coarse correction to each, and
  the coarse operator is the product `P^T A P`. Every level is therefore symmetric and masked
  exactly like the fine one whatever the shape of the cells that take part (a body in a flow,
  a hole), with no geometric rule for walls. Cells with a zero diagonal take no part.
- **Smoother**: damped Jacobi (0.8), two sweeps before and two after the coarse correction, sixty
  on the coarsest level: the V-cycle is a symmetric preconditioner, so conjugate gradients
  converge. The coarse correction is scaled by 1.6 before it is added (over-correction):
  piecewise-constant aggregation under-corrects smooth errors, and with the factor the
  iterations to 1e-10 on a masked, anisotropic box are 14, 17 and 20 on 16, 32 and 64 cells
  (19, 27 and 37 without it).
- **Singular operators**: when no cell holds more on its diagonal than its weights (pure
  Neumann walls, the pressure of a closed box), the problem is solved orthogonally to the
  constants: the right side, the residuals and every coarse right side have their mean over the
  cells that take part removed.

`unit.numerics` checks it against Jacobi-preconditioned conjugate gradients on masked boxes with
unequal weights along the axes, Neumann and Dirichlet walls and a periodic axis (to 1e-8), and
that its iterations to 1e-10 stay at or below 40 and at most double from 16 to 64 cells.
`gpu.numerics` checks the GPU version against the CPU reference (to 1e-4, in at most 40
iterations to a relative residual of 1e-5). On the GPU convergence is judged by the conjugate
gradients' own (recurrence) residual: the true residual `b - A x` cannot be measured in single
precision below about `1e-7 diag |x| / |b|` (a few 1e-4 on a 64 x 64 Poisson problem, as in
"Precision" above), while the recurrence's keeps falling as the solution improves; the solution
itself is what the tests compare. The GPU uploads the CPU's levels, so both run the
same cycle; its scalars, means and vectors stay on the GPU.

## Preview precision

`solver.precision: "preview"` ([scene-format.md](scene-format.md#solver)) keeps the FDTD
solver's E and H in 16-bit floats (binary16 of [IEEE 754-2019](standards.md#ieee-754)) on the
GPU, with H stored as 256 H; every kernel reads them into 32-bit floats, computes as at full
precision and rounds the result back. The kernels reach the fields only through `ldE`, `stE`,
`ldH` and `stH` (`shaders/fdtd.wgsl`, `shaders/reduce.wgsl`): at full precision these are
plain loads and stores, and the results stay bit-identical to before (the `bench_gpu` digests
of `box`, `rcs` and `plasma` are unchanged). The preview variant changes two lines and adds
`enable f16;` (`hem_fdtd_half_variant`). Readers (fields, slices, saved runs) widen the values
back to 32 bits, so projects and checkpoints keep one format.

It is used only where a test shows its accuracy holds (`gpu.f16_preview`, against the same
run at full precision on an Apple M3 Pro):

| Scene | Fields half way (relative L2, E / H) | Probe (largest difference over its peak) | DFT monitor (relative L2) | Used |
| --- | --- | --- | --- | --- |
| Plane wave (TF/SF) on a dielectric sphere, 61^3 cells | 0.098 % / 0.094 % | 0.27 % | 0.016 % | yes; the test's bounds: 0.5 %, 1 %, 0.1 % |
| Current source (dipole), 49^3 cells | 19 % / 17 % | 2.1 % | | no: runs at full precision |

Near a current source the field has a slowly varying part (the charge the current moves) that
is large next to the source and changes little from one node to the next: its differences, which
the update uses, are lost in 16-bit rounding. So a scene with current sources, lumped ports or
charged particles runs at full precision even when it asks for the preview, with a warning in the
log; `HemSolverInfo.field_precision` and the MCP ([MCP 2026-07-28](standards.md#mcp)) job's `solver.precision` say what ran.

Speed, `bench_gpu` case `pw` (a plane wave on a dielectric sphere, 3.3 M nodes, one probe;
full and preview alternated, best of three rounds) on the same machine: 214 to 254 steps/s
(+18 %) with 8 x 8 x 4 workgroups and 264 to 323 (+22 %) with 32 x 8 x 1. A stand-alone Yee
update of 7.1 M nodes ran 1.76x faster with 16-bit storage (390 against 222 steps/s, 32 x 8 x 1
workgroups); the solver gains less because the material indices, the CPML ([Roden and Gedney 2000](standards.md#cpml)) auxiliary fields and
the coefficients stay 32-bit. A run bound by its DFT monitors and far field ([IEEE Std 145-2025](standards.md#far-field)) (`rcs`) gains
nothing: those accumulate in 32 bits.

## Material indices on the GPU

Each FDTD node carries the coefficient index of its three E components and of its three H
components (`mat_e`, `mat_h` in `src/fdtd/fdtd.h`: bytes 0, 1 and 2 of one 32-bit word each).
A coefficient entry is a material, a lumped port's load or a thin-wire correction; the setup
allows at most 256. On the GPU the indices are packed with only as many bits as the scene's
entries need (`src/fdtd/mat_pack.c`), and several nodes share a 32-bit word, a power of two so
that the kernels find a node's word with a shift:

| Coefficient entries | Bits per index | Nodes per word | Material bytes per node (E and H) | GPU bytes per node with E and H |
| --- | --- | --- | --- | --- |
| up to 2 (vacuum and PEC) | 1 | 8 | 1 | 25 |
| up to 4 | 2 | 4 | 2 | 26 |
| up to 32 | 5 | 2 | 4 | 28 |
| up to 256 | 8 | 1 | 8 | 32 (as before) |

E and H take 24 bytes per node in 32-bit floats ([IEEE 754-2019](standards.md#ieee-754)
binary32); CPML ([Roden and Gedney 2000](standards.md#cpml)) auxiliary fields, monitors and
tables come on top and do not depend on this. Every kernel that reads the indices
(`shaders/fdtd.wgsl` through `mat_e_at` and `mat_h_at`, the field energy in
`shaders/reduce.wgsl`, the slice view and the timeline recording) unpacks them into the same
32-bit word as before, so the coefficients, and therefore the results, are bit for bit those of
the unpacked layout. The setup keeps its own unpacked words for the CPU reference, and
checkpoints, `.hem` projects and recordings hold the unpacked indices, so their formats are
unchanged. `gpu.mat_pack` runs scenes with plane waves, conformal PEC, thin wires, ports,
Drude media, particles, 20 materials and 256 entries in every layout that holds their entries,
tiled and not, and compares fields, probes, port voltages, DFT monitors and the field energy
with the unpacked layout bit for bit; `unit.mat_pack` checks the layouts themselves.

The largest grid is set by the largest buffer binding, not by the material indices: E (three
components) must fit one binding, so with the 4 GiB binding of an Apple M3 Pro (Metal) a grid
holds at most 357.8 million nodes either way. At that size the solver's field and material
buffers take 9.3 GB instead of 11.5 GB for a scene with up to 4 entries.

## Shared mathematical forms

**Status: planned (PLAN.md Phase 13b, item 13b.6; owner decision, 2026-12-20).** Not built yet;
this section records the design so each module and each solver added from now on fits it.

Different physics often lead to the same equations. HEM records the **form** of every equation
a module solves, so one solver, one set of verification tests and one set of generators serve
every domain that shares it, and so an engineer (or the agent) can carry intuition from one
field to another. The forms and the modules that use them:

| Form | Equation, in general terms | Modules today | Modules planned | Shared pieces |
| --- | --- | --- | --- | --- |
| Diffusion | `c du/dt = div(k grad u) + s` | heat conduction ([docs/physics/heat.md](physics/heat.md)); scalar diffusion in fluids ([docs/physics/fluids.md](physics/fluids.md)) | magnetic diffusion (eddy currents), species in chemistry, dopant diffusion (Phase C5d level 3), moisture | the variable-coefficient operator and multigrid above (implicit steps); explicit stencils with the stable time step |
| Waves | first-order pairs on a staggered grid, leapfrog in time | EM (FDTD); acoustics ([docs/physics/acoustics.md](physics/acoustics.md)); elastic waves ([Virieux 1986](standards.md#velocity-stress)) | seismic and ultrasonic waves at world scale | staggered layouts, the absorbing layers ([Roden and Gedney 2000](standards.md#cpml)) and their elastic form, source signals (`signal.c`) |
| Transport | `du/dt + v . grad u = ...` | fluid momentum and scalars; heat carried by flow; particles in fields | chemistry, atmosphere and ocean | upwind and limited fluxes, particle push and deposit |
| Potential | `-div(k grad u) = f` | pressure projection; electrostatics; steady conduction; structural statics (the vector form) | magnetostatics, porous flow, quasi-static EM (Phase 8b) | the Poisson and variable-coefficient solvers, multigrid, matrix-free conjugate gradients |
| Eigenproblems | `A x = lambda B x` | structural modes (subspace iteration, [Bathe and Wilson 1972](standards.md#subspace-iteration)) | cavity and waveguide modes, band diagrams of periodic structures (Phase C15, item C15.30), acoustic room modes | one generalised eigensolver over the same operators |

What the form gives:

- **One solver per form.** A module states the form and its coefficients; the shared solver does
  the work. Two modules of the same form with mapped coefficients give bit-identical fields
  (`unit.form_registry`).
- **One verification per form.** A manufactured-solution test per form, with the observed order
  of accuracy and the grid convergence index ([Celik et al. 2008](standards.md#gci)), runs for
  every module that uses the form, so a new module of a known form is verified by the tests
  that already exist.
- **Analogies for people and the agent.** The inspector and MCP show a module's form and its
  analogues (thermal resistance and electrical resistance, acoustic and electrical impedance), so
  a reduced model or a generator written for one domain can be reused for another with its
  coefficients mapped.
