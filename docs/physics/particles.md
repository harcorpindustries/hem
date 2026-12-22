# Particle methods

HEM moves matter and charge as particles where a grid alone struggles: charged particles in
electromagnetic fields (particle-in-cell, [Birdsall and Langdon](../standards.md#pic)), dust,
droplets and aerosols carried by a flow, granular material (sand, powders, grain), splashing
liquids, and solids that flow or break (snow, soil). This page is the design of Phase 6 of
[PLAN.md](../../PLAN.md) and grows into the module's reference as each part ships; sections
marked *planned* describe work not merged yet.

## Methods

| Method | What it models | Where it lives | Status |
| --- | --- | --- | --- |
| Particle-in-cell | Charged macro-particles pushed by the FDTD fields, current deposited back (beams, plasmas, emitters) | `src/fdtd/pic*`, world module `particles` | Shipped (v1.0 and later) |
| Monte Carlo collisions | Electron–neutral and ion–neutral collisions of PIC particles with a background gas: elastic, excitation, ionisation, charge exchange ([Vahedi and Surendra 1995](../standards.md#mcc)) | `src/pic/`, called by the PIC solver (`src/fdtd/pic.c`, `shaders/pic_mcc.wgsl`) | Shipped (6.2) |
| Breakdown and secondary emission | Ionisation avalanches and electron emission where ions and electrons hit metal: gas breakdown ([Paschen 1889, Lieberman and Lichtenberg 2005](../standards.md#paschen)) | `src/pic/see.c`, `src/pic/breakdown.c`, called by the PIC solver (`src/fdtd/pic.c`, `shaders/pic_see.wgsl`) | Shipped (6.3) |
| Tracers and ballistic points | Massless points that follow a flow (streaklines, mixing, residence time); point masses under gravity | `src/particles/`, world module `lagrangian`, methods `tracer` and `ballistic` | Shipped (6.1) |
| Droplets and aerosols | Inertial particles with drag ([Stokes 1851, Schiller and Naumann 1933](../standards.md#stokes-drag)), gravity and buoyancy, one- or two-way coupled to a fluid; evaporation planned | `lagrangian`, method `droplet` | Shipped (6.4) |
| Discrete elements | Grains with Hertz–Mindlin contacts, friction and rolling resistance ([Cundall and Strack 1979](../standards.md#dem)), walls and the ground, fluid drag | `lagrangian`, method `dem` | Shipped (6.5) |
| Smoothed particle hydrodynamics | Free-surface liquids as particles ([Monaghan 2005](../standards.md#sph)): weakly compressible, Wendland C2 kernel, fixed boundary particles | `lagrangian`, methods `sph` and `sph_boundary` | Shipped (6.6) |
| Material point method | Elastic and plastic continua on a background grid: snow, soil, sand ([Sulsky et al. 1994](../standards.md#mpm)); fracture planned | `lagrangian`, method `mpm` | Shipped (6.7) |

Charged particles stay inside the electromagnetic solver because their push is interleaved
with the Yee update at every FDTD step. Every other method is a **species** of one world module
kind, `lagrangian`: species of one module share one store, one sort and one neighbour search,
so grains, droplets and liquid particles in the same module can touch each other, and a scene
may hold several `lagrangian` modules on different regions.

## Shared machinery (6.1)

### Storage

The store is a structure of arrays in binary32 ([IEEE 754-2019](../standards.md#ieee-754)),
with 32-bit indices and ids (the f32 / 32-bit default of HEM):

| Array | Meaning |
| --- | --- |
| `x` (3 per particle) | position, m, relative to the module's region origin (the floating origin of PLAN.md Phase 1.1b, so a particle far from the world's root keeps full precision) |
| `v` (3) | velocity, m/s |
| `species` | index into the module's species list |
| `id` | unique 32-bit id, never reused within a run; it keys the particle's random numbers |
| method side arrays | with mpm species: deformation gradient, affine velocity matrix, initial volume and plastic state (MPM); with grains: radius, angular velocity, contact force and torque, and 12 contact history slots (DEM ([Cundall and Strack 1979](../standards.md#dem))); with sph species, last: density (kg/m^3) and pressure (Pa) of SPH particles (0 for other methods); sorted, gathered, recorded in frames and checkpointed with the rest; planned: diameter and temperature (droplets) |

Each species (`species[]`) has a name, a method (`tracer`, `ballistic`, `droplet`, `mpm`, `sph`, `sph_boundary` or `dem`), a material
density, a diameter and a weight (real particles per computational particle), which give the
mass and volume of one computational particle (`weight ρ π d³ / 6`, `weight π d³ / 6`). Particles are added by sources (`sources[]`: a box, or a point when `min` equals `max`,
filled with `count` particles at the start and fed at `rate` particles per second between
`start` and `stop`, each particle uniformly placed in the box with the source's `velocity`
plus a uniform spread of up to `velocity_spread` per component; with `fill` `lattice` the box
is instead filled at the start with particles on a regular lattice of `spacing` (for SPH
species, the module's `sph_spacing` on an axis given none): cell centres from the low corner,
one layer on `min` of a flat axis) and removed by absorbing faces;
removal happens in the sort, so the order of the remaining particles never depends on the
thread count. When the store holds `max_particles`, further particles are dropped and
counted.

### Sort, bins and neighbours

Every step the particles are binned by cell of a bin grid (the region's grid, or a coarser one
of at least the interaction radius): a key per particle, a stable least-significant-digit radix
sort of (key, index) pairs, and each cell's first particle and count from the sorted keys.
The GPU sort is built on the exclusive prefix sum of the shared numerics library
(`hem_gpu_num_scan_u32`, PLAN.md Phase 1.9), so it is deterministic: the CPU reference and the
GPU give the same permutation bit for bit, and a test checks it. Neighbour queries visit the 27
cells around a particle's cell; DEM contacts, SPH sums and MPM transfers all read the same
sorted ranges.

### Random numbers

Every random number comes from Philox4x32-10 ([Salmon et al. 2011](../standards.md#philox))
(`src/numerics/philox.h`, the same function in WGSL) with the counter (particle id, step,
purpose, 0) and the key from the module's seed. A particle's numbers therefore do not depend
on the order it is processed in, the thread count or the device, so a run is reproducible for
a seed on the CPU and on the GPU.

### Faces

`boundaries[]` sets each face of the region (`where`: a face or `all`; later entries win):
`absorb` (the default) removes a particle that crosses it and counts it per species;
`reflect` mirrors its position back across the face and reverses the normal velocity (an
elastic bounce: speed and kinetic energy are kept exactly); `periodic` brings it back in
through the opposite face, which must be periodic too.

### Motion

Each method moves a particle over a step `Δt` in binary32:

- `tracer` with a carrier velocity `u` coupled in: the midpoint rule
  `x* = x + Δt/2 u(x)`, `v = u(x*)`, `x ← x + Δt v` (second order); without a carrier, it keeps
  its own velocity (`x ← x + Δt v`).
- `ballistic`: kick-drift-kick, `v ← v + Δt/2 g(x)`, `x ← x + Δt v`, `v ← v + Δt/2 g(x)`, with
  `g` standard gravity, the environment's (sampled where the particle is) or none. Under a
  constant `g` it is exact: only rounding is left.
- `droplet`: the exact exponential relaxation under drag, gravity and buoyancy (see
  [Droplets and aerosols](#droplets-and-aerosols-64)).

Carrier and gravity fields are cell-centred and interpolated trilinearly between cell
centres, clamped to the grid at its faces. The module's `time_step` is fixed; it takes as many
steps as fit in each window of the world.

### World integration

The `lagrangian` module follows the module interface of [world.md](../world.md):

- **Publishes** cell fields: `number_density` (1/m^3), `mass_density` (kg/m^3),
  `volume_fraction` (1) and `velocity` (m/s, the mass-weighted mean), each the sum over the
  particles in the cell (nearest cell) divided by its volume. With droplets it also publishes
  `force_density` (N/m^3, the drag the droplets put on the carrier fluid); later methods add
  `heat` (W/m^3).
- **Reads** `carrier_velocity` (m/s, three components) when a coupling feeds it (the `u` of
  any fluid solver; `lagrangian.setup` with `carrier_from` makes the coupling),
  `carrier_density` (kg/m^3, a flow's `rho`; `density_from`) and `gravity` (m/s^2) from the
  environment when `gravity` is `environment`.
- **Steps** at its own `time_step`, sub-cycled inside the world's windows. A method with a
  stability limit bounds the step: the material point method's elastic wave limit shortens
  `time_step` itself; SPH splits each `time_step` into equal sub-steps within its acoustic
  and force limits (below); DEM's contact time is planned. Sources feed the first sub-step;
  frames and fields follow the whole step.
- **Devices**: `device` `cpu`, `gpu` or `auto` (the GPU from 65,536 particles of capacity on,
  when there is one). On the GPU nothing is read back while it steps: the GPU counts the
  particles it holds, and the fields are read back when someone looks at them.
- **Checkpoint and restore** carry the whole store (side arrays included: blob version 6;
  versions 1 to 5 still load into modules without grains, and versions 1 to 4, from before
  SPH, into modules without sph species), the sources' carries and the counters, so a
  restarted run equals the continuous run bit for bit, and `.hem` projects
  ([hem-format.md](../hem-format.md)) save, resume and replay particle runs.
- **Budgets**: particles injected, held, removed and dropped per species
  (injected = held + removed + dropped, exactly), mass, momentum, kinetic energy and, under
  uniform gravity, potential energy `−g · Σ m x`; with droplets, the drag force on the carrier
  of the last window and the drag impulse given to it so far. Later methods add the work of
  coupled forces and their losses (contacts, damping).

### Rendering and replay

One point renderer in the 3D view draws every particle source: the PIC sample of the
electromagnetic solver and every `lagrangian` module (DESIGN.md, "Charged particles"), as
crosses coloured by energy (for modules, the speed), by species, by particle (its id) or by
pressure (SPH).
Each module records frames: an even sample of up to `record_particles` particles of the sorted
store (position, speed, species, density, pressure, id) every `record_interval` (0: at the end of every window),
at most `max_frames`. The frames are part of the module's checkpoint, so `.hem` projects keep
them; the 3D view shows the latest frame or steps back through them (Display > Particles),
and MCP ([MCP 2026-07-28](../standards.md#mcp)) reads them with `lagrangian_frames`.

### Options, MCP and the app

Every option is in the option schema (`module.lagrangian`, `lagrangian.species`,
`lagrangian.source`, `lagrangian.boundary`), so the scene loader, the app's property editors and
MCP ([MCP 2026-07-28](../standards.md#mcp)) edit it in the same way (REQ-OPT-001). The
`lagrangian.setup` operator (MCP `lagrangian_setup`) gives an object or region a module in one
undo step and couples a flow's velocity in. MCP reads a module's report
(`lagrangian_report`), the particles held a page at a time (`lagrangian_particles`) and the
recorded frames (`lagrangian_frames`). `hem-cli world` takes `--lagrangian KEY=VALUE`,
`--lg-device` and `--lg-csv FILE.csv`, and prints each module's report. The app's Display >
Particles menu and the legend's module lines show the colouring and the frame shown.

Examples: `examples/world/particles_hopper.json` (sand poured into a box and a smoke plume),
`examples/world/particles_cavity_tracers.json` (tracers carried by a lid-driven cavity's
flow) and `examples/world/particles_dam_break.json` (the SPH dam break of [Martin and Moyce 1952](../standards.md#dam-break) below).

## Smoothed particle hydrodynamics (6.6)

Method `sph` is a liquid of weakly compressible smoothed particle hydrodynamics (WCSPH,
[Monaghan 2005](../standards.md#sph)); method `sph_boundary` is a fixed wall particle the
liquid presses on. Both share the store, the sort and the neighbour bins of every other
species; tracers and ballistic particles in the same module neither feel nor push the liquid.

### Theory

A field `A` is carried by the particles as `A_i ≈ Σ_j (m_j / ρ_j) A_j W(x_i − x_j, h)`, with
`W` the Wendland C2 kernel of smoothing length `h` (reach `2h`, `q = r / h`):

- `W = α_d (1 − q/2)^4 (2q + 1)` for `q < 2`, with `α_d = 7 / (4π h²)` in two dimensions and
  `21 / (16π h³)` in three;
- `∇_i W = F (x_i − x_j)`, `F = −5 α_d (1 − q/2)³ / h²`.

The liquid is weakly compressible: the Tait equation of state
`p = B ((ρ / ρ0)^7 − 1)`, `B = ρ0 c0² / 7`, with a reference sound speed `c0` at least ten
times the fastest flow keeps the density within about 1 % of `ρ0` (Mach 0.1). The equations of
each liquid particle `i` over its neighbours `j` (liquid and wall):

- **Density**, continuity (default):
  `dρ_i/dt = Σ_j m_j (v_i − v_j) · ∇_i W + D_i`, with the density diffusion of delta-SPH
  `D_i = δ h c0 Σ_j (m_j / ρ_j) 2 (ρ_j − ρ_i − ρ^H_ji) (x_j − x_i) · ∇_i W / (r² + η²)`
  between liquid particles, from which the hydrostatic part `ρ^H_ji = −ρ0 g · (x_i − x_j) / c0²`
  (linearised from the equation of state) is taken out, so a liquid at rest under gravity
  stays at rest; `η² = 0.01 h²`. With `sph_density` `summation`, `ρ_i = Σ_j m_j W_ij`
  (itself included) instead, then the pressures, then the forces.
- **Momentum**:
  `dv_i/dt = −Σ_j m_j (p_i / ρ_i² + p_j / ρ_j² + Π_ij) ∇_i W + g`, with Monaghan's
  artificial viscosity `Π_ij = −α c0 μ_ij / ρ̄_ij`, `μ_ij = h v_ij · r_ij / (r² + η²)` for
  approaching pairs (`v_ij · r_ij < 0`), else 0.
- **Walls**: `sph_boundary` particles do not move; their density follows the continuity
  equation from the liquid around them (never below `ρ0`) and their pressure the equation of
  state, so liquid approaching a wall raises its pressure and is pushed back (dynamic boundary
  particles). Three layers of spacing `dx` cover the kernel's reach `2h = 3 dx`. Faces of the
  region behind them (`reflect`) keep any particle in the region.

Each particle's mass is `ρ0 dx³` (three dimensions) or `ρ0 dx²` per unit depth in two, where
the deposited mass is `ρ0 dx² D` with `D` the region's depth, so `mass_density` stays in kg/m^3.

### Numerics

- **Neighbours** are the particles of the 27 bins around a particle's bin (9 in two
  dimensions, where the region is one cell deep), read from the cell ranges of the last sort.
  The bins are the region's cells, which must be at least `2h` (`h = sph_smoothing × dx`,
  1.5 dx by default); periodic faces wrap the bins and take the nearest image, with at least
  3 cells across. Each particle sums its own neighbours in a fixed order (bin shifts z, then y,
  then x, each −1, 0, 1; within a bin the sorted order), in binary32, on the CPU and the GPU
  (`pt_sph_density`, `pt_sph_apply` and `pt_sph_rates` in `shaders/particles.wgsl`). The sums do not depend
  on threads, and the GPU follows the CPU to rounding.
- **Time**: a symplectic Euler step in three passes over the neighbours' sums. First the
  density, `ρ ← ρ + Δt dρ/dt` from the velocities at the start of the sub-step (or the
  kernel sum), and `p ← p(ρ)`; then the acceleration from the new pressures; then kick and
  drift, `v ← v + Δt (dv/dt)`, `x ← x + Δt v`. Updating the density before the velocity makes
  the pair a symplectic step of the acoustic waves, which grow without bound when both are
  updated from the old state.
- **Step limit**: `Δt ≤ C h / c0` (`sph_courant` C = 0.2 by default) and `Δt ≤ 0.25 sqrt(h / g)`
  ([Monaghan 2005](../standards.md#sph)). The module's fixed `time_step` is split into
  `n = ceil(time_step / Δt_max)` equal sub-steps; the report gives the sub-step, `n`, the
  largest speed and Mach number, so a run whose flow reaches Mach 0.1 shows it.
- **Sound speed**: `sph_sound_speed` 0 (the default) takes ten times the fastest speed the
  liquid's sources can reach: `2 sqrt(g H)` for a box of height `H` along gravity (the front
  speed of a collapsing column) plus their velocity and spread.
- **Start**: a lattice source of liquid under uniform gravity starts hydrostatic, with
  `p = ρ0 |g| (s_top − s)` below its top `s_top` (the highest particle plus `dx / 2` along
  `−g`) and the density of the equation of state; wall particles start at `ρ0`.
- **Mass** is exactly conserved: particles are neither made nor lost inside closed walls and
  each keeps its mass; the report's mass is the count per species times the particle mass.

Options of `module.lagrangian`: `sph_spacing` (m), `sph_smoothing` (h / dx, 1 to 3),
`sph_sound_speed` (m/s, 0 automatic), `sph_viscosity` (α, 0.02), `sph_density_diffusion`
(δ, 0.1), `sph_density` (`continuity` or `summation`), `sph_dimensions` (3, or 2 for a flow in
the x-z plane on a region one cell deep), `sph_courant` (0.2). Sources take `fill` (`random`
or `lattice`) and `spacing`. MCP `lagrangian_report` returns an `sph` object (smoothing
length, sound speed, sub-step, sub-steps, largest speed, Mach number, largest density error
and pressure range); `lagrangian_particles` and `lagrangian_frames` give each particle's
density and pressure (frames in their last two channels); `hem-cli world` prints the SPH line of the report and writes density and
pressure to `--lg-csv`; the app colours particles by pressure.

### Validation

All cases run in CI on the CPU (`unit.lagrangian_sph`) and the GPU against the CPU
(`gpu.lagrangian`), in two dimensions with `dx = a / 20`, `h = 1.5 dx`, the automatic sound
speed, `α = 0.02` and `δ = 0.1`. Numbers measured on the local development machine (Release build):

| Case | Reference | Tolerance (stated in the test) | Result |
| --- | --- | --- | --- |
| Kernel | `∫W dV = 1`; `∇W` against a central difference | 1e-3 | integral 1.000000 (2D, 3D); gradient within 6e-5 |
| Still tank 0.1 m deep, 400 liquid particles, after 1 s | `ρ0 g (H − z)` | rms 2 %, largest 5 % of `ρ0 g H`; bottom row 2 %; settled below 1 % of `sqrt(g H)` | rms 0.3 %, largest 1.0 %, bottom row +0.4 % |
| Dam break, `n² = 2`, `a` = 0.06 m, 800 liquid particles | Surge front `Z = z / a` against `T = t sqrt(2 g / a)`, table 2 of [Martin and Moyce 1952](../standards.md#dam-break) (`a` = 1⅛ in, mean of the records, `T` 0.41 to 3.33) | every point within 0.25 `a` on the measurements' time origin (they set `T` = 1.19 at `Z` = 1.44); FSV GDM "good" or better | largest difference 0.17 `a` (0.27 `a` on the raw time origin, the computed front ahead); FSV ([IEEE Std 1597.1-2022](../standards.md#cem-validation)) ADM 0.048, FDM 0.040, GDM 0.067: all "excellent" |
| Dam break, Ritter's dry-bed front | `Z = 1 + 2 T` (shallow water, no resistance: an upper bound) | computed front behind it | behind it at every step |
| Mass | particles kept, mass at the start | exact | exact (1418 particles, no removal) |
| GPU against CPU, 30 ms (750 sub-steps) | the CPU reference | position 1e-3 `dx`, density 1e-4 `ρ0`, pressure 1e-3 of the largest | 1.7e-5 `dx`, 3.1e-7 `ρ0`, 0.18 Pa of 3.7 kPa; front at `T` = 1.5 equal to 4 digits |
| Checkpoint in the middle | the run that never stopped | bit for bit | bit for bit (CPU and GPU), densities, pressures and frames included |

The measured times in the paper are normalized (the instant of release was not recorded), so
the comparison takes the measurements' own time origin; on the raw origin the computed front
leads by about 0.2 in `T`, as weakly compressible SPH of an instant release usually does.
Because the reading of the table from the scanned paper is the reference, its 15 points are
listed in the test. The analytic early-time Ritter solution is the secondary check above.
Uncertainty in the sense of [ASME V&V 20-2009 (R2021)](../standards.md#vv-20) is not yet
estimated: one resolution runs in CI.

### Limits

- Weakly compressible: the density varies by about `(Mach)²`; the default sound speed keeps
  it near 1 %, at the price of a small step (`C h / c0`).
- Surface tension and turbulence models are not included; the artificial viscosity is a
  numerical damping, not the liquid's viscosity.
- Wall particles are fixed (no moving walls yet); walls are built from `sph_boundary`
  lattice sources, three layers thick.
- Summation density lowers the density at a free surface (missing neighbours) and so its
  pressure; continuity, the default, does not.
- One smoothing length per module; all `sph` species share `c0`, `h` and the step.
- A particle injected at a rate joins its neighbours' sums from the next sub-step.

## Monte Carlo collisions (6.2)

Charged particles of the particle-in-cell solver collide with a uniform background gas
(`particles.collisions`, [scene-format.md](../scene-format.md#particlescollisions)). The
collision engine is `src/pic/mcc.c`; `src/pic/mcc_setup.c` builds each species' tables from the
scene; the CPU solver calls it in `src/fdtd/pic.c` and the GPU runs `shaders/pic_mcc.wgsl`.

- **Null collisions** ([Vahedi and Surendra 1995](../standards.md#mcc)): for each charged
  species, `ν_max = n_g max_E (v(E) Σ_k σ_k(E))` over the cross-section tables (piecewise
  linear in energy, zero below a process's threshold, the last value held past the last
  point). Each step, after the push and the removal of absorbed particles and before beams are
  injected, a particle collides with probability `P = 1 − exp(−ν_max Δt)`; the process is
  picked by the cumulative shares `ν_k(E) / ν_max`, the rest being a null collision. Keep
  `ν_max Δt` below about 0.1 (the rate is low by about `ν_max Δt / 2`, as `unit.mcc` shows):
  the step is the field solver's, so a denser gas needs smaller cells.
- **Random numbers**: twelve per test, three Philox blocks
  ([Salmon et al. 2011](../standards.md#philox)) with the counter (id, step, block, 0) and the
  key (seed, "MCC1"); the second and third blocks are made only for the about `P` of the
  particles whose first number passes. The id is the particle's permanent id
  (`src/fdtd/pic_id.h`), unique for the run: every id comes from one counter in an order that is
  the same on every run and on both devices (a plasma in loading order; particles added through
  the API when added; then each step the pairs ionisation makes, in the order of their
  parents' ids, electron then ion; the beams' particles; cathode emission cell by cell). On the
  GPU the pairs' ids come from a stable radix sort of the pairs by parent id (eight passes of
  four bits, cost proportional to the number of pairs) and the cathodes' from a prefix sum over
  the cells, so a
  run repeats bit for bit whatever order the GPU's threads store and free particles in; the
  CPU's result does not depend on the thread count (the energy totals are summed per thread and
  may differ in the last bits); and the same particle has the same id and draws the same random
  stream on both devices. A particle that is not stored still takes its id. The counter allows
  4,261,412,864 particles per run: a run that would make more stops with an error (no id is
  ever reused). On the GPU the id is the fourth word of the particle's momentum, kept as a
  normal float's bits; checkpoints saved before ids existed load with ids by slot (or by index
  on the CPU).
- **Kinematics** (non-relativistic: `u = γ v` is turned into `v` and back): electron elastic
  scattering, isotropic, losing `2 (m / M)(1 − cos χ) E`; excitation loses its threshold;
  ionisation loses its threshold and shares the rest uniformly between the scattered and the
  new electron; ion isotropic scattering in the centre-of-mass frame against a gas atom drawn
  from the Maxwellian at the gas temperature; charge exchange gives the ion the gas atom's
  velocity.
- **Ionisation** makes an electron of the colliding species and an ion of `ion_species`, both at
  the colliding electron's position, so the pair is neutral and the discrete Gauss law still
  holds; the ion takes the velocity of a gas atom. The scene check requires the ion's charge
  times weight to be the opposite of the electron's. On the CPU the pairs are added after the
  collision tests, in particle order; on the GPU the tests write them to a list and a second
  pass stores them with the same free-slot protocol as injection. A pair that does not fit in
  `particles.max` is counted as dropped (each particle on its own), so held = start + injected −
  removed − dropped stays exact.
- **Energy**: the heat the gas gains (elastic recoil, the energy ions lose or gain in isotropic
  and charge-exchange collisions, minus the kinetic energy of the gas atoms that became ions) and
  the energy spent on thresholds are summed per species (the GPU sums the heat in 64-bit fixed
  point, 2⁻³² eV per unit, and gets the threshold energy from the counts). With the particles'
  kinetic and field energy they close the energy budget. Ion bombardment of walls stays on the
  wall-heat path of the solver.
- **Results**: the solver API's `HemParticleStats` (collisions, ionisations, gas heat, threshold
  energy) and `hem_solver_collision_counts` (per species and process); the MCP `particles`
  tool; the `particles.csv` columns of `hem-cli run`. Checkpoints keep the totals.

### Cross-section data

- **Built-in argon** (`cross_sections: "argon"`): tables of 500 points on a logarithmic grid,
  computed when the run starts from the analytic fits of A. V. Phelps
  ([Phelps, unpublished (JILA compilation)](../standards.md#phelps-argon)), copied term by term (`src/pic/mcc_argon.c`):
  the electron elastic momentum-transfer cross-section Qmel (10⁻⁴ eV to 10 keV, with the
  Ramsauer minimum near 0.21 eV), the total excitation Qex (threshold 11.5 eV) and the
  ionisation Qion (threshold 15.8 eV), the set Phelps used in two-term Boltzmann calculations
  whose ionisation coefficients are within 15 % of Kruithof's measurements from 30 to 300 Td;
  and for Ar⁺ in argon the isotropic Qi = 21.6 / Erel^0.5 and backward (charge-transfer)
  Qb = 52 / Erel^0.08 / (1 + 0.08/Erel) / (1 + Erel/1000)^0.3 (10⁻²⁰ m², Erel the
  centre-of-mass energy, half the ion's energy against an atom at rest), Phelps's revision of
  the model of J. Appl. Phys. 76, 747 (1994). Elastic electron scattering is treated as
  isotropic with the momentum-transfer cross-section, the usual choice for swarm conditions.
  These fits are not peer reviewed: a later step cross-checks them against, or replaces them
  with, the analytic set of the peer-reviewed Phelps and Petrović (1999); until then, load
  your own LXCat ([Pitchford et al. 2017](../standards.md#lxcat)) file for other data.
- **LXCat files** (`cross_sections: "lxcat"`, electrons): tables in the LXCat text format
  ([Pitchford et al. 2017](../standards.md#lxcat)) are read by `mcc_parse_lxcat` (ELASTIC,
  EFFECTIVE, EXCITATION and IONIZATION blocks of the chosen target; ATTACHMENT is refused for
  now); the set's switches keep or drop each kind. Do not combine an EFFECTIVE (total
  momentum-transfer) block with the inelastic blocks of the same set: the inelastic momentum
  transfer would count twice. LXCat's terms of use do not allow third parties to redistribute
  its data, so HEM ships no LXCat tables: download the database you choose from the LXCat site
  (accepting its terms) and put the file next to the scene.

Verification (`unit.mcc`, statistical checks within four standard deviations, fixed seeds):

| Case | Reference |
| --- | --- |
| Unscattered fraction of a 10 eV electron beam in argon of constant cross-section, at `ν t = 1` | the method's own law `(1 − P ν/ν_max)^steps`: 0.40083 measured and expected; against `exp(−n σ v t)` = 0.37008 the rate is low by about `ν_max Δt / 2` (here `ν_max Δt` = 0.19), so steps should keep `ν_max Δt` below 0.1 |
| Elastic cooling at a constant collision frequency, `M = 100 m` | `E0 exp(−2 (m/M) ν t)`: 6.0854 eV measured, 6.0653 eV exact at `ν t` = 25 |
| Excitation and ionisation | the threshold lost exactly; equal cross-sections, equal counts |
| Charge exchange at 500 K | mean ion energy `3/2 k T`: 1.0418e-20 J measured, 1.0355e-20 J exact (sd 3.8e-23 J) |
| LXCat reader | a sample file read; other targets, ATTACHMENT, decreasing energies and unclosed tables refused |

Through the particle-in-cell solver (`unit.pic_backends` on the CPU, `gpu.pic` on the GPU, both
against the same tolerances; `tests/pic_mcc_cases.h`; Apple M3 Pro, December 2026):

| Case | Reference and tolerance | CPU | GPU |
| --- | --- | --- | --- |
| Elastic cooling, 20000 electrons at 10 eV, `M = 100 m`, constant `ν` from an LXCat file, `ν Δt` = 0.01, `ν t` = 25 | `E/E0 = exp(−2 (m/M) ν t)` = 0.60653 within 1 % | 0.60836 (0.30 %) | 0.60837 (0.30 %) |
| the same: collisions | `N steps (1 − exp(−ν Δt))` = 497508, within 1 % + 5σ | 497403 | 497403 |
| the same: kinetic energy lost − gas heat | 0 within 10⁻³ of E0 | 4.6e-5 | 4.5e-5 |
| Ionisation: 4000 electrons at 30 eV and 4000 ions at 1 eV in argon at 1 Torr, 400 steps | held = start + 2 ionisations − dropped, exactly; kinetic + field + gas heat + thresholds constant within 10⁻³ | 8000 → 15550, 3775 ionisations; budget 1.8e-4 | 8000 → 15594, 3797 ionisations; budget 1.8e-4 |
| the same with `max` 9000 | count budget exact with drops | 5180 dropped | 5220 dropped |
| GPU against CPU, counts per process (elastic, excitation, ionisation; ion isotropic, charge exchange) | within 5 standard deviations of the difference | 28796, 2478, 3775; 89, 106 | 28804, 2448, 3797; 92, 103 |

The elastic-cooling energy ratio is high by 0.3 %, the expected discretisation error of a
collision probability of `1 − exp(−ν Δt)` per step (about `ν Δt / 2` of the exponent).

Electron swarm in argon (`val_argon_swarm --gpu --full`, 50000 electrons, N = 8.8 × 10²² m⁻³,
about 0.1 null-collision tests per step; 200000 steps averaged after the swarm relaxed; standard
errors from 20 batch means), against the drift velocity measured by
[Nakamura and Kurachi 1988](../standards.md#argon-swarm) (linear between their points) and the
mean energy of Phelps's two-term Boltzmann tabulation of the same cross-sections:

| E/N (Td) | W (m/s) | measured | error | mean energy (eV) | two-term |
| --- | --- | --- | --- | --- | --- |
| 10 | 10094 ± 125 | 9560 | +5.6 % | 5.33 | 5.37 |
| 15 | 15144 ± 130 | 14180 | +6.8 % | 5.46 | |
| 20 | 19291 ± 103 | 18800 | +2.6 % | 5.60 | |
| 25 | 23528 ± 97 | 22950 | +2.5 % | 5.71 | |
| 30 | 27428 ± 113 | 27100 | +1.2 % | 5.81 | 5.88 |
| 35 | 30846 ± 102 | 30625 | +0.7 % | 5.92 | |
| 40 | 34435 ± 139 | 34150 | +0.8 % | 6.02 | |
| 50 | 41599 ± 83 | 41200 | +1.0 % | 6.21 | |

Tolerances: 12 % on W and 15 % on the mean energy (stated in the test). FSV
([IEEE Std 1597.1-2022](../standards.md#cem-validation)) of the drift-velocity curve, both curves
resampled to 41 fields from 10 to 50 Td: ADM 0.013, FDM 0.007, GDM 0.015, all "Excellent" (the
test requires GDM "Good" or better). The nightly CPU run checks 30 and 50 Td with 1000
electrons. Below 10 Td the swarm needs millions of steps of the field solver to relax, so those
fields are not run; the W of Phelps's fits there is untested.

## Breakdown and secondary emission (6.3)

Charged particles that hit metal release electrons (`particles.secondary_emission`,
[scene-format.md](../scene-format.md#particlessecondary_emission)). With ionisation in the gas
(6.2) this closes the Townsend loop: an electron leaving the cathode multiplies to
`M = exp(α d)` electrons across the gap, its `M − 1` ions return to the cathode and release
`γ (M − 1)` new electrons; the discharge sustains itself, and breaks down, when
`γ (exp(α d) − 1) ≥ 1` ([Paschen 1889, Lieberman and Lichtenberg 2005](../standards.md#paschen)).
With `α/p = A exp(−B p / E)` that gives the Paschen curve
`V_b = B pd / ln(A pd / ln(1 + 1/γ))`.

- **Where**: every particle the push removes because it went into a metal object or through a
  PEC wall of the domain is an impact on that surface (objects in the solver's metal list, then
  the faces `x_min` .. `z_max`); particles leaving through an absorbing face (PML, [Roden and Gedney 2000](../standards.md#cpml)) are
  not. Rules name a surface by object, by material, `walls`, one face, or every metal surface;
  the first rule matching the species and the surface applies (`src/pic/see.c`).
- **Yields** (electrons per real impacting particle): a constant `γ`; the fits of
  [Phelps and Petrović 1999](../standards.md#argon-see) for Ar⁺ against the ion's energy ε
  (eV): on practical, not baked, cathodes
  `γ = 0.006 ε / (1 + ε/10) + 1.05 × 10⁻⁴ (ε − 80)^1.2 / (1 + ε/8000)^1.5` (the second term
  above 80 eV; the corrected form), on atomically clean metal
  `γ = 0.07 + 10⁻⁵ (ε − 500)^1.2 / (1 + ε/70000)^0.7` (above 500 eV), each times the rule's
  `gamma`; and for electron impact the [Vaughan yield](../standards.md#vaughan)
  `δ = δ_max (v e^(1−v))^k`, `v = (E − 12.5 eV)/(E_max − 12.5 eV)`, k 0.62 below the peak and
  0.25 above (true secondaries at normal incidence; no elastic or inelastic backscatter).
  The impact energy is the particle's kinetic energy after its last push on the CPU and before
  it on the GPU (the GPU's push does not keep a removed particle's momentum): they differ by one
  step's energy gain.
- **Count**: the yield times the weight ratio (impacting over released species) is rounded at
  random, `floor(Y + u)`, at most 8 macro-particles per impact.
- **Released electrons**: they start where the impacting particle was at the start of its last
  step (inside the particle region, at most one step's move from the surface), with energies
  from the flux of a Maxwellian of temperature `T` (`E/T² exp(−E/T)`, mean `2T`) or the
  [Chung–Everhart distribution](../standards.md#chung-everhart) `E/(E + φ)⁴` cut at 50 eV
  (sampled exactly: with `y = φ/(E + φ)` the distribution function is `1 − 3y² + 2y³`), and
  directions from the cosine law about the surface's normal. The normal is the axis whose move
  alone takes the particle into the surface (the largest such move), or the reverse of the move
  at an edge; it is exact on faces aligned with the grid and staircased on curved ones.
- **Charge**: an absorbed particle's charge stays where its current took it (inside the object,
  or carried onto the PEC wall); each released electron deposits the charge-conserving current
  of a move from that point to its start, so the metal keeps the opposite charge and the
  discrete Gauss law holds node by node.
- **Order in a step**: push and removal, emission (the electrons are added), collisions with the
  gas (the new electrons take part), injection, emitters. On the GPU (`shaders/pic_see.wgsl`)
  two passes before the push record the free-stack height and copy every slot's position and
  species; after the push the free-stack entries it added are the removed slots, a pass draws
  their electrons into a list, and a last pass stores them with the free-stack protocol and
  deposits their current; `shaders/fdtd.wgsl` is unchanged.
- **Random numbers and ids**: [Philox](../standards.md#philox) with the counter (impact, step,
  block, 0) and the key (`particles.seed`, "SEE1"), where the impact is the impacting
  particle's permanent id, so the CPU and the GPU draw the same numbers for the same impact
  whatever order their threads take. The released electrons take their ids after the push and
  before the collisions' pairs, in the order of the impacting particles' ids and in release
  order within an impact, on both devices (the GPU ranks its list of the step by that key).
- **Results**: impacts and released electrons per surface and species
  (`hem_solver_emission`), the total in `HemParticleStats.secondary_electrons`, the MCP
  `particles` tool (`secondary_emission`), `emission.csv` of `hem-cli run`. Checkpoints keep
  the totals. The ions' kinetic energy goes to the wall heat as before.

### Breakdown judgement

`hem_breakdown_analyse` fits `ln y` against time over the later half of a series (the first
generations are transients) and calls it growing (breakdown) when the fit doubles `y` over that
window with `r²` of 0.8 or more and the rate over the window's later half is positive too,
decaying when the fit halves it, and steady otherwise. The MCP `particles` tool applies it to
the recorded particle count and to the rates of ionisation and emission (`breakdown`, with the
growth rate, doubling time and the Townsend ionisations and secondary electrons per starting
electron); `hem-cli run` prints it for scenes with collisions or emission.

### Validation

`validation.paschen.cpu` (`tests/validation/val_paschen.c`) sets up parallel plates in argon at
1 Torr and 300 K: the built-in electron cross-sections (elastic, excitation, ionisation), ions
that cross the gap without colliding (1 u: their mass sets only how long a generation takes), a
constant ion-induced yield γ = 0.01 at the cathode and an ideal source holding the voltage.
Seed electrons (300) start at the cathode. A run lasts three generation times (one ion and one
electron crossing each) and counts the secondary electrons released in each; the growth
indicator `g = ln(S3/S2)` is positive when each generation makes more electrons than the one
before. The breakdown voltage V_b is found by false position on the sign of `g`. Measured on
the CPU (binary32) with `val_paschen --full`; the nightly CI run checks the swarm at 300 Td and
the pd = 1 Torr cm point (below).

**Townsend coefficient of the swarms.** Electrons in a uniform field in a periodic box (4000
each), `α/N = ν_i / (N W)`, against Kruithof's measured steady-state α/N as tabulated by Dutton
([Nakamura and Kurachi 1988](../standards.md#argon-swarm) entry, Table 7.3); tolerance 25 %:

| E/N (Td) | W (m/s) | α/N (10⁻²¹ m²) | Kruithof | Difference |
| --- | --- | --- | --- | --- |
| 100 | 7.65 × 10⁴ | 1.032 | 0.917 | +12.6 % |
| 150 | 1.10 × 10⁵ | 2.286 | 2.113 | +8.2 % |
| 200 | 1.47 × 10⁵ | 3.574 | 3.409 | +4.8 % |
| 300 | 2.07 × 10⁵ | 6.433 | 6.028 | +6.7 % |
| 450 | 2.98 × 10⁵ | 10.73 | 9.753 | +10.1 % |
| 650 | 4.10 × 10⁵ | 16.23 | 14.31 | +13.5 % |
| 1000 | 5.93 × 10⁵ | 24.76 | 20.45 | +21.1 % |

**Breakdown voltage.** Against the measured curve of
[Lisovskiy et al. 2000](../standards.md#argon-paschen-data) (tolerance 25 %), the
Townsend–Paschen formula with A and B fitted to the swarms' α (A = 11.08 /(Torr cm),
B = 152 V/(Torr cm), from the swarms at 200 to 1000 Td) and the Townsend criterion
`α(E/N) d = ln(1 + 1/γ)` with the swarms' α itself:

| pd (Torr cm) | V_b (V) | Measured (V) | Against measured | Townsend–Paschen (V) | Against it | Townsend with α (V) | Against it |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 0.6 | 273.0 | 268 | +1.9 % | 250 | +9.1 % | 186 | +46.6 % |
| 0.8 | 263.2 | 230 | +14.5 % | 186 | +41.1 % | 185 | +42.1 % |
| 1.1 | 254.3 | 216 | +17.5 % | 172 | +47.6 % | 189 | +34.3 % |
| 1.8 | 259.1 | 226 | +14.4 % | 187 | +38.5 % | 206 | +25.8 % |
| 3 | 289.1 | 255 | +13.5 % | 231 | +25.1 % | 236 | +22.5 % |
| 5 | 331.9 | 299 | +11.0 % | 306 | +8.5 % | 279 | +18.8 % |

FSV ([IEEE Std 1597.1-2022](../standards.md#cem-validation)) of the curve against the
measurements on 41 values of pd from 0.6 to 5 Torr cm: ADM 0.333, FDM 0.471, GDM 0.615 (the means; graded Fair, Poor and Poor by their histograms). REQ-PIC-007 asks for GDM
0.4 or less ("Good"): **the case does not meet it** (known limitation below).

**Why V_b lies above Townsend's formula.** The simulated V_b is 19 to 47 % above the Townsend
criterion evaluated with the code's own swarm α (8 to 48 % above the fitted formula). That gap is physical, not an error: Townsend's
criterion assumes that an electron leaving the cathode multiplies to `exp(α d)` and that every
emitted electron leaves the cathode. Measured in the gap itself (`val_paschen --product`: M from
a run without the cathode's yield, the escape share f_e from the run with it; exp(α d) from a
swarm at the same E/N), at V_b

| pd (Torr cm) | V_b (V) | exp(α d) | M | M / exp(α d) | Escape f_e | γ f_e (M − 1) (u of ln, k = 1) |
| --- | --- | --- | --- | --- | --- | --- |
| 0.6 | 273.0 | 552 | 90.1 | 0.163 | 0.853 | 0.760 (0.149) |
| 0.8 | 263.2 | 691 | 115.6 | 0.167 | 0.793 | 0.909 (0.123) |
| 1.1 | 254.3 | 585 | 123.2 | 0.211 | 0.711 | 0.869 (0.125) |
| 1.8 | 259.1 | 510 | 131.7 | 0.258 | 0.624 | 0.815 (0.126) |
| 3 | 289.1 | 495 | 169.1 | 0.342 | 0.537 | 0.902 (0.106) |
| 5 | 331.9 | 476 | 182.4 | 0.383 | 0.463 | 0.840 (0.105) |

- **The gap multiplies less than exp(α d)**, by a factor 2.6 to 6. Part of it is the swarm's α
  itself: `ν_i / (N W)` with the swarm's mean (flux) drift velocity is the growth of a swarm in
  time, and lies 5 to 21 % above the steady-state spatial α Kruithof measured (table above); the
  rest is the cathode region, where the electrons start with a few eV and must fall through a
  part of the potential before they reach the swarm's energies and ionise at its rate. Both
  weigh more at small pd, where the gap is fewer ionisation lengths long.
- **Some electrons never leave**: 15 % (0.6 Torr cm) to 54 % (5 Torr cm) of the electrons
  emitted at the cathode diffuse back to it in their first collisions and are absorbed, so the
  effective yield is γ f_e.

With the gap's own M and f_e, Townsend's criterion `γ f_e (M − 1) = 1` holds at every
simulated V_b within its expanded counting uncertainty (k = 2; the coverage of [ASME V&V 20-2009 (R2021)](../standards.md#vv-20)): the
`--full` run checks it, and the nightly run checks that the same product is below 1 at the
voltage where the discharge dies out and above 1 where it grows (pd = 1 Torr cm, 25 % below
and above the measured V_b: 0.165 and 1.18).

**Known limitation: FSV against the measurements.** The cathode's yield is held at γ = 0.01,
whatever the field. A real cathode's effective yield (ions, fast atoms and photons together)
rises with E/N ([Phelps and Petrović 1999](../standards.md#argon-see)), which lowers the left
branch of the measured curve and deepens its minimum; with a constant yield the simulated
curve is flatter, within 2 to 18 % of the measurements but of another shape, and FSV, which
weighs the shape of a curve that varies by only about ±15 % here, grades it Poor (GDM 0.615).
An E/N-dependent effective yield for breakdown cases is planned (PLAN.md 6.3b).

## Droplets and aerosols (6.4)

A `droplet` species is a rigid sphere of diameter `d` and material density `ρ_p` (a water
droplet, an aerosol, dust, a sediment grain) that the carrier fluid drags towards its own
velocity. Its equation of motion is

```text
dv/dt = (u − v) / τ + (1 − ρ_f / ρ_p) g,    τ = τ_s / f(Re),    τ_s = ρ_p d² / (18 μ)
Re = ρ_f |u − v| d / μ
```

with `u` and `ρ_f` the carrier's velocity and density at the particle, `μ` its dynamic
viscosity, `g` gravity and `τ_s` the Stokes relaxation time
([Stokes 1851](../standards.md#stokes-drag)). The term `(1 − ρ_f / ρ_p) g` is gravity less
buoyancy, so a droplet lighter than its carrier (an oil droplet in water, a bubble) rises. The
drag factor `f = C_D Re / 24` is the species' `drag`:

| `drag` | `f(Re)` | Range |
| --- | --- | --- |
| `stokes` | 1 | creeping flow, Re below about 1 |
| `schiller_naumann` (default) | `1 + 0.15 Re^0.687` ([Schiller and Naumann 1933](../standards.md#stokes-drag)); above Re 1000 Newton's `C_D = 0.44`, `f = 0.44 Re / 24` | to Re about 2 × 10^5 |

Added mass, the Basset history force, lift (Saffman, Magnus) and the pressure-gradient force of
an accelerating carrier are left out: they matter when the particle is not much denser than
its carrier (bubbles), and are planned with the coupling of 6.8.

### Integrator

Over a step `Δt` the carrier velocity, its density, gravity and `τ` (from the Reynolds number
at the start of the step) are held, and the equation is integrated exactly. With the terminal
velocity `w = u + τ (1 − ρ_f / ρ_p) g` and `h = Δt / τ`:

```text
v ← w + (v − w) e^−h
x ← x + Δt w + (v − w) τ (1 − e^−h)
```

`1 − e^−h` comes from its series below `h = 0.1`, so nothing cancels when `τ ≫ Δt`. The scheme
is unconditionally stable: when `τ ≪ Δt` (fine aerosols) the droplet simply takes the terminal
velocity, and it is exact for Stokes drag ([Stokes 1851, Schiller and Naumann 1933](../standards.md#stokes-drag)) in a uniform carrier whatever `h`. With
Schiller–Naumann drag the frozen `τ` makes the transient first order in `Δt / τ`, but the
terminal velocity (the fixed point) is exact. The carrier velocity and density are sampled
trilinearly at the start of the step, as for tracers. The arithmetic is binary32 in the same
order on the CPU (`pt_droplet_step`) and the GPU (`shaders/particles.wgsl`).

### Carrier and two-way coupling

The carrier's velocity comes from `carrier_velocity` (couple a flow's `u`; without it the
carrier is at rest), its density from `carrier_density` (couple a flow's `rho`; without it the
`carrier_density` option) and its viscosity from the `carrier_viscosity` option. The defaults
are dry air at 20 °C and 101.325 kPa: 1.2041 kg/m³ (the ideal-gas density with
M = 0.0289647 kg/mol and R from [CODATA 2022](../standards.md#codata)) and 1.8205 × 10⁻⁵ Pa s.
The viscosity's source database and release were not recorded when it was added; it is listed
as a gap in docs/conformance.md until it is traced to a named reference.

Each droplet's drag impulse over a step, `J = m (Δv − (1 − ρ_f / ρ_p) g Δt)`, acts on the
carrier with the opposite sign. Without a coupling that takes `force_density` (one-way) the
carrier is not moved, and each droplet steps alone as above. With one (two-way, `lagrangian.setup`
with `force_to`, transfer `conservative`), the droplets and the fluid of each cell are stepped
**together, implicitly**:

- **The cell's cloud and fluid relax exactly.** The droplets the last sort binned in a cell form
  one cloud: mass `M_p = Σ m`, drag coefficient `B = Σ m / τ`, mean slip
  `r_0 = Σ m (v − u) / M_p` and mean gravity less buoyancy `g_m`; the cell's fluid has mass
  `M_f = ρ_f V`. The slip of cloud and fluid obeys `dr/dt = −λ r + g_m` with
  `λ = B (1/M_p + 1/M_f)`, so over the step the fluid drifts by

  ```text
  d(t) = a t + c (1 − e^−λt),   κ = M_p / (M_p + M_f),   a = κ g_m,   c = κ (r_0 − g_m / λ)
  ```

  Each droplet then follows `u + d(t)` exactly with its own relaxation time
  (`v ← K + (v − K) e^−h + a (Δt − τ (1 − e^−h)) − c Q`, `K = u + c + τ g'`,
  `Q = (e^−λΔt − e^−h) / (1 − λτ)` evaluated without cancellation; the position adds
  `Δt K + (v − K) τ (1 − e^−h)` and the trapezoid of the drift terms). For droplets of one
  relaxation time in a cell this is the exact two-phase solution whatever `Δt / τ` and whatever
  the mass loading `M_p / M_f`; with several it is exact for the cloud's mean and stable.
- **Momentum is kept exactly.** The fluid takes `−Σ J` of the cell's droplets, summed in the
  sorted order (one thread per cell on the GPU, the CPU's order: deterministic, no atomics).
- **Sub-steps and windows.** The module steps at `time_step` inside each window of the world.
  The carrier velocity it reads is the fluid's at the window's start, which does not yet hold
  the impulse published at the previous window's end, so each cell's fluid velocity is taken
  as the field plus `(J_published + J_this_window) / M_f`: every sub-step sees the fluid as the
  exchange has left it. At the window's end the module publishes
  `force_density = Σ (−J) / (cell volume × window length)` (N/m³); the coupling hands it to the
  fluid for the next window, which therefore receives exactly the impulse the droplets lost.
- **The fluid solvers.** The lattice Boltzmann solver adds the force density, as
  `f Δt² / (ρ0 Δx)` in lattice units, to the force of Guo's scheme in each cell: the momentum
  `Σ f_i c_i` arrives exactly, step by step. Guo's velocity `(Σ f_i c_i + F Δt/2) / ρ` is half a
  step of forcing behind that momentum, so with a coupled force the module publishes
  `u + F_ext Δt / (2ρ)`: the velocity the droplets read, and the fluid's reported momentum, hold
  every impulse delivered so far, and the exchange sees a consistent state. The projection
  solver adds it to each face's velocity by forward Euler, outside its Adams-Bashforth
  extrapolation, so the impulse arrives exactly and the velocity holds it at once. The
  compressible solver does not take it yet.
- Droplets injected in a step are binned at its end, so their first step is the one-way step
  and their drag goes to the cell they end it in. Buoyancy's reaction is the fluid's own
  hydrostatic balance and is not sent. A droplet absorbed by a face in a step takes that step's
  drag with it.

The exchange is unconditionally stable at any mass loading: the droplets relax towards the
velocity the cell's mixture will have, never past it. (The explicit exchange of 6.4 relaxed them
towards the fluid's old velocity and handed the impulse over a window later, which overshoots
from window to window once a cell's droplets outweigh its fluid.) The module's report gives the
drag force of the last window (still to be handed over) and the impulse given so far, and the
fluid's report its momentum and the coupled force.

**What else limits a dense spray.** A spray drives its carrier: with a mass loading near or above
1 the plume drags the air at speeds near the droplets'. The fluid's own limits then decide
whether it runs: the lattice Boltzmann Mach limit and relaxation time (`tau = 1/2 + 3 nu dt / dx²`
must stay above 0.505 without a turbulence model, so the cell Reynolds number `U Δx / ν` below
about 3.5 at Mach 0.1), and the projection solver's Courant limit and its central advection
(stable for cell Reynolds numbers of a few). Set `velocity_scale` to the speed the spray will
drive, not the inflow's. The air duct first tried for the 6.4 example (cells of 2 cm, 2 m/s:
cell Reynolds number 2700, `tau = 0.50007`) is unstable with no particles at all; the water
channel tried after it (1 mm cells, `velocity_scale` 0.02 m/s) is stable alone and one-way, and
was stopped two-way by its own limits once its 0.5 mm droplets (as large as the cells, mass
loadings near 1 in the plume) drove the water to 0.2 m/s, ten times the velocity scale. The
implicit exchange keeps the coupling stable; the carrier must still be resolved for the flow the
spray drives. `examples/world/particles_spray_air.json` is a dense mist in a 1 × 1 × 2 cm chamber
of air (0.5 mm cells; the plume drives the air to about 0.45 m/s, a cell Reynolds number of
about 15, and `velocity_scale` 0.5 m/s keeps it below half the solvers' limits) that runs on
both solvers.

### Deposition

A droplet that crosses an absorbing face deposits there: it is removed and counted per species
(`removed`), so the deposited mass of each species is `removed × particle_mass`. Reflecting
faces bounce droplets elastically and periodic faces wrap them.

### Options and tools

`species[].method` `droplet` and `species[].drag`; `carrier_density` and `carrier_viscosity`
on the module; `density_from` and `force_to` on `lagrangian.setup` (MCP `lagrangian_setup`).
`lagrangian_report` gives each droplet species its drag law, Stokes relaxation time and
settling velocity in still carrier under standard gravity (the drag law solved exactly), and
the module's carrier block: density, viscosity, the last window's drag force and the impulse
so far. `hem-cli world` prints the drag force and impulse with each module's report. The app
draws droplets like every particle, coloured by species, speed or particle.

Example: `examples/world/particles_spray.json` (oil droplets and sand grains fed into a water
channel: the oil rises to the top, the sand settles onto the floor, both absorbed and counted
there, and their drag acts back on the water).

### Validation

Measured in CI (`unit.lagrangian`, `gpu.lagrangian`; binary32), tolerances set in the tests and
never loosened, compared after [ASME V&V 20-2009 (R2021)](../standards.md#vv-20):

| Case | Reference | Tolerance | Measured |
| --- | --- | --- | --- |
| Stokes settling of a 50 µm water droplet in air from rest (τ = 7.63 ms, v_t = 0.0747 m/s), steps of 0.13, 0.66 and 1.3 τ, over 0.1 s | Exact `v_t (1 − e^−t/τ)` and the exact height | velocity 10⁻⁵ v_t; height half a binary32 ulp of the position per step | velocity 1.1 × 10⁻⁷, 7.7 × 10⁻⁸, 5.7 × 10⁻⁸ of v_t; height 3.0 × 10⁻⁵, 4.9 × 10⁻⁶, 3.0 × 10⁻⁶ m (rounding of the position near 9 m) |
| Schiller–Naumann terminal velocity, water droplets in air of 210, 300, 400 and 600 µm (Re 10.5, 23.2, 42.6, 96.0) | The correlation solved exactly (bisection, residual below 10⁻¹⁵) | 10⁻⁵ relative | 2.4 × 10⁻⁶, 4.3 × 10⁻⁶, 4.1 × 10⁻⁶, 7.8 × 10⁻⁶ |
| The same, velocity at 0.05 s (transient, steps of 1 ms) | RK4 in double with 10⁵ steps | 5 × 10⁻³ relative | 5.7 × 10⁻⁴, 4.3 × 10⁻⁴, 3.2 × 10⁻⁴, 2.0 × 10⁻⁴ (first order in Δt / τ) |
| Two-way coupling: 1500 droplets thrown at 1 m/s through still fluid in a periodic box, 0.2 s; lattice Boltzmann and projection solvers | Droplets plus fluid momentum (plus the last window's drag still to be handed over) equal the initial momentum, every component | 10⁻⁵ of the initial momentum | 4.0 × 10⁻⁹ (lattice Boltzmann), 4.3 × 10⁻⁹ (projection); 93 % of the momentum moved to the fluid |
| Two-way restart from a checkpoint at 0.05 s | The run that never stopped | bit for bit | bit for bit |
| Mass-loaded relaxation and settling: in every cell of a periodic box, droplets thrown at 1 m/s under gravity with a mass loading of 0.1, 1, 10 and 100, Δt / τ = 450 and 0.28, 5 windows, two-way (implicit) | The exact two-phase solution (slip `r_∞ + (r_0 − r_∞) e^−λt`, centre of mass `κ (v_0 + g' t)`) and the momentum budget | 10⁻⁴ m/s (both solvers); budget 10⁻⁵ | both solvers: droplets at most 1.3 × 10⁻⁷, fluid 1.3 × 10⁻⁶ m/s; budget at most 1.6 × 10⁻⁷ |
| The same on the GPU (loadings 1 and 100) | As above | As above | lattice Boltzmann: droplets at most 3.0 × 10⁻⁷, fluid 1.7 × 10⁻⁶ m/s; projection: 1.2 × 10⁻⁷ and 1.3 × 10⁻⁶ m/s; budget at most 1.4 × 10⁻⁶ (Metal, Direct3D WARP and Vulkan lavapipe) |
| Air spray: a dense mist (up to 17 times the air's mass in a cell) in a chamber of air, lattice Boltzmann and projection, 0.1 s (`unit.lagrangian`, `unit.cli_spray_air_lbm`, `unit.cli_spray_air_projection`) | Runs within the solvers' limits | the air below half the Mach and Courant limits (1 m/s) | stable on both; largest mass loading of a cell 16.9 (lattice Boltzmann) and 17.2 (projection); the air up to 0.41 and 0.45 m/s; 7586 and 7567 droplets on the floor |
| GPU: Stokes settling (step 0.26 τ); Schiller–Naumann at Re 43 against the CPU; two-way on the GPU against the CPU | Exact; the CPU | 10⁻⁵ v_t; 10⁻⁵ relative; imbalance 10⁻⁴ (the GPU fluid's distributions are binary32), 10⁻⁴ of the momentum from the CPU | 1.2 × 10⁻⁷ of v_t; 6.5 × 10⁻⁶; imbalance at most 2.5 × 10⁻⁶, droplets equal to the CPU's to 10⁻⁷ and fluid to 2.6 × 10⁻⁶ |

### Evaporation (planned)

The d² law of droplet evaporation needs the droplet's temperature and the carrier's vapour
fraction and heat (a latent-heat sink in the carrier's energy), so it lands with the heat
coupling of 6.8, together with the published `heat` field.

## Granular material (6.5)

Species of method `dem` are grains: spheres that touch each other, the region's walls and the
ground, after the discrete element method of
[Cundall and Strack 1979](../standards.md#dem). Sand, powders, beads and gravel are piles of
them. A grain is a sphere of radius `r` (the species' diameter, or with a source's
`size_spread` uniform in `d (1 ± s)`), mass `m = ρ 4/3 π r³`, moment of inertia `0.4 m r²`,
and keeps an angular velocity besides its velocity.

### Contact model

Two grains touch when their centres are closer than `r_i + r_j`. With the overlap `δ`, the unit
normal `n` from one to the other, the effective radius `R* = r_i r_j / (r_i + r_j)`, mass
`m* = m_i m_j / (m_i + m_j)`, Young's modulus `E* = 1 / ((1 − ν_i²)/E_i + (1 − ν_j²)/E_j)` and
shear modulus `G* = 1 / (2 (2 − ν_i)(1 + ν_i)/E_i + 2 (2 − ν_j)(1 + ν_j)/E_j)`
([Johnson 1985, Tsuji et al. 1992, Ai et al. 2011](../standards.md#dem-contact), the moduli after
Di Renzo and Di Maio 2004):

- **Normal (Hertz)**: `F_n = max(0, k δ^3/2 + ζ √(m* k) δ^1/4 δ')` with `k = 4/3 E* √R*`. The
  dashpot grows as `δ^1/4` (Tsuji, Tanaka and Ishida 1992), so the restitution of an impact
  does not depend on its speed. The damping ratio `ζ` comes from the restitution `e` exactly:
  in the units of the impact (`δ = L x`, `L = (m* v²/k)^2/5`) every impact is
  `x'' = −max(0, x^3/2 + ζ x^1/4 x')` from `x = 0, x' = 1`, so the module integrates it once
  (fourth-order Runge–Kutta in binary64, steps of 2 × 10⁻⁴) and bisects `ζ` until the rebound
  is `e` to 10⁻⁸. It does not use the linear-spring formula `ζ ∝ ln e / √(ln² e + π²)`, which
  gives a Hertz contact a different restitution from the one asked for. The force is clipped
  at 0: grains never pull.
- **Tangential (Mindlin, no-slip)**: a spring `ξ` of the tangential displacement at the contact,
  stiffness `k_t = 8 G* √(R* δ)`, and a dashpot `ζ √(2/3 m* k_t)` (the normal one's ratio).
  Each sub-step the spring is turned into the present tangent plane (its length kept) and
  stretched by the relative tangential velocity of the contact points times the sub-step. When
  `|F_t|` exceeds `μ F_n` ([Coulomb friction, Stewart 2000](../standards.md#rigid-contact)) the
  contact slides: the force is set to `μ F_n` along the trial force and the spring cut back to
  carry it alone.
- **Rolling resistance**: an elastic-plastic spring torque `M` of the relative rolling (the
  relative angular velocity less its twist about `n`), stiffness `k_r = k_t R*²`, limited to
  `μ_r R* F_n` (model C of Ai et al. 2011 without its dashpot; Wensrich and Katterfeld 2012).
  At its limit it is a constant torque against the rolling; below it, it holds a grain at rest
  on a slope up to `tan θ = μ_r`.
- **Two species** meet with the geometric mean of their restitutions, friction and rolling
  friction coefficients.

The grain's lever for the tangential force is its radius. The relative velocity of the contact
points is `v_i − v_j + (r_i ω_i + r_j ω_j) × n`.

### Walls and the ground

Faces of the region of type `reflect` are walls to grains: a flat partner at rest with its own
material (`wall_youngs_modulus` and `wall_poisson_ratio` in `E*` and `G*`; `wall_restitution`,
`wall_friction` and `wall_rolling_friction` are the coefficients of a grain against a wall, as
measured; a grain against a wall uses `R* = r`, `m* = m`). A rough base (beads glued to it, as
angle-of-repose rigs often have) is a wall with high friction and rolling friction. Faces of type `absorb` remove a grain whose centre crosses them and `periodic`
faces wrap grains and contacts across the region (at least 3 cells across such an axis). The
`ground` is either the plane `z = ground_height` or a disc of it (`ground_radius` about
`ground_center`): a base of fixed diameter, from whose rim grains fall off. Scene objects as
walls are not in yet.

### Neighbours and contact history

Grains find their contacts in the 27 bins around their own, the cell ranges of the sort the
module makes every sub-step (the shared machinery of 6.1). That is complete only when a cell is
at least as wide as the largest grain (species' diameter times `1 + size_spread`), and the module
refuses the set-up otherwise, naming both.

Tangential springs and rolling torques persist for the life of a contact. Each grain keeps 12
history slots: the partner's id (another grain's, or a reserved id for each face and the
ground) and 7 floats (the spring, the rolling torque and the energy the two held). A grain
visits its neighbours in a fixed order (bins z, y, x from −1 to 1, each bin's grains in the
sorted order, then the faces `xmin` to `zmax` and the ground), looks each partner up among its
old slots by id, and writes its new slots in that order. The slots travel with the grain
through the sort's gather, the frames and checkpoints.

Both grains of a contact compute it, each from its own side, and every quantity on one side is
the exact negation of the other's: the differences and sums are formed so that IEEE 754
rounding is symmetric (`(x_j − x_i) + shift` against `(x_i − x_j) − shift`, `r_i ω_i + r_j ω_j`
in either order). The two forces are therefore equal and opposite to the bit, and so are the two
springs, without either grain writing to the other. A grain sums its own forces in its own order,
so the GPU does one thread per grain with no atomics and gives the CPU's result to rounding. A
grain with more than 12 contacts computes the rest without history and counts them
(`slots_overflowed`); dense random packings of spheres hold about 6.

### Time stepping

Velocity Verlet ([Andersen 1983](../standards.md#rattle)) over sub-steps of the module's `time_step`: the first half kick (the contact
force and torque of the last sub-step, gravity less buoyancy) and the drift, the faces, the sort,
the contact forces at the new positions (the dashpots take the half-step velocities), the second
half kick. The sub-step is at most `rayleigh_fraction` (0.2) of the smallest grain's
[Rayleigh time](../standards.md#dem-contact) `π r √(ρ/G) / (0.1631 ν + 0.8766)` and at most
`1 / contact_steps` (30) of the shortest [Hertz contact time](../standards.md#dem-contact)
`2.868 (m*² / (R* E*² v))^1/5` at the impact speed `v` (`impact_speed`, or a fall across the
region under standard gravity plus the fastest source). The module takes as many sub-steps of
equal length as that needs in each `time_step`; sources inject at the first. Real glass and
quartz (60 to 70 GPa) need sub-steps of about 10⁻⁷ s for millimetre grains, so piles are run with
a softened modulus as is usual: the packing and the angle of repose
([ISO 4324:1977](../standards.md#angle-of-repose)) do not depend on it while the
overlaps stay small (the report gives the largest overlap over the diameter).

### Fluid drag

Grains are dragged by the carrier as droplets are (6.4): the same drag laws on the grain's own
diameter, buoyancy from the carrier's density in the sub-steps' gravity, and `drag` `none` for
grains in a vacuum (no drag, no buoyancy). One-way, each grain relaxes exactly towards the
carrier over the sub-step after its second half kick. With a coupling that takes `force_density`,
the grains join the implicit two-way exchange: each cell's droplets and grains and its fluid
relax together exactly (the grains with no gravity in it: their sub-steps carry gravity), the
grains' velocities only (they drift in their own push), and the fluid takes minus their drag
impulses, so momentum is kept exactly and the exchange is stable at any mass loading. The drag's
work on the grains is tallied for the energy budget.

### Energy budget

Each grain sums, after its forces, its share of the contacts' elastic energy
(`2/5 k δ^5/2 + 1/2 k_t ξ² + 1/2 M²/k_r`, half of a contact between grains each), the sub-step's
loss to the normal dashpot and its loss to friction: the tangential force's and rolling torque's
work on the relative motion less the change of the springs' energy (sliding, the tangential
dashpot, rolling plasticity, and the work of the Mindlin stiffness changing with the overlap).
The work of a force over velocity Verlet's two half kicks is `h F · v` at the full step, to
second order; the losses take each grain's full-step velocity estimated from its force and torque
of the last sub-step (the dashpots act with the half-step velocities). Each cell sums its grains
in the sorted order every sub-step; the module adds the cells' sums in binary64 at every window
on the CPU and at every report on the GPU. The report's budget is

```text
kinetic + rotational + potential (gravity less buoyancy) + elastic + losses − drag work
```

and its residual against the value at the last injection or removal (each one starts the budget
again): the integration error of the whole run.

### Options and tools

`species[].method` `dem` with `density`, `diameter`, `youngs_modulus`, `poisson_ratio`,
`restitution`, `friction`, `rolling_friction` and `drag` (`none` added); `sources[].size_spread`;
on the module `ground`, `ground_height`, `ground_center`, `ground_radius`, the `wall_*` material,
`contact_steps`, `rayleigh_fraction` and `impact_speed`. `lagrangian_report` adds a `grains` block
(sub-steps, sub-step, contact and Rayleigh times, impact speed, contacts between grains and with
walls, coordination number, largest overlap, slots that overflowed) and the budget to `energy`
(rotational, elastic, `loss_damping`, `loss_friction`, `drag_work`, `budget_reference`,
`budget_residual`); grain species add their restitution, damping ratio and friction.
`lagrangian_particles` adds radius, angular velocity and contacts, and frames record angular
speed and contacts. `hem-cli world` prints the grains' block and budget, and `--lg-csv` writes
radius and angular velocity. The app colours particles by rotation or by contacts (Display >
Particles, MCP `app_set_view` `particle_color` `rotation` or `contacts`).

Examples: `examples/world/particles_sand_pile.json` (sand poured through a funnel onto a base of
fixed diameter) and `examples/world/particles_sand_settling.json` (sand settling through still
water, two-way coupled).

### Validation

Measured on the CPU and on the GPU (Apple M3 Pro, Metal) in binary32; the tolerances are the
tests' (`unit.dem`, `gpu.lagrangian`, `nightly.dem_pile`).

| Case | Reference | Tolerance | CPU | GPU |
| --- | --- | --- | --- | --- |
| Normal impact of two grains, `e` 1, 0.8, 0.5 | restitution asked for; Johnson's Hertz contact time ([Johnson 1985](../standards.md#dem-contact)), damped: the dimensionless impact's duration | 1 % each | `e` within 0.15 %, contact time within 0.07 % | the same to the digits shown |
| Normal impact on a wall, `e` 1, 0.8, 0.5 | as above, `R* = r`, `m* = m` | 1 % each | `e` within 0.07 %, contact time within 0.46 % | the same |
| Sphere on an incline, rolling without slipping | `5/7 g sin θ` | 1 % (travel and speed) | +0.006 %, +0.009 % | — |
| Sphere on an incline, sliding | `g (sin θ − μ cos θ)` | 1 % | +0.011 %, +0.020 % | — |
| Rolling resistance, `tan θ = 0.8 μ_r` | at rest | travel below 0.1 mm, speed below 1 mm/s | travel 5.0 µm, speed 1 × 10⁻⁸ m/s | — |
| Rolling resistance, `tan θ = 2 μ_r` | `5/7 g (sin θ − μ_r cos θ)` | 1 % | −0.005 % | — |
| Settling in water, 0.1 mm (Stokes) and 1 mm (Schiller–Naumann) | terminal velocity of the drag law ([Stokes 1851, Schiller and Naumann 1933](../standards.md#stokes-drag)), gravity less buoyancy | 0.5 % | −0.041 %, +0.001 % | — |
| Energy budget of 320 poured grains (damping and friction) | closes | residual below 1 % of the energy lost | 0.13 % | single impacts: 0.31 % and 0.47 % |
| Elastic frictionless grains, closed box | energy kept | 0.1 % | −0.062 % | — |
| Grains in a periodic box | momentum kept | 10⁻⁵ of it | 4.5 × 10⁻⁷ | — |
| Grains two-way coupled to water | momentum of grains and fluid | 10⁻⁵ | 4.6 × 10⁻⁸ | — |
| GPU against the CPU: an oblique pair, a grain at the ground, a poured cluster | the CPU, grain by grain | position 10⁻⁶ m, velocity 10⁻⁵ m/s (cluster 10⁻⁴), angular velocity 10⁻³ rad/s | — | pair: 0 m, 4.5 × 10⁻⁸ m/s, 2.1 × 10⁻⁵ rad/s; ground: 7.5 × 10⁻⁹ m, 3.6 × 10⁻⁶ m/s, 2.1 × 10⁻⁴ rad/s; cluster: 1.2 × 10⁻⁷ m, 1.7 × 10⁻⁵ m/s |
| Restart from a checkpoint | the run that never stopped | bit for bit | bit for bit | bit for bit |
| Sub-step | at most `1/contact_steps` of the Hertz time and `rayleigh_fraction` of the Rayleigh time | exact | exact | — |
| Coarse pile, 600 grains on a disc of 8 diameters | an angle of repose of glass beads | smoke band 15° to 35° | 21.9° | — |
| Pile poured onto a disc of 20 diameters, measured as [ISO 4324:1977](../standards.md#angle-of-repose) does | measured angle of repose of millimetre glass beads, 20° to 25° ([Elekes and Parteli 2021](../standards.md#repose-glass-beads)) | the measured band | 24.1° (6239 grains held, coordination 4.44, largest overlap 0.027 of a diameter) | — |

### Limits

- Spheres only; shape enters through rolling friction. No cohesion, no liquid bridges, no
  heat conduction between grains yet.
- Each grain keeps 12 contacts with history; more are computed without it and counted.
- The modulus is usually softened to keep the sub-step practical (see Time stepping); impacts
  faster than `impact_speed` are resolved with fewer sub-steps than `contact_steps`.
- Grains are not walls to the fluid: the drag is point-particle drag (a grain smaller than a
  cell, dilute suspensions); dense beds need the volume fraction in the fluid, planned.
- Scene objects (boxes, spheres) as walls are not in yet.
- Sources place grains at random in their box without looking for overlaps: overlapping new
  grains push apart violently. Pour from points (one grain per point per `time_step`, moving more
  than a diameter in it) or from boxes sparse enough, as the examples do.

## Material point method (6.7)

A species of method `mpm` is a continuum (an elastic solid, sand, snow) sampled by material
points: the material point method ([Sulsky et al. 1994](../standards.md#mpm)) in its moving
least squares form (MLS-MPM, Hu et al. 2018) with affine particle-in-cell transfers (APIC,
Jiang et al. 2015). Each point carries its mass, velocity, the affine velocity matrix `C`, the
deformation gradient `F` and its plastic state; each step moves their momentum to the region's
grid, solves the momentum equation there and moves the grid's velocity back. Large
deformation, flow and separation need no mesh.

### Grid and transfers

The grid is the module's region: one node at the centre of each cell (the same cells that bin
the store and carry the deposited fields). Weights are quadratic B-splines, so a point
touches the 3 × 3 × 3 nodes around it and a node sees the points of the 27 cells around it.
With `D = diag(h²/4)` the inertia tensor of those weights, one step of length `Δt` is:

1. **Stress.** Each point's Kirchhoff stress `τ(F)` from its material and
   `Q = m C − Δt V₀ τ D⁻¹` (`V₀` its initial volume, `m = ρ V₀`).
2. **Particle to grid.** Each node gathers `mᵢ = Σ w m` and `pᵢ = Σ w (m v + Q (xᵢ − x))` over
   the points of the 27 cells around it, cell by cell in the sorted order of the store. No
   floating-point atomics: every sum runs in one fixed order, so the CPU and the GPU add the
   same terms in the same order and a run is reproducible.
3. **Grid.** `vᵢ = pᵢ / mᵢ + Δt g` (standard, environment or no gravity; the environment's is
   read at the node), then the faces (below).
4. **Grid to particle.** `v = Σ w vᵢ`, `C = Σ w vᵢ (xᵢ − x)ᵀ D⁻¹`, `x ← x + Δt v`,
   `F ← (I + Δt C) F`, then the plastic return of the material.

The side arrays (`F` and `C`, 9 each, `V₀` and the plastic state) live in the store and move
with it through the sort, the checkpoint and the GPU's gather.

### Materials

`model` picks the constitutive model; `youngs_modulus` `E` and `poisson_ratio` `ν` give the
Lamé parameters `μ = E / (2 (1 + ν))`, `λ = E ν / ((1 + ν)(1 − 2ν))`.

| Model | Elasticity | Plasticity | Plastic strain reported |
| --- | --- | --- | --- |
| `neo_hookean` | Compressible neo-Hookean, `τ = μ (F Fᵀ − I) + λ ln J I` | none | 0 |
| `sand` | Hencky (logarithmic strain) St Venant–Kirchhoff, `τ = U (2μ ε + λ tr ε I) Uᵀ`, `ε = ln Σ` | Drucker–Prager return mapping of Klár et al. 2016 on the singular values of `F`: a stretched point goes to the cone's tip (stress free); a compressed one beyond the cone moves back onto it along the deviatoric strain. The cone `‖dev τ‖ = 3α p` matches Mohr–Coulomb at `friction_angle` `φ` in triaxial compression, `α = √(2/3) · 2 sin φ / (3 − sin φ)` (`cone` `compression`, the default), or in plane strain, `α = √2 tan φ / √(9 + 12 tan² φ)` (`plane_strain`, for flows in a plane). The volume correction of Tampubolon et al. 2017 keeps the dilation a point loses at the tip and counts it against its next compression, so sand settles back to its density | the accumulated plastic strain `q = Σ δγ` |
| `snow` | Fixed-corotated, `τ = 2μ' (F − R) Fᵀ + λ' (J − 1) J I`, `μ', λ' = μ, λ · exp(ξ (1 − Jₚ))` | Singular values of `F` clamped to `[1 − θc, 1 + θs]` (`critical_compression`, `critical_stretch`), the rest kept in the plastic volume ratio `Jₚ`; hardening `ξ` (`hardening`) (Stomakhin et al. 2013) | the magnitude of `ln Jₚ` |

The singular value decomposition is Jacobi's method on `Fᵀ F` (six fixed sweeps, the same steps
in C and WGSL) with `U` built from `F V`; both rotations are proper.

### Faces

Material points never leave the region: the two layers of nodes next to each face apply the
face's `mpm_wall` and points are kept at least one cell inside (where the stencil still lies on
the grid). `separate` (the default) stops motion into the face and lets the material leave
it; `slip` stops motion across the face either way; `sticky` stops all motion. On `separate`
and `slip` faces, `friction` (a Coulomb coefficient `μf`) slows the tangential velocity of a
node pressed into the face by `μf` times the normal velocity removed, down to rest. Periodic
faces are refused with mpm species; `type` (absorb, reflect, periodic) still applies to the
other species of the module.

### Sources of material

A source with `fill` `lattice` places one point at the centre of each cell of a lattice of
`spacing` (one number or one per axis) filling its box, at the start; each point's volume is
the lattice cell's (`V₀ = sx sy sz`), so the material's mass is its density times the box's
volume. Half a grid cell (eight points per cell) is the usual choice. A random source gives
each mpm point the box's volume divided by `count`. The material's boundary lies half a
spacing beyond its outermost points.

### Time step

The explicit update is stable while the fastest elastic wave, `c = √((λ + 2μ) / ρ)` (for
snow, with its hardening at the clamp's most compressed state), crosses at most a fraction of
a cell per step. The module's step is therefore `Δt = min(time_step, mpm_cfl · h_min / c)`
(`mpm_cfl` 0.3 by default): `time_step` becomes an upper bound, the limit is set once at
set-up from the grid and the stiffest mpm species, and the report gives both (`time_step`,
`mpm.time_step_limit`) with the largest particle CFL number `|v| Δt / h` so far. Material speeds
must stay well below the wave speed, as they do in granular flows of these stiffnesses.

### Options, MCP and the app

| Option | Set | Meaning |
| --- | --- | --- |
| `method` `mpm`, `model`, `density`, `youngs_modulus`, `poisson_ratio`, `friction_angle`, `cone`, `hardening`, `critical_compression`, `critical_stretch` | `lagrangian.species` | the material |
| `fill` (`random`, `lattice`), `spacing` | `lagrangian.source` | where the material starts |
| `mpm_wall` (`separate`, `slip`, `sticky`), `friction` | `lagrangian.boundary` | the faces |
| `mpm_cfl` | `module.lagrangian` | the elastic step limit |

`lagrangian_report` adds `mpm`: points held, wave speed, the step limit, the largest CFL number,
plastic strain (largest and mean), von Mises stress of the Cauchy stress `τ / J` (largest and
mean), mean pressure and the range of `J = det F`; per mpm species its model, Lamé parameters
and wave speed. `lagrangian_particles` adds each point's plastic strain, von Mises stress,
pressure and `J`; frames record plastic strain and von Mises stress, and the app colours
points by them (Display > Particles > Colour by plastic strain, Colour by stress;
`app_control` `particle_color` `plastic_strain`, `stress`), with the ramp's top in the
module's legend line. `hem-cli world` prints the mpm line of each module's report.

Example: `examples/world/particles_sand_column.json` (a plane sand column of aspect ratio 2
collapsing in a flume).

### Validation

| Case | Reference | Result (CPU, coarse grid of CI) | Tolerance |
| --- | --- | --- | --- |
| Elastic column, 32 cells high, on a fixed floor between slip walls (uniaxial strain), released under gravity | Fixed-free bar: period `4H/c`, `c = √(M/ρ)`, `M = λ + 2μ`; static sag of the centre of mass `ρ g H² / (3M)` | period +0.07 %, sag +2.40 % (64 cells, nightly: +0.03 %, +0.22 %) | period 1 %, sag 3 % |
| Plane sand column collapse, `a = 0.5`, pinned to 32 cells across | [Lube et al. 2005](../standards.md#column-collapse): `(L − L0)/L0 = 1.2 a` below the regime change, `H/L0 = a` (the top stays) | run-out 0.674 (+12.3 %), height 0.499 (−0.2 %); on this grid only (see the grid study) | 25 % |
| Plane sand column collapse, `a = 3`, pinned to 8 cells across | `(L − L0)/L0 = 1.9 a^(2/3)` above the regime change, `H/L0 = a^0.4` | run-out 4.003 (+1.3 %), height 1.308 (−15.7 %); on this grid only (see the grid study) | 25 % |
| Mass | Every point keeps its volume to the bit; none lost | exact | exact |
| GPU against CPU | The CPU reference | elastic column: centre of mass within 9.3e-4 of the largest sag; sand (`a = 2`, 0.6 s): same points and mass, mean position difference 8.0e-6 m, largest 1.8e-5 m (cell 2.5e-2 m), same front | 1 % of the sag; a tenth of a cell, half a cell at the front |
| Restart | The run that never stopped | bit for bit (CPU and GPU, side arrays included) | exact |

The 25 % band of the collapse is the scatter of the measurements the scaling laws fit across
materials (Lube et al. 2005 put the regime change near `a = 1.8` to 2.3; Lajeunesse et al. 2004
report the same exponents with other prefactors). The case: sand of 1600 kg/m³, `E` 0.25 MPa,
`ν` 0.3, friction angle 25° (the cone matched in triaxial compression), floor and back-wall
friction 0.5, a column 0.1 m wide in a slab one cell thick between frictionless slip faces
(plane flow), points two per cell along each axis, run until at rest.

**The collapse validation is grid dependent.** The run-out of this rate-independent
Drucker–Prager continuum depends on the grid: it changes by about 20 % per halving of the cell,
and it has not converged on the grids tried. No single friction angle fits every aspect ratio.
The two collapse tests are therefore pinned to the grids stated above (32 cells across at
`a = 0.5`, 8 at `a = 3`); on other grids or at other aspect ratios the run-out can leave the
25 % band. The tolerance is not widened for this. This grid study (same material, `E` 1 MPa unless noted) is part
of its validation record ([ASME V&V 20-2009 (R2021)](../standards.md#vv-20): the numerical
uncertainty is of the order of the change between grids, about 20 % per halving of the cell):

| `a` | Cells across | Friction angle, cone | Run-out against the law | Height against the law |
| --- | --- | --- | --- | --- |
| 0.25 | 32 | 25°, compression | −28.9 % | 0.0 % |
| 0.5 | 16 / 32 | 25°, compression | −27.6 % / −2.8 % (`E` 0.25 MPa: −22.3 % / +12.3 %) | −0.2 % / −0.1 % |
| 0.5 | 16 / 32 | 30°, compression | −43.3 % / −32.9 % | −0.1 % |
| 0.5 | 16 / 32 | 30°, plane strain | −13.5 % / +25.2 % | −0.4 % / −0.5 % |
| 1 | 32 | 25°, compression | +30.6 % | −9.1 % |
| 3 | 8 | 25°, compression | −1.9 % (`E` 0.25 MPa: +1.3 %) | −14.3 % (−15.7 %) |
| 4 | 8 / 16 | 25°, compression | +7.6 % / +27.7 % | −18.1 % / −22.6 % |
| 4 | 8 / 16 | 30°, compression | −18.1 % / −2.7 % | −6.0 % / −10.3 % |
| 4 | 8 / 16 | 30°, plane strain | +30.0 % / +58.7 % | −27.1 % / −28.8 % |
| 6 | 8 | 25°, compression | +18.4 % | −32.1 % |

So one friction angle reproduces the scaling laws within the band at the two stated aspect
ratios and grids, not at every aspect ratio and grid: near `a = 1` and for very squat or very
tall columns the run-out leaves the band, and refining the grid lengthens run-outs. The fix is
a rate-dependent friction, the μ(I) rheology ([Jop et al. 2006](../standards.md#mu-i-rheology)),
with a grid-independent regularisation, as in its material point form (Dunatunga and Kamrin
2015): PLAN.md item 6.7b. `unit.mpm` runs the two cases, the elastic column on 32 cells and the rest on every
pull request; `unit.mpm_full` runs the elastic column on 64 cells nightly.

### Limits

- Dense, explicit: the step follows the elastic wave, so stiff materials (steel, rock) need
  very small steps; soft, granular and snow-like materials suit it best.
- Sand is cohesionless and rate independent (no μ(I) rheology,
  [Jop et al. 2006](../standards.md#mu-i-rheology); planned as 6.7b). Like every
  rate-independent Drucker–Prager continuum its run-out depends on the grid (about 20 % per
  halving of the cell; shear bands are a few cells wide) and no single friction angle fits
  every aspect ratio, so the collapse tests are pinned to the grids they state.
- One grid per module, the region's; faces are the only obstacles (scene objects and coupling
  to the structures and rigid modules are planned), and there is no fracture or damage model.
- Material points are kept a cell inside the region, so the walls stand one cell in from its
  faces.

## Validation plan

Each case runs in CI on the CPU and, where the method runs there, on the GPU, with its
tolerance stated in the test and never loosened. Uncertainty is reported after
[ASME V&V 20-2009 (R2021)](../standards.md#vv-20), in the terms of
[ASME VVUQ 1-2022](../standards.md#vv-terminology); where the result is a curve it is compared
with the reference by FSV ([IEEE Std 1597.1-2022](../standards.md#cem-validation)). Gas
properties and cross-sections come from NIST Standard Reference Data
([NIST SRD](../standards.md#nist-data)) and LXCat ([Pitchford et al. 2017](../standards.md#lxcat))
databases, each cited by database name, number, release and the date it was read, with its
terms of use recorded.

| Case | Reference | Item |
| --- | --- | --- |
| Two-stream instability growth rate | Cold-fluid dispersion relation (`unit.pic`, shipped, within 3 %) | PIC (shipped) |
| Projectile under gravity; tracer in solid-body rotation | Exact solutions | 6.1 |
| GPU sort and Philox words | The CPU reference, bit for bit | 6.1 |
| Unscattered fraction and energy relaxation at a constant collision frequency | Exact solutions (shipped) | 6.2 |
| Electron swarm in argon: drift velocity and mean energy against E/N | [Nakamura and Kurachi 1988](../standards.md#argon-swarm), FSV (shipped, 10 to 50 Td) | 6.2 |
| Paschen ([Paschen 1889, Lieberman and Lichtenberg 2005](../standards.md#paschen)) breakdown curve of argon | Townsend–Paschen curve from the code's own α and the [measured Paschen curve](../standards.md#argon-paschen-data), FSV (shipped, see [Breakdown and secondary emission](#breakdown-and-secondary-emission-63)) | 6.3 |
| Stokes settling ([Stokes 1851, Schiller and Naumann 1933](../standards.md#stokes-drag)) velocity and relaxation time | Exact solution; Schiller–Naumann correlation above Re 1 (shipped, see [Droplets and aerosols](#droplets-and-aerosols-64)) | 6.4 |
| Two-way momentum coupling | Droplets plus fluid momentum conserved (shipped) | 6.4 |
| Normal impact of two spheres; granular angle of repose | Hertz contact time ([Johnson 1985](../standards.md#dem-contact)) and restitution; measured angles ([ISO 4324:1977](../standards.md#angle-of-repose) procedure) (shipped, see [Granular material](#granular-material-65)) | 6.5 |
| Hydrostatic pressure in a still tank; dam break | `ρ0 g (H − z)`; surge front of [Martin and Moyce 1952](../standards.md#dam-break), FSV (`unit.lagrangian_sph`, shipped) | 6.6 |
| Elastic column; granular column collapse | Exact period and static sag; run-out and height scaling of [Lube et al. 2005](../standards.md#column-collapse) (shipped, see the section above) | 6.7 |

## Limits

- Particles are point samples: a particle smaller than the grid's cell sees the carrier fields
  interpolated at its centre, and does not resolve the flow around itself. Point-particle
  drag assumes droplets smaller than a cell and a dilute spray (volume fraction below about
  10⁻³; droplets do not collide with each other; grains (method `dem`) collide).
- Droplets do not evaporate yet; turbulent dispersion (a random walk from the carrier's
  turbulence) is planned and off.
- Positions are binary32 relative to the region's origin: the resolution is about 1e-7 of the
  region's size, which is ample for the grids HEM runs.
- The store holds at most 2^31 − 1 particles per module (32-bit indices); the practical limit
  is memory.
- Monte Carlo collisions: the gas is uniform and at rest, with the density and temperature
  of `particles.collisions` (a gas from the environment or coupled from a fluid module is
  planned); electron scattering is isotropic; ionisation splits the excess energy uniformly;
  there is no attachment, no Coulomb collisions between charged particles and no
  excited-state chemistry. The step is the field solver's: keep `ν_max Δt` below about 0.1.
  LXCat files are read for electrons only and are not embedded in `.hem` projects.
- Secondary emission: no backscattered (elastic or inelastic) electrons, no dependence on the
  angle of incidence, no fast-atom, photon or metastable emission (an effective constant `γ`
  stands for them); the surface normal is staircased on curved objects; emission from a
  dielectric is not modelled (only metal objects and PEC walls absorb particles).
