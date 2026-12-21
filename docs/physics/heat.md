# Heat transfer

The `heat` module solves heat conduction in solids (and in any medium treated as a conductor)
on a region of the world engine (docs/world.md). It reads its geometry, materials and
surroundings from the same scene as everything else: objects paint their materials on the
region's cells, each material's `thermal` group gives its properties, the environment gives the
ambient and sky temperatures, and couplings bring heat sources from other modules.

## Equation

```text
rho cp dT/dt = div(k grad T) + Q
```

with `rho` the density, `cp` the specific heat capacity ([ISO 80000-5:2019](../standards.md#thermodynamic-quantities)), `k` the conductivity (a different value
per axis when the material is anisotropic) and `Q` the volumetric heat source (W/m³).

## Set-up in a scene

```json
"physics": [
  { "name": "heat", "kind": "heat", "region": "assembly",
    "scheme": "crank_nicolson", "initial_temperature": 298.15,
    "sources":    [ { "entity": "chip", "power": 3 } ],
    "contacts":   [ { "a": "chip", "b": "spreader", "resistance": 2e-5 } ],
    "anisotropy": [ { "material": "laminate", "factors": [1, 1, 0.1] } ],
    "boundaries": [ { "where": "all",  "type": "convection_radiation", "h": 12 },
                    { "where": "zmin", "type": "temperature", "temperature": 300 } ] }
]
```

Every key is described once in the option schema (`module.heat`, `heat.boundary`,
`heat.source`, `heat.contact`, `heat.anisotropy`; MCP ([MCP 2026-07-28](../standards.md#mcp)) `world_schema` lists them with units,
ranges and defaults), so the app's editors, the MCP tools and the scene loader all check the
same rules.

| Key | Default | Meaning |
| --- | --- | --- |
| `scheme` | `backward_euler` | `explicit`, `backward_euler`, `crank_nicolson` or `steady` |
| `initial_temperature` | 293.15 K | the temperature everywhere at the start, and the reference `T0` |
| `background` | none | material of the cells no object covers (`air`, a scene material, ...); none: those cells take no part |
| `device` | `auto` | `cpu` (double precision), `gpu` (single precision), `auto` (the GPU from 32768 cells, when there is one) |
| `max_step` | 0 | largest implicit step (0: one per window) |
| `safety` | 0.9 | explicit steps as a fraction of the stability limit |
| `tolerance`, `max_iterations` | 1e-6, 20000 | of each conjugate-gradient solve |
| `newton_iterations`, `newton_tolerance` | 50, 1e-6 K | of the steady state |
| `property_update` | 1 K | temperature-dependent properties are evaluated again when a cell has moved this much |
| `boundaries`, `sources`, `contacts`, `anisotropy` | none | lists, below |

### Materials

A cell takes the material of the last object that contains its centre (the same rule as the
electromagnetic solver), else the `background`. The material's `thermal` group must give
`density`, `conductivity` and `heat_capacity`; `emissivity` is used by radiating surfaces.
Each property may be a table against temperature (scene format version 2). Library materials
(`copper`, `aluminium`, `air`, ...) carry their tables and sources. Cells whose material has no
thermal group take no part; their faces are body surfaces.

### Boundaries

`where` is a face of the region's box (`xmin` ... `zmax`), `surface` (faces between a body and
cells that take no part) or `all`. Later entries override earlier ones; faces not listed are
adiabatic.

| `type` | Heat flow into the body through a face of area A |
| --- | --- |
| `adiabatic`, `symmetry` | 0 |
| `temperature` | `A (T_b - T) / (h/2k)`: the face is held at `temperature` |
| `flux` | `A q''` (`flux` W/m², negative: out) |
| `convection` | `A (T_inf - T) / (h/2k + 1/h_c)`: `h` W/(m² K) to the fluid at `ambient` |
| `radiation` | `A eps sigma (T_sink^4 - T^4)`: `emissivity` (default: the material's) to `radiation_temperature` |
| `convection_radiation` | both |
| `periodic` | the opposite face continues the body (both faces of an axis) |
| `exchange` | gray diffuse radiation with every other `exchange` face it sees, and with the surroundings at `radiation_temperature` (below) |

`ambient` defaults to the environment's ambient temperature (a scene on Mars convects to 210 K
without saying so), else to the initial temperature; `radiation_temperature` defaults to the
environment's background (sky or space) temperature, else to the ambient.

### Sources and couplings

`sources` heat an object (`entity`), every cell of a `material`, or the whole region, with a
total `power` (W, spread by volume) or a `power_density` (W/m³). With
`"distribution": "surface"` the power goes into the surface instead, spread by area: a
heating film, absorbed sunlight, a laser spot or friction on an object. The surface is
every face between the selected cells and the cells around them: other objects, other
materials, cells that take no part, and the region's box (periodic axes wrap, so they are no
surface). Each face's power heats the cell behind it. A face of a curved body (sphere or
cylinder) stands for its true area, `face area / (|nx| + |ny| + |nz|)` with `n` the body's
normal, so a `flux` (W/m²) puts the true `q A` into the body and not the staircase's 1.5
times that. A coupling into
`<name>.source` (W/m³) adds another module's power density, for example time-averaged
electromagnetic loss; use `"transfer": "conservative"` so the world's energy bookkeeping sees
the same joules leave one module and arrive in the other. The module publishes `<name>.T` (K).

### Heating by charged particles

The `particles` module (docs/world.md) runs the scene's beams, plasmas and emitters on the particle-in-cell ([Birdsall and Langdon](../standards.md#pic)) solver and publishes `wall_heat` (W/m³): the kinetic energy
`w m c² (γ − 1)` that particles carry into metal objects and PEC walls, summed over `average_time` after `settle_time` and held as a steady rate. Give the metal a thermal material (for example `"pec": true` with a `thermal` group) and couple
`<particles>.wall_heat` into `<heat>.source` with `"transfer": "conservative"`. The solver keeps the sums per grid node (`hem_solver_read_wall_heat`; on a GPU in float on the device).

### Heating by electromagnetic waves

The `em` module (docs/world.md) runs the scene's continuous-wave sources on the FDTD solver
until the fields are periodic (`settle_periods`, default 30) and averages `E²` over whole
periods (`average_periods`, default 4). The solver sums `E²` at every edge after each step
(`hem_solver_accumulate_e2`); on a GPU the sums stay on the device and come back once per
solve, so the averaging window costs no field readback. Each E sample on a cell edge gives
`(σ + ω ε0 ε'') <E²>` from its material (conductivity and dispersive poles at the frequency,
`hem_material_eps`), and each cell takes the mean of its edges, so `em.loss_density` is the
cycle-averaged absorbed power density `½ (σ + ω ε0 ε'') |E|²` on the domain's cells. Couple it
into heat with a conservative transfer:

```json
"couplings": [ { "from": "em.loss_density", "to": "heat.source",
                 "kind": "time_averaged", "transfer": "conservative" },
               { "from": "heat.T", "to": "em.temperature" } ]
```

The second coupling closes the loop: materials listed in the em module's `dependence` (tables
of `eps_r` and `sigma` against temperature) take their values at each object's mean
temperature, and the fields are solved again when it has moved by `temperature_update`
(default 2 K)—a quasi-static loop, since the fields settle in nanoseconds and the
temperature moves in seconds. With `"kind": "picard"` on the temperature coupling (and
`direct` on the loss) the world repeats each window until the exchange settles.

### Radiation between surfaces

Faces with `"type": "exchange"` form an enclosure of gray, diffuse surfaces (emissivity
([ISO 80000-7:2019](../standards.md#emissivity)) from the boundary, else the material). At set-up the module casts `exchange_rays` (default 1000)
cosine-weighted rays from random points of every exchange face through the region's cells,
cell by cell: a ray that enters a conducting cell lands on that face, periodic axes wrap, and
rays that leave the region or land on a face that does not take part go to the surroundings
(at the face's `radiation_temperature`). The counts are the view factors. The irradiation of a
face is the power that arrives from the others, `A_j G_j = sum_i A_i F_ij J_i`, so every watt a
face sends lands somewhere and the exchange conserves energy exactly, whatever the statistical
error of the view factors (which only blurs where it lands). Rays use the counter-based
Philox ([Salmon et al. 2011](../standards.md#philox)) generator with `exchange_seed`, so the view factors, and the run, are deterministic.

Here `sigma` is the Stefan–Boltzmann constant, 5.670374419 × 10⁻⁸ W/(m² K⁴)
([CODATA 2022](../standards.md#stefan-boltzmann); exact in the 2019 SI, `HEAT_SIGMA`).

Before every step the radiosity of the enclosure, `J = eps sigma T^4 + (1 - eps) G`, is solved by
Jacobi iteration from the temperatures, and each face then
radiates towards its irradiation `G` like a radiation boundary: net power in
`eps A (G - sigma T^4)`, the emission implicit in the step and `G` held from its start (use
`max_step` for fast radiative transients). A steady state alternates radiosity and conduction
solves until the temperatures settle. Concave bodies see themselves.

**Cut cells.** A curved body is a staircase of cell faces whose area is larger than the
surface's: a smooth surface of normal n is covered by faces adding up to
`|nx| + |ny| + |nz|` times its own area. Each exchange face therefore takes the true normal of
the object's surface nearest to it (from the shape's signed distance: spheres, boxes,
cylinders) and stands for its area divided by that sum, in its emission and its irradiation;
its rays leave cosine-weighted about the true normal. Faces of meshes, and of plain region
boxes, keep their own area and axis.

### Phase change

A material whose `phase_change` group gives a `melting_point` and a `latent_fusion` melts and
solidifies (set `"phase_change": false` on the module to ignore it). The module then keeps the
**enthalpy** of each cell, sensible plus latent, as its state: the latent heat is taken up
linearly over a mushy zone of `mushy_range` kelvin (default 1) centred on the melting point,
and the temperature follows from the enthalpy. Explicit steps update the enthalpy directly;
implicit steps iterate Newton on `(H(T) − H^n)/dt = beta L(T) + (1 − beta) L(T^n)` with the
apparent capacity `dH/dT` on the diagonal and the corrections applied to the enthalpy (Voller
and Swaminathan's scheme), so a cell can cross the whole mushy zone in one step without losing
latent heat. The stored energy then includes the latent heat, and the budget still closes.
`heat_report` gives the mean liquid fraction of the cells that melt. Phase change runs on the
GPU too (the same Newton iteration in `shaders/heat.wgsl`, the enthalpy in single precision
relative to T0); only a steady state with phase change stays on the CPU.

### Contacts

`contacts` add a resistance per area (m² K/W) on every face between two objects or materials
(`a`, `b`): bolted joints, thermal paste, gaps.

## Tools

| Where | How |
| --- | --- |
| Document operators | `heat.setup` (an object or region, options, a coupled source: one undo step); every option by its path with `property.set` (`physics/heat/boundaries/0/h`) |
| MCP | `heat_setup`; `world_open`, `world_run`; `heat_report` (temperatures, power, energy budget, last solve), `heat_probe` (T at points, paged), `world_field_read`, `world_status`; `world_schema` id `module.heat` |
| Command line | `hem-cli world scene.json --heat-scheme crank_nicolson --heat KEY=VALUE --set PATH=VALUE --ambient K --probe heat.T@x,y,z` |
| C API | `hem_world_build`, `hem_world_field_at`, `hem_world_module_stats`, `hem_scene_json_set` |

## Discretisation

Finite volumes on the region's uniform grid, one temperature per cell centre.

- **Faces between cells** have the conductance `A / (h/(2 k_1) + h/(2 k_2) + R_c)`: the two half
  cells in series (the harmonic mean of the conductivities, which keeps the flux continuous
  across a material interface) plus any contact resistance.
- **Boundary faces** add the conductance of the half cell in series with the surface
  coefficient (fixed temperature: the half cell alone). Radiation acts at the cell's
  temperature, written as `rc (T_s² + T²)(T_s + T)(T_s − T)` so a small difference stays
  accurate; its derivative `4 rc T³` enters the implicit matrix.
- The unknown is `theta = T − T0`, so single precision on the GPU resolves millikelvin changes
  of bodies at thousands of kelvin.

### Time stepping

| Scheme | Step | Order | Stability |
| --- | --- | --- | --- |
| `explicit` | forward Euler | 1 | sub-steps at `safety` times `min C / sum(G)` (radiation evaluated at 1.25 times the hottest temperature) |
| `backward_euler` | `(C/dt + J) d = L(theta)` | 1 | unconditional; no oscillation |
| `crank_nicolson` | `(C/dt + J/2) d = L(theta)` | 2 | unconditional; sharp initial jumps decay with alternating sign |
| `steady` | Newton: `J d = L(theta)` until `\|d\| <= newton_tolerance` | — | — |

`L` is the net power into each cell and `J` its derivative (the conductances, plus the
linearised radiation). The implicit schemes are linearly implicit: radiation is linearised
about the start of each step, accurate while a step changes `T` by a small fraction of itself
(use `max_step` for fast radiative transients). The linear systems are symmetric positive
definite and are solved by conjugate gradients with a diagonal preconditioner
(`src/numerics/stencil.c`, and `hem_gpu_stencil_*` on the GPU).

### Energy

Every step adds the energy that crossed the boundary, computed with exactly the fluxes the
scheme used (`dt (F_b(theta) − beta (G_b + h_r) d)`), to a per-cell compensated (Kahan) sum, and
the source energy to a double. The budget

```text
stored(t) − stored(0) = sources − lost
```

then closes to the linear solver's tolerance (interior face fluxes cancel in pairs exactly).
`world_status` reports it: `energy_in` is all source energy (own and coupled), `energy_lost`
the net energy that left through the boundaries, `energy_stored` `sum C theta` relative to
`T0`. With temperature-dependent heat capacity the stored energy uses the capacity of the
current properties, so the budget closes to the size of that change.

### CPU and GPU

`src/heat/heat_cpu.c` (double precision) is the reference; `shaders/heat.wgsl` with
`src/heat/heat_gpu.c` repeats it step for step in single precision, recording the heat kernels
and the solver into one command stream and reading back one number every ten solver
iterations. Runs are deterministic on a given device (reductions add in a fixed order), and a
checkpoint restores a run bit for bit on either device. A checkpoint whose step count is not a
whole number in range is refused.

On the GPU the temperatures stay on the device between steps. They come back (one readback
of theta, and of the enthalpy with phase change) only when something reads them: a coupling,
a view, a probe, the energy budget, a checkpoint, a property update, the radiation exchange
or the steady enclosure loop ([fields left on the GPU](../world.md#fields-left-on-the-gpu)).
Explicit steps read nothing back unless a surface radiates (the stable step then follows the
hottest cell); up to eight of them are queued on the GPU before the host waits for the oldest.
The total source power and, without radiation, the explicit stable step are worked out once
per model upload instead of in every step. `test_lazy_readback` in
`tests/gpu/test_gpu_heat.c` checks that reading T after every window and only at the end
gives the same bits, with and without radiation.

Measured on an Apple M3 Pro (Metal, Release build, `hem-cli world` on a 128 x 128 x 64 aluminium
block of 1 mm cells with a source, convection and a fixed-temperature face, device `gpu`,
against the build before; three or four runs each, alternating; the checkpoints at the end
were byte for byte the same): explicit, 100 windows of 20 ms, 3.51, 3.58 and 3.57 s before and
1.45, 1.44 and 1.29 s after; explicit, 200 windows of 2 ms (one step each), 4.85, 4.86 and
4.80 s and 0.49, 0.49 and 0.48 s; backward Euler, 40 windows of 20 ms, 4.91, 4.23, 4.88 and
4.02 s and 3.71, 3.96, 3.76 and 3.77 s (an earlier set of 20 such windows gave 1.98, 1.98
and 2.33 s against 2.18, 2.17 and 2.19 s: within the noise of these short runs, which is why
the longer set was run); backward Euler, 20 windows of 2 ms, 0.90, 0.91 and
0.70 s and 0.68, 0.67 and 0.68 s.

## Limits

- Conduction only: no fluid flow (Phase 4 adds conjugate heat transfer). Convection is a
  boundary coefficient.
- Uniform Cartesian grids; curved bodies are staircased at the cell size.
- Radiation is gray and diffuse; participating media (P1, discrete ordinates) and solar load
  from the environment layer come later. View factors are cast on the GPU when the module runs there
  (`shaders/heat_rays.wgsl`, the same Philox rays as the CPU's), up to 2^24 cells.
- Boundary conditions are uniform over a face or over all body surfaces.
- The region and its objects are taken in one frame.
- The GPU path needs 14 floats per cell in one buffer (about 2.4 million cells with the default
  128 MiB binding limit); larger regions run on the CPU.

## Validation

`tests/unit/test_heat.c` (CPU, every CI build) and `tests/gpu/test_gpu_heat.c` (GPU against the
CPU) check against analytic solutions. Tolerances are set from the measured discretisation
error and are not loosened.

| Case | Reference | Result |
| --- | --- | --- |
| 1D slab, face raised 100 K, 20 s, 200 cells | `T = T_s + (T_i − T_s) erf(x / 2 sqrt(alpha t))` | max error: Crank–Nicolson 3.2e-3 K, backward Euler 1.7e-2 K, explicit 9.5e-4 K; second order in space |
| Steady 3D cube, source, conductivity (1, 4, 9) k, faces at 300 K | triple sine series | centre error 0.17 % at 21³ cells, 0.61 % at 11³; second order |
| Composite wall with a contact resistance | piecewise-linear exact solution | exact to the float storage of T |
| Flux in, radiation out to a 300 K sink | `q = eps sigma (T⁴ − T_sink⁴)` and a linear profile | exact; Newton converges in a few iterations |
| Energy budget: own and coupled sources, contact, convection, radiation, fixed T, flux | `stored − stored0 = in − lost` | closes to 1e-10 (CPU, every scheme), 1e-4 (GPU, float) |
| Electron beam (2 keV, 1 mA) on a copper anode, through the `particles` module | beam power `I V` | see `tests/unit/test_heat_em.c` (within 3 %); every joule published is stored in the anode (1e-6) |
| Wall heat in the solver: electrons fired into an anode and a PEC wall | the kinetic energy fired | every joule (CPU 1e-6, GPU 1e-5), only on the two surfaces hit |
| Surface source: a heater block heated on its two faces in a 1D bar, ends at 300 K | `T = T0 + q x / k`, q = P / 2A | the discrete solution (source half a cell inside the face) to 1e-5; the continuum within `h / 2x` (2.5 %) |
| Surface flux on a sphere, 10 cells per radius | `P = 4 pi r^2 q` | see `tests/unit/test_heat.c` (within 2 %); every joule stored (1e-4) |
| Checkpoint, temperature-dependent properties | the uninterrupted run | bit for bit (CPU and GPU) |
| GPU against CPU, four schemes | the CPU run | within 1e-3 of the temperature range |
| Microwave heating: a 2.45 GHz plane wave on a 2 cm slab (eps_r 10, sigma 0.5 S/m) | transfer-matrix absorbed power, and `P t / (rho cp V)` | see `tests/unit/test_heat_em.c` (within 3 %); every joule the EM module emits is stored by heat (1e-6) |
| The loop: the slab's eps_r and sigma follow its temperature | the transfer-matrix power at the slab's temperature, window by window | within 3 % at every re-solve |
| Stefan problem: wax at its melting point, the face raised 10 K, 1 h | front `s = 2 lambda sqrt(alpha t)` | see `tests/unit/test_heat.c` (explicit within 2 %, backward Euler within 3 %); latent heat in the energy budget (1e-6) |
| Radiation between infinite gray parallel plates (eps 0.8 and 0.5), 1000 K and 500 K | `q = sigma (T1^4 - T2^4) / (1/eps1 + 1/eps2 - 1)` | see `tests/unit/test_heat.c` (0.2 %) |
| A black sphere heated inside a gray spherical cavity (staircase surfaces, Monte Carlo view factors) | `P = sigma A1 (T1^4 - T2^4) / (1/eps1 + (A1/A2)(1/eps2 - 1))` | within 5 % |
| A copper plate on Mars (environment ambient 210 K) | lumped `T = T_amb + P / (h A)` | within 1 % of the rise; follows the ambient when it is edited |
