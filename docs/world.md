# World engine core (experimental)

`include/hem/world.h` is the start of HEM's multiphysics core: one **world** in which several
**physics modules** run, each on its own **region** and grid, exchanging **fields** through
**couplings**. Electromagnetics will become the first module; heat, acoustics and fluids follow.
The interface is experimental: it may change in any minor release and is outside the ABI
guarantee of `hem/hem.h`.

## Pieces

| Piece | What it is |
| --- | --- |
| Region | A box of `nx * ny * nz` cells (`HemGridSpec`: origin, cell size, cell counts). Same limits as scenes: up to 1,048,576 cells per axis and 7e8 nodes. |
| Module | A `HemModuleClass` (a table of callbacks) plus its state. It declares the fields it **provides** and **requires**, says its largest stable step, and advances itself. |
| Field | `module.name`, an SI unit ([SI Brochure 9th ed.](standards.md#si-units)) string, a location and a number of components, with a CPU copy the world allocates and an optional GPU buffer the module owns. |
| Coupling | Carries a provided field to a required one, between any two regions, with a transfer mode and a coupling kind. |

### Writing a module: the module ABI

A module is a `HemModuleClass`: a versioned table of callbacks, the interface physics plugins
will be built against. Start it with `HEM_MODULE_CLASS_HEADER` and name only the callbacks the
module has:

```c
static const HemModuleClass k_heat = {HEM_MODULE_CLASS_HEADER, .name = "heat",
                                      .create = heat_create, .declare = heat_declare,
                                      .advance = heat_advance, .destroy = heat_destroy};
```

- `abi_version` and `struct_size` record what the module was built against. The world refuses a
  class built for another major version (`HEM_MODULE_ABI_MAJOR`) with a message naming both
  versions; `hem_world_module_abi()` gives this build's version for a loader to check first.
- Within a major version callbacks are only appended (the minor version grows). The world copies
  each class when the module is added, as far as the module's `struct_size` goes, and reads
  every callback the module does not have as NULL; a newer module's extra callbacks are ignored.
  The class therefore need not outlive the world.
- `create(w, self, config, &state, err, n)` returns 0 and the module's state (which may be NULL
  for a module without state), or -1 with a message the world reports as the reason.
  `destroy` is called for a state create made.

### Locations

`HEM_LOC_CELL` (cell centres), `HEM_LOC_NODE` (corners), and the Yee staggerings
`HEM_LOC_EDGE` (component *c* half a cell along axis *c*, like E) and `HEM_LOC_FACE` (component
*c* half a cell off axis *c*, like H). Data are stored component after component, x fastest.

### Units

Units are SI strings: `W/m^3`, `kg m^-3`, `V/m`, `m/s^2`, `1`. They are parsed into exponents of
kg, m, s, A, K, mol and cd (`hem_unit_parse`), so `W/m^3` and `kg m^-1 s^-3` are the same and a
coupling from `K` to `W/m^3` is refused at setup. No prefixes: fields are in base SI units.

### Transfers

- **Trilinear** interpolates values: temperatures, velocities, field strengths.
- **Conservative** (cell-centred only) gives each destination cell the volume-weighted mean of
  the source cells it overlaps, so the integral of a density (a heat source in W/m³) is kept
  exactly where the destination region covers the source.
- Outside the source region the destination takes the coupling's `fill` value.

The same arithmetic runs on the CPU (`src/world/transfer.c`) and on the GPU
(`hem_gpu_num_transfer`, `shaders/numerics/linalg.wgsl`). The host works out the mapping in
double precision, so regions far from the origin transfer as accurately as regions near it.

## Field catalogue

Every field a built-in module publishes or needs carries one **quantity** from one catalogue
(`src/world/quantities.c`), so the output of any module is described exactly like the input of
any other. A quantity has a name, a canonical SI unit, a number of components and the standard
that defines it ([ISO 80000-1:2022](standards.md#iso-80000-1) and its parts). A module may keep
its own short field name (`heat.T`); the registry reports the quantity beside it
(`hem_world_field_quantity`, MCP ([MCP 2026-07-28](standards.md#mcp)) `world_fields` and
`field_catalogue`), and a coupling end or a field read may use the quantity's name instead:
`heat.temperature` is `heat.T`, `em.heat_source_density` is `em.loss_density`. In a coupling,
the `from` end resolves among published fields and the `to` end among needed ones, so
`fluid.temperature` is the flow's `T` as a source and its `wall_temperature` as a destination.
The tests (`unit.field_catalogue`) build worlds with every optional field of every module
switched on and check that each field has its quantity, with the same unit dimensions and
components.

| Quantity | Unit | Components | Standard | Published by | Needed by |
| --- | --- | --- | --- | --- | --- |
| `temperature` | K | 1 | [ISO 80000-5:2019](standards.md#thermodynamic-quantities) | `heat.T`, `fluid.T` | `em.temperature`, `acoustics.temperature`, `fluid.wall_temperature`, `struct.temperature` |
| `heat_source_density` | W/m³ | 1 | ISO 80000-5:2019 | `em.loss_density`, `particles.wall_heat`, `fluid.wall_heat`, `source.q` | `heat.source`, `relaxation.source` |
| `energy_density` | J/m³ | 1 | [ISO 80000-4:2019](standards.md#mechanics-quantities) | `relaxation.u` | |
| `displacement` | m | 3 | [ISO 80000-3:2019](standards.md#space-time-quantities) | `struct.u` | |
| `velocity` | m/s | 3 | ISO 80000-3:2019 | `fluid.u`, `struct.v`, `rigid.velocity`, `lagrangian.velocity` | `lagrangian.carrier_velocity` |
| `acceleration` | m/s² | 3 | ISO 80000-3:2019 | the environment's `gravity` | `fluid.gravity`, `struct.gravity`, `rigid.gravity`, `lagrangian.gravity` |
| `vorticity` | 1/s | 3 | ISO 80000-3:2019 | `fluid.vorticity` | |
| `stress` | Pa | 6 (xx, yy, zz, yz, xz, xy) | ISO 80000-4:2019 | `struct.stress` | |
| `equivalent_stress` | Pa | 1 | ISO 80000-4:2019 | `struct.von_mises` | |
| `yield_utilisation` | 1 | 1 | ISO 80000-4:2019 | `struct.yield_ratio` | |
| `force_density` | N/m³ | 3 | ISO 80000-4:2019 | | `rigid.force_density` |
| `pressure` | Pa | 1 | ISO 80000-4:2019 | `fluid.p` (gauge), the environment | |
| `density` | kg/m³ | 1 | ISO 80000-4:2019 | `fluid.rho`, the environment | |
| `mach_number` | 1 | 1 | [ISO 80000-11:2019](standards.md#characteristic-numbers) | `fluid.mach` | |
| `aeroacoustic_source` | Pa/m² | 1 | Lighthill's source term (docs/physics/fluids.md) | `fluid.lighthill` | |
| `body_index` | 1 | 1 | HEM's own | `rigid.body_id` | |
| `sound_pressure` | Pa | 1 | [ISO 80000-8:2020](standards.md#acoustic-quantities) | `acoustics.p` | |
| `sound_particle_velocity` | m/s | 3 | ISO 80000-8:2020 | `acoustics.v` | |
| `sound_pressure_rms` | Pa | 1 | ISO 80000-8:2020 | `acoustics.p_rms` | |
| `sound_pressure_level` | 1 (dB re 20 µPa) | 1 | ISO 80000-8:2020 | `acoustics.spl` | |
| `electric_field` | V/m | 3 | [IEC 80000-6:2022](standards.md#em-quantities) | (transient modules, to come) | |
| `electric_field_rms` | V/m | 3 | IEC 80000-6:2022 | `em.e_rms` | |
| `magnetic_field_strength` | A/m | 3 | IEC 80000-6:2022 | (transient modules, to come) | |
| `magnetic_flux_density` | T | 3 | IEC 80000-6:2022 | the environment's `magnetic_field` | |
| `current_density` | A/m² | 3 | IEC 80000-6:2022 | (transient modules, to come) | |
| `current_density_rms` | A/m² | 3 | IEC 80000-6:2022 | `em.j_rms` | |
| `irradiance` | W/m² | 1 | [ISO 80000-7:2019](standards.md#radiation-quantities) | the environment | |
| `amount_concentration` | mol/m³ | 1 | [ISO 80000-9:2019](standards.md#physical-chemistry-quantities) | a fluid scalar in mol/m³ | |
| `mass_fraction` | 1 | 1 | ISO 80000-9:2019 | a fluid scalar in 1 | |
| `passive_scalar` | any | 1 | HEM's own | any other fluid scalar | |
| `number_density` | 1/m³ | 1 | ISO 80000-9:2019 | `lagrangian.number_density` | |
| `mass_concentration` | kg/m³ | 1 | ISO 80000-9:2019 | `lagrangian.mass_density` (the particles' mass per volume) | |
| `volume_fraction` | 1 | 1 | ISO 80000-9:2019 | `lagrangian.volume_fraction` | |

Notes:

- `heat_source_density` is the one power density: couplings that carry it count the energy
  they move (see "Energy bookkeeping") and move it conservatively.
- `em.e_rms` is the root-mean-square of each component of the time-harmonic electric field,
  `sqrt(<E_c²>)`, the cycle mean of `E_c²` over the four Yee edges of that component around each
  cell; `em.j_rms` is `σ_eff e_rms` with the effective conductivity `σ + ω ε0 ε''` of the
  material at the cell's centre, the current that dissipates the loss. The microwave-slab test
  (`unit.heat_em`) checks `e_rms` in front of a lossy slab against the standing wave of the
  transfer-matrix solution within 3 % of the incident RMS field (with the reflection plane fitted
  within 1.5 cells of the slab's face: where the staircased face sits, and the phase the
  numerical dispersion adds over the round trip through the slab; CI finds 1.1 mm at 1 mm cells,
  with the field within 2.8 %), and, in every cell inside the
  slab away from its faces, `Σ j_rms² / σ` against the loss density within 1e-5 (the two are
  the same sum there; at the faces the loss goes only to the lossy cells, as the loss density
  has always done).
- The magnetic field and the instantaneous fields of transient electromagnetics have names in
  the catalogue already; no world module publishes them yet (the time-harmonic module averages
  `E²` only).
- A plugin module outside the built-in kinds has no ports: its fields have no quantity and are
  coupled by their own names, with units checked as before.

## Couplings found, not only declared

The world does not wait for every coupling to be written down. From the scene alone (which
modules are on, their regions, the objects and materials they share, the sources and their
power) the advisor (`src/world/advisor.c`) finds where two physics interact and puts each
interaction in one of three classes, as PLAN.md Phase 13b item 13b.1 sets out:

| Class | When | What HEM does |
| --- | --- | --- |
| wired | Both modules are on, they share an object, and one publishes a heat source the other reads: EM losses into heat (`em.loss_density` → `heat.source`, time-averaged, conservative), particle impact heat into heat (`particles.wall_heat` → `heat.source`) | The coupler adds the coupling when the world is built, and it reports the energy it carries like any other. Shown in the health list as "Coupled", with **Not now** to keep the two apart (`world.auto_couplings: false` does it for every one). When two providers could feed one heat module, neither is wired; both are proposed. |
| proposed | Both modules are on and share an object, but whether the coupling matters depends on size | Estimated first and offered with the estimate in words; applied only on a yes (**Couple**), as one undo step. |
| suggested | The interaction needs a module that is off | "Turn on Heat" (or Structures) with the estimate; HEM never turns a module on by itself ([DESIGN.md](../DESIGN.md), rule A.4). |

The interactions it knows today, with the measure that decides and the threshold:

| Interaction | Class | Estimate | Shown when |
| --- | --- | --- | --- |
| EM losses heat an object | wired; suggested with heat off | the power a continuous-wave plane wave deposits: incident intensity `E0² / (2 η0)` on the object's cross-section times the fraction a slab of the object's thickness absorbs at normal incidence (transfer matrix); the object's temperature rise from it | wired: always; suggested: a rise of 1 K or more |
| Particles heat what they strike | wired; suggested with heat off | the beam power `I V` (current times energy per charge) | wired: always; suggested: a rise of 1 K or more |
| Heat changes temperature-dependent EM materials | proposed | the relative change of ε_r or σ of a material in the EM module's `dependence` over the expected rise (a resonance moves by about half the permittivity change; [IEC 80000-6:2022](standards.md#em-quantities)) | 1 % or more |
| Heat causes thermal stress | proposed (static structures); suggested with structures off | `E α ΔT` of a fully restrained part against its yield strength (against 100 MPa when none is given) | 1 % of the yield strength (proposed), 10 % (suggested) |
| Heat changes the speed of sound | proposed | `Δc / c = ΔT / (2 T)` | 1 % or more |
| A flow and a heated solid (conjugate heat transfer) | proposed (both couplings in one step, through `fluid.setup` with `conjugate_with`) | the solid's expected rise above its surroundings | 1 K or more, while the heat module's source is free |

The expected temperature rise of the objects a heat module covers is the smaller of
`P t / (ρ c V)` over the world's `end_time` and the steady rise `P / (h A)` with
`h = 10 W/(m² K)`, the order of natural convection in air, over the objects' surface, plus the
distance of the module's initial temperature from the ambient one. `P` adds the module's own
sources, the EM losses and the beam power. These are first estimates, never the answer: their
job is to tell whether a coupling is worth running. The tests (`unit.coupling_advice`) check
that the EM power estimate of the microwave slab is within 10 % of what the coupled run then
carries (it is the transfer-matrix power, within about 1 %), that each fixture gives the advice
it must and no other, and that decoupled cases (a lossless slab, a field too weak to warm
anything, structures that cannot take a temperature or a material that does not expand, a flat
temperature table, a heat module that neither heats nor starts away from the ambient) give
none.

Each item has an id (`couple:em.loss_density>heat.source`, `conjugate:heat<>air`,
`suggest:heat@slab`), the operator calls that apply it (one undo step) and a key, the order of
magnitude of its estimate. **Not now** stores `{id, key}` in `world.dismissed`; the item stays
hidden until its estimate changes by an order of magnitude, a new reason. The app shows the items
under the pre-run checks (the first slice of the health list); MCP gives the same items, calls
and undo step (`coupling_advice`, `coupling_apply`, `coupling_dismiss`).

Not covered yet: structure and acoustics (no module publishes a wall velocity for the sound
field to take), the particles' own fields (they run self-consistently on the FDTD grid already),
and estimates for sources other than a continuous plane wave (a dipole's absorbed power is
reported by the wired coupling once the run starts, and no suggestion is made without an
estimate).

## Validity limits

Each physics model states what it assumes, where it holds, the standards it follows and its
validation evidence: its **model card** (`src/world/validity.c`; MCP `model_card`), the first
slice of the knowledge layer of PLAN.md Phase 13b item 13b.7. HEM checks the limits it can
measure and warns, with the numbers, the reason and the model to use instead, when a scene leaves
a model's range before it runs, or when a world's fields leave it after steps. The app lists the
warnings under the pre-run checks ("Outside the model: ... Instead: ..."), reading a world's
fields only while it stands still (paused or done), so a run is never slowed; MCP
`validity_check` gives the same list for a scene, or with `world` for an open world as well.

| Model | Limit | Holds | Checked | Outside it |
| --- | --- | --- | --- | --- |
| Electromagnetics (FDTD) | cells per shortest wavelength in the materials | 10 or more | before the run, by the pre-run checks | smaller cells |
| | lumped port length / free-space wavelength at the highest frequency | below 0.1 (the lumped-element condition) | before the run | a shorter gap, or a plane wave or distributed source |
| | cell / skin depth `sqrt(2 / (ω μ σ))` of a good conductor (σ > ω ε0 ε_r) | 1 or less | before the run | a perfect conductor when its loss does not matter, or cells of half the skin depth |
| Particles ([Birdsall and Langdon](standards.md#pic)) | cell / Debye length `sqrt(ε0 kT / (n e²))` of a plasma | 1 or less (else grid heating) | before the run | cells no larger than the Debye length |
| | plasma frequency × time step | 0.2 or less (above 2 the leapfrog push is unstable) | before the run | a smaller time step |
| Acoustics | shortest sound wavelength / cell | 10 or more (about 1 % phase error per wavelength) | before the run | smaller cells |
| | peak acoustic pressure / (ρ c²) (the acoustic Mach number) | 0.01 or less (about 154 dB in air) | before the run | the compressible flow solver, which steepens waves and forms shocks |
| Structures | shortest shear wavelength / cell (dynamic analysis) | 10 or more (15 along a free surface) | before the run | smaller cells |
| | largest von Mises stress / Young's modulus (the strain) | 0.01 or less (small strain) | after steps | a large-deformation model (material point method ([Sulsky et al. 1994](standards.md#mpm)), Phase 6) |
| | largest von Mises stress / yield strength | 1 or less | after steps | a plasticity model (material point method, Phase 6) |
| Fluid flow | flow speed / speed of sound (lattice Boltzmann, projection) | below 0.3 (low Mach) | before the run (`velocity_scale`) and after steps (`u`) | the compressible solver |
| | expansion coefficient × temperature difference (Boussinesq, β = 1/T of a gas) | 0.1 or less | after steps (`T`) | the compressible solver with heat |
| Heat | temperature against each material's property tables | inside the table (beyond it the end value is held) | after steps | extend the table |
| | highest temperature / boiling point | below 1 (melting is modelled, boiling is not) | after steps | a two-phase model (planned) |
| Particles and droplets (Lagrangian) | particle diameter / cell | below 1 (point particles) | documented | resolved bodies |
| Rigid bodies | distance moved in one step / smallest half size | below 1 (no continuous collision detection) | documented | a smaller time step |

`unit.validity` checks every card (assumptions, standards, evidence and at least one limit for
every module kind and the FDTD solver) and makes each checked limit fire on a fixture just
outside it (5 to 20 % past the bound) and stay quiet on the same fixture just inside, with
nothing else reported.

## Time: windows, sub-steps and couplings

The world advances in synchronisation **windows** (`hem_world_step(w, dt)`). In each window every
module takes as many of its own steps as its `stable_dt` needs (sub-cycling): an
electromagnetic module may take thousands of femtosecond steps while a heat module takes one.

| Kind | Behaviour | Use |
| --- | --- | --- |
| `HEM_COUPLE_DIRECT` | The consumer gets the provider's field at the start of the window and holds it over the window. First order in the window length. | Weak or one-way coupling. |
| `HEM_COUPLE_TIME_AVERAGED` | The provider's field averaged over a window (over all its sub-steps) is delivered for the next window. | Fast physics feeding slow physics: cycle-averaged EM loss heating a body. |
| `HEM_COUPLE_PICARD` | The window is repeated: modules are restored from a checkpoint and the exchange uses `(1 - theta) * start + theta * end`, until the exchanged fields change by less than the tolerance. With `theta = 0.5`, second order. | Stiff two-way coupling: conjugate heat transfer, temperature-dependent materials. |

Modules in a Picard coupling must implement `checkpoint` and `restore`, and cannot also provide a
time-averaged field.

### Fields left on the GPU

A module that steps on a GPU need not read its results back after every step. Instead of
writing a provided field it can mark the field pending (`hem_world_field_pending`, in
`src/world/world_internal.h`); the world then calls the module's `provide` callback to bring
the field up to date before anything reads it: a coupling at the start of a window, a
time-averaged or Picard exchange, `hem_world_field_data`, `hem_world_field_at`, a checkpoint,
or `hem_world_sync`. The values are the same bits; only the moment of the copy changes. The
heat module works this way ([heat](physics/heat.md#cpu-and-gpu)), so a run whose temperatures
nobody reads between windows keeps them on the GPU.

## Energy bookkeeping

For couplings that carry a cell-centred power density (`W/m^3`), the world integrates the field
over the source and destination regions at each exchange and accumulates **energy sent** and
**energy received** (`hem_world_coupling_stats`). Modules report the energy they store, receive,
emit and lose (`hem_world_module_stats`), so a run can show where every joule went; the tests
check that the budget closes across two regions with different, misaligned grids.

The budget covers every coupling, not only those that carry energy:

- `hem_world_coupling_energy` gives each coupling (the environment fills too, after the declared
  ones; `hem_world_coupling_count`) with its ends, the catalogue quantity it carries, whether it
  carries energy, and its energy sent, received and **uncovered** (sent minus received: the part
  of the source the destination region does not cover). A time-averaged coupling delivers a
  window's mean in the next window, so it also reports what it holds for its next exchange
  (**pending**) and what its first exchange delivered from the start value before any mean
  existed (**startup**). A coupling that carries a state (a
  temperature, a velocity) or an environment quantity moves no energy itself, and says so; the
  energy such a state causes shows up in the modules it feeds.
- `hem_world_module_energy` gives each module's stored energy, its **change** since the world
  was set up, what it reports taking in, emitting and losing, and the part that came from
  couplings (**received**) and went into them (**sent**), and what its couplings **took** from
  it (sent, less the start-up, plus what is pending).
- `hem_world_energy` adds them up, with the energy **no coupling accounts for**: what a module
  emitted beyond what its couplings took, plus what a coupling delivered beyond what the
  module took in. It is zero, to rounding, when every joule that left one module arrived in
  another. A source that varies within a window shows here too: a time-averaged coupling takes
  the window's mean from the values at its sub-steps, so a module with few sub-steps per window
  and a fast-changing output is carried with that quadrature's error, which this number then
  reports.

The start of the budget (each module's stored energy at setup, each coupling's start-up energy)
is saved in the checkpoint (`BUDG` chunk), so a resumed run reports the same change. A checkpoint from before the chunk
existed still loads; its change is then unknown (NaN) until a new world is set up.

`unit.energy_budget` closes the budget on one cross-domain world: a 2.45 GHz plane wave heats a
lossy slab (EM to heat: energy), the slab's temperature feeds its temperature-dependent
permittivity ([IEC 80000-6:2022](standards.md#em-quantities)) back to EM and a static thermal-stress analysis (states), gravity comes from the
environment, and a reference source feeds an energy store on a coarse, misaligned grid
(energy). Every coupling is reported with what it carries; each energy coupling's sent and
received agree within 1e-6; each sender emitted what its couplings took and each receiver
took in what was delivered, within 1e-6; each receiver's stored change plus losses equals what
it took in, within 1e-6; the unaccounted energy is below 1e-6 of what moved; and a world loaded
from a checkpoint reports the same. `world_status` (MCP) and `hem-cli world` print the same
budget.

## Tests

`tests/unit/test_world.c` builds worlds from three test-only modules (a heat source, a decaying
store of energy, and a linear two-variable system) and checks:

- unit parsing, and the setup errors for missing providers, unit mismatches, Picard modules
  without checkpoints and misuse;
- conservative transfers keep integrals, trilinear transfers are exact on linear functions;
- sub-cycling is exact on a linear equation (37 sub-steps give the same answer as one, and the
  analytic one);
- the energy budget closes between a fine source region and a coarse, misaligned consumer;
- time-averaged coupling delivers the window mean of a fast oscillation;
- Picard coupling converges at second order where explicit exchange is first order.

`tests/gpu/test_gpu_numerics.c` checks the GPU transfers against the CPU ones, including a pair of
regions a kilometre from the origin.

## Checkpoints

`hem_world_save` / `hem_world_load` (and the `_memory` variants) store the whole state of a
set-up world: its time, every module's checkpoint blob, every field, and each coupling's running
average and statistics. A world loaded from a checkpoint continues bit for bit like the original
(the tests compare the serialised state after the same windows). Uses: stop and resume long
multiphysics runs, and branch one state into several what-if runs. A project file
([docs/hem-format.md](hem-format.md)) keeps a world's checkpoint as its `run/world` chunk, so the
app, `hem-cli world --save-project / --resume` and MCP ([MCP 2026-07-28](standards.md#mcp)) `project_save` / `project_open` save and
resume worlds the same way.
Writing and reading a checkpoint file checks every write, seek and close, so a full disk or a
cut-short file is an error, never a checkpoint that looks complete.

File layout (little-endian):

| Part | Contents |
| --- | --- |
| Header (24 bytes) | `HEMWORLD`, version (1), chunk count, flags (0), CRC-32 of the 20 bytes before it |
| Chunk | tag, reserved (0), payload length (u64), payload, CRC-32 of the whole chunk before it |
| `TIME` | world time (f64) |
| `BUDG` | module count (u32), each module's stored energy when the budget started (f64), coupling count (u32), each coupling's start-up energy (f64); optional on load |
| `MODL` | module name, then its checkpoint blob |
| `FELD` | field name, value count, values (f32) |
| `CPLG` | coupling index, energy sent / received, exchanges, Picard iterations and last change, averaging time and accumulator |
| `"END "` | empty; nothing may follow |

Loading reads the whole file and checks every size, checksum, name and count against the world
before changing anything, so a truncated, damaged or mismatched file is refused and the world is
left as it was (the tests truncate the file at thousands of lengths, change bytes everywhere and
apply random mutations). Files are limited to 64 GiB. Compression is not done yet: the flags
word is reserved for it. Every module that advances must implement `checkpoint` and `restore`;
a restore blob may sit at any alignment, so modules copy from it rather than casting it, and
check every count in it (steps, solves) is a whole number its integer type holds before
converting it (`hem_ckpt_count_ok`); a blob that fails is refused like a damaged file. The
loader and the heat and acoustics states are fuzzed (docs/testing.md, "Fuzzing").

## Option schemas and module kinds

Every setting of the world model is described once, in the option schema (`src/schema/`,
the world's sets in `sets_world.c`): one option set
per JSON ([RFC 8259](standards.md#json)) object of the scene format (material groups, `world`, `region`, `physics`, `coupling`,
`output`) and one per module kind (`module.<kind>`), each option with its type, SI unit, range,
default and meaning. The scene loader parses and checks material groups and known modules'
options from these sets, the MCP ([MCP 2026-07-28](standards.md#mcp)) tools check edits against them and publish them
(`world_schema`, `options_schema`), and the app's World pages and material and object
editors are drawn from them, so a setting added in one place
is available to people and agents alike. A CI test (`unit.mcp_world`) sets every option through
MCP and checks every stored key has a set.

The JSON Schema ([JSON Schema 2020-12](standards.md#json-schema)) each option set publishes is checked against the 2020-12 dialect in CI
(`unit.mcp_modern`); a key shared by several options is listed once in `required`.

Module kinds (`src/world/modules.c`) pair a `HemModuleClass` with its option set.
`hem_world_from_scene` builds a set-up world from a scene's regions (`domain` is the
electromagnetic domain), physics entries and couplings. Available now:

| Kind | Publishes / needs | Model |
| --- | --- | --- |
| `source` | publishes `q` (W/m³) | uniform `power_density`, optionally modulated: `P (1 + m sin 2πft)`; its emitted energy is integrated exactly |
| `relaxation` | needs `source` (W/m³), publishes `u` (J/m³) | `du/dt = source - u / tau`, solved exactly with the source held over a step; reports stored, received and lost energy |
| `em` | publishes `loss_density` (W/m³), `e_rms` (V/m) and `j_rms` (A/m²); needs `temperature` (K) when a coupling feeds it | time-harmonic electromagnetics on the domain: the FDTD solver runs the scene's continuous-wave sources until the fields are periodic and averages the absorbed power `½ (σ + ω ε0 ε'') \|E\|²` over whole periods; materials with a `dependence` take ε_r and σ at their objects' mean temperature, solved again when it moves by `temperature_update` |
| `heat` | publishes `T` (K); needs `source` (W/m³) when a coupling feeds it | heat conduction: explicit, backward Euler, Crank–Nicolson or steady; the scene's objects and materials on its grid, boundary conditions, sources, contact resistances; ambient and sky temperatures from the environment (docs/physics/heat.md) |
| `particles` | publishes `wall_heat` (W/m³) | the scene's charged particles (beams, plasmas, emitters) and fields on the FDTD solver (particle-in-cell ([Birdsall and Langdon](standards.md#pic))): it runs for `settle_time`, then sums the kinetic energy the particles carry into metal (objects and PEC walls) over `average_time` and publishes that rate, held steady, on the cells next to where they went in (cells inside objects first), so every joule lands in the metal hit |
| `acoustics` | publishes `p` (Pa), `v` (m/s), `p_rms` (Pa), `spl` (dB); needs `temperature` (K) when a coupling or the environment gives it | linear acoustics: the staggered pressure-velocity scheme, the scene's media and walls on its grid, relaxation and air absorption ([ISO 9613-1:1993](standards.md#air-absorption)), impedance and CPML ([Roden and Gedney 2000](standards.md#cpml)) boundaries, sources, probes and maps; `c(T)` and the ambient gas from the environment (docs/physics/acoustics.md) |
| `fluid` | publishes `u` (m/s), `p` (Pa, gauge), `rho` (kg/m³), `vorticity` (1/s), `lighthill` (Pa/m²); with heat `T` (K) and `wall_heat` (W/m³), and each scalar; needs `gravity` (environment) for buoyancy, and `wall_temperature` (K) and `force_density` (N/m³, a particle module's drag; lattice Boltzmann and projection solvers) when a coupling feeds them | fluid flow by the lattice Boltzmann method (D3Q19 / D3Q27; BGK, TRT or regularised collisions; Smagorinsky and WALE turbulence): the scene's fluids and solid bodies on its grid, walls at their exact place, moving and spinning walls, inlets, outlets, symmetry, periodic faces and a log-law wall function; forces on bodies with drag, lift and Strouhal number, probes, flow rates, mass and energy budgets; heat (natural and forced convection, Boussinesq buoyancy with the environment's gravity, conjugate heat transfer with `heat`) and passive scalars with sources; the ambient gas from the environment (docs/physics/fluids.md) |
| `struct` | publishes `u` (displacement, m), `v` (m/s), `stress` (Pa, 6 components), `von_mises` (Pa) | structural mechanics: elastic waves on the staggered velocity-stress grid ([Virieux 1986](standards.md#velocity-stress)), the scene's solids on its grid (void elsewhere: free surfaces), constant-Q attenuation from the materials' loss factors, free, fixed, symmetry and CPML faces, point forces, explosions, moment tensors, transducers and plane waves, receivers, an exact energy budget (docs/physics/structures.md) |
| `lagrangian` | publishes `number_density` (1/m³), `mass_density` (kg/m³), `volume_fraction` (1), `velocity` (m/s, the mass-weighted mean) and, with droplets or grains with drag, `force_density` (N/m³, their drag on the carrier); needs `gravity` (environment) for ballistic and droplet species, and `carrier_velocity` (m/s, 3 components) and `carrier_density` (kg/m³) when a coupling feeds them (a flow's `u` and `rho`) | particles ([particles](physics/particles.md)): species of tracers that follow the carrier velocity, ballistic point masses under gravity, droplets dragged by the carrier (Stokes or Schiller–Naumann drag ([Stokes 1851, Schiller and Naumann 1933](standards.md#stokes-drag)), gravity, buoyancy; their drag acts back on a coupled fluid), material points of elastic solids, sand and snow (the material point method ([Sulsky et al. 1994](standards.md#mpm)) on the region's grid), SPH ([Monaghan 2005](standards.md#sph)) liquids with fixed wall particles (weakly compressible, sub-stepped within the acoustic limit) and grains with Hertz–Mindlin contacts, friction and rolling resistance against each other, the walls and the ground ([Cundall and Strack 1979](standards.md#dem)), from sources that fill a box or feed it at a rate, in one store sorted by cell every step (the same order on the CPU and the GPU), with absorbing, reflecting and periodic faces; frames recorded for replay; checkpoints bit for bit |
| `rigid` | publishes `body_id` (1: which body covers each cell, 0: none) and `velocity` (m/s, the bodies' rigid velocity on their cells); needs `gravity` (environment) and `force_density` (N/m³, 3 components) when a coupling feeds it | rigid-body dynamics: scene objects as bodies with mass, centre of mass and inertia from their shape and density (analytic, or summed over the region's cells), fixed and kinematic bodies, a [velocity Verlet](standards.md#rattle) step with the rotation by the [DLM splitting](standards.md#rigid-splitting), ball and hinge joints held after every step, contacts against a ground plane and between spheres, boxes and cylinders with a [coefficient of restitution](standards.md#rigid-contact) and Coulomb friction, the coupled force density summed into each body's force and torque, per-body series and an energy budget (docs/physics/rigid.md) |

Electromagnetics in a world is the time-harmonic form: it answers "how much power does this
continuous wave deposit", which is what slow physics needs. Transient electromagnetics
(pulses, S-parameters ([Kurokawa 1965](standards.md#s-parameters)), far fields) still runs with `run` / `hem-cli run`; the `particles` module samples a particle-in-cell run for the heat its particles leave in metal.

`source` and `relaxation` are small reference modules with exact solutions, for building and
testing couplings, checkpoints and the energy budget end to end. A module kind may also
*prepare* its configuration from the scene for its region's grid (`HemModuleKind.prepare`):
`heat` paints the objects' materials on its cells, resolves sources and contacts to cells, and
takes the environment, so the world itself never holds a pointer into the scene. Module kinds
may keep their option sets with their code (`src/heat/heat_options.c`); the registry joins
them. `em` is a known kind that still runs outside the
world (the `run` tool) until the electromagnetic module is wrapped.

## Anywhere, at any scale: frames, units and the environment

### Reference frames

A world has a tree of frames. Frame 0, `root`, is inertial: the centre of a planet, of the Sun,
or a lab. Below it:

| Kind | Placement in its parent |
| --- | --- |
| `fixed` | an origin and an orientation (axis and angle) |
| `rotating` | as fixed, and turning about `axis` at `rate` rad/s since `epoch` (a planet's body-fixed frame: Earth 7.2921159e-5 rad/s) |
| `moving` | as fixed, its origin moving at `velocity` m/s since `epoch` (a vehicle, an orbiter in a straight-line approximation) |
| `enu` | East-North-Up at `lat`, `lon`, `height` on the parent body's ellipsoid (`equatorial_radius`, `flattening`; WGS84 by default) |

Regions and objects are placed in frames (`"frame"` in scene format version 2). Points and
vectors move between any two frames at any time (`hem_world_frame_point`,
`hem_world_frame_vector`). Everything is double precision on the CPU. On the GPU each region
works relative to its own origin (its *floating origin*: `hem_world_to_local` /
`hem_world_from_local`), so a 1 mm grid a hundred million kilometres from the root keeps its
precision in float; the tests check exactly that.

### Unit scales

A module can work in its own units: an atomic-scale module in nanometres, femtoseconds and
electronvolts, an orbital one in kilometres and hours. It declares its length, time and energy
units in SI (`"units": {"length": 1e-9, "time": 1e-15, "energy": 1.602176634e-19}` on its
physics entry, or `hem_world_set_unit_scales`). Its fields then hold values in its units,
`advance()` gets times in its time unit and `stable_dt()` answers in it. The world converts
every value that crosses a coupling, through SI (mass follows as energy × time² / length²;
current, temperature, amount and luminosity stay SI). Field reads, outputs and the energy budget
are SI. The tests run the same physics with one module in SI and in millimetres, milliseconds
and microjoules and get the same answer.

### Environment

Modules read their surroundings from the world instead of constants:

| Quantity | Unit | Models |
| --- | --- | --- |
| `gravity` | m/s² (3 components) | none, uniform vector, point mass `GM` with an optional J2 term (linear inside the body's radius) |
| `magnetic_field` | T (3 components) | none, uniform vector, dipole |
| `pressure`, `temperature`, `density` | Pa, K, kg/m³ | ambient values, and a composition by mole fraction |
| `irradiance` | W/m² | a distant source (with its direction) and a background temperature |

A module that requires a field with one of these names (and its unit) and no coupling feeding it
gets it from the environment, evaluated at its own samples in its region's frame at the start of
each window. A vacuum is simply an environment with zero pressure; another planet is a
different `GM`, radius and ambient. Presets for Earth, Mars, the Moon, orbits and vacuum come
with Phase 7.0; until then every value is set by hand or by an agent through MCP. Gravity here
is gravitation only: a module in a rotating frame adds the frame's own centrifugal and Coriolis
terms.

### Option types and flags

The schema describes any entity's properties, not only physics modules, so the same mechanism
serves the CAD, electronics and content parts of the document as they arrive:

| Type | Values |
| --- | --- |
| `number`, `integer` | in `[min, max]` (an exclusive minimum where marked), with an SI unit |
| `boolean`, `string`, `enum` (with `choices`) | |
| `vec3` | three numbers, or one for all three |
| `property` | a number, `{value}`, or a table against temperature |
| `name`, `field` (`module.field`), `path` (relative, inside the output folder) | |
| `reference` | the name of another entity of the kind given (`frame`, `region`, ...); `""` is the default |
| `object` | a nested object described by another set |
| `map` | names to numbers (a composition) |
| `array` | a list of objects of another set, or of numbers in range |

Flags: `animatable` (may change over time: keyframes and drivers will use it), `readonly`
(computed, shown but not edited), `advanced` (tucked away in editors). `world_schema` publishes
all of it, with a JSON Schema ([JSON Schema 2020-12](standards.md#json-schema)) per set.

## From the command line and the API

`hem_world_build` builds a set-up world from a loaded scene, exactly as the app and the MCP
server do; `hem_scene_json_set` sets one property of a scene document by its path, checked
against its option. `hem-cli world scene.json` puts them together:

```text
hem-cli world examples/world/heat_board.json --until 600 --heat-scheme crank_nicolson \
    --set physics/heat/sources/0/power=5 --ambient 308 \
    --probe heat.T@0.03,0.03,0.0046 -o chip.csv --save-checkpoint board.ckpt
```

It prints every published field's minimum, maximum and mean and each module's energy budget
at the end; `--load-checkpoint` resumes a saved run.

## Operators and undo

Every change to a scene is an **operator** (`src/doc/`): a named action with parameters described
by an option set, a precondition and an execution. The built-in ones are `scene.patch`,
`item.add`, `item.update`, `item.remove`, `item.duplicate`, `property.set`, `property.unset` and
`material.physics`. The MCP edit tools are made of them, and the app and scripts will use the
same ones, so every way of editing a scene does the same thing and lands in the same undo
history.

The history keeps each step as two JSON merge patches (undo and redo) between the stored scenes,
up to 1000 steps per scene; a new step after an undo drops the steps that were undone. A
**batch** runs several operators as one transaction: if one fails, or the scene loader refuses
the result, nothing changes; otherwise it is one undo step. Properties are addressed by path:
segments separated by `/`, list entries by index or by name
(`materials/copper/thermal/conductivity`, `regions/0/cell`, `world/end_time`), and checked
against their option when the schema describes them.
