# HEM plan: from EM simulator to a GPU multiphysics world engine

HEM today is a GPU 3D FDTD electromagnetic simulator with charged particles (PIC), photon
detectors, far field and RCS, S-parameters, a desktop app, a CLI, a C API and SDK, and an MCP
server. This plan takes it beyond electromagnetics: heat and thermodynamics, acoustics, air
and water flow, structures, particle methods, chemistry and a real-world environment layer,
all running on the GPU and coupled in one scene.

This is a living document: phases are delivered in order as pull requests, and each release
is recorded in [CHANGELOG.md](CHANGELOG.md).

## What "world engine" means here
1. **A multiphysics core**: one world, many physics modules (EM, heat, fluids, acoustics, structures, particles, chemistry…) on GPU grids, coupled to each other.
2. **An environment layer**: real terrain, buildings, atmosphere, weather, sun, oceans — so the engine can simulate a piece of the real world (weather changes the air's refractive index, which bends and ducts radio waves, so the environment matters for EM propagation).
3. **Any environment, any scale**: nothing about Earth is hard-coded. Gravity, atmosphere, surface, radiation, magnetic field, day length and terrain all come from an environment description, so a scene can be on Earth, Mars, the Moon, Titan, in orbit, in deep space, inside a vacuum chamber, or on a fully custom world. Scale runs from quantum states and atoms up to planets and orbits, through a set of solvers each valid in its own range, coupled across scales (Phase 8e and the multiscale framework in Phase 1).
4. **Two speeds of use**: *accurate* (validated engineering results) and *interactive* (coarser, real-time preview of the same scene). Same scene, same code, different resolution and tolerances.

Ground rules: pure C11 + wgpu-native + WGSL; every build and test runs on GitHub Actions; GitHub Flow, Conventional Commits, squash merges, SemVer; DESIGN.md kept in sync with the UI; every physics module is validated against analytical or published reference results before it ships.

**Rule: humans and agents edit everything.** Every option of every physics module, material, coupling, region, solver setting, output and view is editable both in the app (by people) and through the MCP server (by AI agents), in the same release. The MCP server is never a subset of the app or the C API. Each module describes its options once, in a declarative **option schema** (name, type, unit, range, default, description, which physics it belongs to); the app's editors, the MCP tools, the scene-format docs and validation are all generated from that one description, and a CI check fails if any scene key is missing from the app or from MCP.

---

## Phase 0 — GPU speed (in progress)

| # | Item | What | Done when |
|---|---|---|---|
| 0.1 | Dispatch fusion | Fold the one-thread `advance_step` and the source/probe passes into neighbouring kernels in `shaders/fdtd.wgsl` / `src/fdtd/fdtd_gpu.c` | Fewer dispatches per step, bit-identical results |
| 0.2 | DFT decimation | Frequency monitors accumulate every N steps; N from the excitation's real bandwidth (not just monitor frequencies, to avoid aliasing) with a safety margin; scene `"dft_decimation": "auto" \| N` | All validations inside existing tolerances; N=1 vs auto compared in CI |
| 0.3 | Shared-memory tiling | `update_h`/`update_e` load a tile + halo into workgroup memory; switch `HEM_GPU_TILING` | Kept on only if faster; bit-identical |
| 0.4 | Multi-GPU | Split the grid across several GPUs with deep halos (exchange every k steps); `--gpus`, `HEM_GPUS` | Bit-identical to one GPU in CI (two logical devices on lavapipe). Helps only on machines with >1 GPU |

Phase 0.4's domain decomposition is reused by every later module (it is the start of the scaling layer, Phase 9).

---

## Phase 1 — Multiphysics core (the foundation; no new physics yet)
Goal: turn "the FDTD solver" into "EM module #1 inside a world", with **no behaviour change** — every existing test must stay bit-identical.

### 1.1 World, regions, grids
- **World**: time, global units (SI), coordinate frame, list of regions, modules, couplings, outputs.
- **Region**: a box (later: any shape) with its own grid. Each module runs on its own region/grid because physics need different resolution (EM: λ/20; heat: millimetres to metres; fluid: boundary-layer driven).
- **Grid kinds** (added over time, one interface): uniform Cartesian (today) → graded/non-uniform Cartesian → block-structured AMR (Phase 9) → sparse bricks for huge mostly-empty worlds (Phase 9). Staggering (cell centre, faces, edges, nodes) is declared per field.

### 1.1b Scales, units and reference frames
- **Reference frames as a tree**: inertial/celestial frame → body-fixed frame (a planet or moon, rotating) → local surface frame (East-North-Up) → region → object. Every region and object lives in one frame; transforms are exact and time-dependent (orbits, rotation).
- **Positions in double precision on the CPU and relative to a local origin on the GPU** (floating origin), so a millimetre-scale part on a planet or a spacecraft in orbit keeps full f32 accuracy where the physics runs.
- **Per-module non-dimensionalisation**: each module chooses its own length/time/energy scales (Ångström and femtoseconds for atoms, metres and seconds for rooms, kilometres and hours for weather, astronomical units and days for orbits) so values stay well inside f32 range; conversion happens only at coupling and output.
- **Scale handoff (multiscale coupling)**: a finer-scale module produces parameters or fields for a coarser one and vice versa: quantum/atomistic → material properties (permittivity, conductivity, elastic constants, reaction rates) → continuum solvers → environment. Handoffs are explicit couplings with recorded provenance and validity ranges, never silent.

### 1.2 Field registry
- Every quantity is a named, typed field: `name`, unit, location (centre/face/edge/node), component count, owner module, GPU buffer, optional CPU mirror.
- Examples: `em.E`, `em.H`, `em.loss_density` (W/m³), `heat.T` (K), `fluid.u` (m/s), `fluid.p` (Pa), `fluid.rho`, `struct.u` (displacement), `species.Y[k]`.
- Modules declare what they **provide** and **require**; the world checks units and wires them at setup (clear error if something required is missing).

### 1.3 Module interface (internal C vtable first, public plugin SDK later)
`create / validate(scene) / setup(gpu) / stable_dt() / advance(t, dt) / provide(field) / accept(field) / checkpoint / restore / destroy`, plus info (memory, cost per step, fields). EM is wrapped first (`src/fdtd/*` behind `src/world/module_em.c`); PIC and photons stay inside EM.

### 1.4 Coupler and multi-rate scheduler (the hard part)
Physics run on wildly different time scales: EM steps are femto- to picoseconds; acoustics microseconds; fluids milliseconds; heat seconds to hours. They cannot all step together. Strategies, chosen per coupling:
- **Time-averaged one-way** (EM → heat): run EM to steady state, take the cycle-averaged loss density from the DFT (`½σ|E|² + ½ωε''|E|²`), feed it to heat as a source for seconds of simulated time.
- **Quasi-static iteration** (EM ⇄ heat): when temperature changes materials (ε(T), σ(T)) by more than a threshold, re-run EM to steady state with the new materials, then continue heat. Converges in a few loops for microwave heating, RF ablation, antenna self-heating.
- **Sub-cycling** (similar rates, e.g. fluid ⇄ acoustics, fluid ⇄ heat): the faster module takes n small steps per big step; exchange at the big step.
- **Implicit coupling** (stiff two-way, e.g. conjugate heat transfer fluid ⇄ solid): iterate the exchange within a step until the interface flux converges (Picard, later Aitken relaxation).
- **Field transfer between grids**: conservative (volume-weighted) for sources and fluxes so energy is conserved; trilinear for state values; mismatched staggering handled in one GPU transfer kernel library.
- **Energy bookkeeping**: every coupling reports energy sent and received per exchange; a world-level budget shows leaks (a built-in check, also used in tests).

### 1.5 Materials v2
- One material = property groups, each optional: **electromagnetic** (today's ε, μ, σ, poles), **thermal** (k, cp, ρ, emissivity, absorptivity, transmissivity), **fluid** (μ viscosity, equation of state, surface tension), **mechanical** (E, ν, α thermal expansion, yield, damping), **acoustic** (c, ρ, attenuation), **phase change** (melt/boil temperatures, latent heats), **chemical** (species, reactions).
- Any property can be a constant, a table vs temperature (piecewise linear), or later a function of other fields. GPU kernels read per-material tables; temperature-dependent properties are re-evaluated when T changes past a threshold.
- **Material library**: built-in common materials (air, water, copper, aluminium, steel, FR-4, glass, concrete, soil, tissue types…) with every value's source recorded; user libraries as JSON files; editor in the UI.
- API keeps `HemMaterial` (it has `reserved[8]` for 1.x) and adds a parallel `HemMaterialPhysics` so nothing breaks.

### 1.6 Scene format v2
- `schema_version: 2` adds `world`, `regions`, `physics` (one section per module), `couplings`, `materials` (v2), `outputs`. Version 1 files keep loading (upgraded internally to an EM-only world); EM-only scenes still save as v1 so older HEM versions open them.
- Same limits/validation discipline as today (`HEM_MAX_*`, non-finite rejected), per module and for total memory.

### 1.7 API v2 (additive, stays 1.x)
- Keep every `hem_solver_*` call (wrapped over the EM module).
- Add `hem_world_*`: create/destroy, step/run with progress, list modules and fields, `hem_field_read` (whole/slice/probe), per-module result calls through a generic named-results interface, checkpoint/restore, energy budget.
- Version 2.0.0 only if something truly must break; the plan avoids that.

### 1.8 Checkpoint / restart
Long multiphysics runs (hours) need it: every module serialises its GPU state; world writes one checkpoint file (chunked, compressed, checksummed, versioned); resume from CLI/GUI/MCP; also used for "branching" what-if runs.

### 1.9 Shared GPU numerics library (`src/numerics/`)
Needed by most later modules, built once and tested once:
- Reductions/scans (extend `src/fdtd/gpu_reduce.c`), radix sort (particles, binning), stream compaction.
- **Linear solvers on GPU**: Jacobi/Chebyshev smoothers, conjugate gradient, BiCGStab, **geometric multigrid** (Poisson for pressure, electrostatics, implicit heat). Matrix-free stencils.
- GPU FFT (3D, for spectral solvers, convolution, and fast Poisson on periodic boxes).
- Interpolation/transfer kernels, stencil helpers, random numbers (counter-based, deterministic).
- **Precision strategy**: f32 everywhere by default; store *deviations* where absolute values swamp increments (temperature as T − T₀, pressure as p − p₀, LBM distributions as f − f_eq(ρ₀)); compensated (Kahan) sums for long accumulations; optional double-float (two f32) for sensitive reductions; f16 storage as an optional speed mode where validated.

Exit criteria for Phase 1: all v1 tests bit-identical; a dummy second module (e.g. a "decay" field) couples to EM in a test; checkpoint/restore bit-identical; energy budget test.

---

## Phase 2 — Heat transfer & thermodynamics (first new physics)
### 2.1 Conduction
- ρ cp ∂T/∂t = ∇·(k∇T) + Q on a Cartesian grid, anisotropic k allowed, material interfaces with harmonic-mean conductivity.
- Time stepping: explicit (simple, small dt) **and** implicit (backward Euler / Crank–Nicolson with the GPU multigrid/CG) for the long time scales heat needs. Steady-state solve option.
- Boundary conditions: fixed T, fixed flux, convection h(T − T∞), radiation εσ(T⁴ − T∞⁴), symmetry, periodic, contact resistance between parts.
### 2.2 Sources and couplings
- EM → heat (absorbed power from Phase 1.4), PIC → heat (particles hitting walls deposit energy), volumetric/surface heat sources, later fluid ⇄ heat (Phase 4) and chemistry (Phase 8).
- Heat → EM: temperature-dependent ε, σ (quasi-static loop).
### 2.3 Radiation heat transfer
- Surface-to-surface with view factors (GPU ray-cast hemicube or Monte Carlo) for enclosures; participating media later via P1 approximation or discrete ordinates; solar load from the environment layer (Phase 7).
### 2.4 Phase change
- Enthalpy method (melting/solidification) with latent heat; mushy zone; later evaporation/condensation coupled to fluids.
### 2.5 Thermodynamics
- Equations of state: ideal gas, Peng–Robinson real gas, incompressible liquids, tabulated (water/steam tables from IAPWS formulations).
- Moist air & psychrometrics (humidity, dew point, latent loads) — needed by the atmosphere layer and HVAC-style scenes.
- Thermodynamic properties as functions for fluids & chemistry modules.
### 2.6 Validation
1D slab transient vs analytical (erfc), steady 3D conduction vs analytical, contact resistance, radiation between parallel plates/concentric spheres, Stefan problem for melting, microwave heating of a lossy slab (coupled EM→heat vs analytic absorbed power + heat equation), energy conservation to machine-level tolerance.

---

## Phase 3 — Acoustics (cheap win, reuses the FDTD machinery)
- Linear acoustics on a staggered pressure–velocity grid: the equations have the same shape as EM's Yee scheme, so the kernels, CPML, sources, probes, DFT monitors and far-field code are reused.
- Materials: c, ρ, attenuation (frequency-dependent via relaxation, same as EM poles); boundaries: rigid, soft, impedance (absorbers), CPML.
- Sources: monopoles, pistons, imported signals (WAV); outputs: SPL maps, impulse responses, room acoustics (RT60), auralisation (write WAV at a listener).
- Couplings: structure ⇄ acoustics (Phase 5), fluid → acoustics (aeroacoustics via Lighthill/FW-H source terms from Phase 4), heat → acoustics (c(T)).
- Validation: point source in free space vs analytic, rectangular room modes, plane-wave reflection from an impedance wall, Helmholtz resonator.

---

## Phase 4 — Fluids ("air", water and more)
### 4.1 Lattice Boltzmann (primary solver — best GPU fit)
- D3Q19 / D3Q27, cumulant or regularised collision for stability, local and explicit: the same voxel-grid style as FDTD, scales to billions of cells.
- Turbulence: LES (Smagorinsky, WALE) built into the collision.
- Boundaries: bounce-back walls, interpolated curved walls, velocity/pressure inlets/outlets, moving walls, periodic, wall functions for high Reynolds numbers.
- Thermal: coupled advection–diffusion for T (double-distribution or finite-difference), Boussinesq buoyancy for natural convection, conjugate heat transfer with solids (Phase 2).
- Multiphase/free surface: free-surface LBM (volume-of-fluid style) for water; Shan–Chen for simple multiphase.
### 4.2 Incompressible Navier–Stokes (finite volume on a MAC grid)
- Projection method with the GPU multigrid pressure solve. Better than LBM for low-Mach, low-speed, very viscous or long-time problems; second solver for cross-checking LBM.
### 4.3 Compressible flow
- Finite-volume Euler/Navier–Stokes with HLLC fluxes, MUSCL/WENO reconstruction, SSP Runge–Kutta: shocks, blasts, high-speed air, supersonic flow, nozzles. Uses the thermodynamics EOS (Phase 2.5).
### 4.4 Species and scalars
- Passive scalars (smoke, pollutants, humidity) advected by any fluid solver; diffusion; sources; feeds chemistry (Phase 8).
### 4.5 Couplings
Fluid ⇄ heat (conjugate), fluid → acoustics, fluid ⇄ structures (Phase 5, FSI), fluid ⇄ particles (drag on DEM/SPH/droplets), fluid → EM (plasma flows / ionised air refractive index, weather refractivity in Phase 7).
### 4.6 Validation
Poiseuille & Couette (analytic), lid-driven cavity (Ghia et al. 1982), flow past a cylinder (Strouhal ≈ 0.16–0.21 for Re 100–200, drag coefficient), natural convection in a square cavity (de Vahl Davis 1983), Rayleigh–Bénard onset (Ra ≈ 1708), Sod shock tube (compressible, exact Riemann solution), turbulent channel vs DNS data (Moser, Kim & Mansour) for LES, dam break (free surface) vs experiments.

---

## Phase 5 — Structural mechanics & bodies
- **Elastic waves** (elastodynamics) on a staggered velocity–stress grid — again Yee-like; seismic and ultrasonic waves, attenuation.
- **Statics & slow deformation**: voxel finite elements solved matrix-free with GPU CG/multigrid (works directly on the voxelised scene, no meshing).
- **Thermal stress**: temperature from Phase 2 → expansion → stress/deformation; deformation → geometry update for EM (antenna detuning when hot).
- **Rigid-body dynamics**: bodies with mass/inertia, contacts, joints; driven by fluid forces/pressure or EM forces (Lorentz/Maxwell stress).
- **Fluid–structure interaction** (later): immersed boundary with LBM.
- Nonlinear materials (plasticity), fracture: later, via MPM (Phase 6).
- Validation: cantilever deflection (beam theory), Lamb's problem, plate modes, thermal expansion of a bar, rigid pendulum/projectile.

---

## Phase 6 — Particle methods (beyond today's PIC)
- **PIC upgrades**: Monte Carlo collisions (electron–neutral, ion–neutral), ionisation/excitation → gas discharges and plasma breakdown; secondary emission; coupling to fluid neutral gas and heat.
- **DEM** granular (sand, powders) with GPU neighbour search (sorted cells); fluid drag.
- **SPH** for splashing liquids where grids struggle.
- **MPM** (material point method): snow, soil, fracture, large deformation.
- **Lagrangian tracers/droplets/aerosols** in fluids (sprays, pollution, rain).
- Shared: GPU sort/bin from Phase 1.9, deterministic RNG, one particle renderer.
- Validation: two-stream instability growth rate, Paschen breakdown curve, granular angle of repose, SPH dam break, MPM sand column collapse vs experiments, Stokes drag settling velocity.

---

## Phase 7 — The world/environment layer (any body, any environment)
### 7.0 Environment descriptions and celestial bodies
- An **environment** is data, editable in the app and via MCP like everything else, and saved in the scene or as a reusable preset file:
  - **Body**: mass (GM), radius/ellipsoid, rotation period and axis, gravity model (point mass, J2 oblateness, spherical-harmonic field from public models), surface gravity.
  - **Atmosphere**: none (vacuum) or composition by gas, temperature/pressure/density profiles vs altitude (tables or layered models), scale height, winds, dust/aerosols, clouds; refractive index and absorption derived from composition.
  - **Ionosphere/plasma environment**: electron density profiles (they bend and absorb radio waves), solar wind.
  - **Magnetic field**: none, dipole, or a spherical-harmonic model; crustal anomalies.
  - **Radiation and light**: host star spectrum and distance (solar flux), albedo, day/night cycle, eclipse, cosmic/particle radiation levels.
  - **Surface**: terrain from elevation models, regolith/soil/rock/ice/ocean materials with EM, thermal, mechanical and optical properties.
  - **Temperature and climate**: surface and subsurface temperature models, seasons.
- **Built-in presets** from public-domain data (NASA/USGS/ESA fact sheets and models, each value's source recorded): Earth, Moon, Mars, Venus, Mercury, Titan, Europa, Jupiter (atmosphere layers), the Sun (as a light and particle source), low Earth orbit, geostationary orbit, deep space, laboratory vacuum chamber, underwater. Users clone a preset and change anything, or build a world from scratch.
- Terrain data for other bodies (e.g. Mars and Moon laser-altimeter elevation models, which are public) loads through the same terrain path as Earth's.
- Every module reads gravity, ambient pressure/temperature/composition, radiation and fields from the environment instead of constants, so moving a scene from Earth to Mars changes buoyancy, heat transfer, radio propagation, dust transport and everything else consistently.
- Validation: preset values against their sources; hydrostatic atmospheres vs the profile tables; Mars/Moon surface temperature cycles vs published measurements; radio propagation through the Martian/Earth ionosphere vs published cases.


### 7.1 Geography
- Coordinate systems: WGS84 lat/lon/height ↔ local East-North-Up metres; map projections for display.
- **Terrain** from digital elevation models (GeoTIFF, SRTM/Copernicus DEM); **buildings** from footprints + heights (OpenStreetMap-derived or user files); land cover/ground materials (soil, water, vegetation, urban) with EM, thermal and acoustic properties.
- Tiled, level-of-detail storage so a city or a valley fits in GPU memory; streams tiles in.
### 7.2 Atmosphere & weather
- Standard atmosphere profiles; user profiles; import of weather model output (GRIB2/NetCDF) for temperature, pressure, humidity, wind.
- Derived: air density, refractivity N (ITU-R P.453), gas absorption (ITU-R P.676), rain attenuation (ITU-R P.838), clouds/fog (P.840).
- Optional local weather dynamics with the fluid module (boundary-layer winds over terrain, heat islands).
### 7.3 Sun, sky and surface energy
- Sun position from date/time/location; direct + diffuse solar radiation; surface energy balance (solar, longwave, convection, ground conduction) → realistic surface temperatures for heat and thermal imaging.
### 7.4 Ocean & water surfaces
- Sea-surface roughness spectra for radar clutter and scattering; later wave dynamics.
### 7.5 Propagation at world scale (EM over kilometres, where full FDTD is too big)
- **Parabolic equation** solver (split-step Fourier, GPU FFT) over terrain with refractivity profiles → ducting, diffraction.
- **Ray tracing / shooting-and-bouncing rays** over terrain & buildings (GPU BVH) for urban coverage, multipath, delay spread.
- **ITU-R empirical models** (P.452, P.526, P.1546, P.2108…) as fast baselines and cross-checks.
- **Hybrid**: FDTD near antennas/structures, PE or rays in the far region, with documented hand-off.
- Outputs: coverage maps, path loss, link budgets, interference, radar detection maps.
### 7.6 Validation
ITU reference cases for each implemented recommendation, PE vs analytic flat-earth two-ray and published ducting cases, ray tracing vs measured urban data sets where licensing allows, solar position vs NOAA algorithm.

---

## Phase 8 — Chemistry, combustion, reactions
- Species transport (Phase 4.4) + reaction kinetics (Arrhenius, stiff solvers on GPU per cell), mechanism import (simple text format; Cantera-compatible subset).
- Combustion: premixed/non-premixed flames, heat release into heat & fluid; fire spread in the world layer.
- Electrochemistry (batteries, electrolysis) and surface reactions as later packs.
- Validation: 1D laminar flame speed vs reference mechanisms, ignition delay, simple equilibrium vs NASA polynomials.

## Phase 8b — Further domains (packs, later; listed so nothing is forgotten)
- Low-frequency EM: electrostatics, magnetostatics, eddy currents/induction heating (quasi-static solvers on multigrid) — also gives PIC proper initial fields.
- Semiconductors: drift–diffusion (devices, solar cells), coupled to heat and EM.
- Bio-heat (Pennes equation) for medical RF/microwave.
- Molecular dynamics (simple pair potentials) as a particle pack — only if needed.
- Out of scope (stated honestly): production-scale quantum chemistry, reactor physics/neutronics, quark-level physics (lattice QCD), general relativity, full global climate models.

## Phase 8c — Gravity
- **World gravity setting** used by every module automatically: a constant vector by default; in the environment layer, real Earth gravity varying with latitude and height (normal gravity formula), optionally a geoid/gravity-anomaly grid.
- Where it acts: fluid buoyancy and hydrostatic pressure, free surfaces, the atmosphere's pressure and density profile, rigid bodies, DEM/SPH/MPM, droplets and tracers, charged particles (where it matters), structural self-weight.
- **Self-gravity** (Newtonian): mass density → gravitational potential with the GPU multigrid/FFT Poisson solver; used by fluids and particles for self-gravitating gas, dust and debris clouds.
- **Many-body orbital mechanics**: N-body with symplectic integrators (leapfrog/Yoshida), Barnes–Hut tree or particle-mesh on GPU for large N; orbits, tides, satellite paths that the environment layer can use (e.g. a satellite link moving overhead).
- Options in the option schema, editable in the app and via MCP like everything else.
- Validation: hydrostatic column (exact), Kepler orbits and energy/angular-momentum conservation over many orbits, two-body vs analytic, Plummer sphere equilibrium, projectile motion, buoyant plume vs similarity solutions.
- Out of scope: general relativity.

## Phase 8d — Optics
HEM already does wave optics through FDTD (double slit, nanoscale gold sphere, photon detectors). This phase adds the methods that scale to real optical systems:
- **Ray optics**: sequential and non-sequential GPU ray tracing through lenses, mirrors, prisms and arbitrary meshes; dispersion (Sellmeier/Cauchy, glass catalogues from public data), polarisation (Jones/Mueller), Fresnel losses, aberrations, spot diagrams, MTF, ray fans.
- **Physical optics**: Gaussian beam propagation, Fresnel/Fraunhofer diffraction and the angular-spectrum method (GPU FFT), beam propagation method (BPM) for waveguides, thin-film stacks (transfer-matrix coatings, filters, mirrors).
- **Guided optics**: fibre and waveguide mode solvers (finite-difference eigenmodes), coupling efficiency, dispersion.
- **Scattering and transport**: Monte Carlo light transport in scattering media (tissue, fog, clouds, paint), Mie scattering tables, volumetric absorption.
- **Imaging**: cameras and sensors (pixel size, quantum efficiency, noise) that turn the light at a detector into images; photometric/radiometric units.
- **Hybrid**: FDTD for wavelength-scale structures (gratings, metasurfaces, nanoparticles) handing off to rays or angular spectrum for the large-scale system.
- **Couplings**: optics → heat (laser heating, absorbed light as a source), heat → optics (thermo-optic index change, thermal lensing), optics → structures (radiation pressure), environment → optics (atmospheric refraction, sky/sun illumination).
- Options in the option schema, editable in the app and via MCP.
- Validation: thin-lens and thick-lens formulas, Snell/Fresnel, Airy disk and Gaussian beam waist vs analytic, grating orders, thin-film reflectance vs transfer-matrix references, step-index fibre modes vs analytic LP modes, Monte Carlo transport vs diffusion theory and published tissue benchmarks.

## Phase 8e — Quantum, atomic and subatomic scales
Each item is a module on the same core, coupled upward to continuum physics. Some are research-grade and will be labelled as such until validated.
- **Quantum states (wave mechanics)**: time-dependent and stationary Schrödinger equation on grids (split-operator FFT, Crank–Nicolson; eigenstates by Lanczos/LOBPCG on GPU) for wells, barriers, tunnelling, atoms in fields, quantum dots; spin; density matrices for open systems (Lindblad).
- **Light–matter at the quantum level**: two-level and multi-level atoms coupled to FDTD (Maxwell–Bloch), lasers and gain media, saturable absorbers; this extends today's EM directly.
- **Quantum information**: state-vector and density-matrix simulator for qubits on GPU (gates, noise channels, measurement), with pulses designed from EM simulations of the control hardware.
- **Electronic structure**: tight-binding first; then real-space Kohn–Sham density functional theory for small systems (molecules, unit cells) to compute band structures, permittivity and conductivity that feed EM and heat. Large-scale production quantum chemistry stays out of scope (it is a field of its own).
- **Atomistic**: classical molecular dynamics on GPU (Lennard-Jones, Coulomb with particle-mesh Ewald, embedded-atom metals, simple bonded force fields); thermostats/barostats; outputs thermal conductivity, viscosity, diffusion, elastic constants for the continuum modules.
- **Subatomic and high-energy particles**: relativistic charged-particle tracking (today's PIC pusher is relativistic) through fields over any distance; particle–matter interaction by Monte Carlo (stopping power from Bethe–Bloch, multiple scattering, ionisation, simple electromagnetic showers, radiation dose); radiation environments from Phase 7.0 (solar particles, cosmic rays, radiation belts) hitting spacecraft and surfaces.
- **Nuclear decay and activation** (simple): decay chains and heat from radioactive sources (e.g. radioisotope power sources), not reactor physics.
- Below that (quarks, lattice QCD) is out of reach on this design and is stated as such.
- Validation: particle in a box, harmonic oscillator and hydrogen levels (analytic), tunnelling coefficients, Rabi oscillations, standard quantum gates and circuits, tight-binding graphene bands, DFT total energies vs reference codes for small molecules, MD argon (Lennard-Jones) properties vs published data, stopping powers vs NIST tables.

---

## Phase 9 — Scale
- Multi-GPU for every module (built on Phase 0.4): domain decomposition, deep halos, load balancing.
- **Cluster / cloud**: MPI between machines (C, optional build), job runner that ships a scene + checkpoint, collects results.
- **AMR** (block-structured, octree bricks) so fine cells go only where needed; **sparse worlds** (only allocate occupied bricks).
- Out-of-core streaming for terrain tiles and huge output time series.
- Interactive mode: coarse grid + temporal upsampling for live preview, then the same scene at full accuracy.
- Performance regression tracking per module in the bench workflow; published cells/second per GPU type.

---

## Phase 10 — Geometry & meshing
- Keep voxel + conformal (today) for grids; add signed-distance-field geometry (CSG on SDFs, smooth booleans), cut-cell boundaries for fluids.
- Import: STL/OBJ (today), PLY, glTF; STEP/IGES (CAD) — pure-C options are limited, so: tessellate via an optional external converter process (kept outside the core), or a small STEP-tessellation subset; decision recorded per format.
- Terrain/buildings importers (Phase 7), point clouds (LiDAR) → surfaces.
- Parametric shapes and assemblies with transforms, instancing, motion paths (moving/rotating parts: fans, rotating radar dishes).

## Phase 11 — Data, I/O, results
- Time series for every field: VTI/VTU + PVD (ParaView), chunked HDF5-compatible container or own chunked format with compression (decision: avoid heavy deps; evaluate HDF5's C library licence/size).
- Results database per run: metadata, scene hash, version, timings, energy budget, all outputs — queryable from CLI/MCP.
- Ensembles & sweeps stored together; diff two runs.
- Exports: CSV, Touchstone (today), WAV (acoustics), GeoTIFF/KML (coverage maps), glTF (animated geometry), images/video (MP4 via an optional encoder, else PNG sequences).

## Phase 12 — Visualisation & UI/UX
- **Multi-field view**: any field from any module as slice, volume, isosurface; several fields overlaid (temperature volume + EM isosurface + flow streamlines).
- Vector fields: glyphs, streamlines/pathlines, line-integral convolution; particles for DEM/SPH/MPM/tracers; deformation shown magnified.
- Timeline replay for all modules (fixes today's gap where particles/volume show live state during replay).
- **World view**: terrain, buildings, sky/sun, map overlays, coverage maps draped on terrain, camera fly-through.
- **Physics setup UX**: physics picker on the start screen; one panel per module; a coupling graph (modules as boxes, couplings as arrows with their strategy); material library editor; region editor; run queue with per-module progress, dt, energy budget and stability warnings.
- Editors that are missing today: ports, plane waves, monitors (part of this phase's UI work).
- Keyboard focus/navigation for custom widgets (today's accessibility gap); Linux pinch if GLFW allows.
- DESIGN.md updated with every new panel/pattern; screenshots from CI for review on every UI PR.

## Phase 13 — Automation, scripting, optimisation
- CLI: `hem-cli run world.json`, per-module flags, sweeps, checkpoints, `--gpus`.
- **MCP (full parity, a rule)**: every option of every module, generated from the option schema, readable and writable by agents; tools to create/edit/delete every scene item, region, material and coupling; run/pause/step/checkpoint/restore; read any field, slice, probe, monitor or result; drive the views (camera, slice, volume settings) and export images; run sweeps, optimisations and validations; inspect the energy budget, logs and errors. Resources for the material library, the option schemas and the scene format. Same caps/locking/limits discipline as today; a CI check that nothing in the app or C API is missing from MCP.
- In-app agent link: same tools.
- Python bindings (ctypes/cffi over the C SDK, shipped as a wheel built in CI) and a small embedded scripting option for in-app automation (decision: Lua is pure C and tiny — recommended).
- **Optimisation & inverse design**: parameter sweeps, gradient-free optimisers (Nelder–Mead, CMA-ES), then **adjoint methods** (adjoint FDTD for EM inverse design, adjoint heat/flow) for gradient-based shape/topology optimisation.
- Uncertainty quantification: Monte Carlo/Latin hypercube over material and geometry tolerances.
- Plugin SDK: user modules (C + WGSL) loaded at runtime with the Phase 1.3 interface; sandbox rules documented.

## Phase 14 — Quality, safety, security
- **Validation suite per module** (listed in each phase) runs in CI on small grids; a nightly/weekly workflow runs larger validation and publishes a validation report (tables + plots) as an artifact; tolerances never loosened to make a test pass.
- Coupled-physics benchmarks (microwave heating, conjugate heat transfer, thermal stress of an antenna, aeroacoustic cylinder tone).
- Energy-conservation and determinism tests for every module; GPU-vs-CPU reference implementation for every kernel (small grids), as today.
- Sanitizers, TSan, cppcheck, clang-tidy, MSVC /analyze on all new code (as today); **fuzzing** of every parser (scene v2, GRIB/NetCDF/GeoTIFF readers, mesh importers, MCP JSON) in a CI fuzz job; size/count limits for all new inputs; untrusted data files never trusted.
- Licence review of every new dependency (THIRD_PARTY_NOTICES), SHA-256-pinned downloads as today; data-set licences (terrain, building, material data) recorded.
- Documentation per module: theory, numerics, limits, validation results, examples; `docs/` grows `physics/*.md`.

## Phase 15 — Releases & roadmap
SemVer stays 1.x as long as nothing breaks (everything here is additive).

| Release | Content |
|---|---|
| 1.5 | Phase 0 speed work |
| 1.6 | Phase 1 multiphysics core (EM inside a world, scene v2, checkpoints, numerics library) |
| 1.7 | Phase 2 heat & thermodynamics + EM→heat microwave heating |
| 1.8 | Phase 3 acoustics |
| 1.9–1.10 | Phase 4 fluids (LBM first, then incompressible FV, compressible) |
| 1.11 | Phase 5 structures |
| 1.12 | Phase 6 particle methods |
| 1.13–1.14 | Phase 7 world layer + world-scale propagation |
| next | Phase 7.0 environments and celestial bodies, Phase 8c gravity, Phase 8d optics, Phase 8e quantum/atomic/subatomic |
| later | Phases 8, 9–13 by priority; 2.0 only if a breaking change becomes unavoidable |

Each release: version bump PR, CHANGELOG, tag, all platforms built and packaged in CI, then checked on real hardware.

Size: Phase 0 is days; Phase 1 is the largest single structural change (weeks); each physics phase is weeks to months to reach *validated* quality. The order above puts the cheapest, most-reusable steps first (core → heat → acoustics reuse FDTD machinery) and the largest (fluids, world layer) after the numerics they depend on exist.

---

## Critical files (where the work lands)
- Existing, to be wrapped/reused: `src/fdtd/fdtd_gpu.c`, `src/fdtd/fdtd_setup.c`, `shaders/fdtd.wgsl`, `src/fdtd/gpu_reduce.c`, `shaders/reduce.wgsl`, `src/gpu/gpu_context.c`, `src/gpu/readback.c`, `src/platform/pool.c`, `src/scene/scene.c`, `src/scene/scene_json.c`, `include/hem/scene.h` (`HemMaterial.reserved`), `include/hem/solver.h`, `src/api/solver.c`, `src/io/out_vti.c`, `src/app/volume.c`, `src/app/view3d.c`, `src/mcp/tools_*.c`.
- New: `src/world/` (world, regions, registry, coupler, scheduler, checkpoint), `src/numerics/` (+ `shaders/numerics/*.wgsl`), one directory per module (`src/heat/`, `src/acoustics/`, `src/fluid/`, `src/struct/`, `src/particles/`, `src/env/`, `src/prop/`, `src/chem/`), `include/hem/world.h`, `docs/physics/*.md`, `examples/world/*.json`, `tests/validation/<module>/`.

## Verification (applies to every phase)
- All work on GitHub Actions: build on macOS arm64/x64, Windows, Linux gcc/clang; unit + GPU (lavapipe, WARP) + validation suites; sanitizers/TSan/static analysis; bench workflow for speed numbers.
- Phase 1 gate: every existing test bit-identical after the EM module wrap.
- Each physics phase gate: its validation list passes within stated tolerances, energy budget closes, GPU matches CPU reference, example scenes render correctly in CI screenshots (reviewed before merge).
- Each release: installed from the published packages, versions and signatures checked, behaviour confirmed on real hardware.
