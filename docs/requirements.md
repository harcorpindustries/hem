# Requirements and traceability

This page states HEM's requirements for what is built today, each with an ID, and traces each
one to its source in [PLAN.md](../PLAN.md) and to the tests that verify it. It follows the
procedure of ISO/IEC/IEEE 29148:2018 (requirements engineering): each requirement is a single
"shall" statement that can be verified, and says how it is verified. The draft third edition
(ISO/IEC/IEEE DIS 29148, 2026) is tracked, not adopted. Nobody certifies against the
standard, and HEM claims no certification.

`tools/check_traceability.py` runs in CI. It fails when a requirement has no verification,
when a test named here doesn't exist in `tests/CMakeLists.txt`, or when an ID is repeated.
The test approach is in [testing.md](testing.md).

## How to read the tables

- **ID**: `REQ-<area>-<number>`. IDs are never reused; a dropped requirement is struck
  through and kept.
- **Verification**: T (test), A (analysis), I (inspection), D (demonstration).
- **Tests**: CTest names (`*` matches any test with that prefix). A CI job is written as
  `ci:<job>`.
- **Source**: the PLAN.md phase or section the requirement comes from.

## Electromagnetics

| ID | Requirement | Source | Verification | Tests |
| --- | --- | --- | --- | --- |
| REQ-EM-001 | The FDTD solver shall reproduce the resonant frequencies of a closed cavity within the tolerance stated in its test. | Shipped (v1.0) | T | `validation.cavity.cpu`, `validation.cavity.gpu` |
| REQ-EM-002 | The CPML ([Roden and Gedney 2000](standards.md#cpml)) absorbing boundary shall reflect less than the level stated in its test at normal incidence. | Shipped (v1.0) | T | `validation.cpml.cpu`, `validation.absorber.cpu`, `validation.absorber.gpu` |
| REQ-EM-003 | Plane-wave reflection and transmission at a dielectric interface shall match the Fresnel equations. | Shipped | T | `validation.fresnel.cpu`, `validation.fresnel.gpu`, `unit.cli_run_fresnel_cpu` |
| REQ-EM-004 | Dispersive materials (Drude, Lorentz, Debye) shall match their analytic frequency response. | Shipped | T | `validation.dispersive.cpu`, `validation.dispersive.gpu` |
| REQ-EM-005 | Curved PEC surfaces shall use conformal cells so a sphere's resonances converge at first order or better. | Shipped | T | `validation.conformal.cpu`, `validation.conformal.gpu` |
| REQ-EM-006 | Thin wires and thin sheets shall be modelled without resolving their thickness. | Shipped | T | `validation.thinwire.cpu`, `validation.thinwire.gpu`, `validation.sheet.cpu`, `validation.sheet.gpu` |
| REQ-EM-007 | The near-to-far-field ([IEEE Std 145-2025](standards.md#far-field)) transform shall give the radiation pattern ([IEEE Std 145-2025](standards.md#antenna-terms)) of a dipole and the radar cross-section ([IEEE Std 686-2024](standards.md#rcs)) of a sphere within the tolerances stated in their tests. | Shipped | T | `validation.dipole.cpu`, `validation.dipole.gpu`, `validation.rcs.cpu`, `validation.rcs.gpu` |
| REQ-EM-008 | Lumped ports shall give S-parameters ([Kurokawa 1965](standards.md#s-parameters)) and write them as Touchstone ([Touchstone 2.1](standards.md#touchstone)) files. | Shipped | T | `validation.ports.cpu`, `validation.ports.gpu`, `unit.cli_sparams_cpu` |
| REQ-EM-009 | Decimated frequency-domain monitors shall equal full-rate monitors within round-off. | Phase 0 | T | `unit.dft_decim`, `validation.dft_decim.cpu`, `validation.dft_decim.gpu` |
| REQ-EM-010 | A grid split across several GPUs shall give the same fields as one device. | Phase 0 | T | `unit.decomp`, `gpu.multi`, `gpu.cli_multi` |

## Charged particles and photons

| ID | Requirement | Source | Verification | Tests |
| --- | --- | --- | --- | --- |
| REQ-PIC-001 | Particle-in-cell ([Birdsall and Langdon](standards.md#pic)) shall push charged particles in the fields and deposit their current back into the fields. | Shipped | T | `unit.pic`, `gpu.pic` |
| REQ-PIC-002 | The CPU (threaded) and GPU particle backends shall give the same totals for the same scene. | Phase 6 | T | `unit.pic_backends`, `unit.pic_threads` |
| REQ-PIC-004 | Charged particles shall collide with a background gas by the null-collision Monte Carlo method ([Vahedi and Surendra 1995](standards.md#mcc)) on the CPU and the GPU: elastic cooling at a constant collision frequency within 1 % of the exact law, every ionisation adding one electron and one ion (or counting them as dropped), and the kinetic, field, gas-heat and threshold energies summing to the starting energy within 0.1 %; with collisions on, the GPU's counts of each process shall agree with the CPU's within 5 standard deviations. | Phase 6 (6.2) | T | `unit.mcc`, `unit.pic_backends`, `gpu.pic` |
| REQ-PIC-005 | Electrons in argon with the built-in cross-sections shall drift at the measured swarm drift velocity within 12 % from 10 to 50 Td, with an FSV ([IEEE Std 1597.1-2022](standards.md#cem-validation)) global grade of Good or better. | Phase 6 (6.2) | T | `validation.argon_swarm.cpu` |
| REQ-PIC-006 | Charged particles that hit metal shall release secondary electrons by a constant yield, the energy-dependent Ar⁺ fits ([Phelps and Petrović 1999](standards.md#argon-see)) or the electron-impact yield ([Vaughan 1989](standards.md#vaughan)) on the CPU and the GPU: the released-to-impact ratio within 5 standard deviations of the yield, the Maxwellian-flux energy and cosine-law direction within 5 standard deviations, the count budget exact and the discrete Gauss law kept (10⁻³ CPU, 10⁻² GPU); the GPU's impacts and released electrons shall agree with the CPU's within 5 standard deviations. | Phase 6 (6.3) | T | `unit.see`, `unit.pic_backends`, `gpu.pic` |
| REQ-PIC-007 | With the built-in argon cross-sections and a constant cathode yield, the simulated breakdown voltage of argon between parallel plates shall follow the Townsend–Paschen curve ([Paschen 1889, Lieberman and Lichtenberg 2005](standards.md#paschen)) from the code's own Townsend coefficient and the measured curve ([Lisovskiy et al. 2000](standards.md#argon-paschen-data)) within the tolerances stated in the test, with an FSV ([IEEE Std 1597.1-2022](standards.md#cem-validation)) global grade of Good or better. | Phase 6 (6.3) | T | `validation.paschen.cpu` |
| REQ-PIC-003 | Photon detectors shall convert the field energy flux through them into photon counts. | Shipped | T | `unit.photons`, `gui.smoke_photons` |
| REQ-PART-001 | The particle module shall move a ballistic particle under constant gravity on the exact parabola and a tracer in solid-body rotation with second-order accuracy in the step, within the tolerances stated in its tests, on the CPU and on the GPU. | Phase 6 (6.1) | T | `unit.lagrangian`, `gpu.lagrangian` |
| REQ-PART-002 | The CPU and GPU particle backends shall sort the same keys into the same order bit for bit, make the same random numbers bit for bit, and give the same counts of particles injected, held, removed and dropped for the same scene. | Phase 6 (6.1) | T | `gpu.lagrangian` |
| REQ-PART-003 | A particle run restarted from a checkpoint shall continue bit for bit as the run that never stopped, its recorded frames included, and a damaged checkpoint shall be refused without changing the run. | Phase 6 (6.1), Phase 1.8 | T | `unit.lagrangian`, `gpu.lagrangian` |
| REQ-PART-004 | Every particle a module makes shall be accounted for: injected equals held plus removed plus dropped, and the deposited fields sum to the particles held. | Phase 6 (6.1) | T | `unit.lagrangian`, `unit.mcp_lagrangian` |
| REQ-PART-010 | A droplet settling from rest under Stokes drag ([Stokes 1851](standards.md#stokes-drag)) shall follow the exact velocity v_t (1 − exp(−t / τ)) and the exact height within the tolerances stated in its tests, for steps from below to above its relaxation time, on the CPU and on the GPU. | Phase 6 (6.4) | T | `unit.lagrangian`, `gpu.lagrangian` |
| REQ-PART-011 | A droplet under Schiller–Naumann drag ([Schiller and Naumann 1933](standards.md#stokes-drag)) shall reach the terminal velocity of the correlation solved exactly at particle Reynolds numbers from 10 to 100, within the tolerance stated in its test, and the GPU shall follow the CPU. | Phase 6 (6.4) | T | `unit.lagrangian`, `gpu.lagrangian` |
| REQ-PART-012 | With two-way coupling the droplets' drag shall act back on the fluid (lattice Boltzmann and projection solvers) so that the momentum of droplets and fluid together is conserved within the tolerance stated in its tests, on the CPU and on the GPU, and a two-way run restarted from a checkpoint shall continue bit for bit. | Phase 6 (6.4) | T | `unit.lagrangian`, `gpu.lagrangian` |
| REQ-PART-013 | Droplet options (method, drag law, carrier density and viscosity, the density and force couplings) shall be editable in the app, through MCP ([MCP 2026-07-28](standards.md#mcp)) and on the command line, and the reports shall give the drag on the carrier. | Phase 6 (6.4) | T | `unit.option_parity`, `unit.mcp_world`, `unit.mcp_lagrangian`, `unit.cli_droplets` |
| REQ-PART-014 | Two-way coupled droplets and fluid shall relax and settle as the exact two-phase solution at mass loadings from 0.1 to 100 and steps from below to far above the droplets' relaxation time, with the momentum of droplets and fluid conserved, within the tolerances stated in the tests, on the CPU and on the GPU, on the lattice Boltzmann and projection solvers. | Phase 6 (6.4) | T | `unit.lagrangian`, `gpu.lagrangian` |
| REQ-PART-015 | A dense spray in air, two-way coupled, shall run stably on the lattice Boltzmann and on the projection solver. | Phase 6 (6.4) | T | `unit.lagrangian`, `unit.cli_spray_air_lbm`, `unit.cli_spray_air_projection` |
| REQ-PART-030 | An elastic material point column on a fixed floor released under gravity shall oscillate with the exact period of a fixed-free bar within 1 % and about the exact static sag of its centre of mass within 3 %. | Phase 6 (6.7) | T | `unit.mpm` |
| REQ-PART-031 | A plane sand column (Drucker–Prager material points, [Sulsky et al. 1994](standards.md#mpm)) shall collapse to a run-out and final height within 25 % of the scaling laws of Lube et al. 2005 at an aspect ratio below and one above their regime change. | Phase 6 (6.7) | T | `unit.mpm` |
| REQ-PART-032 | Material points shall conserve mass exactly: every point keeps its volume to the bit and none is lost while the material flows. | Phase 6 (6.7) | T | `unit.mpm` |
| REQ-PART-033 | The material point grid transfers shall sum each node's particles in one fixed order without floating-point atomics, and the GPU shall follow the CPU reference within the bounds stated in its tests. | Phase 6 (6.7) | T | `gpu.lagrangian` |
| REQ-PART-034 | A material point run restarted from a checkpoint shall continue bit for bit as the run that never stopped, deformation gradients, affine matrices, volumes and plastic state included, on the CPU and on the GPU. | Phase 6 (6.7) | T | `unit.mpm`, `gpu.lagrangian` |
| REQ-PART-035 | The module's step with material points shall not exceed the stated fraction of a cell per crossing of the fastest elastic wave of its materials. | Phase 6 (6.7) | T | `unit.mpm` |
| REQ-PART-036 | Sand and snow material points shall yield (plastic strain above zero) and keep their deformation finite and their volume ratio positive. | Phase 6 (6.7) | T | `unit.mpm` |
| REQ-PART-037 | A lattice source shall place one point at the centre of each lattice cell filling its box, each with the lattice cell's volume. | Phase 6 (6.7) | T | `unit.mpm` |
| REQ-PART-038 | Every material point option shall be editable in the app and through MCP ([MCP 2026-07-28](standards.md#mcp)), and MCP shall report plastic strain, stress, pressure and the volume ratio of the material points. | Phase 6 (6.7) | T | `unit.option_parity`, `unit.mcp_world`, `unit.mcp_lagrangian` |
| REQ-PART-039 | The singular value decomposition of the plastic models shall reproduce the deformation gradient with proper rotations. | Phase 6 (6.7) | T | `unit.mpm` |
| REQ-PART-020 | The SPH ([Monaghan 2005](standards.md#sph)) method shall use the Wendland C2 kernel, whose integral over its support is 1 within 1e-3 in two and three dimensions and whose gradient matches the derivative of the kernel, and the Tait equation of state, zero at rest density. | Phase 6 (6.6) | T | `unit.lagrangian_sph` |
| REQ-PART-021 | A still SPH tank shall settle to the hydrostatic pressure rho0 g (H - z) within the tolerances stated in its test (rms and largest error over the liquid, the bottom row). | Phase 6 (6.6) | T | `unit.lagrangian_sph` |
| REQ-PART-022 | The SPH dam break ([Martin and Moyce 1952](standards.md#dam-break)) (n^2 = 2) shall follow the measured surge front within the band stated in its test, with the FSV ([IEEE Std 1597.1-2022](standards.md#cem-validation)) global difference measure (IEEE Std 1597.1) graded good or better, and stay behind Ritter's dry-bed front. | Phase 6 (6.6) | T | `unit.lagrangian_sph` |
| REQ-PART-023 | An SPH run shall conserve mass exactly: every particle kept (none removed or dropped inside a closed tank) and the mass held equal to the mass at the start, bit for bit. | Phase 6 (6.6) | T | `unit.lagrangian_sph`, `gpu.lagrangian`, `unit.mcp_lagrangian` |
| REQ-PART-024 | The GPU SPH step shall follow the CPU reference: the same counts and mass, and positions, densities and pressures within the tolerances stated in its test. | Phase 6 (6.6) | T | `gpu.lagrangian` |
| REQ-PART-025 | An SPH run restarted from a checkpoint shall continue bit for bit as the run that never stopped, densities, pressures and frames included, on the CPU and the GPU; checkpoints from before SPH still load. | Phase 6 (6.6), Phase 1.8 | T | `unit.lagrangian_sph`, `gpu.lagrangian` |
| REQ-PART-026 | The SPH step shall respect the acoustic limit C h / c0 and the force limit 0.25 sqrt(h / g): the module's time_step is split into equal sub-steps within them, and the report gives the sub-step, the Mach number and the density error. | Phase 6 (6.6) | T | `unit.lagrangian_sph`, `unit.mcp_lagrangian` |
| REQ-PART-027 | A lattice source of an SPH species shall fill its box at the start with particles on a regular lattice at its spacing (the module's sph_spacing on an axis given none; one layer on min of a flat axis), at rest at the hydrostatic density under gravity. | Phase 6 (6.6) | T | `unit.lagrangian_sph` |
| REQ-PART-028 | The module shall refuse SPH set-ups it cannot run: neighbour bins smaller than the kernel's reach 2 h, two dimensions on a region more than one cell deep, a lattice fed at a rate, no sound speed to estimate. | Phase 6 (6.6) | T | `unit.lagrangian_sph` |
| REQ-PART-029 | Every SPH option shall be editable in the app and through MCP ([MCP 2026-07-28](standards.md#mcp)) (option schema parity), the CLI shall take it, MCP shall report the SPH state and each particle's density and pressure, and the app shall colour particles by pressure. | Phase 6 (6.6) | T | `unit.option_parity`, `unit.mcp_world`, `unit.mcp_lagrangian`, `unit.cli_lagrangian_sph` |
| REQ-PART-040 | A normal impact of two grains, and of a grain against a wall, shall rebound with the restitution asked for within 1 % and, elastic, last Johnson's Hertz contact time ([Johnson 1985](standards.md#dem-contact)) within 1 % (damped: the dimensionless impact's duration), on the CPU and on the GPU. | Phase 6 (6.5) | T | `unit.dem`, `gpu.lagrangian` |
| REQ-PART-041 | A grain on an incline shall roll without slipping at 5/7 g sin θ when the friction allows, slide at g (sin θ − μ cos θ) when it does not, stay at rest while tan θ is below the rolling friction and roll at 5/7 g (sin θ − μ_r cos θ) past it, within the tolerances stated in its tests. | Phase 6 (6.5) | T | `unit.dem` |
| REQ-PART-042 | Glass beads poured through a funnel onto a base of fixed diameter shall stand at the measured angle of repose of glass beads ([Elekes and Parteli 2021](standards.md#repose-glass-beads)), measured from the cone's height and base diameter as [ISO 4324:1977](standards.md#angle-of-repose) does, within the band stated in its test. | Phase 6 (6.5) | T | `nightly.dem_pile`, `unit.dem` |
| REQ-PART-043 | The grains' energy budget (kinetic, rotational, potential, elastic, losses to damping and to friction, the drag's work) shall close within 1 % of the energy lost, elastic frictionless grains shall keep their energy within 0.1 %, and grains in a periodic box shall keep their momentum to rounding, on the CPU and (the budget) on the GPU. | Phase 6 (6.5) | T | `unit.dem`, `gpu.lagrangian` |
| REQ-PART-044 | The GPU shall gather each grain's contact forces over its sorted neighbours with no atomics and follow the CPU grain by grain within the tolerance stated in its test; a grain run restarted from a checkpoint shall continue bit for bit, on the CPU and on the GPU. | Phase 6 (6.5) | T | `unit.dem`, `gpu.lagrangian` |
| REQ-PART-045 | A module with grains shall refuse cells narrower than its largest grain (size spread included), a periodic axis of fewer than 3 cells, a grain weight other than 1, a restitution no contact can reach and a ground disc without a radius, with a message that names the cause. | Phase 6 (6.5) | T | `unit.dem` |
| REQ-PART-046 | A grain settling in still water shall reach the terminal velocity of its drag law (gravity less buoyancy) within 0.5 %, and grains two-way coupled to a fluid shall keep the momentum of grains and fluid together within 10⁻⁵. | Phase 6 (6.5) | T | `unit.dem` |
| REQ-PART-047 | The grains' options (species material, size spread, ground, wall material, sub-step limits) shall be editable in the app, through MCP ([MCP 2026-07-28](standards.md#mcp)) and on the command line, and the reports shall give the contacts, coordination number and energy budget. | Phase 6 (6.5) | T | `unit.option_parity`, `unit.mcp_world`, `unit.mcp_lagrangian`, `unit.cli_dem` |
| REQ-PART-048 | The sub-step of a module with grains shall be at most the configured fractions of the shortest Hertz contact time and of the smallest grain's Rayleigh time ([Johnson 1985](standards.md#dem-contact)). | Phase 6 (6.5) | T | `unit.dem` |
| REQ-PART-049 | Particle checkpoints of earlier versions (1 to 3) shall still load into modules without grains and continue. | Phase 6 (6.5), Phase 1.8 | T | `unit.dem` |

## Heat, acoustics, structures and thermodynamics

| ID | Requirement | Source | Verification | Tests |
| --- | --- | --- | --- | --- |
| REQ-HEAT-001 | Heat conduction shall match the analytic erfc slab and steady 3D solutions. | Phase 2.1, 2.6 | T | `unit.heat`, `gpu.heat` |
| REQ-HEAT-002 | The heat module's energy budget shall close within the tolerance stated in its test. | Phase 2.6 | T | `unit.heat` |
| REQ-HEAT-003 | Radiation exchange and phase change shall run on the GPU and agree with the CPU reference. | Phase 2.3, 2.4 | T | `gpu.heat`, `gpu.heat_full` |
| REQ-HEAT-004 | Electromagnetic losses shall heat materials, and temperature-dependent materials shall feed back into the field solution. | Phase 2.2 | T | `unit.heat_em` |
| REQ-AC-001 | Linear acoustics shall reproduce the modes of a rigid room and a Helmholtz resonator. | Phase 3 | T | `unit.acoustics`, `gpu.acoustics` |
| REQ-AC-002 | Room-acoustic parameters shall be computed from impulse responses following the procedure of ISO 3382-1. | Phase 3 | T | `unit.acoustics_room` |
| REQ-ST-001 | Elastic waves shall reproduce Lamb's problem ([Lamb 1904](standards.md#lamb-problem)), the surface motion of a half-space under a point force, within the tolerance stated in its test, on the CPU and on the GPU. | Phase 5 | T | `unit.struct_wave`, `gpu.struct` |
| REQ-ST-002 | Material damping shall hold a constant quality factor ([Emmerich and Korn 1987](standards.md#constant-q)) over its frequency band, and elastic waves shall attenuate as the fitted solid predicts, within the tolerances stated in the test. | Phase 5 | T | `unit.struct_wave` |
| REQ-ST-003 | The structures module's energy budget shall close (stored = put in − lost) within the tolerance stated in its test, and a run restored from a checkpoint shall continue bit for bit. | Phase 5 | T | `unit.struct_wave`, `gpu.struct` |
| REQ-ST-004 | Static deformation by voxel finite elements shall match beam theory for a cantilever and the exact solutions of uniaxial stress and self-weight within the tolerances stated in the test, on the CPU and on the GPU. | Phase 5 | T | `unit.struct_static`, `gpu.struct` |
| REQ-ST-005 | Temperature from the heat module shall reach the structures module through a coupling as thermal expansion: a bar's free elongation and held stress, and a heated cantilever's bending, within the tolerances stated in the test, with the energy bookkeeping closed. | Phase 5 | T | `unit.struct_static` |
| REQ-ST-006 | Modal analysis shall reproduce the natural frequencies of a clamped plate and the rigid-body modes of a free body within the tolerances stated in the test. | Phase 5 | T | `unit.struct_static` |
| REQ-ST-007 | The app shall show the structures module's results on a plane of cells (the displacement and its components, the von Mises stress, the stress components and the yield ratio) on the deformed shape with a magnification, with the module's report and, for a modal analysis, its natural frequencies and a choice of the mode shown that is an undoable edit of the scene; every setting shall be usable through the accessibility tree and over [MCP 2026-07-28](standards.md#mcp). | Phase 5, DESIGN.md, docs/mcp.md | T | `unit.struct_view`, `gui.smoke_struct`, `gui.smoke_struct_modes_narrow`, `gui.a11y_struct`, `gui.agent_struct` |
| REQ-RB-001 | Rigid-body mass, centre of mass and inertia shall be exact for boxes, spheres and cylinders of uniform density, exact for the voxel set of an object summed over the region's cells, and within the tolerance stated in the test of the exact values for a sphere twelve cells in radius. | Phase 5 | T | `unit.rigid` |
| REQ-RB-002 | A projectile without drag shall follow the exact parabola to round-off, with standard gravity and with the environment's gravity, and keep its energy. | Phase 5 | T | `unit.rigid` |
| REQ-RB-003 | A rigid pendulum on a hinge or a ball joint shall swing with the small-amplitude period 2 pi sqrt(I / (m g d)) and the large-amplitude period from the [complete elliptic integral](standards.md#elliptic-integrals), keep its energy and hold its joint, and a double pendulum shall keep its energy and joints, within the tolerances stated in the test. | Phase 5 | T | `unit.rigid` |
| REQ-RB-004 | A free rigid body shall keep its angular momentum and energy within the tolerances stated in the test, precess as a symmetric top at (I3 − I1) / I1 w3, turn over when spun about its intermediate axis ([Dzhanibekov](standards.md#tennis-racket)) and stay when spun about the others. | Phase 5 | T | `unit.rigid` |
| REQ-RB-005 | Contacts shall reproduce bounce heights e^2n h on the ground and on a body for a [coefficient of restitution](standards.md#rigid-contact) e, the stopping distance v^2 / (2 mu g) of Coulomb friction, a stack at rest, and the exact outcome of colliding spheres with momentum kept, within the tolerances stated in the test. | Phase 5 | T | `unit.rigid` |
| REQ-RB-006 | A force density coupled from another module shall act on each body as the force and torque it sums to over the body's cells, and its work shall enter the energy budget, which closes (stored = start + work in − lost) within the tolerance stated in the test. | Phase 5 | T | `unit.rigid` |
| REQ-RB-007 | Rigid-body runs shall be deterministic, and a run restored from a checkpoint shall continue bit for bit. | Phase 5 | T | `unit.rigid` |
| REQ-TH-001 | Water and steam properties shall match the IAPWS verification values for the regions implemented. | Phase 2.5 | T | `unit.thermo` |

## Fluids

| ID | Requirement | Source | Verification | Tests |
| --- | --- | --- | --- | --- |
| REQ-FLD-001 | The incompressible projection solver shall match plane Poiseuille and Couette flow, the lid-driven cavity of Ghia et al. (1982) and flow past a cylinder at Re 100 within the tolerances stated in its tests. | Phase 4.2, 4.6 | T | `unit.fluid_proj`, `unit.fluid_proj_heat`, `unit.fluid_proj_cylinder` |
| REQ-FLD-002 | The projection solver shall carry heat with Boussinesq buoyancy and passive scalars, conserve them to round-off, and match natural convection in a square cavity of de Vahl Davis (1983) and conjugate heat transfer with a heat module within the tolerances stated in its tests. | Phase 4.2, 4.4, 4.5, 4.6 | T | `unit.fluid_proj_heat`, `unit.fluid_proj_convection` |
| REQ-FLD-004 | The projection solver shall run on the GPU with the shared numerics' multigrid-preconditioned pressure solve and agree with its CPU reference, and that solve with its CPU reference, within the tolerances stated in their tests. | Phase 1.9, 4.2 | T | `gpu.fluid_proj`, `gpu.fluid_proj_full`, `gpu.numerics`, `unit.numerics` |
| REQ-FLD-005 | The compressible solver shall match the exact solution of Sod's shock tube ([Toro 2009](standards.md#compressible-flow)), reach its schemes' observed orders on a smooth wave, carry sound at the thermodynamics library's speed and match compressible Couette flow, within the tolerances stated in its tests. | Phase 4.3, 4.6 | T | `unit.fluid_comp` |
| REQ-FLD-006 | The compressible solver shall conserve mass and energy (and momentum without walls) to round-off, restart from a checkpoint bit for bit, and on the GPU agree with its CPU reference within the tolerances stated in its tests. | Phase 4.3, 1.8 | T | `unit.fluid_comp`, `gpu.fluid_comp`, `unit.cli_fluid_shock_tube`, `unit.cli_fluid_blast` |
| REQ-FLD-003 | Each fluid region shall choose its own solver, and the projection and lattice Boltzmann solvers shall agree on the same problem within the cross-check tolerances stated in their tests. | Phase 4.2, 4.6 | T | `unit.fluid_proj`, `unit.fluid_proj_convection`, `unit.cli_fluid_two_solvers` |

## World runtime and document

| ID | Requirement | Source | Verification | Tests |
| --- | --- | --- | --- | --- |
| REQ-WLD-001 | The world runtime shall couple modules only through named fields with units, and refuse a coupling whose units do not match. | Phase 1.2, 1.4 | T | `unit.world`, `unit.world_options` |
| REQ-WLD-002 | A run restarted from a checkpoint shall continue exactly as the uninterrupted run. | Phase 1.8 | T | `unit.checkpoint`, `unit.cli_world_resume` |
| REQ-WLD-003 | Reference frames shall place objects consistently for every module. | Phase 1.1b | T | `unit.frames` |
| REQ-WLD-004 | A scene scaled from millimetre to 10 nm cells, with frequencies scaled to match, shall give the same probe signals step for step. | Phase 1.1b | T | `unit.scale`, `gui.smoke_nano` |
| REQ-WLD-005 | Every field a built-in module publishes or needs shall name one quantity of the field catalogue, with the same unit dimensions and components, and a coupling end may name the quantity instead of the module's own field. | Phase 1.2 | T | `unit.field_catalogue` |
| REQ-WLD-006 | Where two modules that are on share an object and one publishes a heat source the other reads, the world shall wire that coupling unless it was set aside; couplings whose importance depends on size shall be proposed with an estimate and applied only on a yes; an interaction that needs a module that is off shall only be suggested; the app and MCP ([MCP 2026-07-28](standards.md#mcp)) shall give the same advice and apply it as one undo step. | Phase 1.4 | T | `unit.coupling_advice` |
| REQ-WLD-007 | The world's energy budget shall report every coupling with what it carries and every module's energy with the part that came from and went to couplings, and close within 1e-6 of the energy moved across a cross-domain world. | Phase 1.4 | T | `unit.energy_budget` |
| REQ-WLD-008 | Every module shall state its assumptions, validity limits, standards and validation evidence, and HEM shall warn, with the limit, the value and the higher-fidelity alternative, when a scene or a world leaves a checked limit, in the app and through MCP ([MCP 2026-07-28](standards.md#mcp)). | Phase 1.4 | T | `unit.validity` |
| REQ-DOC-001 | Every edit shall be an operator that either succeeds completely or changes nothing. | Phase C0 | T | `unit.doc`, `unit.entity` |
| REQ-DOC-002 | Undo shall restore the document exactly as it was before the edit, and a batch shall undo as one step. | Phase C0 | T | `unit.history`, `unit.doc` |
| REQ-DOC-003 | Removing or renaming an entity shall update or remove everything that refers to it. | Phase C0 | T | `unit.entity` |

## Design (CAD)

| ID | Requirement | Source | Verification | Tests |
| --- | --- | --- | --- | --- |
| REQ-CAD-001 | Variables, datums, sketches and every sketch entity and constraint shall have an immutable id, references between them shall be stored by id, and renaming a variable shall rename it in every expression that uses it. | Phase C1.5 | T | `unit.cad_doc`, `unit.doc_ids` |
| REQ-CAD-002 | Every design operator shall leave the document solved and undo exactly as one step (a batch too); a change of a variable shall solve again exactly the sketches that use it. | Phase C1.5 | T | `unit.cad_doc` |
| REQ-CAD-003 | A sketch whose constraints conflict shall be kept with its solve report naming the conflicting constraints, and its geometry shall stay as it was. | Phase C1.5, C1.4 | T | `unit.cad_doc`, `unit.cad_solver` |
| REQ-CAD-004 | The loader shall refuse design sections with a bad id, name, kind, reference, expression, dimension or cycle, with a message naming the item. | Phase C1.5 | T | `unit.cad_doc` |
| REQ-CAD-005 | A document without design sections shall be written exactly as before (schema_version 1 or 2); one with them as schema_version 3, in scene files and `.hem` projects alike. | Phase C1.5 | T | `unit.cad_doc`, `unit.doc_ids` |
| REQ-CAD-006 | Every design option and operator shall be editable in the app and through [MCP 2026-07-28](standards.md#mcp) alike. | Phase C1.5, C1.7 | T | `unit.option_parity`, `unit.operator_parity` |
| REQ-CAD-007 | The Sketch view shall let a sketch be drawn, constrained to fully defined, a conflict shown in words and undone, with the pointer and through the UI tree alike. | Phase C1.7 | T | `gui.sketcher`, `gui.agent_sketcher_*` |

## Project files

| ID | Requirement | Source | Verification | Tests |
| --- | --- | --- | --- | --- |
| REQ-PRJ-001 | The `.hem` container shall store every chunk losslessly, compressed with Zstandard ([RFC 8878](standards.md#zstd)) and checked by its SHA-256 digest ([FIPS 180-4](standards.md#sha2)), and read back exactly the bytes and binary32 ([IEEE 754-2019](standards.md#ieee-754)) values written. | Phase 11b | T | `unit.hemfile` |
| REQ-PRJ-002 | The reader shall treat every file as untrusted: it shall apply the stated size and count limits before allocating, refuse a damaged, truncated, overlapping or non-finite chunk with a message, and never return data other than what was written. | Phase 11b, Phase 14 | T | `unit.hemfile`, `fuzz.hemfile` |
| REQ-PRJ-003 | Every later HEM shall open a file of an earlier format version, and a file that needs a newer HEM shall be refused with the format version it needs and the HEM that wrote it. | Phase 11b | T | `unit.hemfile` |
| REQ-PRJ-004 | Saving shall never leave a damaged file at the target path: the file shall be written beside it, flushed to the disk, read back and checked, and only then renamed over it. | Phase 11b, Phase 12d | T | `unit.hemfile` |
| REQ-PRJ-005 | A project shall hold the scene with its materials, the view settings and the workspace layout, and reopen with each of them as saved; settings or a layout that do not pass their option sets shall be left out with a warning while the scene still opens. | Phase 11b | T | `unit.project`, `unit.project_app` |
| REQ-PRJ-007 | A run saved in a project and resumed shall continue bit for bit as a run that never stopped, for the electromagnetic solver (with dispersive materials, plane waves, ports, monitors and charged particles) on the CPU and the GPU, and for every world module. | Phase 11b, Phase 1.8 | T | `unit.resume`, `gpu.resume`, `unit.cli_resume`, `unit.project`, `gui.project_open`, `gui.project_resume` |
| REQ-PRJ-008 | A resume shall be refused, with the reason and with nothing changed, when the scene differs from the one the run was saved from, when the run was saved on another backend, or when any part does not fit the scene. | Phase 11b | T | `unit.resume`, `unit.cli_resume` |
| REQ-PRJ-009 | A project shall keep the run's recording (the recorded plane's frames and every probe) so a finished run replays without running again, in the app, through `hem-cli` and through MCP ([MCP 2026-07-28](standards.md#mcp)). | Phase 11b | T | `unit.project`, `unit.cli_export_recording`, `gui.project_replay` |
| REQ-PRJ-010 | Recordings shall be exact by default; with an error bound, every recorded value shall be within it, the bound shall be stored with the data and shown with every view and export of it, and it shall never apply to the run's state or the probes. | Phase 11b | T | `unit.hemfile`, `unit.project`, `unit.cli_export_recording` |
| REQ-PRJ-011 | The app shall autosave unsaved work and its run at a chosen interval, apart from the user's files, and after a session that did not close offer to recover it as unsaved work belonging to its file; a running session's autosave shall never be offered to another. `hem-cli` shall autosave a running project at a chosen interval. | Phase 11b, Phase 12d | T | `unit.recovery`, `unit.cli_resume`, `gui.project_recovery`, `gui.settings_projects` |
| REQ-PRJ-012 | The welcome screen shall list recent projects with the state of their run (not run, paused with its progress, done, failed) read from their manifests alone, and offer one-click Resume, Replay and Open where the project allows it, each named for screen readers; MCP ([MCP 2026-07-28](standards.md#mcp)) shall list the same and offer the same actions. | Phase 11b, Phase 12b | T, I | `unit.project`, `gui.smoke_start_narrow`, `gui.recent_projects`, `gui.recent_projects_narrow` |
| REQ-PRJ-014 | `hem-cli` runs and the MCP server's run jobs shall record a field plane into the project they save, as the app does, compressing each frame on a worker thread while the run goes on, exactly or within error bounds that are never the default. | Phase 11b | T | `unit.cli_record`, `unit.project`, `gui.project_replay` |
| REQ-PRJ-015 | Before a run, the app shall show what the recording will take: frames, plane size, GPU memory and about the size saved. | Phase 11b | T, I | `gui.recording_budget` |
| REQ-PRJ-013 | A project shall embed the mesh files its scene names unless asked to refer to them by path, open on a machine without those files, and keep the same scene digest there so its run can resume. | Phase 11b | T | `unit.project` |
| REQ-PRJ-006 | Saving and opening a project shall be available in the app, in `hem-cli` and through MCP ([MCP 2026-07-28](standards.md#mcp)) with the same parameters, taken from one option set per action; scene `.json` files shall still open and export. | Phase 11b, UI/MCP parity rule | T | `unit.project`, `unit.project_app`, `unit.cli_project` |

## Scene format and option schema

| ID | Requirement | Source | Verification | Tests |
| --- | --- | --- | --- | --- |
| REQ-SCN-001 | The loader shall accept every shipped example and refuse a document with a dangling reference, with a message naming it. | Phase 1.6 | T | `unit.scene`, `unit.scene_v2`, `unit.robust` |
| REQ-SCN-002 | Scene schema version 1 shall only grow within 1.x: a scene valid in an earlier 1.x release shall load. | Shipped | T | `unit.scene` |
| REQ-SCN-003 | Pre-run checks shall report problems in a scene before it runs. | Shipped | T | `unit.checks`, `gui.smoke_checks` |
| REQ-OPT-001 | Every option shall be editable in the app and through MCP ([MCP 2026-07-28](standards.md#mcp)), and both shall change the scene in the same way. | UI/MCP parity rule | T | `unit.option_parity` |
| REQ-OPT-002 | Every option shall state its type, SI unit ([SI Brochure 9th ed.](standards.md#si-units)), range and default. | Phase 1.5 | T | `unit.options` |

## Interfaces

| ID | Requirement | Source | Verification | Tests |
| --- | --- | --- | --- | --- |
| REQ-API-001 | The shared library shall export exactly the functions declared `HEM_API`. | Phase 1.7 | T | `unit.api`, `ci:build` |
| REQ-API-002 | Public struct layouts shall not change within 1.x. | Phase 1.7 | T | `unit.abi` |
| REQ-CLI-001 | `hem-cli` shall run a scene headless and write the requested outputs, with a non-zero exit code on failure. | Shipped | T | `unit.cli_run_cpu`, `gpu.cli_run*`, `unit.cli_particles`, `unit.cli_struct`, `unit.cli_struct_static` |
| REQ-CLI-002 | `hem-cli` shall refuse a run it cannot do with a message, not a crash. | Shipped | T | `unit.cli_world_refused`, `unit.cli_acoustics_refused`, `unit.cli_struct_refused` |
| REQ-MCP-001 | The MCP server shall expose every scene, run and result operation the app offers. | UI/MCP parity rule | T | `unit.mcp`, `unit.mcp_world`, `unit.mcp_acoustics`, `unit.mcp_struct`, `unit.mcp_doc`, `unit.option_parity` |
| REQ-MCP-002 | Safety limits on the MCP server shall be configurable, and paging shall return every item. | Phase 13 | T | `unit.mcp_limits` |
| REQ-MCP-003 | The MCP server shall run as a separate process over stdio and over HTTP bound to 127.0.0.1. | Shipped | T | `unit.mcp_smoke` |
| REQ-MCP-004 | The app's agent link shall serve the app's accessibility tree (`app_ui_tree`, resource `hem://ui/tree`) with ids stable across frames, filters, answers within stated caps that say how to page, the nodes changed since a revision, and change notifications to subscribers, also with screen-reader support off. | Phase 13, UI/MCP parity rule | T | `unit.a11y_json`, `unit.mcp_ui`, `gui.agent_ui_tree`, `gui.agent_ui_tree_env` |
| REQ-MCP-005 | `app_ui_act` shall act on a node only through the screen reader's action path, return the node's new state, and refuse a stale id, a disabled control, an action the control does not take, a control behind a modal dialog, and any action while the app waits for the user to answer a question. | Phase 13, UI/MCP parity rule | T | `gui.agent_ui_tree`, `gui.agent_ui_tree_env` |

## App

| ID | Requirement | Source | Verification | Tests |
| --- | --- | --- | --- | --- |
| REQ-UI-001 | Text shall meet a contrast ratio of at least 4.60:1 against its background in every theme. | Phase 12, DESIGN.md | T | `unit.contrast` |
| REQ-UI-002 | Every command shall be reachable from the menus, the command palette and, where listed in DESIGN.md, a keyboard shortcut. | Phase 12 | T | `gui.smoke_menu*`, `gui.smoke_palette*`, `gui.smoke_shortcuts`, `unit.menubar` |
| REQ-UI-003 | Keyboard focus shall move between a window's controls in order and be visible. | Phase 12 | T | `gui.smoke_focus` |
| REQ-UI-004 | The app shall stay usable at narrow window sizes and on high-density displays. | Phase 12 | T | `gui.smoke_narrow`, `gui.smoke_hidpi`, `gui.smoke_start_narrow`, `gui.a11y_small`, `gui.a11y_fhd`, `gui.a11y_fhd2x`, `gui.a11y_small_200`, `gui.smoke_settings_200` |
| REQ-UI-005 | The app shall draw no frames while nothing changes. | Phase 0 | T | `gui.idle` |
| REQ-UI-006 | No surface, glass container, switch or control shall have a rim, border, outline or stroke; where a 3:1 boundary is needed, a solid fill shall give it. | Phase 12, DESIGN.md | T, I | `unit.no_rims`, `unit.design_tokens`, `unit.contrast` |
| REQ-UI-008 | Text and controls shall be drawn at the system's own scale at 100 %, and at the system's scale times the chosen percentage from 75 % to 200 % in 5 % steps, set in the app and over MCP; an optional comfortable mode shall size them from the monitor's physical size, never under the physical floors; where the screen is too small for a size, the largest that fits shall be used and shown; the size shall follow the window to another monitor. | Phase 12, DESIGN.md | T | `unit.ui_scale`, `gui.smoke_screen_*`, `gui.a11y_size_*` |
| REQ-UI-009 | The layout shall follow the window's width (compact, regular, wide) with hysteresis, keeping the view's room in compact windows, and nothing shall clip or overlap at 200 % text. | Phase 12, DESIGN.md | T | `unit.ui_scale`, `gui.a11y_size_*`, `gui.a11y_small_200` |
| REQ-UI-007 | Glass shall be drawn solid when the system's or the user's Reduce Transparency or Increase Contrast setting is on, and shall not bend under Reduce Motion; each setting shall be readable and settable in the app and over MCP. | Phase 12, DESIGN.md, docs/mcp.md | T, I | `gui.smoke_menu_solid`, `gui.smoke_about_solid` |
| REQ-UI-010 | While a window is resized, every frame shall be drawn at the window's framebuffer size and laid out for it, without stretching the last frame, without nesting frames and without stepping the solver. | Phase 12 | T | `unit.live_resize`, `gui.live_resize` |
| REQ-UI-011 | For every selection kind, the tools listed for the selection shall be exactly the listed operators of the capabilities that are on that apply to it; the tool search shall also find the tools of capabilities that are off and name the capability to turn on; no two shortcuts shall clash within a context. | Phase 12g (12g.6), DESIGN.md | T | `unit.tools_context`, `unit.keymap_clash` |
| REQ-UI-012 | A capability that is off in a project shall leave no view tab, scene-tree group, menu item or Insert row in the app or its UI tree, and shall delete nothing; turning it off and on again shall give the document back byte for byte, in one undo step each, the same through the app and MCP; the command search shall list its commands with the capability to turn on. | Phase 12g (12g.1 to 12g.3), DESIGN.md | T | `unit.capabilities`, `gui.capabilities_mcp`, `gui.capability_off`, `gui.search_disabled_tool` |
| REQ-UI-013 | The left panel's Tools tab shall list the tools for the selection with each one's description and shortcut, open a picked tool's settings in the panel and never in a dialog over the view, leave the document unchanged on Cancel, and run the tool as one undo step on OK; no tool's shortcut shall clash with a menu key. | Phase 12g (12g.5, 12g.6), DESIGN.md | T | `gui.tools_panel`, `gui.keymap_clash`, `unit.tools_context`, `unit.keymap_clash` |
| REQ-UI-014 | A layout preset shall change only the panels, the side panel's tab and the view, never the document or its undo steps, shall be offered only when the project's capabilities give it something to show, and shall never show a view whose capability is off; a person's own layouts shall be saved, applied and removed by name in the app and over MCP. | Phase 12g (12g.8), DESIGN.md | T | `unit.layout_presets`, `gui.layout_presets` |
| REQ-UI-015 | A suggestion to turn a capability on shall never turn it on by itself; Not now shall keep it dismissed for the project until its reason changes; a project template shall set exactly its capabilities; the Capabilities page shall offer each capability as a named switch, in the app and over MCP. | Phase 12g (12g.4), DESIGN.md | T | `unit.capability_suggest`, `gui.capabilities_page` |
| REQ-UI-017 | File > New project shall offer an empty scene and each project template, each named with the capabilities it turns on, and shall open an empty project with exactly the chosen template's capabilities, in the app and over MCP. | Phase 12g (12g.4), DESIGN.md | T | `gui.new_project`, `gui.smoke_new_project` |
| REQ-UI-016 | Nothing but the content, the navigation gizmo with its column, the selection pill, the corner label and a lens's colour bar shall be drawn over a view; the slice's plane, field, range and zoom shall be its corner label at the bottom left, covering none of the slice at zoom 1, at interface sizes 75 % to 200 %. | Phase 12g (12g.7), DESIGN.md | T | `gui.view_clear` |

## Platform, quality and security

| ID | Requirement | Source | Verification | Tests |
| --- | --- | --- | --- | --- |
| REQ-PLT-001 | HEM shall build with warnings as errors on gcc, clang and MSVC, and run on Linux, Windows and macOS. | Shipped | T | `ci:build` |
| REQ-PLT-002 | Every GPU solver shall have a CPU reference, and the two shall agree. | Phase 0 | T | `gpu.vs_cpu`, `gpu.selftest` |
| REQ-QA-001 | The unit and GPU tests shall pass under AddressSanitizer, UndefinedBehaviorSanitizer and ThreadSanitizer. | Phase 14 | T | `ci:sanitize`, `ci:sanitize-app`, `ci:tsan` |
| REQ-SEC-001 | Third-party components shall be pinned by version and SHA-256, and the configure step shall fail on a hash mismatch. | Phase 14 | I | Review of cmake/HemDeps.cmake and cmake/WgpuNative.cmake |
| REQ-SEC-002 | The MCP HTTP transport shall refuse requests whose Origin is another site. | Phase 13 | T | `unit.mcp_smoke` |
| REQ-SEC-003 | The UI tree tools and resource shall exist only when the app hosts the server, and no answer shall contain a password-like field's value or the agent link's token; every string in an answer shall be bounded. | Phase 13 | T | `unit.mcp_ui`, `unit.a11y_json`, `gui.agent_ui_tree` |
