# Acoustics

The `acoustics` module solves linear acoustics (sound in gases, liquids and anything treated as
a fluid) on a region of the world engine (docs/world.md). Like every module it reads its
geometry, materials and surroundings from the one scene: objects paint their materials on the
region's cells, each material's `acoustic` group gives its speed of sound, density and
attenuation, the environment gives the ambient gas (its composition, pressure and temperature),
and a coupling can bring each cell's temperature from a heat module, so the speed of sound
follows `c(T)`.

## Equations

    rho dv/dt + sigma rho v = -grad p + f
    dp/dt + sigma p = -K0 div v + sum_k dK_k dr_k/dt + K0 q
    dr_k/dt = -div v - r_k / tau_k

`p` is the sound pressure ([ISO 80000-8:2020](../standards.md#acoustic-quantities)) (the deviation from the static pressure), `v` the particle velocity,
`rho` the density and `K0 = rho c^2` the bulk modulus. The sources are a volume flow per volume
`q` (monopoles) and a force per volume `f` (dipoles).

- **Attenuation at every frequency alike**: `sigma = c alpha` damps both equations equally (a
  "matched" damping, like a distortionless line), so a wave decays as `exp(-alpha x)` without
  dispersion; `alpha` is the material's `attenuation` in Np/m.
- **Frequency-dependent attenuation** comes from relaxation processes, the acoustic twin of the
  Debye poles of the electromagnetic solver. Process `k` has a relaxation frequency
  `f_k = 1 / (2 pi tau_k)` and a strength `eps_k = dK_k / K0`: below `f_k` the medium has bulk
  modulus `K0`, above it `K0 (1 + eps_k)`, and in between it absorbs. The exact wavenumber of the
  model is `k = (w / c) / sqrt(1 + sum_k eps_k i w tau_k / (1 + i w tau_k))`; for small `eps_k`
  a process absorbs `alpha_k = pi eps_k f^2 f_k / (c (f_k^2 + f^2))`, which has the form of the
  oxygen and nitrogen terms of ISO 9613-1. Materials give up to four processes
  (`relaxation_frequency`, `relaxation_strength`); `air_absorption: iso9613` adds the standard's
  oxygen, nitrogen and classical absorption to the ambient air at each cell's temperature, the
  ambient pressure and the `humidity` (the classical `f^2` term as a process at `c / h`, ten
  times the highest frequency the grid resolves, which keeps it within 1 % below that).

## Speed of sound and density

- A material with an `acoustic` group that gives `sound_speed` carries sound with that speed
  and its `density` (constants or tables against temperature).
- A **gas** follows the gas law at each cell's temperature `T`: `c = sqrt(gamma R T / M)` and
  `rho = p M / (R T)` (so `K0 = gamma p`). Gases are the ambient medium (`background:
  "environment"`, the default), whose molar mass and heat capacity ratio come from the
  environment's composition (ideal-gas mixing of the thermodynamics library's presets: N2, O2,
  Ar, CO2, CH4, H2, He, H2O; dry air without a composition), and materials whose `fluid` group is
  an ideal gas with a molar mass and `gamma` (the library's `air`). `gas_law: false` uses the
  `acoustic` values instead.
- The temperature comes from `temperature_source`: a **coupling** feeding `name.temperature`
  (`heat.T`, for example), the **environment**'s ambient temperature, or the **fixed**
  `temperature` option; `auto` picks the first that exists. When it comes from a field, the
  properties are evaluated again once a cell has moved `property_update` kelvin.
- So a Mars atmosphere is the environment's `ambient` block (CO2 95 %, 610 Pa, 210 K) and nothing
  else: sound there travels at about 229 m/s.

Cells whose material has no speed of sound (no `acoustic` group, or one with only an
`absorption`) are **walls**.

## Numerics

The pressure lives at cell centres and the normal velocity on the faces between cells,
leapfrogged half a step apart: the Yee scheme of the electromagnetic solver with `p` in place of
one field and `v` of the other. Face densities are the mean of the two cells' (so the flux is
continuous across material interfaces); damping is time-centred; each memory variable `r_k` is
integrated exactly over a step for the divergence held over it
(`r <- exp(-dt / tau) r - tau (1 - exp(-dt / tau)) div v`), which is stable however short
`tau` is.

The time step is `courant` (0.9) times the stability limit `h / (c sqrt(3))` (for unequal cells
`1 / (c sqrt(1/hx^2 + 1/hy^2 + 1/hz^2))`) at the fastest high-frequency sound in the region
(`c sqrt(1 + sum eps_k)`), shortened by `speed_margin` (1.1) so the speed of sound may rise
while it runs (a heated region); faster sound than that stops the run with a clear message.
When a coupled temperature arrives before the first step, the step is chosen for it. The
module keeps its own fixed step and takes as many as fit in each window of the world; its time
lags the world's by less than one step.

### Boundaries

`where` is a face of the region's box, `surface` (faces between the medium and walls) or `all`;
a surface entry may name an `entity` or a `material` to apply only to those walls. Later
entries override earlier ones. Faces not listed are rigid; a wall whose material has an
`absorption` coefficient absorbs that much.

| Type | Condition | Discretisation |
| --- | --- | --- |
| `rigid`, `symmetry` | `v . n = 0` | the face's velocity is held at zero |
| `soft` | `p = 0` (a free water surface, an antisymmetry plane) | the impedance below with `Z = 0` |
| `impedance` | a locally reacting surface `Z(w) = R + i w M + K / (i w)` (resistance, mass and stiffness per area: porous layers, panel and membrane absorbers) | over the half cell between the cell centre and the wall, `rho du/dt = (2 / h)(p_c - p_w)` with `p_w = R u + M du/dt + K xi`, time-centred; the face's displacement `xi` is kept when `K > 0` |
| `absorption` | the real `Z` that absorbs the given fraction at normal incidence, `Z = rho c (1 + sqrt(1 - a)) / (1 - sqrt(1 - a))` with the medium's `rho c` | as `impedance` |
| `cpml` | free field: an absorbing layer of the region's outer `cells` | the CFS-CPML of the electromagnetic solver (polynomial grading of order `order`, `kappa_max`, a frequency shift `alpha_frequency`), on the derivatives of both equations; the layer's outer wall is rigid |
| `periodic` | the opposite face continues | both faces of an axis |

### Sources

| Kind | What | Amplitude key | Discretisation |
| --- | --- | --- | --- |
| `monopole` | a breathing point: volume flow `Q(t)` | `flow` (m³/s) | `p += dt K0 Q / V` in its cell, at the half step |
| `dipole` | a point force `F(t)` along `axis` | `force` (N) | `v += dt F / (rho V)` on the face nearest the point |
| `piston` | a disc of `radius` normal to `axis` moving with `u(t)`: a loudspeaker in a wall when it sits on a wall | `velocity` (m/s) | the faces whose centres are in the disc hold `u(t)` |
| `plane` | a sheet normal to `axis` sending plane waves of velocity `u(t)` both ways | `velocity` (m/s) | `p += dt K0 (2 u / h)` on its layer of cells |
| `pressure` | a point held at `p(t)` | `pressure` (Pa) | the cell's pressure is set |

Each source has a signal of peak 1 times its amplitude (the shared signals of
`src/numerics/signal.c`, which the structures module uses too): `gaussian` (60 dB down at `frequency`),
`gaussian_derivative`, `ricker`, `sine` (ramped on over `ramp_cycles`), `tone_burst`
(`cycles` in a Hann window), `chirp` (a linear sweep from `frequency` to `frequency_end` over
`duration`, with 5 % tapers), `impulse` (one step: impulse responses), `noise` (white
Gaussian, standard deviation 1/3, from counter-based random numbers ([Salmon et al. 2011](../standards.md#philox)) so every run and machine
gives the same noise) and `wav` (a recording: PCM 8/16/24/32-bit or 32/64-bit float, any
channel, resampled linearly to the solver's times, times `gain`). Every signal starts after
`delay`. A source may sit on an `entity` (its position is then an offset from the object's
centre), so moving the object moves the source.

### Outputs

- **Fields** of the world (couplings, outputs, the app's views): `p` (Pa), `v` (m/s, 3
  components at cell centres), `p_rms` (Pa) and `spl` (dB re 20 µPa), the last two averaged
  from `spl_start`.
- **Probes**: the pressure every step, interpolated between cell centres (and the particle
  velocity when `velocity` is on): impulse responses, spectra, time of flight. At most
  `max_samples` per probe are kept.
- **Monitors**: maps on a plane (`axis`, `position`) or the whole region: `dft` (the complex
  pressure `int p e^(-i w t) dt` at each of up to 64 `frequencies`, between `start` and `end`)
  or `spl` (the equivalent level `Leq` between `start` and `end`).
- **Energy**: the scheme's discrete energy
  `H = sum p^n p^(n+1) / (2 K0) V + sum rho_f v^2 / 2 V` is exactly conserved in a closed
  lossless box, so the budget closes to round-off: the module reports the energy stored, the
  energy put in by the sources that add (monopoles, dipoles, planes; the work they do in the
  scheme's own energy identity) and the energy lost (absorbed by walls, layers and the medium).

### Devices, checkpoints

The CPU path runs in double precision and is the reference; the GPU path
(`shaders/acoustics.wgsl`) does the same arithmetic in single precision, kernel for kernel, and
records its steps in batches (the sources' values, the maps' switches and their Fourier tables
uploaded once per batch, the probes read back once). `device: auto` uses the GPU from 32768
cells. Checkpoints hold the whole state (fields, memory variables, CPML ([Roden and Gedney 2000](../standards.md#cpml)) and displacement
memories, the maps' sums with their compensations, the probe series, the time step) and restore
bit for bit on either device; one whose step count is not a whole number in range is refused.

## Room acoustics and auralisation

A probe's series is an impulse response when its source is an `impulse` (or any short pulse:
the metrics come from the band-filtered energy, so a gaussian works as well). From it
(`src/acoustics/acoustics_room.c`, [ISO 3382-1:2009](../standards.md#reverberation-time)):

- **Bands**: octaves or third octaves ([IEC 61260-1:2014](../standards.md#octave-bands)), each a sixth-order Butterworth band-pass (a third-order
  prototype in three second-order sections, bilinear transform with both edges prewarped) run
  forwards and backwards for zero phase, its bandwidth set so that the two passes together are
  3 dB down at the band edges; up to the time step's Nyquist frequency. The filters meet the
  class 1 acceptance limits of IEC 61260-1:2014 at every limit frequency, and their effective
  bandwidth is within 0.05 dB of nominal (checked in `unit.acoustics_room`; the mask values as
  reproduced in the open-source pyfar library). Running the filter backwards as well as
  forwards limits the bias of its own ringing on short decays (time-reversed filtering:
  Jacobsen and Rindel, J. Sound Vib. 117 (1987) 187-190); for the forward pass alone, the
  bandwidth-time product B T should stay well above 16. The bands are base-ten bands as IEC 61260-1:2014
  defines them: G = 10^(3/10), exact mid-band frequencies 1000 G^(x/b) Hz (b = 1 for octaves,
  3 for third octaves) named by their nominal frequencies ([ISO 266:1997](../standards.md#preferred-frequencies): 125, 1000, 1250 Hz), and
  edges at G^(-+1/(2b)) times the mid-band frequency. A nominal frequency asked for is mapped to
  its exact mid-band frequency (reported as `midband`); a frequency that is not a nominal one is
  used as given.
- **Onset** of the direct sound where the squared response first comes within 20 dB of its
  peak; **Schroeder**'s backward integration gives the decay curve from there.
- **EDT** (0 to -10 dB), **T20** (-5 to -25 dB) and **T30** (-5 to -35 dB), each the
  least-squares slope extrapolated to 60 dB, with the fit's correlation; **C50**, **C80**
  (early to late energy, dB), **D50** (early to total) and the **centre time**, all as defined in
  [ISO 3382-1:2009](../standards.md#reverberation-time).
- **Sabine** `T = 24 ln10 V / (c S a)` and **Eyring** `T = 24 ln10 V / (-c S ln(1 - a))`
  ([Sabine 1922, Eyring 1930](../standards.md#sabine-eyring)) for a room's volume, surface and
  mean random-incidence absorption ([ISO 354:2003](../standards.md#sound-absorption)); the random-incidence absorption
  of a locally reacting real impedance comes from Paris' integral over angles.
- **Auralisation**: the response resampled to an audio rate (a Hann-windowed sinc, cut off at
  0.95 of the lower Nyquist frequency) and, with a dry recording, convolved with it (FFT: vDSP from Apple's Accelerate framework on macOS, the portable
  transform elsewhere; see [docs/numerics.md](../numerics.md#fft)); written
  as 32-bit float or 16-bit PCM WAV ([RIFF WAVE 1991](../standards.md#wav)), normalised to -1 dBFS or calibrated (`full_scale` Pa).

## Tools

- **Operator** `acoustics.setup` (document undo, `op_call`, `batch`): an object (its region
  follows its bounds) or a region gets an acoustics module with its options, and
  `temperature_from` couples another module's temperature (`heat.T`) into it.
- **MCP** ([MCP 2026-07-28](../standards.md#mcp)): `acoustics_setup`, `acoustics_report`, `acoustics_probe` (series and spectra, paged),
  `acoustics_map` (paged), `acoustics_room` (with Sabine and Eyring) and `acoustics_auralise`
  (docs/mcp.md). Every option is also a property path for `prop_get` / `prop_set`.
- **CLI**: `hem-cli world scene.json` with `--acoustics KEY=VALUE` (every acoustics module),
  `--ac-device`, `--ac-probes FILE.csv`, `--ac-room PROBE [--ac-fraction 3]`,
  `--ac-wav PROBE=FILE.wav [--ac-dry RECORDING.wav] [--ac-rate HZ]`.

## Limits

- WAV files are read with every seek checked; a truncated or damaged file is refused. A data
  chunk that claims more bytes than the file holds is read as far as the file goes (memory
  grows with what is read, not with the claim). 64-bit float samples beyond the 32-bit float
  range read as 0, like NaN and infinity.
- Linear acoustics: small amplitudes, no flow (no convection of sound by a mean flow, no
  nonlinear steepening); solids are treated as fluids (longitudinal waves only), so shear waves
  and structural vibration need the structural module (Phase 5), through the coupling hook.
- Staircase geometry: surfaces follow cell faces. Resolve the shortest wavelength of interest
  with 10 cells or more (the phase error is then below about 1 % per wavelength travelled).
- Locally reacting walls: an impedance reacts to the pressure at its face only (no extended
  reaction of a porous layer's interior).
- The time step follows the fastest sound in the region; a region of water in air runs at
  water's step.

## Validation (CI)

`unit.acoustics` (CPU, double precision) and `gpu.acoustics` (GPU against the CPU) check, with
tolerances fixed from the physics and the discretisation, never loosened:

| Case | Reference | Tolerance |
| --- | --- | --- |
| Point source in free field (56³ cells of 1 cm, CPML, a gaussian 60 dB down at 2 kHz; probes 14 cells along an axis and 8 along a diagonal) | `p = rho Q'(t - r/c) / (4 pi r)` | 2 % of the peak |
| Rectangular room 0.5 × 0.4 × 0.3 m, 2 cm cells, rigid: modes (1,0,0), (0,1,0), (1,1,0), (0,0,1), (0,1,1) | `f = (c/2) sqrt((l/Lx)^2 + (m/Ly)^2 + (n/Lz)^2)`; and the scheme's own dispersion relation `sin^2(w dt / 2) = (c dt)^2 sum sin^2(k_a h / 2) / h^2` | 0.3 %; 0.02 % |
| Plane wave on an absorbing wall (absorption 0.5) and on a mass-spring-damper wall (resonant at 500 Hz), 200 Hz to 1 kHz | `\|R\| = \|(Z - rho c) / (Z + rho c)\|` | 0.02 |
| Rigid and soft walls | `\|R\| = 1` | 0.005 |
| Helmholtz resonator (10 cm cube, 2 × 2 × 4 cm neck, quarter model with symmetry planes, open field) | `f = (c / 2 pi) sqrt(S / (V L_eff))`, `L_eff = L + 1.7 r` | 5 % (the lumped model's own accuracy) |
| A relaxation process (1 kHz, strength 0.1) on a plane wave, 300 Hz to 1.5 kHz | the exact dispersion relation | 3 % |
| ISO 9613-1 at 20 °C, 50 % RH | the standard's 4.66 dB/km at 1 kHz; the relaxation processes against its formula, 125 Hz to 4 kHz | 0.05 dB/km; 1 % |
| Mars atmosphere from the environment alone | the gas law of the mixture | 0.2 % (time of flight) |
| Energy in closed rigid and periodic boxes, monopoles and dipoles | stored = put in | 1e-10 (round-off) |
| A lossy medium | `exp(-2 c alpha t)` | 0.5 % |
| Room acoustics of exponential decays (T60 0.8 s) | EDT, T20, T30; `D50 = 1 - e^(-0.05 k)`, `C80 = 10 log(e^(0.08 k) - 1)`, `Ts = 1 / k` | 0.5 %; 2e-3, 0.02 dB, 1 ms |
| The same under noise, in octave bands 125 Hz to 4 kHz | T30 | 5 % (one noise record) |
| Reverberant room 2 × 1.6 × 1.2 m, every wall absorbing 0.1 at normal incidence (0.18 random), 500 Hz octave | Eyring | 15 % (a rectangular room is not perfectly diffuse) |
| Resampling and convolution | a sine, a delayed impulse | 2e-3, 2 % |
| Checkpoint / restore, repeated runs | bit for bit | exact |
| GPU against CPU (every part of the module at once) | the CPU | 1e-4 of the peak |
| One tool: half a duct heated to 330 K by a heat module coupled through `c(T)` | the first mode from a Sturm–Liouville solution of `-(T g')' + kx^2 T g = mu g` (the gas law at constant pressure) | the shift within 1.5 % |

The measured numbers are printed by the tests in every CI run.
