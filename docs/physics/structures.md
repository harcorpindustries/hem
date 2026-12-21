# Structures

The `struct` module solves structural mechanics on a region of the world engine
(docs/world.md), in one of three analyses: `dynamic`, elastic waves in solids (seismic waves
in the ground, ultrasound in parts, vibration of machines and buildings); `static`, the
deformation and stress under loads, self-weight and thermal expansion (thermal stress from a
heat module, slow deformation); and `modal`, the natural frequencies and mode shapes. Like every module it reads its geometry and materials
from the one scene: objects paint their materials on the region's cells, and each material's
`mechanical` group gives its density, Young's modulus, Poisson's ratio, thermal expansion,
yield strength and loss factor ([Emmerich and Korn 1987](../standards.md#constant-q)). Cells whose material has no mechanical group are void, so
every surface of a body is a free surface without any meshing.

## Equations

Elastodynamics in velocity-stress form ([Virieux 1986](../standards.md#velocity-stress)):

    rho dv/dt = div sigma + f
    d sigma/dt = lambda_U tr(e') I + 2 mu_U e' - sum_l r_l,        e' = (grad v + grad v^T) / 2

`v` is the particle velocity, `sigma` the stress tensor, `rho` the density and `lambda`, `mu`
the Lamé constants from Young's modulus `E` and Poisson's ratio `nu`
(`mu = E / (2 (1 + nu))`, `lambda = E nu / ((1 + nu)(1 - 2 nu))`). The compressional (P) and
shear (S) waves travel at `c_P = sqrt((lambda + 2 mu) / rho)` and `c_S = sqrt(mu / rho)`; along
a free surface the Rayleigh wave travels a little slower than `c_S`.

**Attenuation.** A material's `loss_factor` `eta` (its inverse quality factor `1/Q`, the
fraction `2 pi eta` of the energy a wave loses per cycle) applies to the P modulus
`M = lambda + 2 mu`, and its `shear_loss_factor` (the same when not given) to the shear
modulus. Each modulus is a generalised standard linear solid of `L` relaxation mechanisms
(`mechanisms`, 3 by default) at angular frequencies `w_l` spaced logarithmically over the
attenuation band (`band_low` to `band_high`; by default a twentieth of the highest source
frequency to twice it):

    M(w) = M_R (1 + sum_l Y_l i w / (w_l + i w))
    dr_l/dt + w_l r_l = w_l Y_l M_R d(strain)/dt

The given `E` and `nu` are the relaxed (static) moduli `M_R`; the instantaneous ones are
`M_U = M_R (1 + sum Y_l)`. The weights `Y_l` are the least-squares fit of
`Im M(w) = eta Re M(w)` at `4 L + 1` frequencies
over the band. The fit is of `Im M(w) = eta Re M(w)` itself, which is linear in the weights, so it holds Q, not only its small-loss approximation; with four mechanisms they reach a quarter beyond each end of the band. The waves then have the attenuation and the velocity dispersion that a
constant-Q solid has (causality ties the two together). Three mechanisms hold Q within
5 % over two decades, four within 2.5 %.

## Numerics

**Grid.** The normal stresses sit at cell centres, each normal velocity component on the faces
between cells (`v_x` on the faces normal to x, ...), and the shear stresses on the cell edges
(`sigma_yz` on the edges along x, ...); stresses and velocities are leapfrogged half a step
apart. This is the Yee scheme of the electromagnetic and acoustic solvers with the stress
tensor in place of one field and the velocity of the other. Face densities are the mean of the
two cells' and edge shear moduli the harmonic mean of the four cells' (so the traction is
continuous across material interfaces). Void cells have zero density and moduli, so a shear
stress on any edge that touches void is zero and a face velocity next to void moves with half
the mass: on a free surface lying on a cell face this is exactly the stress image of a planar
free surface. The memory variables are integrated with the trapezoidal rule, centred on the
stress update.

**Time step.** `courant` (0.9) times the stability limit
`1 / (c_P sqrt(1/hx^2 + 1/hy^2 + 1/hz^2))` of the fastest (unrelaxed) P wave in the region, or a
fixed `time_step` below that limit. The module keeps its own step and takes as many as fit in
each window of the world; its time lags the world's by less than one step.

**Energy.** Without sources or losses the scheme conserves

    E = 1/2 sum m_f v^n . v^(n+1) + 1/2 sum V sigma : S : sigma

(`m_f` the face masses, `S` the compliance of the instantaneous moduli; edges on fixed faces
count half), exactly. Sources add their work in the scheme's own energy identity, so the budget
closes to round-off: the module reports the energy stored, the energy put in by the sources
and the energy lost (absorbed by the absorbing layers and the material damping).

### Boundaries

The faces of the region's box are listed under `boundaries` (`where`: a face or `all`; later
entries override earlier ones); faces not listed are free.

| Type | Condition | Discretisation |
| --- | --- | --- |
| `free` | no traction (a free surface) | void beyond the face |
| `fixed` | no motion (clamped) | the normal velocity on the face is held at zero; the tangential velocity is mirrored with its sign changed, so it is zero on the face |
| `symmetry` | no normal motion, no shear traction (a mirror plane) | the normal velocity on the face is held at zero; void beyond for the shear stresses |
| `cpml` | an unbounded medium: an absorbing layer of the region's outer `cells` | the convolutional PML ([Roden and Gedney 2000](../standards.md#cpml)) on every spatial derivative of both equations, as [Komatitsch and Martin 2007](../standards.md#elastic-cpml) apply it to elastic waves: polynomial grading of order `order` (2), `kappa_max` (1), and a frequency shift `alpha_frequency` (by default half the highest source frequency) that absorbs grazing surface waves; the outer wall of the layer is fixed |

### Sources

| Kind | What | Amplitude key | Discretisation |
| --- | --- | --- | --- |
| `force` | a point force along `direction` (default down, -z) | `force` (N) | each component spread over the 8 nearest points of its velocity component (trilinear weights), `dv = dt F / (rho_f V)` |
| `explosion` | an isotropic moment `M(t)` (a blast, a volume source) | `moment` (N m) | the normal stresses of the 8 nearest cells change by `-dM / V` each step |
| `moment_tensor` | six moment components `Mxx Myy Mzz Myz Mxz Mxy` (an earthquake's double couple, a crack) | `moment_tensor` (N m) | normal parts on the cells, shear parts on the 8 nearest edges of each shear component |
| `transducer` | a disc of `radius` normal to `axis` pressing with a traction along `direction` (along the axis: compressional waves, across it: shear waves): an ultrasonic probe on a surface | `stress` (Pa) | the force `t A` on each velocity point of the disc in the layer nearest the plane |
| `plane` | a whole plane of traction: plane P or S waves | `stress` (Pa) | as `transducer`, over the whole plane |

Each source has a signal of peak 1 times its amplitude, the signals of the acoustics module
(docs/physics/acoustics.md): `ricker` (the default: a wavelet peaking at `frequency`, the usual
seismic source), `gaussian`, `gaussian_derivative`, `sine`, `tone_burst` (the usual ultrasonic
pulse), `chirp`, `impulse`, `noise` and `wav` (a recorded ground motion or drive signal). A
source may sit on an `entity`, its position then an offset from the object's centre.

### Outputs

- **Fields** of the world (couplings, outputs, the app's views), at cell centres: `u`
  (displacement, m, 3 components: the mean of the two faces' displacement, integrated in time
  with the trapezoidal rule), `v` (velocity, m/s, 3), `stress` (Pa, 6: xx yy zz yz xz xy; the
  shear components the mean of the cell's four edges) and `von_mises` (Pa). Deformation is
  thereby available to every other module through a coupling.
- **Probes** (receivers): velocity and displacement (3 components each) every step, each
  component interpolated between the points of its own staggered family: seismograms, time of
  flight, spectra. At most `max_samples` per probe are kept.
- **Energy**: stored, put in, lost, as above.

### Devices, checkpoints

The CPU path runs in double precision and is the reference; the GPU path
(`shaders/struct.wgsl`) does the same arithmetic in single precision, kernel for kernel, and
records its steps in batches (the sources' values uploaded once per batch, the probes read back
once). `device: auto` uses the GPU from 32768 cells. Checkpoints hold the whole state
(velocities, displacements, stresses, memory variables, CPML memories, the sources' last
values, the probe series) and restore bit for bit on either device; a damaged blob is refused
and changes nothing.

## Statics and thermal stress (analysis `static`)

    div sigma + rho g = 0,      sigma = C : (eps - alpha (T - T_ref) I)

on the solid cells of the region, by voxel finite elements: every solid cell is an 8-node
brick with trilinear displacements, enriched with the three incompatible bubble modes per
component of [Wilson et al. 1973](../standards.md#incompatible-modes) and condensed out at the
element level. Plain trilinear bricks lock in bending (a cantilever four bricks deep comes out
several times too stiff); with the bubbles each brick bends exactly, so thin parts need no fine
meshing through their thickness. The bricks of a region are all the same size, so the 24 × 24
stiffness (2 × 2 × 2 Gauss points, double precision) is computed once per material and the
global matrix is never formed: `K u` is a sum over the elements (CPU) or, on the GPU, a gather
over each node's eight elements. Conjugate gradients with the diagonal as preconditioner solve
`K u = f` (numerics/krylov.h on the CPU in double precision; the shared matrix-free solver
`hem_gpu_pcg_*` on the GPU in single precision, refined against residuals computed in double
precision on the CPU until they meet the same tolerance: mixed-precision iterative refinement),
warm-started from the last solution.

- **Supports**: faces of the box (`fixed`: every component held; `symmetry`: the normal
  component), and objects (`where: object`, `entity`: every node of the object's cells held: a
  wall mount, a foundation). Nodes that touch no solid are left out. A body with no support is
  refused for statics (it would float; modal analysis takes it).
- **Loads** (`loads`): point forces (spread over the eight nodes of their cell), pressures
  (normal, pushing into the body) and tractions (any direction) on the solid faces of a face of
  the box, optionally only an object's; self-weight (`gravity`: `standard`, 9.80665 m/s² down z,
  or the environment's gravity at each cell, for a structure on another planet or in orbit).
- **Thermal expansion**: each cell's temperature rise over `reference_temperature` (the
  stress-free state) from a coupling (`temperature_source: coupling`, for example `heat.T`), a
  fixed temperature, or none. With a coupling the module solves again whenever the temperature
  arrives, so a transient heat module drives a quasi-static thermal-stress history.
- **Outputs**: `u` (the mean of the cell's eight nodes), `stress` and `von_mises` at the cell
  centre (`sigma = C (B u - alpha dT)`), `yield_ratio` (von Mises over the material's yield
  strength: above 1 the material would yield), and `v` zero.
- **Energy bookkeeping**: the strain energy
  `W = sum_e 1/2 u_e K_e u_e - dT_e u_e . g_e + dT_e^2 c_e` (`g_e` the brick's thermal load per
  kelvin) is quadratic in the displacements and temperatures, so the work of the loads
  `1/2 (f_0 + f_1) . (u_1 - u_0)` plus the work of the temperature change
  `sum_e 1/2 (dW/dT_e|_0 + dW/dT_e|_1) (dT_1 - dT_0)_e` between two solves equals the change of
  `W` exactly. The module reports `W` as stored, the sum of both works as put in, and their
  difference (zero to the solver's tolerance) as lost. The energy that thermal expansion takes
  from the temperature field is that work; the heat module does not get it back (one-way
  thermoelastic coupling: the thermoelastic heating `T alpha d(tr sigma)/dt` is many orders of
  magnitude below the conduction terms for structures, and is left out).

## Natural frequencies and modes (analysis `modal`)

`K phi = w^2 M phi` on the same bricks, with lumped masses (an eighth of each brick's mass on
each of its nodes), by [subspace iteration](../standards.md#subspace-iteration): a block of
`min(2 modes, modes + 8)` vectors is driven towards the lowest modes by solves with `K + s M`,
and the Rayleigh–Ritz problem of the block gives the
frequencies and shapes at each step, until the `modes` lowest frequencies change by less than
1e-9 relatively. The small shift `s` keeps an unsupported body solvable; its six rigid-body
modes come out at zero frequency. Each mode reports its frequency, participation factor and
effective mass along x, y and z (the share of the total mass the mode carries in that
direction); the fields show mode `mode_shown` scaled to a largest displacement of `mode_scale`.

The solves with `K + s M` are direct where the body is small enough: `K + s M` is assembled
once, with the nodes numbered so the grid's longest axis is the slowest (a brick's unknowns then
lie within `3 (n_a n_b + n_a + 1) + 2` of one another, `n_a` and `n_b` the two shorter node
counts), and factored as `L L^T` in that band (Cholesky); each solve is then two triangular
sweeps. That is used while the band holds at most 16 million numbers (128 MB) and the
factorisation takes at most 2e10 operations; larger bodies use conjugate gradients with a
Jacobi preconditioner, warm-started, to a relative residual of 1e-10. On a thin plate `K` is
badly conditioned and the conjugate gradients take thousands of iterations a solve: the
Structures view's example (`examples/world/struct_plate_modes.json`, 20 x 20 x 2 bricks, 6
modes) took 88 s to open in the app on an Apple M3 Pro (Release build, other work running),
the modes alone 51.6 s; with the factorisation the modes take 1.1 s and the app opens it in
about 1 s. Both ways
give the same frequencies to 1e-8 relative (`unit.struct_static`, `test_modes_direct`). The
module's report says which was used (`hem-cli` and [MCP 2026-07-28](../standards.md#mcp) `struct_report`'s `modal.linear_solver`:
`banded_cholesky` or `pcg`, with `cg_iterations` 0 for the former).

## In the app

The **Structures** tab of the working area (also View ▸ Structures, `--view structures`,
`app_control` view mode `structures`, `window_open` mode `structures`) shows the scene's first
structures module on a plane of cells: the displacement's magnitude or a component, the von
Mises stress, a stress component or the yield ratio, with void cells left empty and a colour
bar in the quantity's unit ([viridis](../standards.md#colormaps) for magnitudes, a diverging map
centred on zero for components). The plane defaults to the middle of the thinnest axis; the
controls above it pick the quantity, the axis and the position along it. **Deformed shape**
draws the plane's cells moved by their in-plane displacement times a scale, over the undeformed
plane drawn faint. The automatic scale draws the largest displacement as a tenth to a
twenty-fifth of the plane (1, 2 or 5 times a power of ten, never below 1); typing a scale keeps
it, and **Auto** goes back. The side bar has the module's report: the analysis, the solid
cells and the device, the steps and time (waves) or solves with the last solve's iterations
and residual (statics), the energy stored and put in, the largest displacement and von Mises
stress, and for a modal analysis the natural frequencies. The **Mode** picker shows another
mode of a modal analysis: it sets the scene's `mode_shown` (so Edit ▸ Undo takes it back, and
the saved scene keeps it), and the module writes that mode into its fields without solving
again. Hovering a cell reads its value and position; the context menu has the same choices and
exports the plane (`_struct.csv`: the quantity and the three displacement components).

Agents set the same through `app_control` view: `struct_quantity` (`displacement`, `ux`, `uy`,
`uz`, `von_mises`, `sxx`, `syy`, `szz`, `syz`, `sxz`, `sxy`, `yield_ratio`), `struct_axis` (x,
y, z, auto), `struct_position` (m, null the middle), `struct_range` (`[low, high]`, 0
automatic), `struct_deformed`, `struct_magnification` (0 automatic) and `struct_mode` (the
mode shown, 1 the lowest); the app's state lists them under `view.structures` with the
module, its analysis, the report, the frequencies, the mode shown and what is drawn.

Examples: `examples/world/struct_bracket.json` (a steel cantilever with a hole under a tip
load: statics, the stress round the hole) and `examples/world/struct_plate_modes.json` (the
lowest six modes of a clamped steel plate).

## Tools

- **Operator** `struct.setup` (document undo, `op_call`, `batch`): an object (its region
  follows its bounds) or a region gets a structures module with its options, and
  `temperature_from` couples another module's temperature (`heat.T`) into it for thermal
  stress (the analysis becomes `static`, its temperature from the coupling).
- **MCP** ([MCP 2026-07-28](../standards.md#mcp)): `struct_setup`, `struct_report`
  (displacement, stress, energy, solver iterations, the modes' frequencies, participation
  factors and effective masses), `struct_series` (a probe's velocity and displacement, paged),
  `struct_slice` (a plane of any field, paged) and `struct_modes` (the modes, and the one the
  fields show) (docs/mcp.md). Every option is also a property path for `prop_get` /
  `prop_set`.
- **CLI**: `hem-cli world scene.json` with `--struct KEY=VALUE` (every structures module),
  `--st-device`, `--st-probes FILE.csv`; a report of each structures module is printed after
  the run.
- **Examples**: `examples/world/struct_bracket_cli.json` (a steel bracket bolted to a concrete
  wall, held where it touches the wall, under a pressure, a point load and its own weight) and
  `examples/world/struct_bracket_modes.json` (its natural frequencies), besides the waves of
  `struct_seismic.json` and `struct_ultrasound.json`.

## Limits

- Statics and modes: linear, small displacements (no buckling, no contact); the stresses at
  re-entrant corners of staircase geometry are singular and grow with refinement, so read
  stresses a cell or two away from them.
- Linear elasticity, small strains, isotropic materials; plasticity and fracture come later
  (Phase 6, material point method ([Sulsky et al. 1994](../standards.md#mpm))). The yield strength is reported against, not acted on.
- Staircase geometry: surfaces follow cell faces. A free surface by the vacuum formulation is
  first order for surfaces that are not planar; resolve the shortest shear (or Rayleigh)
  wavelength of interest with 15 cells or more along a free surface, 10 inside a body.
- The time step follows the fastest P wave of the region, so a stiff part in a soft one runs at
  the stiff part's step.
- The constant-Q fit holds over its band; outside it the attenuation falls off. Loss factors
  above about 0.1 (Q below 10) are outside the fit's linear approximation (the exact model's Q
  still follows from `M(w)`, which the validation uses).

## Validation (CI)

`unit.struct_wave` (CPU, double precision) and `gpu.struct` (GPU against the CPU) check, with
tolerances fixed from the physics and the discretisation, never loosened:

| Case | Reference | Tolerance |
| --- | --- | --- |
| Constant-Q fit, Q = 50 over 1–100 Hz | `Q^-1(w) = Im M / Re M` of the fitted solid | 5 % (3 mechanisms), 2.5 % (4) |
| Plane P wave in a column with symmetry sides (1 cm cells, ricker at 1 kHz), speed between two receivers 3 m apart | the scheme's dispersion relation; `c_P` | 0.05 %; 0.2 % |
| The same with Q = 25 (loss factor 0.04), amplitude decay 0.6–1.8 kHz | the fitted solid's exact wavenumber `k = w sqrt(rho / M(w))`; `pi f / (Q c)` | 4 %; 10 % |
| [Lamb's problem](../standards.md#lamb-problem): a vertical point force (ricker at 5 Hz) on a Poisson solid (`c_S` = 1000 m/s), quarter model with symmetry planes and CPML, 4 m cells (50 per shear wavelength at the peak frequency); the surface's vertical displacement 120 m and 200 m away, against the four images of the force the symmetry planes make | the wavenumber integral `w = -P/(2 pi mu) int ks^2 nu_p k J0(kr) / F(k) dk` at complex frequency (tests/struct_lamb.h), which itself reproduces Boussinesq's static displacement to 0.5 % | RMS misfit of the trace 4 %, peak 3 % (measured 1.5–2.2 % and 1.1–1.5 %; at 25 cells per wavelength four times larger, as second order says) |
| The same in a Q = 50 solid | the same integral with the fitted solid's complex moduli | the same |
| Energy in a free block of steel and glass, every kind of source, attenuation off | stored = put in, constant once the sources stop | 1e-9 |
| The same with fixed faces and symmetry planes | stored = put in | 1e-9 |
| Absorbing faces, lossy materials | lost = put in − stored ≥ 0; under 5 % left after the waves have gone | 1e-12 (closure) |
| Checkpoint / restore, repeated runs | bit for bit | exact |
| GPU against CPU | the CPU | 1e-4 of the peak |

`unit.struct_static` (CPU) and `gpu.struct` check statics, thermal stress and modes:

| Case | Reference | Tolerance |
| --- | --- | --- |
| The element: symmetry, rigid motions, the thermal load against a free expansion | exact | 1e-12, 1e-10, 1e-10 |
| A bar under 100 MPa of uniaxial stress (symmetry planes) | `sigma / E`, `-nu sigma / E` | 1e-6 |
| A column under its own weight (uniaxial strain) | `u(top) = -rho g L^2 / (2 (lambda + 2 mu))` | 1e-6 |
| A free bar heated 100 K | elongation `alpha dT L`, no stress | 1e-6 |
| The same held between two walls | `sigma_xx = -E alpha dT` | 1e-6 |
| A cantilever 400 × 20 × 40 mm, clamped, a 1 kN tip load, 10 mm and 5 mm bricks | [Timoshenko](../standards.md#beam-plate-theory) beam theory with Cowper's shear coefficient | 1.5 %, 1 % (a 3D clamp adds root flexibility beam theory lacks) |
| One tool: a heat module holds a cantilever's top 100 K above its bottom (steady conduction), the structures module takes the temperatures through a coupling | thin-beam curvature `12 alpha sum T_l z_l h_l / h^3` from the heat module's own layer temperatures | 2 % |
| Energy bookkeeping over six windows of a transient heat module warming a held, loaded bar | stored = work of the loads and of the thermal expansion | 1e-6 |
| A square steel plate 0.5 m wide, 10 mm thick, all edges clamped, 20 bricks across and 2 through | [Leissa 1969](../standards.md#beam-plate-theory) (Kirchhoff plate): `w a^2 sqrt(rho h / D)` = 35.99 and 73.41 (a pair) | 2 %; the pair to 1e-4 |
| A free steel block | six rigid-body modes at zero | below 1e-3 of the first elastic mode |
| GPU against CPU, a heated cantilever under load and self-weight | the CPU's solution, both to a residual of 1e-10 | 1e-5 (the stiffness's condition number, about 1e6, times the residual bounds the difference; measured 4e-9 to 1e-7) |
| Checkpoint / restore | bit for bit | exact |

The measured numbers are printed by the tests in every CI run.
