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
| Monte Carlo collisions | Electron–neutral and ion–neutral collisions of PIC particles with a background gas: elastic, excitation, ionisation, charge exchange ([Vahedi and Surendra 1995](../standards.md#mcc)) | `src/pic/` with hooks in the PIC solver | Planned (6.2) |
| Breakdown and secondary emission | Ionisation avalanches and ion-induced electron emission at cathodes: gas breakdown ([Paschen 1889, Lieberman and Lichtenberg 2005](../standards.md#paschen)) | `src/pic/` | Planned (6.3) |
| Tracers and ballistic points | Massless points that follow a flow (streaklines, mixing, residence time); point masses under gravity | `src/particles/`, world module `lagrangian`, methods `tracer` and `ballistic` | Shipped (6.1) |
| Droplets and aerosols | Inertial particles with drag ([Stokes 1851, Schiller and Naumann 1933](../standards.md#stokes-drag)), gravity and buoyancy, one- or two-way coupled to a fluid; evaporation planned | `lagrangian`, method `droplet` | Shipped (6.4) |
| Discrete elements | Grains with Hertz–Mindlin contacts, friction and rolling resistance ([Cundall and Strack 1979](../standards.md#dem)) | `lagrangian`, method `dem` | Planned (6.5) |
| Smoothed particle hydrodynamics | Free-surface liquids as particles ([Monaghan 2005](../standards.md#sph)): weakly compressible, Wendland C2 kernel, fixed boundary particles | `lagrangian`, methods `sph` and `sph_boundary` | Shipped (6.6) |
| Material point method | Elastic and plastic continua on a background grid: snow, soil, sand, fracture ([Sulsky et al. 1994](../standards.md#mpm)) | `lagrangian`, method `mpm` | Planned (6.7) |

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
| `rho`, `p` | density (kg/m^3) and pressure (Pa) of SPH particles (0 for other methods); sorted, gathered, recorded in frames and checkpointed with the rest |
| method side arrays (planned) | radius and angular velocity (DEM ([Cundall and Strack 1979](../standards.md#dem))), deformation gradient, affine velocity matrix and plastic state (MPM), diameter and temperature (droplets) |

Each species (`species[]`) has a name, a method (`tracer`, `ballistic`, `droplet`, `sph` or `sph_boundary`), a material
density, a diameter and a weight (real particles per computational particle), which give the
mass and volume of one computational particle (`weight ρ π d³ / 6`, `weight π d³ / 6`). Particles are added by sources (`sources[]`: a box, or a point when `min` equals `max`,
filled with `count` particles at the start and fed at `rate` particles per second between
`start` and `stop`, each particle uniformly placed in the box with the source's `velocity`
plus a uniform spread of up to `velocity_spread` per component; with `fill` `lattice` the box
is instead filled at the start with particles on a regular lattice of `spacing`, or the
module's `sph_spacing`: cell centres from the low corner, one layer in the middle of an axis
thinner than the spacing) and removed by absorbing faces;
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
  stability limit splits each `time_step` into equal sub-steps within it (SPH: the acoustic
  and force limits below; later methods: contact time for DEM, elastic wave speed for MPM).
  Sources feed the first sub-step; frames and fields follow the whole step.
- **Devices**: `device` `cpu`, `gpu` or `auto` (the GPU from 65,536 particles of capacity on,
  when there is one). On the GPU nothing is read back while it steps: the GPU counts the
  particles it holds, and the fields are read back when someone looks at them.
- **Checkpoint and restore** carry the whole store (densities and pressures included; blob
  version 2, version 1 from before SPH still loads), the sources' carries and the counters, so a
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
density and pressure; `hem-cli world` prints the SPH line of the report and writes density and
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

## Monte Carlo collisions (6.2, in progress)

`src/pic/mcc.c` is the collision engine the particle-in-cell solver will call after each push
(the next pull request wires it into the PIC solver on the CPU and the GPU and into the scene):

- **Null collisions** ([Vahedi and Surendra 1995](../standards.md#mcc)): for each charged
  species, `ν_max = n_g max_E (v(E) Σ_k σ_k(E))` over the cross-section tables (piecewise
  linear in energy, zero below a process's threshold, the last value held past the last
  point). Each step a particle collides with probability `1 − exp(−ν_max Δt)`; the process is
  picked by the cumulative shares `ν_k(E) / ν_max`, the rest being a null collision. The random
  numbers are passed in (Philox words keyed by particle and step), so the CPU and the GPU can
  make the same choices.
- **Kinematics** (non-relativistic): electron elastic scattering, isotropic, losing
  `2 (m / M)(1 − cos χ) E`; excitation loses its threshold; ionisation loses its threshold and
  shares the rest uniformly between the scattered and the new electron, with a new ion at the
  velocity of a gas atom; ion isotropic scattering in the centre-of-mass frame against a gas
  atom drawn from the Maxwellian at the gas temperature; charge exchange gives the ion the gas
  atom's velocity. Every collision reports the energy given to the gas.
- **Cross-section data**: tables in the LXCat text format
  ([Pitchford et al. 2017](../standards.md#lxcat)) are read by `mcc_parse_lxcat` (ELASTIC,
  EFFECTIVE, EXCITATION and IONIZATION blocks; ATTACHMENT is refused for now). LXCat's terms
  of use do not allow third parties to redistribute its data, so HEM ships no LXCat tables:
  the user downloads the database they choose from the LXCat site (accepting its terms) and
  points HEM at the file. Which data, if any, HEM bundles for argon is an open decision
  (cross-sections computed from published formulas, or NIST data whose licence is checked
  first), recorded in PLAN.md item 6.2.

Verification (`unit.mcc`, statistical checks within four standard deviations, fixed seeds):

| Case | Reference |
| --- | --- |
| Unscattered fraction of a 10 eV electron beam in argon of constant cross-section, at `ν t = 1` | the method's own law `(1 − P ν/ν_max)^steps`: 0.40083 measured and expected; against `exp(−n σ v t)` = 0.37008 the rate is low by about `ν_max Δt / 2` (here `ν_max Δt` = 0.19), so steps should keep `ν_max Δt` below 0.1 |
| Elastic cooling at a constant collision frequency, `M = 100 m` | `E0 exp(−2 (m/M) ν t)`: 6.0854 eV measured, 6.0653 eV exact at `ν t` = 25 |
| Excitation and ionisation | the threshold lost exactly; equal cross-sections, equal counts |
| Charge exchange at 500 K | mean ion energy `3/2 k T`: 1.0418e-20 J measured, 1.0355e-20 J exact (sd 3.8e-23 J) |
| LXCat reader | a sample file read; other targets, ATTACHMENT, decreasing energies and unclosed tables refused |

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
are dry air at 20 °C and 101.325 kPa: 1.2041 kg/m³ and 1.8205 × 10⁻⁵ Pa s
([NIST SRD](../standards.md#nist-data)).

Each droplet's drag impulse over a step, `J = m (Δv − (1 − ρ_f / ρ_p) g Δt)`, acts on the
carrier with the opposite sign. Every step each cell sums `−J` of the droplets that end the
step in it, in the sorted order (deterministic on the CPU and the GPU, no atomics), and at the
end of each window of the world the module publishes

```text
force_density = Σ (−J) / (cell volume × window length)        (N/m^3)
```

A coupling into a fluid's `force_density` (`lagrangian.setup` with `force_to`, transfer
`conservative`) hands it to the fluid at the start of the next window, where the lattice
Boltzmann solver adds it to the force of Guo's scheme and the projection solver to the momentum
equation on each face (the mean of its two cells); the compressible solver does not take it
yet. With windows of one length the fluid receives exactly the impulse the droplets lost, one
window later, so droplets and fluid together keep their momentum: the module's report gives the
drag force of the last window (still to be handed over) and the impulse given so far, and the
fluid's report its momentum and the coupled force. Buoyancy's reaction is the fluid's own
hydrostatic balance and is not sent. A droplet absorbed by a face in a step takes that step's
drag with it.

The exchange is explicit and lags by one window, so it is stable while the droplets' mass in a
cell stays below the fluid's (a mass loading below 1): heavier loadings of droplets that relax
within a window overshoot from window to window. Shorter windows do not change that limit;
dense sprays need the implicit exchange planned with DEM's fluid drag (6.5).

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
| Two-way coupling: 1500 droplets thrown at 1 m/s through still fluid in a periodic box, 0.2 s; lattice Boltzmann and projection solvers | Droplets plus fluid momentum (plus the last window's drag still to be handed over) equal the initial momentum, every component | 10⁻⁵ of the initial momentum | 1.1 × 10⁻⁷ (lattice Boltzmann), 1.4 × 10⁻⁷ (projection); 93 % of the momentum moved to the fluid |
| Two-way restart from a checkpoint at 0.05 s | The run that never stopped | bit for bit | bit for bit |
| GPU: Stokes settling (step 0.26 τ); Schiller–Naumann at Re 43 against the CPU; two-way on the GPU against the CPU | Exact; the CPU | 10⁻⁵ v_t; 10⁻⁵ relative; imbalance 10⁻⁴ (the GPU fluid's distributions are binary32), 10⁻⁴ of the momentum from the CPU | 1.2 × 10⁻⁷ of v_t; 6.5 × 10⁻⁶; imbalance 2.8 × 10⁻⁵, droplets equal to the CPU's to 10⁻⁷ and fluid to 2.6 × 10⁻⁶ |

### Evaporation (planned)

The d² law of droplet evaporation needs the droplet's temperature and the carrier's vapour
fraction and heat (a latent-heat sink in the carrier's energy), so it lands with the heat
coupling of 6.8, together with the published `heat` field.

## Validation plan

Each case runs in CI on the CPU and, where the method runs there, on the GPU, with its
tolerance stated in the test and never loosened. Uncertainty is reported after
[ASME V&V 20-2009 (R2021)](../standards.md#vv-20), in the terms of
[ASME VVUQ 1-2022](../standards.md#vv-terminology); where the result is a curve it is compared
with the reference by FSV ([IEEE Std 1597.1-2022](../standards.md#cem-validation)). Gas
properties and cross-sections come from NIST data ([NIST SRD](../standards.md#nist-data)) and
LXCat ([Pitchford et al. 2017](../standards.md#lxcat)) databases, with each source and its terms
recorded.

| Case | Reference | Item |
| --- | --- | --- |
| Two-stream instability growth rate | Cold-fluid dispersion relation (`unit.pic`, shipped, within 3 %) | PIC (shipped) |
| Projectile under gravity; tracer in solid-body rotation | Exact solutions | 6.1 |
| GPU sort and Philox words | The CPU reference, bit for bit | 6.1 |
| Unscattered fraction and energy relaxation at a constant collision frequency | Exact solutions | 6.2 |
| Electron swarm in argon: drift velocity and mean energy against E/N | Published swarm measurements | 6.2 |
| Paschen ([Paschen 1889, Lieberman and Lichtenberg 2005](../standards.md#paschen)) breakdown curve of argon | Townsend–Paschen curve and published measurements, FSV | 6.3 |
| Stokes settling ([Stokes 1851, Schiller and Naumann 1933](../standards.md#stokes-drag)) velocity and relaxation time | Exact solution; Schiller–Naumann correlation above Re 1 (shipped, see [Droplets and aerosols](#droplets-and-aerosols-64)) | 6.4 |
| Two-way momentum coupling | Droplets plus fluid momentum conserved (shipped) | 6.4 |
| Normal impact of two spheres; granular angle of repose | Hertz contact time and restitution; measured angles ([ISO 4324:1977](../standards.md#angle-of-repose) procedure) | 6.5 |
| Hydrostatic pressure in a still tank; dam break | `ρ0 g (H − z)`; surge front of [Martin and Moyce 1952](../standards.md#dam-break), FSV (`unit.lagrangian_sph`, shipped) | 6.6 |
| Granular column collapse | Run-out scaling of [Lube et al. 2005](../standards.md#column-collapse) | 6.7 |

## Limits

- Particles are point samples: a particle smaller than the grid's cell sees the carrier fields
  interpolated at its centre, and does not resolve the flow around itself. Point-particle
  drag assumes droplets smaller than a cell and a dilute spray (volume fraction below about
  10⁻³; four-way collisions come with DEM).
- Droplets do not evaporate yet; turbulent dispersion (a random walk from the carrier's
  turbulence) is planned and off.
- Positions are binary32 relative to the region's origin: the resolution is about 1e-7 of the
  region's size, which is ample for the grids HEM runs.
- The store holds at most 2^31 − 1 particles per module (32-bit indices); the practical limit
  is memory.
