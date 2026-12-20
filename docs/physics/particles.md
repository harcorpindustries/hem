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
| Breakdown and secondary emission | Ionisation avalanches and ion-induced electron emission at cathodes: gas breakdown ([Paschen 1889, Lieberman and Lichtenberg 2005](../standards.md#paschen)) | `src/pic/` | Planned (6.3) |
| Tracers and ballistic points | Massless points that follow a flow (streaklines, mixing, residence time); point masses under gravity | `src/particles/`, world module `lagrangian`, methods `tracer` and `ballistic` | Shipped (6.1) |
| Droplets and aerosols | Inertial particles with drag ([Stokes 1851, Schiller and Naumann 1933](../standards.md#stokes-drag)), gravity, buoyancy and evaporation, one- or two-way coupled to a fluid | `lagrangian`, method `droplet` | Planned (6.4) |
| Discrete elements | Grains with Hertz–Mindlin contacts, friction and rolling resistance ([Cundall and Strack 1979](../standards.md#dem)) | `lagrangian`, method `dem` | Planned (6.5) |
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

Each species (`species[]`) has a name, a method (`tracer` or `ballistic` so far), a material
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

Carrier and gravity fields are cell-centred and interpolated trilinearly between cell
centres, clamped to the grid at its faces. The module's `time_step` is fixed; it takes as many
steps as fit in each window of the world.

### World integration

The `lagrangian` module follows the module interface of [world.md](../world.md):

- **Publishes** cell fields: `number_density` (1/m^3), `mass_density` (kg/m^3),
  `volume_fraction` (1) and `velocity` (m/s, the mass-weighted mean), each the sum over the
  particles in the cell (nearest cell) divided by its volume. Later methods add
  `force_density` (N/m^3, the drag the particles put on a fluid) and `heat` (W/m^3).
- **Reads** `carrier_velocity` (m/s, three components) when a coupling feeds it (the `u` of
  any fluid solver; `lagrangian.setup` with `carrier_from` makes the coupling), and `gravity`
  (m/s^2) from the environment when `gravity` is `environment`.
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
  uniform gravity, potential energy `−g · Σ m x`. Later methods add the work of coupled
  forces and their losses (contacts, drag, damping).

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
  ([Salmon et al. 2011](../standards.md#philox)) with the counter (particle, step, block, 0) and
  the key (seed, "MCC1"); the second and third blocks are made only for the about `P` of the
  particles whose first number passes. The CPU keys by the particle's index in its store, which
  the solver keeps in the same order for every thread count, so a CPU run is the same for any
  number of threads (the energy totals are summed per thread and may differ in the last bits).
  The GPU keys by the particle's slot: a run without particles entering or leaving repeats bit
  for bit, but when particles are made or removed the GPU's free-slot order depends on thread
  timing, so two GPU runs then draw different samples of the same distributions. CPU and GPU
  results agree statistically (REQ-PIC-002, REQ-PIC-004).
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
  ([Phelps, unpublished](../standards.md#phelps-argon)), copied term by term (`src/pic/mcc_argon.c`):
  the electron elastic momentum-transfer cross-section Qmel (10⁻⁴ eV to 10 keV, with the
  Ramsauer minimum near 0.21 eV), the total excitation Qex (threshold 11.5 eV) and the
  ionisation Qion (threshold 15.8 eV), the set Phelps used in two-term Boltzmann calculations
  whose ionisation coefficients are within 15 % of Kruithof's measurements from 30 to 300 Td;
  and for Ar⁺ in argon the isotropic Qi = 21.6 / Erel^0.5 and backward (charge-transfer)
  Qb = 52 / Erel^0.08 / (1 + 0.08/Erel) / (1 + Erel/1000)^0.3 (10⁻²⁰ m², Erel the
  centre-of-mass energy, half the ion's energy against an atom at rest), Phelps's revision of
  the model of J. Appl. Phys. 76, 747 (1994). Elastic electron scattering is treated as
  isotropic with the momentum-transfer cross-section, the usual choice for swarm conditions.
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
| Unscattered fraction and energy relaxation at a constant collision frequency | Exact solutions (shipped) | 6.2 |
| Electron swarm in argon: drift velocity and mean energy against E/N | [Nakamura and Kurachi 1988](../standards.md#argon-swarm), FSV (shipped, 10 to 50 Td) | 6.2 |
| Paschen ([Paschen 1889, Lieberman and Lichtenberg 2005](../standards.md#paschen)) breakdown curve of argon | Townsend–Paschen curve and published measurements, FSV | 6.3 |
| Stokes settling ([Stokes 1851, Schiller and Naumann 1933](../standards.md#stokes-drag)) velocity and relaxation time | Exact solution; Schiller–Naumann correlation above Re 1 | 6.4 |
| Normal impact of two spheres; granular angle of repose | Hertz contact time and restitution; measured angles ([ISO 4324:1977](../standards.md#angle-of-repose) procedure) | 6.5 |
| Dam break | Surge front of [Martin and Moyce 1952](../standards.md#dam-break), FSV | 6.6 |
| Granular column collapse | Run-out scaling of [Lube et al. 2005](../standards.md#column-collapse) | 6.7 |

## Limits

- Particles are point samples: a particle smaller than the grid's cell sees the carrier fields
  interpolated at its centre, and does not resolve the flow around itself.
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
