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
| Droplets and aerosols | Inertial particles with drag ([Stokes 1851, Schiller and Naumann 1933](../standards.md#stokes-drag)), gravity, buoyancy and evaporation, one- or two-way coupled to a fluid | `lagrangian`, method `droplet` | Planned (6.4) |
| Discrete elements | Grains with Hertz–Mindlin contacts, friction and rolling resistance ([Cundall and Strack 1979](../standards.md#dem)) | `lagrangian`, method `dem` | Planned (6.5) |
| Smoothed particle hydrodynamics | Free-surface liquids as particles ([Monaghan 2005](../standards.md#sph)) | `lagrangian`, method `sph` | Planned (6.6) |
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
| method side arrays | radius and angular velocity (DEM ([Cundall and Strack 1979](../standards.md#dem))), density and pressure (SPH), deformation gradient, affine velocity matrix and plastic state (MPM), diameter and temperature (droplets) |

Each species (`species[]`) has a name, a method (`tracer`, `ballistic` or `mpm` so far), a material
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
  their limits: CFL on the bin grid, contact time for DEM, sound speed for SPH; the material
  point method's elastic wave limit is shipped).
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
| Plane sand column collapse, `a = 0.5`, 32 cells across | [Lube et al. 2005](../standards.md#column-collapse): `(L − L0)/L0 = 1.2 a` below the regime change, `H/L0 = a` (the top stays) | run-out 0.674 (+12.3 %), height 0.499 (−0.2 %) | 25 % |
| Plane sand column collapse, `a = 3`, 8 cells across | `(L − L0)/L0 = 1.9 a^(2/3)` above the regime change, `H/L0 = a^0.4` | run-out 4.003 (+1.3 %), height 1.308 (−15.7 %) | 25 % |
| Mass | Every point keeps its volume to the bit; none lost | exact | exact |
| GPU against CPU | The CPU reference | elastic column: centre of mass within 9.3e-4 of the largest sag; sand (`a = 2`, 0.6 s): same points and mass, mean position difference 8.0e-6 m, largest 1.8e-5 m (cell 2.5e-2 m), same front | 1 % of the sag; a tenth of a cell, half a cell at the front |
| Restart | The run that never stopped | bit for bit (CPU and GPU, side arrays included) | exact |

The 25 % band of the collapse is the scatter of the measurements the scaling laws fit across
materials (Lube et al. 2005 put the regime change near `a = 1.8` to 2.3; Lajeunesse et al. 2004
report the same exponents with other prefactors). The case: sand of 1600 kg/m³, `E` 0.25 MPa,
`ν` 0.3, friction angle 25° (the cone matched in triaxial compression), floor and back-wall
friction 0.5, a column 0.1 m wide in a slab one cell thick between frictionless slip faces
(plane flow), points two per cell along each axis, run until at rest.

The run-out of a rate-independent Drucker–Prager continuum depends on the grid, so the case is
defined on the grids above, and this grid study (same material, `E` 1 MPa unless noted) is part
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
tall columns the run-out leaves the band, and refining the grid lengthens run-outs. A
rate-dependent rheology (μ(I)) and a grid-independent regularisation are the known remedies
(planned). `unit.mpm` runs the two cases, the elastic column on 32 cells and the rest on every
pull request; `unit.mpm_full` runs the elastic column on 64 cells nightly.

### Limits

- Dense, explicit: the step follows the elastic wave, so stiff materials (steel, rock) need
  very small steps; soft, granular and snow-like materials suit it best.
- Sand is cohesionless and rate independent (no μ(I) rheology); like every rate-independent
  Drucker–Prager continuum its run-out depends on the grid (shear bands are a few cells wide),
  so the validation states the cells it was run on.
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
| Stokes settling ([Stokes 1851, Schiller and Naumann 1933](../standards.md#stokes-drag)) velocity and relaxation time | Exact solution; Schiller–Naumann correlation above Re 1 | 6.4 |
| Normal impact of two spheres; granular angle of repose | Hertz contact time and restitution; measured angles ([ISO 4324:1977](../standards.md#angle-of-repose) procedure) | 6.5 |
| Dam break | Surge front of [Martin and Moyce 1952](../standards.md#dam-break), FSV | 6.6 |
| Elastic column; granular column collapse | Exact period and static sag; run-out and height scaling of [Lube et al. 2005](../standards.md#column-collapse) (shipped, see the section above) | 6.7 |

## Limits

- Particles are point samples: a particle smaller than the grid's cell sees the carrier fields
  interpolated at its centre, and does not resolve the flow around itself.
- Positions are binary32 relative to the region's origin: the resolution is about 1e-7 of the
  region's size, which is ample for the grids HEM runs.
- The store holds at most 2^31 − 1 particles per module (32-bit indices); the practical limit
  is memory.
