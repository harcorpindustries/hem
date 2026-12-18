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
| Random numbers | `philox.h`: Philox4x32-10 | the same function; bit-identical words |
| Poisson operator `A = -Laplacian` (7-point, zero Dirichlet boundary) | `poisson.c` | matrix-free |
| Damped Jacobi, conjugate gradients, multigrid V(2,2) with red-black Gauss–Seidel | `poisson.c` (double) | `gpu_num.c` (float) |
| Variable-coefficient 7-point operator (per-cell diagonal, a weight per face, periodic axes) and Jacobi-preconditioned conjugate gradients | `stencil.c` (double) | `hem_gpu_stencil_*` (float; scalars stay on the GPU, one readback per ten iterations, restarted from the true residual when the recurrence drifts) |
| Source signals (pulses, tones, sweeps, noise, WAV ([RIFF WAVE 1991](standards.md#wav)) recordings) shared by the wave modules | `signal.c` | — |
| Multigrid-preconditioned conjugate gradients for the same operators: coarse levels by Galerkin aggregation of 2 x 2 x 2 cells, one V-cycle of damped Jacobi; masked cells and singular (pure Neumann) operators | `stencil_mg.c` (double) | `hem_gpu_stencil_multigrid`, `hem_gpu_stencil_mgpcg` (float; the cycle, the means and every scalar on the GPU, one readback per four iterations) |
| Matrix-free conjugate gradients for any symmetric positive definite operator a module supplies (an apply callback and a diagonal or own preconditioner): the voxel finite elements of structural statics | `krylov.c` (double) | `hem_gpu_pcg_*` (float; the operator recorded by the module's own kernels, scalars on the GPU, one readback per ten iterations, true-residual confirmation) |
| A module's own kernels in the same command stream (`hem_gpu_num_add_kernels`, `hem_gpu_num_run`), and their partial results read from the scalar buffer (`hem_gpu_num_read_scalars`: the compressible solver's fastest wave) | — | the shared parameter block and bindings |

## Subgroup reductions

A workgroup's sum (or maximum) is found in one of two ways, chosen when the shader is compiled
(`hem_gpu_shader_module` in `src/gpu/gpu_context.c`):

- **Workgroup memory** (every GPU): each thread writes its value, then a tree of eight steps
  with a barrier after each halves the values until one is left.
- **Subgroup operations** (GPUs that offer the WebGPU `subgroups` feature: Apple GPUs through
  Metal SIMD groups, most Vulkan GPUs, D3D12 with DXC): each subgroup (32 threads on Apple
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
