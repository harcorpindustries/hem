# Fluid flow

The `fluid` module simulates the flow of liquids and gases on a region of the world engine
(docs/world.md). Like every module it reads its geometry, materials and surroundings from the
one scene: objects paint their materials on the region's cells, a material with a `fluid`
group flows and any other is a solid wall, and the environment gives the ambient gas (its
composition, pressure and temperature), so the air of Mars or a nitrogen glovebox needs no
settings of its own.

The default solver is the **lattice Boltzmann method** (LBM): explicit, local and memory-bound,
the best fit for GPUs, on the same kind of voxel grid as the electromagnetic and acoustic
solvers. `solver: projection` is a second, incompressible finite-volume solver on a staggered
grid with the same boundaries, heat, buoyancy and scalars, for low-speed, very viscous and long
runs and to cross-check the lattice Boltzmann results ("The projection solver" below). Each
fluid module runs on its own region, so one scene can hold several regions, each with its own
solver (`examples/world/fluid_convection_two_solvers.json`). `solver: compressible` solves the
Euler or Navier-Stokes equations of an ideal gas by finite volumes with shock-capturing fluxes:
shocks, blasts, high-speed and supersonic air ("The compressible solver" below). Free-surface
flow follows in a later release.

## Equations

Each cell holds `Q` particle distributions `f_i`, one per lattice velocity `c_i` (19 for
`d3q19`, 27 for `d3q27`). A step streams them to the neighbouring cells and relaxes them towards
the local equilibrium:

    f_i(x + c_i, t + 1) = f_i(x, t) - omega (f_i - f_i^eq) + F_i
    f_i^eq = w_i rho (1 + 3 c_i.u + 4.5 (c_i.u)^2 - 1.5 u.u)

in lattice units (cells and steps). Density and momentum are the moments `rho = sum f_i` and
`rho u = sum c_i f_i + F / 2`. To second order this is the Navier-Stokes equation of a weakly
compressible fluid with sound speed `c_s = 1 / sqrt(3)` and kinematic viscosity
`nu = (1 / omega - 1/2) / 3`; the pressure is `p = c_s^2 rho`.

- **Collisions** (`collision`): `bgk` (one relaxation time); `trt` (two: the symmetric part
  relaxes with `omega`, the antisymmetric part with a rate set by `trt_magic`; with the default
  3/16 bounce-back walls sit exactly half way between cells whatever the viscosity, so plane
  Poiseuille flow is the scheme's exact steady state); `regularized` (the default: the even
  part of the non-equilibrium is projected on its second-order Hermite moment `Pi_neq` before
  it relaxes, which removes the ghost modes that make BGK unstable at high Reynolds numbers,
  and the odd part relaxes at the TRT rate of `trt_magic`. A purely projected collision leaves
  half-way walls off their place by a viscosity-dependent slip, 12 % of the centre velocity of a
  16-cell channel at tau 0.8 and 41 % at tau 0.55; relaxing the odd part as TRT does brings it
  to 0.2 %).
- **Forces** enter by Guo's scheme (`F_i = w_i [(1 - omega/2)(9 (c.u)(c.F) - 3 u.F) +
  (1 - omega_-/2) 3 c.F]`): a `body_force` (an acceleration, a driving pressure gradient over
  the density) and the wall model's shear.
- **Turbulence** (`turbulence`): large-eddy simulation built into the collision. `smagorinsky`
  takes the strain rate from the local `Pi_neq` and solves the relaxation time
  `tau = (tau0 + sqrt(tau0^2 + 18 sqrt(2) Cs^2 |Pi_neq| / rho)) / 2` (Hou et al. 1996);
  `wale` (Nicoud and Ducros 1999) takes the velocity gradient by central differences of the
  step before and adds `nu_t = Cw^2 (Sd:Sd)^(3/2) / ((S:S)^(5/2) + (Sd:Sd)^(5/4))`, which
  vanishes at walls and in pure shear.

## Storage and precision

Distributions are stored as deviations from the rest equilibrium, `f_i - w_i`, so a fluid at
rest is all zeros and the increments of a step stay well inside float precision. The CPU runs
in double precision (the reference); the GPU in single precision. (Half-float storage was tried:
IEEE binary16 deviations missed plane Poiseuille flow by 3.3 %, outside the 1 % it had to meet,
so it is not offered.)

Each step is one fused kernel: every cell pulls the post-collision values of the step before
from its upstream neighbours, applies the boundary conditions where the upstream cell is a wall
or outside the box, collides and stores its own post-collision values. Cells away from walls
and faces take a fast path with fixed offsets. Everything a cell reads lies within one cell of
it, so a region can later be split into slabs over several GPUs with a one-cell halo exchange,
like the electromagnetic solver's domain decomposition.

## Boundaries

`boundaries` lists conditions on the faces of the region's box (`xmin` ... `zmax`), on the
surfaces of solid bodies (`surface`, optionally for one `entity` or one `material`), or both
(`all`). Faces not listed are no-slip walls; surfaces not listed are no-slip walls at their
exact place. Where faces meet, the stronger condition wins (wall, velocity, pressure, outflow,
symmetry).

| Type | Faces | Surfaces | Method |
| --- | --- | --- | --- |
| `wall` | yes | yes | bounce-back half way between cells; on surfaces with `interpolation: bouzidi` (the default) the wall sits where it really cuts each link (Bouzidi, Firdaouss and Lallemand 2001), so a cylinder is round and not a staircase. A `velocity` makes it slide (a lid, a belt); `angular_velocity` about `center` makes a body spin. |
| `velocity` | yes | | an inlet: bounce-back of a wall moving at the inflow velocity, uniform or `parabolic` (fully developed laminar flow across the face's non-periodic axes), ramped up over `ramp_time` |
| `pressure` | yes | | an outlet at a gauge pressure: the zero-gradient outflow's populations, then every population of the cell next to the face moved, all directions alike, to the face's density at the cell's velocity. Anti-bounce-back of the unknown populations, used before, reflected the outgoing non-equilibrium back into the box and made BGK blow up near tau 1/2 as vortices left (the cylinder example at Re 117). `sponge` (pressure and outflow faces) adds an absorbing layer where tau rises quadratically towards 1 at the face |
| `outflow` | yes | | zero normal gradient: the fluid leaves freely |
| `symmetry` | yes | | free slip: specular reflection |
| `periodic` | yes | | the opposite face continues (both faces of an axis) |

**Wall function** (`wall_function: log` on walls): at high Reynolds numbers a coarse grid does
not resolve the thin layer next to a wall, and a no-slip wall then gives far too little shear.
With the wall function the first cell's tangential velocity sets the friction velocity `u_tau`
from the law of the wall (`u+ = y+` in the viscous sublayer, `u+ = ln(y+) / 0.41 + 5.2` above
`y+ = 11.06`, where they meet), and the wall carries that shear: it slips when the law asks for
less shear than a wall at rest gives, and the rest is applied as a force on the cell when it
asks for more. In the viscous sublayer this is exactly a no-slip wall (tested).

## Physical units and stability

The region's cells are the lattice spacing `dx`; they must be cubes. The time step comes from
the **velocity scale** `U` (`velocity_scale`, or the fastest inlet, moving wall, spinning body
or initial velocity) and the target lattice **Mach number** `mach` (default 0.1):
`dt = mach c_s dx / U`. The relaxation time follows from each fluid's viscosity,
`tau = 1/2 + 3 nu dt / dx^2`:

- When the most viscous fluid would need `tau > max_tau` (default 2), the time step is made
  smaller instead (a lower Mach number), which keeps the walls accurate.
- When the least viscous fluid gets `tau < min_tau` (default 0.505) the flow is under-resolved
  (the cell Reynolds number `U dx / nu` is too large) and the set-up is **refused** with a
  message that gives the cell size that would work; with a turbulence model the limit drops to
  `0.5 + 1e-6`, since the eddy viscosity stabilises the run.
- A fixed `time_step` is refused when its Mach number is above `mach_limit`.
- While it runs, the module stops with an error naming the time and speed when the flow
  anywhere exceeds `mach_limit` (default 0.4) or stops being finite.

Fields are published in SI: `u` (m/s), `p` (Pa, gauge: relative to `pressure`, the reference),
`rho` (kg/m³) and `vorticity` (1/s). `p = c_s^2 (rho - 1) rho0 (dx/dt)^2`.

## Fluids and the environment

- A material with a `fluid` group flows with its `viscosity` (a constant or a table against
  temperature) at the module's `temperature`; its density is its `density`, or `p M / (R T)`
  when it is an ideal gas (`eos: ideal_gas` and a molar mass).
- `background: environment` (the default) fills the region with the environment's ambient gas:
  its composition by mole fraction gives the molar mass and, through the thermodynamics library
  (docs/physics/thermo.md), each gas's viscosity by Sutherland's law (White, *Viscous Fluid
  Flow*, tables 1-2 and 1-3) mixed by Wilke's rule; the density is the environment's, or the
  ideal-gas law at its pressure and temperature. Dry air without an environment.
- So the wind on Mars is the environment's `ambient` block (CO2 95 %, 610 Pa, 210 K): a density
  of 0.0152 kg/m³ and a kinematic viscosity of about 7e-4 m²/s, 50 times air's
  (`examples/world/fluid_mars_wind.json`).
- Several fluid materials may share a region (each with its own viscosity); the reference
  density is the background's.

## Heat and passive scalars

`thermal: boussinesq` carries the temperature with the flow and conducts it, and lets it drive
the flow by buoyancy (natural convection); `thermal: passive` carries and conducts it without
buoyancy. `scalars` adds up to eight passive scalars (smoke, humidity, a pollutant), each a
field `name.<scalar>` in the unit it is given.

- **Equation**: `dT/dt + u . grad T = div(alpha grad T) + q / (rho cp)`, and the same for each
  scalar with its `diffusivity`. Each is solved on its own D3Q7 lattice (a double-distribution
  method: seven distributions per cell beside the flow's), `g_i^eq = w_i T (1 + 4 c_i . u)` with
  `w_0 = 1/4` and `w_i = 1/8`, relaxing at `tau = 1/2 + 4 alpha` (lattice units). Temperature is
  stored as `T - T0`, `T0` the module's `temperature`. The scheme's diffusivity is
  `(tau - 1/2)(1/4 - u^2)` along the flow: the `u^2` term is below 1 % at the default Mach
  number (tested exactly).
- **Buoyancy** (Boussinesq): a force per volume `-rho0 beta (T - T0) g` on the flow, where `g`
  is the environment's gravity at each cell (a uniform vector, or a planet's point mass and J2:
  the same scene on Mars or the Moon needs nothing else), a fixed `gravity_vector`, or none.
  `beta` is the module's `expansion`, else `1 / T0` for gases (the environment's gas, ideal-gas
  materials) and the new `expansion` key of a liquid's `fluid` group (water: 2.76e-4 1/K).
- **Properties**: `alpha = k / (rho cp)` from each material's `thermal` group, and for the
  environment's gas from the thermodynamics library (conductivity by Sutherland's law and
  Wilke's rule, heat capacity of the ideal-gas mixture). A turbulence model adds the eddy
  diffusivity `nu_t / Pr_t` (`turbulent_prandtl`, 0.85) and `nu_t / Sc_t` for scalars
  (`turbulent_schmidt`, 0.7).
- **Walls**: `thermal` on a wall is `insulated` (bounce-back: no flux), `temperature` (held at
  `temperature`: anti-bounce-back, the wall half way), `heat_flux` (a given flux into the fluid)
  or, on the surfaces of bodies, `coupled`. A wall's `scalars` holds those scalars at values
  there; the others see no flux. Inlets bring `inlet_temperature` (the reference when 0) and
  their `scalars` (0 for the others); outlets and outflow faces take a zero gradient; symmetry
  faces no flux.
- **Conjugate heat transfer**: a coupling into `name.wall_temperature` (a heat module's `T`)
  gives `coupled` walls the solid's temperature at every link, and the module publishes
  `name.wall_heat` (W/m³ in each solid cell next to the fluid): the heat the fluid took from it
  over the window, exactly what crossed the links. Couple it back into the heat module's
  `source` (conservative transfer) and heat flows both ways, conserved; a heat module with a
  fixed temperature behind a copper plate gives the cavity's Nusselt number within 3 % (tested).
- **Sources** (`sources`): heat in W or a scalar's amount per second, spread over the fluid
  cells of an object, a box or a point.
- **Initial state**: `temperature` (with a `temperature_gradient` about the region's centre, a
  stratified layer, and a seeded random `temperature_noise` that starts instabilities), each
  scalar's `initial`, and `initial` entries that set temperature, velocity and scalars over
  objects or boxes (a puff of smoke, a hot pocket of gas).
- **Budget**: the thermal energy `rho cp (T - T0)` joins the stored energy, the sources' heat
  the energy in, and the heat given to bodies the energy out.

**Particle drag (two-way coupling)**: a coupling into `name.force_density` (N/m³, three
components; a `lagrangian` module's `force_density`, the drag of its droplets,
[particles.md](particles.md)) adds a force per volume to the fluid cells: the lattice Boltzmann
solver adds it, as `f Δt² / (ρ0 Δx)` in lattice units, to the force of Guo's scheme in each
cell (the momentum arrives exactly; Guo's velocity `(Σ f_i c_i + F Δt/2) / ρ` is half a step
of forcing behind it, so with a coupled force the module publishes `u` plus `F_ext Δt / (2ρ)`
and its report's momentum likewise: both hold every impulse delivered so far), and the projection
solver to each face's velocity (the mean of its two cells' values) by forward Euler, outside the
Adams-Bashforth extrapolation, so a force that changes from window to window delivers exactly
its impulse. The particle module steps droplets and fluid together implicitly, so the coupling is
stable at any mass loading. Its work joins the energy in, the fluid's report gives its integral (the
coupled force, N) and the fluid's momentum (kg m/s, every solver), and droplets and fluid
together keep their momentum (tested to 10⁻⁵ of the momentum on the CPU, 10⁻⁴ on the GPU in binary32 ([IEEE 754-2019](../standards.md#ieee-754))). The
compressible solver refuses the coupling for now.

**Flow noise**: every module publishes `name.lighthill`, Lighthill's source
`d2(rho u_i u_j) / dx_i dx_j` (Pa/m²), the term an acoustics module takes as the aeroacoustic
source of the flow; it is zero in uniform flow (tested).

## Forces, probes, planes and budgets

- `forces`: the force the flow exerts on a body (an `entity`), on every body of a `material`,
  or on every solid surface, by momentum exchange on its wall links (with the moving-wall
  correction of Wen et al. 2014), recorded every `sample_interval`. The report gives the force
  now and its mean since `average_start`, the drag and lift coefficients
  `C = F / (0.5 rho0 U^2 A)` (the reference area defaults to the body's frontal area within the
  region, so a 2D run gets the area per depth of its one cell) and the **Strouhal number**
  `St = f L / U` from the period of the lift's upward crossings through its mean; once the
  lift is periodic the mean force is taken over whole periods. At ten cells to a diameter the
  lattice itself matters: a cylinder 0.2 cells off a symmetric placement shows a mean lift
  coefficient of 0.11 (zero when centred on a cell or between two), so lift is worth checking
  at a finer cell.
- `probes`: velocity and pressure at points (trilinear between cell centres), recorded with the
  forces.
- `planes`: volume and mass flow, mean velocity and mean pressure across a layer of cells.
- **Mass**: the mass in the region now and at the start, and the net mass that came in through
  the open faces (sampled at the windows). Half-way walls, at rest or sliding along themselves,
  and periodic faces keep the mass to round-off; Bouzidi's interpolation is not exactly
  conservative (below 1e-3 over a run in the tests). In open runs the net inflow is the
  trapezoid sum of the open faces' flow over the windows, counted at the centres of the first
  layer of cells: the cylinder example's books close to 4e-4 of its mass over its 10 s start-up
  with windows of 0.02 s, and 1 s windows add about 2e-4 there.
- **Energy**: `energy_stored` is the kinetic energy plus the compression (acoustic) energy
  `p'^2 / (2 rho0 c_s^2)`, the partner of the `p' u` flux through the faces: the lattice
  Boltzmann fluid is weakly compressible, and in a start-up or any transient much of the work
  done sits in pressure waves for a while (`compression_energy` in the report); `energy_in` the work of the body force and
  the net flux of pressure and kinetic energy through the open faces; `energy_lost` the viscous
  dissipation `2 rho nu_eff S:S`, with the strain rate taken from each cell's own `Pi_neq` (so it
  matches the scheme), both integrated over the windows. In steady flow the power in equals the
  dissipation (tested to 2 % in plane Poiseuille flow); in a closed box where a moving slab
  launches sound both ways, kinetic + compression + dissipated stays constant to 3 % (without
  the compression energy it does not). The work of moving walls is not counted.
- **Checkpoints**: the distributions, the macroscopic values, the series and the budgets; a
  restored run continues bit for bit, on the CPU and on the GPU. A step count that is not a
  whole number in range is refused.

## The projection solver

`solver: projection` solves the incompressible Navier-Stokes equations on a staggered (MAC)
grid (Harlow and Welch 1965) on the same cells, with the same boundaries, probes, planes,
forces, fields and budgets, as a cross-check of the lattice Boltzmann results and for flows
where compressibility errors matter. It runs on the CPU in double precision
(`src/fluid/fluid_proj.c`, the reference) and on the GPU in single precision
(`src/fluid/fluid_proj_gpu.c`, `shaders/fluid_proj.wgsl`, kernel for kernel the CPU's), chosen by
`device` as for the lattice Boltzmann solver (`auto`: the GPU from 32768 cells).

- Unknowns: the normal velocity on each cell face, the pressure at cell centres.
- A step: the advection (conservative, central) and viscous terms by second-order
  Adams-Bashforth; then the pressure from `A p = -div u*`, where `A` is minus the Laplacian on
  the fluid cells only (no flux through faces next to a wall or a body: homogeneous Neumann;
  pressure and outflow faces hold their pressure half a cell away: Dirichlet); then
  `u = u* - grad p`. The divergence left is the pressure solve's residual (`pressure_tolerance`,
  1e-9 by default).
- The pressure solve is conjugate gradients preconditioned by one multigrid V-cycle (MGPCG),
  the shared numerics' `hem_stencil7_mgpcg` on the CPU and `hem_gpu_stencil_mgpcg` on the GPU
  (docs/numerics.md).
  Coarse levels are Galerkin products `P^T A P` of 2 x 2 x 2 aggregates, so every level is
  symmetric and masked exactly like the fine one whatever the bodies' shapes, and the smoother
  (damped Jacobi, the same before and after) keeps the V-cycle a symmetric preconditioner. The
  iterations hardly grow with the grid (11, 17, 25 on 16^2, 32^2, 64^2 to 1e-12 in the
  prototype; `unit.fluid_proj` holds them to 60).
- Time step: the smaller of `cfl dx / U` (`cfl` 0.25) and the explicit viscous limit
  `dx^2 / (4 d nu)` (`d` the axes with more than one cell). A Courant number above 1 anywhere
  stops the run with a message.
- Walls lie on cell faces (bodies are staircases of cells); tangential velocity sees them
  through the ghost value `2 u_wall - u`. One cell across an axis makes the run 2D along it.
- On the GPU the pressure is found as a correction of the step before's: the right side
  `b - A p` is solved from zero and added, so the solve's residual is relative to the step's
  change. Single precision measures a relative residual to about 1e-6, so the GPU solves to
  `max(pressure_tolerance, 1e-5)` of it; the report's divergence shows what remains.
- Not yet: turbulence models, interpolated (curved) walls and wall functions (turbulence is
  refused with a message; curved surfaces are staircases).

### Heat, buoyancy and scalars

`thermal` and `scalars` mean the same as for the lattice Boltzmann solver (the options, the
walls' and faces' conditions, sources, initial conditions, coupled walls and the budget are
shared), solved by finite volumes on the cells:

- **Fluxes on faces**: on each face between two fluid cells the flux of a field `phi` is
  `u_f phi_f - D_f (phi_hi - phi_lo)`, with `u_f` the face's normal velocity after the
  projection (divergence-free) and `D_f` the harmonic mean of the two cells' diffusivities, so
  what leaves one cell enters the other and the amount is conserved to round-off (tested to
  1e-12). The face value `phi_f` is van Leer's limited upwind-biased value
  (`advection: van_leer`, the default: second order where the field is smooth, no new highs or
  lows, so smoke stays between its inflow and zero) or the mean of the two cells
  (`advection: central`: second order everywhere, with ripples at sharp fronts). Where the
  two cells differ by less than the smallest normal single-precision number, the GPU takes the
  upwind value: some GPUs (NVIDIA under DX12 and Vulkan) flush such a subnormal difference to
  zero when dividing by it, and the limiter's ratio would come out infinite and then NaN.
- **Walls**: a held temperature or scalar value sits half a cell away (`2 D (value - phi)`), a
  heat flux enters as given, insulated walls pass nothing; coupled walls take the solid cell's
  temperature, and the heat each face carries is added to that cell's `name.wall_heat`, exactly
  what crossed. Inlets carry their `inlet_temperature` and scalars in, open faces carry the
  cell's value out (zero gradient).
- **Buoyancy**: `-beta (T - T0) g` on each face from its two cells (the environment's gravity at
  each cell, or the fixed vector), in the momentum's right side.
- **Time**: the same second-order Adams-Bashforth step as the momentum, with the explicit
  diffusion limit `dx^2 / (4 d D)` of the largest diffusivity in the time step.

### Verification and validation

Fluid validation follows ASME V&V 20-2009 (R2021) (terms: [ASME VVUQ 1-2022](../standards.md#vv-terminology)), *Standard for Verification and Validation in
Computational Fluid Dynamics and Heat Transfer* (with its 2024 supplement VVUQ 20.1). The terms,
on first use:

- **Code verification** ([ASME V&V 20-2009 (R2021)](../standards.md#vv-20)) (ASME V&V 20, section 1): showing the equations are solved as
  designed, here by the **observed order of accuracy** ([Celik et al. 2008](../standards.md#gci)) against exact solutions on three grids,
  `p = ln(e_coarse / e_medium) / ln r`, compared with the scheme's formal order.
- **Solution verification** and the **numerical uncertainty** `u_num` (ASME V&V 20, section 2):
  estimated with the **grid convergence index** (GCI) of three systematically refined grids,
  `GCI_fine = F_s |(f_2 - f_1) / f_1| / (r^p - 1)` with the factor of safety `F_s = 1.25` and
  the observed order `p` from the three solutions (Roache's GCI, in the procedure of Celik et
  al. 2008, J. Fluids Eng. 130, 078001, which ASME V&V 20 follows).
- **Validation** (ASME V&V 20, section 1): the comparison error `E = S - D` between the
  simulation `S` and the reference data `D` (here Ghia, Ghia and Shin's 1982 cavity solution),
  against the validation uncertainty that combines `u_num`, the input and the data
  uncertainties.

`unit.fluid_proj` checks: the masked Poisson solve against a manufactured solution (observed
order 1.8-2.2 on 16, 32, 64 cells; residual 1e-12 within 60 iterations); plane Poiseuille flow
(error below 1 % on 16 cells, observed order at least 1.8 on 8, 16, 32); the cavity at Re 100
on 16, 32 and 64 cells (within 0.02 of the lid speed of Ghia on 64, observed order of u(0.5,
0.4531) at least 1.5 and its fine-grid GCI below 5 %, `|div u| dt` below 1e-7, and within 0.02
of the lattice Boltzmann centre line on the same grid); checkpoints bit for bit with a body and
its force. The cases will also be registered with the validation report framework (PR #128)
once it is in.

## The compressible solver

`solver: compressible` solves the compressible Euler equations (`equations: euler`) or
Navier-Stokes equations (`navier_stokes`, the default: viscous stresses with Stokes's
hypothesis and Fourier conduction) of a calorically perfect ideal gas by finite volumes on the
region's cells: on the CPU in double precision (`src/fluid/fluid_comp.c`, the reference) and on
the GPU in single precision (`src/fluid/fluid_comp_gpu.c`, `shaders/fluid_comp.wgsl`, kernel for
kernel the CPU's, in the same dimensionless units so every value stays near one), chosen by
`device` (`auto`: the GPU from 32768 cells). The GPU reads back one number per 256 cells each
step, the fastest wave, to choose the step as the CPU does; each workgroup finds its largest
value through subgroup operations where the GPU has them (a maximum does not depend on the
order, so both paths give the same step; [numerics.md](../numerics.md#subgroup-reductions)).

- **Unknowns**: each cell's density, momentum and total energy `E = p / (gamma - 1) + rho
  |u|^2 / 2`, and `rho phi` of each passive scalar. Each face's flux leaves one cell and enters
  the next, walls pass no mass or energy, so mass, energy and (but for the walls' pressure)
  momentum are conserved to round-off (tested to 1e-12).
- **The gas** comes from the thermodynamics library (docs/physics/thermo.md): the environment's
  gas mixture (its heat capacity ratio, molar mass, viscosity and conductivity by Sutherland's
  law and Wilke's rule) or a material whose `fluid` group has `eos: ideal_gas` with `gamma` and
  `molar_mass`. The module's `temperature` and `pressure` are the reference state: its density
  and sound speed `c0 = sqrt(gamma R T0 / M)` set the units the solver works in (cells, `rho0`,
  `c0`), so single-precision storage keeps its digits. One gas per region; liquids are refused.
- **Reconstruction** (`reconstruction`) of the primitive values to each side of a face:
  MUSCL ([Toro 2009](../standards.md#compressible-flow)) with a slope limiter (`limiter`:
  `van_leer`, `minmod`, `mc`), fifth-order WENO (Jiang and Shu 1996; smooth flow to fifth order,
  shocks without oscillations) or `first_order`. A face whose reconstructed density or pressure
  is not positive falls back to first order.
- **Fluxes** (`riemann`): HLLC (Toro, Spruce and Speares 1994) with Einfeldt's wave speeds
  (contacts and shear layers stay sharp), HLL, or Rusanov.
- **Time**: strong-stability-preserving Runge-Kutta (`time_integration`: `ssp_rk3`, Shu and
  Osher 1988, or `ssp_rk2`). Every step is chosen from the state: `dt = cfl dx / max(sum over
  the axes of |u| + c)` and the explicit diffusion limit; a step that would pass a window's end
  waits for the next, so results do not depend on the windows. A fixed `time_step` is checked
  every step and the run stops if it is above the Courant limit.
- **Boundaries**: walls and symmetry faces mirror the cells (the normal velocity reversed) and
  pass only their pressure; with viscosity, walls are no-slip (moving walls and spinning bodies
  as for the other solvers) and `thermal` holds a temperature, a heat flux, the coupled solid's
  temperature (`name.wall_heat` reports the heat into each solid cell) or nothing. Velocity
  inlets bring their velocity and `inlet_temperature` with the pressure of the cell inside
  while the inflow is subsonic, the reference pressure when it is supersonic; pressure outlets
  hold their pressure while the outflow is subsonic; outflow faces copy the cell inside.
- **Initial state**: the reference pressure and temperature and `initial_velocity`, then the
  `initial` entries with their `temperature`, `pressure` (absolute) and velocity: a shock tube or
  a blast is two entries.
- **Fields and reports**: `u`, `p` (gauge, relative to the reference pressure), `rho`, `T`,
  `vorticity`, `lighthill`, `mach` and the scalars; forces on bodies (pressure and shear), probes,
  planes; `fluid_report`'s `compressible` block has the Mach number, the density range, the total
  energy and momentum, `gamma` and the sound speed. Gravity acts through `body_force` (the full
  buoyancy of the density); `thermal: boussinesq` and turbulence models are refused with a
  message.
- Not yet: real-gas and liquid equations of state, temperature-dependent viscosity and
  turbulence models.

### Validation

`unit.fluid_comp`, with tolerances fixed before the runs:

| Case | Reference | Tolerance |
| --- | --- | --- |
| Sod's shock tube ([Toro 2009](../standards.md#compressible-flow)), 200 cells, at Sod's time 0.2 | the exact solution of the Riemann problem (Toro, ch. 4) | L1 density error below 0.006 kg/m^2 (MUSCL and WENO5 with HLLC), 0.009 (minmod with HLL; MC with Rusanov and SSP-RK2), 0.015 (first order, and at least 1.3 times MUSCL's); star pressure and velocity within 1 %; the shock within 2 cells |
| a smooth density wave carried at Mach 0.2 for one crossing, 32, 64, 128 cells | the exact translation | observed L1 order at least 1.6 (MUSCL) and 2.7 (WENO5 with SSP-RK3) |
| a 1 % sound pulse in the environment's air at 293.15 K | the thermodynamics library's ideal-gas sound speed | 1 % (the report's sound speed to 1e-12) |
| Couette flow at Mach 0.1 (Navier-Stokes), 16 cells | the exact line | 1 % of the wall speed |
| a blast in a periodic box, and in a closed box with a body | conservation | mass and energy 1e-12; momentum 1e-12 (periodic) |
| checkpoints and repeated runs (an inlet, an outlet, a hot wall, a body, a scalar, sources) | the uninterrupted run | bit for bit |
| GPU against CPU (`gpu.fluid_comp`), the same fixed step: an inlet, an outlet, a hot and a moving wall, a body, WENO5, Navier-Stokes, a scalar and sources | the CPU reference | density 1e-4; velocity 1e-3 of its peak; temperature 1e-2 K; scalar 1e-3 of its peak; force 1e-3 |
| Sod's shock tube on the GPU, 200 cells | the exact solution | L1 density error below 0.006 kg/m^2 |
| a blast in a closed box on the GPU | conservation | mass and energy 1e-5 (single precision) |
| checkpoints and repeated runs on the GPU | the uninterrupted run | bit for bit |

Results (December 2026): Sod L1 density error 0.0028 (MUSCL, HLLC), 0.0024 (WENO5), 0.0043
(minmod, HLL), 0.0035 (MC, Rusanov, SSP-RK2) and 0.0133 (first order) kg/m², the star pressure and
velocity within 0.1 %, the shock within 1 cell; observed orders 1.98 (MUSCL) and 4.61 (WENO5);
sound at 343.25 m/s against 343.23 m/s; Couette 1.3e-5 of the wall speed; mass, energy and
momentum kept to 2.4e-14 or better. GPU (Apple M3 Pro, Metal): within 2.1e-6 of the CPU's
density, 3.1e-6 of its peak speed, 8.5e-4 K, 1.1e-6 of the scalar, 1.6e-6 of the force; Sod
0.0028; mass and energy to 5e-8; checkpoints bit for bit.

Examples: `examples/world/fluid_shock_tube.json` (Sod's tube in air, 200 cells) and
`examples/world/fluid_blast.json` (a 10 bar blast in a street with a concrete pillar, WENO5, the
force on the pillar and a pressure gauge).

## In the app: the Flow view

The **Flow** tab of the working area (also View ▸ Flow, `--view flow`, `app_control` view
mode `flow`, `window_open` mode `flow`) runs the scene's world and shows its first fluid module
on a plane of cells: speed, a velocity component, pressure, vorticity, density, temperature,
Lighthill's source, the heat into walls, the Mach number (compressible) or any passive scalar,
with the bodies in grey, arrows
of the in-plane velocity and a colour bar ([viridis](../standards.md#colormaps) for magnitudes, a diverging map centred on
zero for signed quantities). The plane defaults to the middle of the thinnest axis, the plane of
a 2D run. The side bar has the Reynolds number, the fastest cell's Mach number and speed, the
pressure range, tau, the mass drift, temperatures and heat into bodies, and for each force its
mean and present drag and lift coefficients and the Strouhal number, then the planes' flow
rates. Hovering a cell reads its value and position. The context menu picks the quantity, the
plane, the arrows and the automatic range, and exports the plane (`_flow.csv`). Agents set the
same through `app_control` view: `flow_quantity`, `flow_axis` (x, y, z, auto), `flow_position`
(m, null the middle), `flow_arrows` and `flow_range` (`[low, high]`, 0 automatic); the app's
state lists them under `view.flow` with the module's quantities and the range shown.

## Validation (CI)

Tolerances are fixed before the runs and are not loosened.

| Case | Reference | Tolerance |
| --- | --- | --- |
| plane Poiseuille, 16 cells (`unit.fluid`) | analytic parabola | TRT 1e-4 of the centre velocity (D3Q19, D3Q27); BGK and regularised 1 % |
| plane Couette, 16 cells | analytic line | 1e-4 of the wall speed |
| log wall function in the sublayer | the no-slip wall | 1e-10 of the wall speed |
| walls 0.3 cells off the faces | analytic parabola | Bouzidi 2 %, and 4 times better than the staircase |
| forces on walls (bounce-back) | the body force put in | 1e-4 |
| inlet and outlet channel | Hagen-Poiseuille | mass flow constant to 0.5 %; pressure drop 5 % |
| energy budget, Poiseuille | power in = dissipation | 2 % |
| mass in closed and periodic boxes | conservation | 1e-12 (half-way walls), 1e-3 (Bouzidi) |
| lid-driven cavity, Re 100, 64 x 64 | Ghia, Ghia and Shin (1982) | 0.02 of the lid speed on both centre lines |
| flow past a cylinder, Re 100, D = 10 cells (`gpu.fluid`) | St 0.16-0.21; Cd of Park, Kwon and Choi (1998) | St in range; mean Cd within 15 % of 1.35; mean Cl within 0.1 of zero |
| GPU against CPU (D3Q19 and D3Q27, BGK, TRT, regularised, LES, every boundary) | the CPU reference | velocities 1e-4, forces 1e-3 |
| Poiseuille on the GPU | analytic | 1e-3 (TRT, regularised) |
| checkpoints and repeated runs | the uninterrupted run | bit for bit (CPU and GPU) |
| air on Mars | ideal-gas mixture, Sutherland and Wilke | 1e-12 (density), 1e-6 (viscosity) |
| conduction between two temperatures, and from a heat flux (`unit.fluid_thermal`) | exact lines | 1e-4 of the span |
| a puff of a scalar in uniform flow | its moments | amount 1e-12; speed 1e-6; spread 0.5 % of the scheme's diffusivity |
| heat and scalar sources | the amounts put in | 1e-9 (energy), 1e-5 (scalar, float field) |
| natural convection in a square cavity, 48 x 48 | de Vahl Davis (1983) | Nu within 3 % at Ra 1e3 (Earth's gravity) and Ra 1e4 (Mars's gravity, from the environment) |
| natural convection, 64 x 64, GPU (`gpu.fluid`) | de Vahl Davis (1983) | Nu within 3 % at Ra 1e5 |
| onset of Rayleigh-Benard convection | linear stability, Ra_c = 1707.8 | within 5 % (growth rates at Ra 1900 and 2300, extrapolated to zero) |
| a copper plate in a heat module heats the cavity (conjugate heat transfer) | de Vahl Davis, Ra 1e4 | Nu within 3 %; heat through the coupling within 5 % |
| heat and scalars on GPU and CPU | the CPU reference | temperature 1e-3 K, scalar 1e-4, velocity 1e-3 |
| checkpoints with heat and scalars | the uninterrupted run | bit for bit (CPU and GPU) |
| gas transport | Incropera et al., table A.4; CRC | air viscosity 1 %, conductivity 3 %; CO2 3 % and 6 %; argon 3 % |

Validated in CI by `unit.fluid_proj_heat`, `unit.fluid_proj_convection` and
`unit.fluid_proj_cylinder` with the lattice Boltzmann cases' tolerances:

| Case | Reference | Tolerance |
| --- | --- | --- |
| plane Couette, 16 cells | the exact line | 1e-4 of the wall speed |
| conduction between two temperatures, and from a heat flux | the exact lines | 1e-4 of the span |
| a puff of a scalar in uniform flow (central) | its moments | amount 1e-12; speed 1e-6; spread 0.5 % of the diffusivity |
| a puff of a scalar in uniform flow (van Leer) | conservation, no new extrema | amount 1e-12; values within [0, 1] to 1e-12; speed 1 % |
| heat and scalar sources | the amounts put in | 1e-9 |
| natural convection, 48 x 48 | de Vahl Davis (1983) | Nu within 3 % at Ra 1e3 (Earth) and 1e4 (Mars, from the environment) |
| natural convection, Ra 1e4, 48 x 48 | the lattice Boltzmann solver on the same grid | Nu within 2 %; centre-line velocity within 3 % of its peak |
| a copper plate in a heat module heats the cavity | de Vahl Davis, Ra 1e4 | Nu within 3 %; heat through the coupling within 5 % |
| flow past a cylinder, Re 100, D = 10 cells (staircase) | St 0.16-0.21; Cd of Park, Kwon and Choi (1998) | St in range; mean Cd within 15 % of 1.35; mean Cl within 0.1 of zero |
| checkpoints and repeated runs with heat and a scalar | the uninterrupted run | bit for bit |
| GPU against CPU (`gpu.fluid_proj`): an inlet, an outlet, a moving wall, symmetry, two bodies, Boussinesq heat, a scalar, sources, a force and a probe | the CPU reference | velocity 1e-3 of its peak; temperature 1e-3 K; scalar 1e-4 of its peak; force and probe series 1e-3 |
| the lid-driven cavity at Re 100, 64 x 64, on the GPU (nightly, `gpu.fluid_proj_full`) | Ghia, Ghia and Shin (1982) | 0.02 of the lid speed |
| natural convection at Ra 1e5, 64 x 64, on the GPU (nightly) | de Vahl Davis (1983) | Nu within 3 % of 4.519 |
| checkpoints and repeated runs on the GPU | the uninterrupted run | bit for bit |

GPU results (Apple M3 Pro, Metal, December 2026): the busy scene within 1.5e-7 of the CPU's peak
velocity, 3e-5 K, 1.7e-6 of the scalar's peak, 1.2e-6 of the force; the cavity 0.0036 of the
lid speed from Ghia in 8 pressure iterations a step; natural convection at Ra 1e5 Nu 4.559
(0.88 % from 4.519); checkpoints and repeated runs bit for bit. The shared multigrid takes
14, 17 and 20 iterations to 1e-10 on 16, 32 and 64 cells of a masked anisotropic box on the CPU,
and 12 to 16 iterations to 1e-5 on the GPU.

Results in CI (December 2026): Couette 5.7e-7 of the wall speed; conduction exact to the
float fields; the puff's amount kept to 2e-15 (central), its values within [0, 0.70] (van
Leer); natural convection Nu 1.1186 at Ra 1e3 (0.06 % from 1.118) and 2.2529 at Ra 1e4 on Mars
(0.44 % from 2.243); the lattice Boltzmann solver's Nu 0.23 % below and its centre-line velocity
within 1.24 % of its peak; the copper plate Nu 2.2528 and 8.816e-4 W through the coupling (0.56 %
from Nu); the cylinder St 0.1746, mean Cd 1.215 (10 % below 1.35: the staircase cylinder with
D = 10 cells) and mean Cl -0.0005.

## Examples

- `examples/world/fluid_cylinder.json`: the vortex street behind a cylinder in water at
  Re 117 and Mach 0.1 (10 cells to the diameter, centred on a cell, BGK collision,
  tau 0.515), with its drag, lift and Strouhal number; its pressure outlet has a 3 D absorbing
  layer (`sponge`). `gpu.fluid` runs it to its end as the app does (90 s; device `auto` picks
  the CPU at this size) and checks it stays stable and sheds at St 0.16-0.21. At this tau the
  other collisions do not hold to the end: the regularised one goes unstable in the wake after
  about 24 to 30 D / U, with or without the outlet's layer, and TRT at the velocity inlet after
  about 48 D / U (measured in CI). Near tau 1/2 with open faces, use BGK or finer cells.
- `examples/world/fluid_cavity.json`: the lid-driven cavity at Re 100.
- `examples/world/fluid_convection_two_solvers.json`: natural convection of air in two square
  cavities side by side (Ra about 7.6e3), one by the lattice Boltzmann method and one by
  projection, for comparing the two on the same physics in one run.
- `examples/world/fluid_mars_wind.json`: an 8 m/s wind over a boulder on Mars, with WALE
  turbulence and a log-law wall function on the ground.
- `examples/world/fluid_heated_plate.json`: a heat module's aluminium plate with a 20 W heater
  standing in still air; the plate warms, the air rises past it (conjugate heat transfer both
  ways), and a smoke source shows the plume.
