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
| Discrete elements | Grains with Hertz–Mindlin contacts, friction and rolling resistance ([Cundall and Strack 1979](../standards.md#dem)), walls and the ground, fluid drag | `lagrangian`, method `dem` | Shipped (6.5) |
| Smoothed particle hydrodynamics | Free-surface liquids as particles ([Monaghan 2005](../standards.md#sph)) | `lagrangian`, method `sph` | Planned (6.6) |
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
| method side arrays | radius and angular velocity (DEM ([Cundall and Strack 1979](../standards.md#dem))), density and pressure (SPH), deformation gradient, affine velocity matrix and plastic state (MPM), diameter and temperature (droplets) |

Each species (`species[]`) has a name, a method (`tracer`, `ballistic` or `droplet` so far), a material
density, a diameter and a weight (real particles per computational particle), which give the
mass and volume of one computational particle (`weight ρ π d³ / 6`, `weight π d³ / 6`). Particles are added by sources (`sources[]`: a box, or a point when `min` equals `max`,
filled with `count` particles at the start and fed at `rate` particles per second between
`start` and `stop`, each particle uniformly placed in the box with the source's `velocity`
plus a uniform spread of up to `velocity_spread` per component) and removed by absorbing faces;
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
- **Steps** at its own `time_step`, sub-cycled inside the world's windows (later methods add
  their limits: CFL on the bin grid, contact time for DEM, sound speed for SPH, elastic wave
  speed for MPM).
- **Devices**: `device` `cpu`, `gpu` or `auto` (the GPU from 65,536 particles of capacity on,
  when there is one). On the GPU nothing is read back while it steps: the GPU counts the
  particles it holds, and the fields are read back when someone looks at them.
- **Checkpoint and restore** carry the whole store, the sources' carries and the counters, so a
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
crosses coloured by energy (for modules, the speed), by species or by particle (its id).
Each module records frames: an even sample of up to `record_particles` particles of the sorted
store (position, speed, species, id) every `record_interval` (0: at the end of every window),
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

Examples: `examples/world/particles_hopper.json` (sand poured into a box and a smoke plume)
and `examples/world/particles_cavity_tracers.json` (tracers carried by a lid-driven cavity's
flow).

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
| The same on the GPU (loadings 1 and 100) | As above | As above | lattice Boltzmann: droplets 3.0 × 10⁻⁷, fluid 1.6 × 10⁻⁶ m/s; projection: 1.2 × 10⁻⁷ and 1.3 × 10⁻⁶ m/s; budget at most 7.6 × 10⁻⁷ |
| Air spray: a dense mist (up to 17 times the air's mass in a cell) in a chamber of air, lattice Boltzmann and projection, 0.1 s (`unit.lagrangian`, `unit.cli_spray_air_lbm`, `unit.cli_spray_air_projection`) | Runs within the solvers' limits | the air below half the Mach and Courant limits (1 m/s) | stable on both; largest mass loading of a cell 16.9 (lattice Boltzmann) and 17.2 (projection); the air up to 0.41 and 0.45 m/s; 7586 and 7567 droplets on the floor |
| GPU: Stokes settling (step 0.26 τ); Schiller–Naumann at Re 43 against the CPU; two-way on the GPU against the CPU | Exact; the CPU | 10⁻⁵ v_t; 10⁻⁵ relative; imbalance 10⁻⁴ (the GPU fluid's distributions are binary32), 10⁻⁴ of the momentum from the CPU | 1.2 × 10⁻⁷ of v_t; 6.5 × 10⁻⁶; imbalance 2.5 × 10⁻⁶, droplets equal to the CPU's to 10⁻⁷ and fluid to 2.6 × 10⁻⁶ |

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

__DEMVAL__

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
| Normal impact of two spheres; granular angle of repose | Hertz contact time ([Johnson 1985](../standards.md#dem-contact)) and restitution; measured angles ([ISO 4324:1977](../standards.md#angle-of-repose) procedure) (shipped, see [Granular material](#granular-material-65)) | 6.5 |
| Dam break | Surge front of [Martin and Moyce 1952](../standards.md#dam-break), FSV | 6.6 |
| Granular column collapse | Run-out scaling of [Lube et al. 2005](../standards.md#column-collapse) | 6.7 |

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
