# Scene file format (schema_version 1, 2 and 3)

A HEM scene is a single JSON ([RFC 8259](standards.md#json)) object. This document describes every key the loader
(`src/scene/scene_json.c`) accepts and every check that `hem_scene_validate`
(`src/scene/scene.c`) applies after parsing.

## General rules

- Units are SI: metres, seconds, hertz, S/m, ohms, amperes, volts.
- `schema_version` is required and must be the integer `1`, `2` for scenes that use the
  [version 2 additions](#version-2-world-and-material-physics) (material physics groups, the
  material library and the world block), or `3` for scenes with
  [design sections](#version-3-design-variables-datums-sketches) (variables, datums and
  sketches). Everything in version 1 means the same in versions 2 and 3, and everything in
  version 2 the same in version 3. `hem_scene_save_json` writes version 1 unless the scene uses
  something of version 2 (then 2) or has a design section (then 3), so scenes without design
  data are written exactly as before, and HEM versions before 1.13 refuse a design document
  with their "unsupported schema_version" message instead of dropping its design.
- Keys are case sensitive.
- Unknown keys are ignored without a warning, at every level. A misspelled optional key
  therefore falls back to its default silently.
- Every key must have the JSON type listed for it: a string key given a number, a boolean
  key given `1` or `"true"`, or a numeric key given a string is an error.
- A **vec3** is an array of three numbers `[x, y, z]`. Every vec3 key also accepts a single
  number, which is used for all three components (`"cell": 0.001` means
  `[0.001, 0.001, 0.001]`).
- Loading stops at the first error and returns one message.
- A scene file may be at most 64 MiB.
- A project file (`.hem`, [docs/hem-format.md](hem-format.md)) holds a scene as its
  `scene.json` chunk, in exactly this format and with the same limit. Relative mesh paths in a
  project's scene resolve against the project's folder, as they do against a scene file's.
  The option schema also describes what a project keeps beside its scene (the sets
  `project.settings`, `project.layout` and the parameters `op.project.save` and
  `op.project.open`); those are not part of the scene.
- A scene file is UTF-8 text ([RFC 3629](standards.md#utf-8)), as JSON
  ([RFC 8259](standards.md#json)) requires: names may use any script (`"Prüfglas"`, `"玻璃"`,
  `"\u00e4"` escapes too). A file that is not UTF-8 (for example one saved in Latin-1) is
  refused with the offset of the first bad byte; nothing in it is read or written back
  damaged. Bad bytes include overlong forms, encoded surrogates and a character cut short.
- Names (materials, objects, sources, probes, monitors, ports, species, particle sources) are
  cut to 47 bytes, always between characters: a name in a script of two to four bytes per
  character holds fewer characters. References to a material or a species (an object's
  `material`, a particle source's `species`, a material's physics groups) are cut the same
  way, so they still find it. Two materials (or two species) whose names are the same once
  cut are duplicates. The scene name is cut to 95 bytes, also between characters.

The loader reads the top-level keys in this order, so errors are reported in this order:
`schema_version`, `name`, `domain`, `time`, `boundaries`, `pml`, `materials`, `objects`,
`sources`, `plane_wave`, `probes`, `monitors`, `far_field`, `ports`, `sparams`, `species`,
`particle_sources`, `particles`. The order of keys in the file does not matter.

`hem_scene_save_json` writes the same format and its output parses back to the same scene. It
refuses (and writes nothing) when a name set through the C API is not UTF-8.

## Top level

| Key | Type | Required / default | Meaning |
| --- | --- | --- | --- |
| `schema_version` | number | required | Format version: `1`, `2` (see [version 2](#version-2-world-and-material-physics)) or `3` (see [version 3](#version-3-design-variables-datums-sketches)). |
| `name` | string | `"untitled"` | Scene title. |
| `domain` | object | required | Grid extent and cell size. See [domain](#domain). |
| `time` | object | required | Run length and time step. See [time](#time). |
| `boundaries` | string or object | all faces `pec` | See [boundaries](#boundaries). |
| `pml` | object | defaults below | CPML ([Roden and Gedney 2000](standards.md#cpml)) settings. See [pml](#pml). |
| `solver` | object | full precision | How the GPU solver stores the fields. See [solver](#solver). |
| `materials` | array | none | User materials. See [materials](#materials). |
| `objects` | array | none | Geometry. See [objects](#objects). |
| `sources` | array | none | Current sources. See [sources](#sources). |
| `plane_wave` | object | disabled | TF/SF plane wave. See [plane_wave](#plane_wave). |
| `probes` | array | none | Point field probes. See [probes](#probes). |
| `monitors` | array | none | DFT plane monitors. See [monitors](#monitors). |
| `far_field` | object | disabled | Near-to-far-field ([IEEE Std 145-2025](standards.md#far-field)) box. See [far_field](#far_field). |
| `ports` | array | none | Lumped ports. See [ports](#ports). |
| `sparams` | object | disabled | S-parameter ([Kurokawa 1965](standards.md#s-parameters)) sweep. See [sparams](#sparams). |
| `species` | array | none | Charged particle species. See [species](#species). |
| `particle_sources` | array | none | Particle beams and plasmas. See [particle_sources](#particle_sources). |
| `particles` | object | defaults below | Particle settings. See [particles](#particles). |
| `ids` | object | none | The document's id seed and counter for stable ids of design items. See [ids](#ids). |
| `feature_types` | array | none | Operators the document defines (custom features). See [feature_types and features](#feature_types-and-features). |
| `features` | array | none | Calls of those operators, evaluated whenever the document changes. See [feature_types and features](#feature_types-and-features). |
| `capabilities` | object | none | The project's capabilities, when it names them. See [capabilities](#capabilities). |

## domain

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `min` | vec3 | required | Lower corner of the domain, m. | `max > min` on every axis. |
| `max` | vec3 | required | Upper corner of the domain, m. | |
| `cell` | vec3 | required | Cell size `dx, dy, dz`, m. | Each `> 0`. At least 2 cells on every axis. |
| `conformal` | boolean | `false` | Conformal PEC: curved PEC surfaces are not staircased. | Must be `true` or `false`. |

The number of cells per axis is `(max - min) / cell` rounded to the nearest integer. An extent
that is not a whole number of cells is rounded without a warning.

`conformal` belongs inside `domain`, not at the top level. It affects only objects whose
material is PEC.

## time

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `steps` | number | one of `steps` / `duration` | Number of time steps. Truncated to an integer. | |
| `duration` | number | one of `steps` / `duration` | Simulated time, s. Used when `steps` is absent or not positive. | |
| `courant` | number | `0.99` | Fraction of the 3D CFL limit. | `0 < courant <= 1`. |
| `dft_decimation` | string or number | `"auto"` | DFT monitors, far-field faces and photon detectors accumulate every N steps instead of every step. `"auto"` picks N from the spectrum of the sources and the plane wave; `1` accumulates every step. | `"auto"` or a whole number 1 to 1024. |

At least one of `steps` and `duration` must be present. If `steps` is positive it is used and
`duration` is ignored. Otherwise the step count is `ceil(duration / dt)`. The resulting step
count must be positive.

The time step is `dt = courant / (c0 * sqrt(1/dx^2 + 1/dy^2 + 1/dz^2))`.

**DFT decimation.** A DFT monitor sums `E(t) exp(-j 2 pi f t) dt` over the run. Sampling the sum
every N steps (each sample weighted by N) gives the same result as long as everything in the
summand stays below half the sampling rate. The fields of a linear simulation hold only the
frequencies the excitation holds, so `"auto"` measures the highest frequency within 120 dB of
the peak of every source's and the plane wave's actual sampled waveform (an FFT), takes the
larger of that and the highest monitor frequency, f_hi, and uses `N = floor(1 / (4 f_hi dt))`
(twice the Nyquist rate for the summand), at most 64. The fields need not have died away by
the end of the run (a charge a current source left behind, a resonator still ringing), so the
sum hands over smoothly to every step over the last 10 sigma steps, sigma = ceil(4.72 N): the
decimated part stays exact. Runs shorter than 40 sigma steps accumulate every step. N is 1
with charged particles (their fields are not limited to the excitation's
spectrum), without sources or a plane wave, or for runs longer than 1048576 steps (the
spectrum is not measured). An explicit number is used as given, so a value above what
`"auto"` would pick can alias. `hem-cli run --dft-decimation N|auto` overrides the file, and
`HemSolverInfo.dft_decimation` reports the N in use.

## boundaries

Boundary kinds:

| Value | Meaning |
| --- | --- |
| `"pec"` | Perfect electric conductor wall. |
| `"cpml"` | Convolutional PML absorber, added outside the domain. |
| `"pml"` | Alias of `"cpml"`. |
| `"periodic"` | Periodic boundary. |

Two forms are accepted.

String form: one kind for all six faces.

```json
"boundaries": "cpml"
```

Object form: one kind per face. The face keys are `x-`, `x+`, `y-`, `y+`, `z-`, `z+`. A face
that is not listed keeps the default `pec`.

```json
"boundaries": { "x-": "cpml", "x+": "cpml", "y-": "periodic", "y+": "periodic",
                "z-": "pec", "z+": "pec" }
```

Constraints:

- An unknown kind is an error.
- `periodic` must be set on both faces of an axis, or on neither.

## pml

Settings for the CFS-CPML (Roden and Gedney). They apply to every face set to `cpml`. The
block is accepted even when no face uses CPML.

| Key | Type | Default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `cells` | number | `10` | Thickness in cells. Truncated to an integer. | `1` to `64`. |
| `order` | number | `3` | Polynomial grading order `m`. | `>= 0`. |
| `sigma_factor` | number | `1` | Scales `sigma_max = factor * 0.8 (m + 1) / (eta0 d)`. | `>= 0`. |
| `kappa_max` | number | `1` | Maximum coordinate stretching. | `>= 1`. |
| `alpha_max` | number | `0.05` | Maximum CFS alpha, S/m. | `>= 0`. |

## solver

| Key | Type | Default | Meaning | Constraints |
| --- | --- | --- | --- | --- |
| `precision` | string | `"full"` | `"full"`: the fields are 32-bit floats, binary32 of [IEEE 754-2019](standards.md#ieee-754). `"preview"`: **preview speed**, the GPU keeps E and H in 16-bit floats (binary16) and computes in 32-bit; faster, less accurate (see below). For a quick look only: never for results or validation. | `"full"` or `"preview"`. |

The preview precision needs a GPU with 16-bit floats in shaders (the WebGPU `shader-f16`
feature: Apple GPUs, most Vulkan GPUs, D3D12 GPUs with DXC; not D3D12 with FXC, nor
Direct3D 12's software adapter, whose 16-bit arithmetic is less accurate). Elsewhere, and on the CPU
reference solver, it runs at full precision and says so in the log;
`HemSolverInfo.field_precision` and the MCP ([MCP 2026-07-28](standards.md#mcp)) job's `solver.precision` report what ran. It is
only used for fields driven by plane waves: a scene with current sources, lumped ports or
charged particles runs at full precision (a test showed 16-bit storage loses the near field of
a current source). H is
stored as 256 H, so both fields sit in the range of binary16 (6.1e-5 to 65504 at full
relative precision): a field above 65504 V/m overflows, so the preview is for scenes whose
fields stay below that. Everything else (the CPML auxiliary fields, sources, probes, ports,
DFT monitors and the far field) stays in 32-bit floats, and saved runs and projects keep the
fields as 32-bit floats either way, so they open at either precision.

How far the preview is from a full-precision run, and how much faster it is, is measured in
[numerics.md](numerics.md#preview-precision).

## materials

An array of material objects. Objects refer to materials by name.

### Built-in materials

Every scene has two materials that are always present and need no definition:

| Name | Meaning |
| --- | --- |
| `vacuum` | `eps_r = 1`, `mu_r = 1`, lossless. Fills all space not covered by an object. |
| `pec` | Perfect electric conductor. |

A user material may not reuse the names `vacuum` or `pec`; that is a duplicate-name error.

### Material keys

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `name` | string | required | Unique, non-empty name. | No duplicates, including the built-ins. |
| `eps_r` | number | `1` | Relative permittivity ([IEC 80000-6:2022](standards.md#em-quantities)). For a dispersive material this is `eps_inf`. | `> 0` (unless `pec`). |
| `eps_inf` | number | none | Alias of `eps_r`, read only when `poles` is present. If both are given, `eps_inf` wins. | |
| `mu_r` | number | `1` | Relative permeability. | `> 0` (unless `pec`). |
| `sigma` | number | `0` | Electric conductivity, S/m. | `>= 0` (unless `pec`). |
| `sigma_m` | number | `0` | Magnetic loss, ohm/m. | `>= 0` (unless `pec`). |
| `pec` | boolean | `false` | Make the material a perfect electric conductor. | When `true`, the other parameters are not checked. |
| `poles` | array | none | Dispersion terms. | At most 4 poles. |

At most 255 materials in total, including the two built-ins.

### Dispersion poles

The relative permittivity of a dispersive material is (time convention `e^{jwt}`):

```text
eps(w) = eps_inf + sum(poles) - j sigma / (w eps0)
```

Each entry of `poles` is an object:

| Key | Type | Required / default | Meaning and units |
| --- | --- | --- | --- |
| `type` | string | required | `"lorentz"`, `"drude"` or `"debye"`. |
| `delta_eps` | number | `0` | Permittivity change (Lorentz, Debye). |
| `f0` | number | `0` | Lorentz resonance frequency, Hz. |
| `fp` | number | `0` | Drude plasma frequency, Hz. |
| `gamma` | number | `0` | Damping, 1/s (Lorentz, Drude). |
| `tau` | number | `0` | Debye relaxation time, s. |

| Pole | Term | Keys used |
| --- | --- | --- |
| Lorentz | `delta_eps w0^2 / (w0^2 - w^2 + j w gamma)`, `w0 = 2 pi f0` | `delta_eps`, `f0`, `gamma` |
| Drude | `wp^2 / (-w^2 + j w gamma)`, `wp = 2 pi fp` | `fp`, `gamma` |
| Debye | `delta_eps / (1 + j w tau)` | `delta_eps`, `tau` |

All pole keys are read for every pole type; keys a type does not use are ignored.
Validation requires `f0 > 0` and `gamma >= 0` for Lorentz poles, `fp > 0` and `gamma >= 0`
for Drude poles, and `tau > 0` for Debye poles.

```json
"materials": [
  { "name": "alumina", "eps_r": 9.8, "sigma": 0.001 },
  { "name": "water", "eps_inf": 4.9,
    "poles": [ { "type": "debye", "delta_eps": 74.1, "tau": 8.3e-12 } ] }
]
```

## objects

An array of shapes. Every object has these common keys:

| Key | Type | Required / default | Meaning |
| --- | --- | --- | --- |
| `name` | string | `"object<i>"` | Name. `<i>` is the 0-based index in the array. Names need not be unique. |
| `type` | string | required | `box`, `sphere`, `cylinder`, `mesh`, `wire` or `sheet`. |
| `material` | string | required (see `sheet`) | Name of a built-in or user material. Must be defined in `materials` (or be built in). |

### Overlap rule

Objects are painted in array order. Where objects overlap, the object that comes **later** in
the array sets the material ("later wins"). Space covered by no object is `vacuum`.

`wire` and `sheet` are sub-cell objects. They are applied to grid edges, not by this volume
painting.

### box

| Key | Type | Required / default | Meaning and units |
| --- | --- | --- | --- |
| `min` | vec3 | required | Lower corner, m. |
| `max` | vec3 | required | Upper corner, m. |

The box includes its faces.

### sphere

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `center` | vec3 | required | Centre, m. | |
| `radius` | number | required | Radius, m. | `> 0`. |

### cylinder

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `center` | vec3 | required | Centre of the **base** disc, m. The cylinder extends from `center` to `center + height` along `axis`. | |
| `radius` | number | required | Radius, m. | `> 0`. |
| `height` | number | required | Length along the axis, m. | |
| `axis` | string | `"z"` | Cylinder axis: `"x"`, `"y"` or `"z"`. | Any other string is an error. |

### mesh (STL)

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `file` | string | required | Path to a binary or ASCII STL file. | Non-empty; the file must load. |
| `scale` | number | `1` | Factor from file units to metres (for example `0.001` for mm). | `> 0`. |
| `translate` | vec3 | `[0, 0, 0]` | Offset in metres, applied after scaling. | |

Reading a scene or an STL file checks every seek and read; a file cut short is refused with
a message.

A relative `file` path is resolved against the directory of the scene file. A scene file or
project may name only mesh files in its own folder or below it ([Security](#security)). When a
scene is parsed from a string (`hem_scene_parse_json`, text the caller trusts), it is resolved
against the current working directory. On POSIX systems a path that starts with `/` is
absolute; on Windows also one that starts with `\` or has `:` as its second character. `hem_scene_save_json` writes the path relative to the saved file (with `/`
separators) when the mesh is in the same folder or below it, and absolute otherwise, so a
folder with a scene and its meshes can be moved.

The inside test uses the even-odd rule. Meshes should be closed, and separate parts of one
mesh must not overlap.

### wire

A thin PEC wire along one grid axis, modelled below cell size.

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `start` | vec3 | required | First end point, m. | `start` and `end` must differ along exactly one axis. |
| `end` | vec3 | required | Second end point, m. | |
| `radius` | number | required | Wire radius, m. | `> 0`, and below half the cell size on both axes across the wire. |

The material must be PEC (`"pec"` or a material with `"pec": true`). Use a `cylinder` for
thicker conductors. Thin wires can also lower the stable Courant number; the solver reports this.

### sheet

A zero-thickness rectangle.

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `min` | vec3 | required | Lower corner, m. | `min` and `max` equal along exactly one axis (the sheet normal). |
| `max` | vec3 | required | Upper corner, m. | |
| `sheet_resistance` | number | `0` | Surface resistance, ohm per square. `0` means use the material. | `>= 0`. |

- If `sheet_resistance` is `0` or absent, the material must be PEC.
- If `sheet_resistance` is positive, the sheet is resistive and the material is not used.
  In that case `material` may be omitted; it then defaults to `vacuum`.

## sources

An array of electric current elements. Each one is a Hertzian dipole one cell long on one E
component.

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `name` | string | `"source<i>"` | Name; `<i>` is the 0-based index. | |
| `type` | string | `"current"` | Source kind. Only `"current"` is supported. | Any other string is an error. |
| `component` | string | required | Field component: `Ex`, `Ey` or `Ez`. | `Hx`, `Hy`, `Hz` parse but fail validation. |
| `position` | vec3 | required | Location, m. | Inside the domain (faces included). |
| `waveform` | object | required | Time signal; amplitude is a current in A. See [waveforms](#waveforms). | |

Component names are `Ex Ey Ez Hx Hy Hz`. The first letter may also be lower case (`ez`); the
second letter must be lower case.

### waveforms

The `waveform` object is used by sources, `plane_wave` and ports.

| Key | Type | Required / default | Meaning and units |
| --- | --- | --- | --- |
| `type` | string | required | `gaussian`, `modulated_gaussian`, `ricker` or `sine`. |
| `amplitude` | number | `1` | Peak value: A for current sources, V/m for the plane wave, V for ports. |
| `f0` | number | `0` | Centre, peak or carrier frequency, Hz. |
| `bandwidth` | number | `0` | Bandwidth of `modulated_gaussian`, Hz. |
| `f_max` | number | `0` | Frequency where the `gaussian` spectrum is -20 dB, Hz. |
| `delay` | number | `0` | Time offset `t0`, s. A value `<= 0` selects an automatic delay. |

| Type | Signal | Required parameters | Automatic delay |
| --- | --- | --- | --- |
| `gaussian` | `exp(-((t - t0) / tau)^2)`, -20 dB at `f_max` | `f_max > 0` | `4.5 tau` |
| `modulated_gaussian` | Gaussian envelope times `sin(2 pi f0 (t - t0))`; -20 dB at `f0 +- bandwidth/2` | `f0 > 0`, `bandwidth > 0` | `4.5 tau` of the envelope |
| `ricker` | Ricker wavelet with peak frequency `f0` | `f0 > 0` | `1.5 / f0` |
| `sine` | Continuous wave at `f0`, with a raised-cosine ramp over `3 / f0` | `f0 > 0` | none (`0`) |

Here `tau = sqrt(ln 10) / (pi f)`, with `f = f_max` for `gaussian` and `f = bandwidth / 2` for
`modulated_gaussian`. Keys a type does not use are ignored. The required parameters are
checked by validation.

## plane_wave

An axis-aligned plane wave injected through a total-field/scattered-field (TF/SF) box. At most
one plane wave per scene.

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `direction` | string | required | Propagation direction: `+x`, `-x`, `+y`, `-y`, `+z`, `-z`. A bare `x`, `y` or `z` means the `+` direction. | The propagation axis must not be periodic. |
| `polarization` | string | required | E-field axis: `x`, `y` or `z`. A leading `+` or `-` is accepted and ignored. | Must differ from the propagation axis. |
| `box` | object | inset 4 cells from the domain | TF/SF box with `min` and `max` (vec3, m; both required if `box` is given). | `max > min` on every axis. |
| `waveform` | object | required | Incident field; amplitude in V/m. | Same checks as for sources. |

The box may extend beyond the domain. Faces outside the grid are not used, which gives a
one-sided injection (for example for half-space reflection). On periodic axes the box always
spans the full period.

## probes

An array of point probes that record one field component per time step.

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `name` | string | `"probe<i>"` | Name; `<i>` is the 0-based index. Names need not be unique. | |
| `component` | string | required | `Ex`, `Ey`, `Ez`, `Hx`, `Hy` or `Hz` (first letter may be lower case). | |
| `position` | vec3 | required | Location, m. | Inside the domain (faces included). |

## monitors

An array of plane monitors of two kinds: DFT planes (`"dft_plane"`, the default) and photon
detectors (`"photon_detector"`).

A DFT plane records a running DFT of `Ex`, `Ey`, `Ez` on one grid plane.

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `name` | string | `"monitor<i>"` | Name; `<i>` is the 0-based index. | |
| `type` | string | `"dft_plane"` | `"dft_plane"` or `"photon_detector"`. | Any other string is an error. |
| `normal` | string | required | Plane normal: `x`, `y` or `z`. A leading `+` or `-` is accepted and ignored. | |
| `position` | number | required | Coordinate of the plane along the normal, m. | Within the domain extent on that axis. |
| `frequencies` | number or array | required | One frequency, or an array of frequencies, Hz. | 1 to 8 values, each `> 0` and finite. |

### photon_detector

Light seen as particles. The detector records the energy flux of the wave through its plane
at one frequency and draws `photons` detection events from it: each photon lands at a place
with probability proportional to the local flux. Run a scene and the events build up the
pattern the wave predicts, one photon at a time (the app's **Photons** view, the MCP ([MCP 2026-07-28](standards.md#mcp))
`photons` tool and `hem-cli`'s `photons_<name>.csv`).

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `name` | string | `"monitor<i>"` | Name. | |
| `type` | string | required | `"photon_detector"`. | |
| `normal` | string | required | Plane normal: `x`, `y` or `z`. | |
| `position` | number | required | Coordinate of the plane along the normal, m. | Within the domain. Kept one cell away from the domain faces. |
| `frequency` | number | required | Frequency of the light counted, Hz (`frequencies` with one value is also accepted). | `> 0` and finite. The excitation must have energy there. |
| `photons` | number | `10000` | Detection events to draw. | 1 to 10,000,000. |
| `seed` | number | `1` | Seed of the random draw; the same seed gives the same events. | 0 to 4294967295. |
| `min`, `max` | vec3 | the plane inside the PML | Corners of the detector rectangle, m (the component along the normal is ignored). | Both or neither; `max > min` in the plane; each coordinate within ±3.4 × 10³⁸ m (the detector keeps them in 32-bit floats). |

How it works:

- The detector records tangential E on its plane and tangential H half a cell on either side,
  and forms the flux density along the normal at each cell centre,
  `S_n = 2 Re(E x H*) . n`, in J/(m² Hz): the energy that crossed a square metre per hertz
  of bandwidth around the frequency (with the DFT convention `E(f) = sum E(t) e^(-j 2 pi f t)
  dt`).
- Photons are drawn with probability proportional to `|S_n| dA`, each at a uniform position
  inside its cell, from a seeded generator that gives the same events on every platform and
  for any number of CPU threads (photon `i` always takes draws `3i + 1` to `3i + 3` of one
  sequence; see [numerics](numerics.md#photon-detectors-sampling-and-export)).
- The energy through the detector divided by the photon energy `h f` gives the number of
  photons per hertz that the simulated wave carries.

This is the semi-classical picture of detection (Born rule on the classical field). It shows
how a wave pattern appears as single, random detection events. It does not model quantum
states of light such as single-photon sources, entanglement or photon statistics beyond
independent random events.

Example: two slits in a metal screen, lit by a line source, with a detector behind them
(`examples/double_slit.json`):

```json
"monitors": [
  { "name": "screen", "type": "photon_detector", "normal": "z", "position": 0.2,
    "frequency": 10e9, "photons": 20000, "seed": 1 }
]
```

## far_field

A near-to-far-field transformation box, made of six DFT face monitors. It is used for radar
cross section and needs a plane wave.

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `box` | object | required | Box with `min` and `max` (vec3, m), both required. | `max > min` on every axis. Must enclose the plane-wave TF/SF box. |
| `frequencies` | number or array | required | One frequency, or an array of frequencies, Hz. | 1 to 8 values, each `> 0` and finite. |

Constraints: a `plane_wave` must be present, because the RCS ([IEEE Std 686-2024](standards.md#rcs)) is normalised to it. The box lies
in the scattered-field region, so it must enclose the TF/SF box; this is a usage rule and is
not checked by validation.

## ports

An array of lumped sheet ports, at most 8. A port is a Thevenin source (voltage waveform plus
internal resistance) spread over a rectangle of grid edges. Edges run along the port axis from
`min` to `max`. All node columns inside the box on the other two axes are in parallel. The
port voltage is the line integral of E along the axis, positive in the `+axis` direction.

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `name` | string | `"P<n>"` | Name; `<n>` is the **1-based** index. | |
| `direction` | string | required | Port axis: `x`, `y` or `z`. A leading `+` or `-` is accepted and ignored. | |
| `min` | vec3 | required | Lower corner of the port box, m. | `min <= max` on every axis, inside the domain. |
| `max` | vec3 | required | Upper corner of the port box, m. | `max > min` along the port axis. |
| `impedance` | number | `50` | Internal resistance, ohm. | `> 0`. |
| `excite` | boolean | `false` | Drive this port in a plain run. | |
| `waveform` | object | none | Source voltage; amplitude in V. See [waveforms](#waveforms). | Required when `excite` is `true` or when `sparams` is present. |

## sparams

A linear S-parameter sweep. In a sweep each port is driven in turn.

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `start` | number | required | First frequency, Hz. | `> 0`. |
| `stop` | number | required | Last frequency, Hz. | `>= start`. |
| `points` | number | required | Number of frequencies. Truncated to an integer. | A value `<= 0` disables the sweep. |

When the sweep is enabled, at least one port is required and every port needs a valid
`waveform`.

## species

Charged particles (particle-in-cell, [Birdsall and Langdon](standards.md#pic)). A scene with at least one species runs the particle
solver, on the GPU or on the CPU reference solver. At most 16 species.

Particles are macro-particles: each stands for `weight` real particles. They move under the
grid's E and H (B = µ0 H) plus the uniform [static fields](#particles), with the relativistic
Boris push, and their current feeds back into the E update with a charge-conserving scheme
(Esirkepov), so the fields obey Gauss's law without a separate charge solver. A particle is
removed when it enters a PEC object (its charge is counted as collected by that object), the
CPML, or comes within half a cell of a PEC domain face (counted as escaped; its charge is
carried onto the wall, which then holds it as surface charge). On a periodic axis particles
wrap around.

On the GPU, positions and momenta are single precision and the current is summed with
atomic adds, so results match the CPU reference to float rounding, not bit for bit. In a
cell cut by the surface of a PEC object the GPU decides absorption from the interpolated
metal fraction (half or more of the cell's corners by weight), where the CPU reference tests
the object's exact shape.

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `name` | string | `"species<n>"` | Name, referred to by particle sources. | Unique. |
| `preset` | string | none | `electron`, `positron`, `proton` or `ion`; sets `charge` and `mass`. | |
| `charge_state` | number | `1` | `ion`: charge in elementary charges (negative for anions). | Non-zero. |
| `mass_amu` | number | none | `ion`: mass in atomic mass units. | `> 0`; required for `ion`. |
| `charge` | number | from the preset | Charge of one real particle, C. Overrides the preset. | Required without a preset; non-zero. |
| `mass` | number | from the preset | Mass of one real particle, kg. Overrides the preset. | Required without a preset; `> 0`. |
| `weight` | number | `1` | Real particles per macro-particle. | `> 0`. |

The file stores `charge` and `mass` (the preset is not written back).

## particle_sources

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `name` | string | `"particles<n>"` | Name. | |
| `type` | string | required | `beam`, `plasma` or `emission`. | |
| `species` | string | required | Name of a species. | Must exist. |

**beam**: mono-energetic particles enter through a disc during the run. They appear on the
disc (spread over one step of travel in front of it), so put the disc on a metal surface,
such as a cathode, or accept the charge that appears there.

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `center` | vec3 | required | Centre of the disc, m. | Inside the domain. |
| `radius` | number | `0` | Disc radius, m (0: a point). | `>= 0`. |
| `direction` | string | required | Direction of travel, normal to the disc: `+x`, `-x`, `+y`, `-y`, `+z`, `-z`. | |
| `energy_ev` | number | required | Kinetic energy per particle, eV. | `> 0`. |
| `current` | number | required | Beam current, A. | `>= 0`. |
| `waveform` | object | constant | Shape of the current: I(t) = `current` × waveform(t), `amplitude` defaults to 1. Negative values inject nothing. See [waveforms](#waveforms). | |

**plasma**: particles fill a box at t = 0, placed uniformly at random with a Maxwellian
velocity distribution. The fields start at zero, which implies an immobile background of the
opposite charge: the plasma starts neutral.

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `box` | object | required | `{"min": vec3, "max": vec3}`, m; clipped to the domain. | `max > min`. |
| `density` | number | required | Real particles per m³. | `> 0`. |
| `temperature_ev` | number | `0` | Temperature, eV (0: cold). | `>= 0`. |
| `drift` | vec3 | `0` | Mean velocity, m/s. | Below the speed of light. |

**emission**: a space-charge-limited ([Child 1911, Langmuir 1913](standards.md#child-langmuir)) emitting surface (a thermionic or photo cathode with
ample supply). Each step, each cell of the plane releases as much charge as cancels the
field normal to the cathode surface (between the cathode and the plane; Gauss's law), when
that field pulls the species away; in a planar diode this gives the Child-Langmuir current. Particles start on the plane,
at a random place in the cell, with `energy_ev` along `direction`. Their charge is drawn
from one cell behind the plane, so put the plane one cell in front of the cathode (a PEC
wall or object): the cathode then holds the opposite charge. The plane must lie where
particles may be (half a cell or more from a PEC wall, outside the PML).

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `direction` | string | required | Normal of the plane and direction of emission: `+x` .. `-z`. | |
| `position` | number | required | Position of the plane along its normal, m (rounded to the nearest node). | Inside the domain. |
| `box` | object | the whole domain | `{"min": vec3, "max": vec3}`, m: the emitting rectangle on the two other axes. | `max > min` across. |
| `energy_ev` | number | `0` | Kinetic energy at release, eV. | `>= 0`. |

## particles

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `max` | number | `1000000` | Most macro-particles alive at once; more are dropped (and counted). | 1 .. 10⁸. |
| `seed` | number | `1` | Random seed for plasma loading and beam injection. | 0 .. 4294967295. |
| `static_e` | vec3 | `0` | Uniform external E, V/m. Acts on the particles only, not part of the grid fields. | Finite. |
| `static_b` | vec3 | `0` | Uniform external B, T (for example, a focusing solenoid or a magnetron's field). Acts on the particles only. | Finite. |
| `hold_voltage` | bool | `false` | Treat `static_e` as a voltage held by an ideal source between the end walls of its axis (the axis of its largest component): each step the source carries the mean particle current along that axis back, so the voltage across stays put. Without it the gap charges up like a capacitor as current crosses. For a diode between two PEC walls with periodic sides. | Needs `static_e`. |

| `collisions` | object | none | Monte Carlo collisions ([Vahedi and Surendra 1995](standards.md#mcc)) of the particles with a uniform background gas: see [particles.collisions](#particlescollisions). | |
| `secondary_emission` | object | none | Electrons released where charged particles hit metal (ion-induced emission, the gamma of Townsend breakdown ([Paschen 1889, Lieberman and Lichtenberg 2005](standards.md#paschen)), and electron-induced emission): see [particles.secondary_emission](#particlessecondary_emission). | |

### particles.collisions

Charged particles collide with a background gas by the null-collision Monte Carlo method
([Vahedi and Surendra 1995](standards.md#mcc)); the theory, the built-in argon data and the
validation are in [physics/particles.md](physics/particles.md#monte-carlo-collisions-62).

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `enabled` | bool | `false` | Collisions on. The block may stay in the scene switched off. | |
| `gas` | string | `"Ar"` | Name of the gas, for reports. | |
| `pressure` | number | `133.322` (1 Torr) | Gas pressure, Pa; the density is p / (k T) (ideal gas). Give `density` instead to set the density directly. | 0 .. 10⁸. |
| `density` | number | none | Gas atoms per m³; used when `pressure` is absent or 0. | 0 .. 10³⁰. |
| `temperature` | number | `300` | Gas temperature, K: the speeds of the atoms the ions meet and the ions ionisation makes. | (0, 10⁵]. |
| `mass_amu` | number | `39.948` | Mass of one gas atom, u (argon). | (0, 10⁴]. |
| `seed` | number | `1` | Seed of the collisions' random numbers ([Philox](standards.md#philox), keyed by the particle and the step). | 0 .. 4294967295. |
| `sets` | array | `[]` | One entry per colliding species (below). | At most 16, one per species. |

Each entry of `sets`:

| Key | Type | Required / default | Meaning | Constraints |
| --- | --- | --- | --- | --- |
| `species` | string | required | The colliding species. | A species name. |
| `kind` | string | `"electron"` | `electron`: elastic (momentum transfer), excitation and ionisation. `ion`: isotropic elastic and charge exchange of an ion in its parent gas. | |
| `cross_sections` | string | `"argon"` | `argon`: the built-in argon set from published analytic fits; `lxcat`: a file in the LXCat text format ([Pitchford et al. 2017](standards.md#lxcat)) that you supply (electrons only). HEM bundles no LXCat data: its terms do not allow redistribution. | |
| `file` | string | required for `lxcat` | The LXCat file, relative to the scene's folder. Like a mesh file it must lie in that folder or below it (see [Security](#security)) and be a regular file of at most 16 MiB. | |
| `target` | string | `""` | The file's target whose blocks are read (`"Ar"`); empty reads every ELASTIC, EFFECTIVE, EXCITATION and IONIZATION block. ATTACHMENT blocks are refused. | |
| `elastic`, `excitation`, `ionisation` | bool | `true` | Electron processes on or off. | `kind` electron. |
| `ion_species` | string | required when ionising | The species of the ions ionisation makes, next to the new electron. | Opposite charge × weight to the electrons' (one ion per electron keeps the pair neutral). |
| `isotropic`, `charge_exchange` | bool | `true` | Ion processes on or off. | `kind` ion. |

```json
"species": [{ "name": "e", "preset": "electron", "weight": 1e4 },
            { "name": "Ar+", "preset": "ion", "mass_amu": 39.948, "charge_state": 1,
              "weight": 1e4 }],
"particles": { "collisions": { "enabled": true, "gas": "Ar", "pressure": 13.3,
  "temperature": 300, "mass_amu": 39.948, "seed": 1, "sets": [
    { "species": "e", "kind": "electron", "cross_sections": "argon", "ion_species": "Ar+" },
    { "species": "Ar+", "kind": "ion", "cross_sections": "argon" } ] } }
```

### particles.secondary_emission

Charged particles that hit a metal object or a PEC wall of the domain release electrons; the
theory, the yields and the validation are in
[physics/particles.md](physics/particles.md#breakdown-and-secondary-emission-63).

| Key | Type | Required / default | Meaning and units | Constraints |
| --- | --- | --- | --- | --- |
| `enabled` | bool | `false` | Emission on. The block may stay in the scene switched off. | |
| `rules` | array | `[]` | Which impacts release electrons (below); the first rule that matches an impact's species and surface applies. | At most 32. |

Each entry of `rules`:

| Key | Type | Required / default | Meaning | Constraints |
| --- | --- | --- | --- | --- |
| `surface` | string | `""` | Where: an object's name, a material's name (every metal object of it), `walls` (every PEC face of the domain), one face (`x_min`, `x_max`, `y_min`, `y_max`, `z_min`, `z_max`), or empty for every metal surface. | An object, a material, `walls` or a face. |
| `species` | string | required | The impacting species. | A species name. |
| `electrons` | string | required | The species of the released electrons. | A negative species. |
| `yield` | string | `"constant"` | `constant`: `gamma` electrons per impact. `argon_ion`: the energy-dependent fit for Ar⁺ on practical (not baked) cathodes ([Phelps and Petrović 1999](standards.md#argon-see)), times `gamma`. `argon_ion_clean`: their fit for atomically clean metal, times `gamma`. `electron`: the electron-impact yield of [Vaughan 1989](standards.md#vaughan) from `yield_max` and `energy_max_ev`. | |
| `gamma` | number | `0.07` | The constant yield, or the factor on an argon fit (1: as published). | 0 .. 100. |
| `yield_max` | number | `2` | `electron`: the largest yield. | 0 .. 100. |
| `energy_max_ev` | number | `400` | `electron`: the impact energy of the largest yield, eV. | (12.5, 10⁵]. |
| `energy` | string | `"maxwellian"` | Energy of the released electrons: `maxwellian`, the flux of a Maxwellian of temperature `emit_ev` (mean 2 `emit_ev`); `chung_everhart`, the [Chung–Everhart distribution](standards.md#chung-everhart) with work function `emit_ev`, below 50 eV. Directions follow the cosine law about the surface's normal. | |
| `emit_ev` | number | `2` | The temperature or the work function, eV. | (0, 100]. |

The yield is per real impacting particle; with different weights the released macro-particles
are scaled by the weight ratio and rounded at random (at most 8 per impact).

```json
"particles": { "static_e": [0, 0, -23000], "hold_voltage": true,
  "secondary_emission": { "enabled": true, "rules": [
    { "surface": "z_min", "species": "Ar+", "electrons": "e", "yield": "constant",
      "gamma": 0.01, "energy": "chung_everhart", "emit_ev": 4.5 } ] } }
```

Results: `hem-cli run` writes `particles.csv` (totals over time and the charge each object
collected; with collisions also their count, the ionisations, the heat given to the gas and the
energy spent on excitation and ionisation; with secondary emission the electrons released),
`collected.csv`, with secondary emission `emission.csv` (impacts and released electrons per
surface and species) and a printed breakdown verdict, and, with `--particle-dump N`, `particle_dump.csv`; the MCP tools
`particles` and `particle_trace` give totals, energy histograms, phase space and trajectories
(see [mcp.md](mcp.md)).

Pre-run checks warn when the plasma frequency times the time step exceeds 0.25 (an error
from 2, where the run blows up), when cells are more than 3 Debye lengths (numerical
heating), and when the run needs more macro-particles than `max`.

```json
"species": [{ "name": "e", "preset": "electron", "weight": 1e4 }],
"particle_sources": [
  { "name": "gun", "type": "beam", "species": "e", "center": [0, 0, 0.002], "radius": 0.002,
    "direction": "+z", "energy_ev": 5000, "current": 0.5 },
  { "name": "gas", "type": "plasma", "species": "e", "box": {"min": -0.01, "max": 0.01},
    "density": 1e16, "temperature_ev": 2 }
],
"particles": { "max": 2000000, "static_b": [0, 0, 0.05] }
```

## ids

Design items (sketches, their entities and constraints, datums, variables; docs/suite/cad.md)
have a stable `id` beside their `name`: 16 lower-case hex digits that never change and are never
reused, so a reference survives a rename. The document keeps what new ids are made from:

| Key | Type | Meaning |
| --- | --- | --- |
| `seed` | string | 16 lower-case hex digits, drawn when the document got its first id. Two copies of a document edited apart keep apart through their own seeds. |
| `next` | number | The counter of the next id, a whole number from 1 to 2^53. |

Operators add and advance it; it is not edited by hand. A path segment (MCP `prop_get`,
`prop_set`, operators) may name a list item by its id as well as by its name or index; a
16-digit id made only of digits is an id, not an index. A document without design items has no
`ids` and is written exactly as before.

## feature_types and features

A document can define its own operators, **custom features** (docs/suite/cad.md, C0.6). Each
entry of `feature_types` (option set `feature_type`) is one:

| Key | Type | Meaning |
| --- | --- | --- |
| `name` | name | Required. The operator's name: MCP `op_call` runs it by this name, after the built-in operators (a type may not take a built-in name). |
| `title` | string | What people see, and its undo label. |
| `description` | string | One line, as `op_list` shows it. |
| `options` | array | Its parameters, in the schema language `options_schema` describes every set in: `key`, `type` (`number`, `integer`, `boolean`, `string`, `enum`, `vec3` or `name`), `label`, `description`, `unit`, `min`, `max`, `min_exclusive`, `required`, `default` and, for an enum, `choices`. A call's parameters are checked exactly as a built-in operator's are; unknown keys are refused. |
| `body` | object | What it does: a node graph, `nodes` and `outputs` (below). |

Body nodes are `{id, kind, ...}`, at most 128:

- `parameter` with `parameter`: the call's value of that option (a number, integer or boolean
  as a number, a `vec3` as a vector);
- `read` with `path` (a property path, `{key}` filled in with a parameter) and `type`
  `number` (default) or `vector`: a value of the document;
- a node kind with `inputs` (`"id"` or `"id:socket"`, one per input socket, types checked)
  and `params` (numbers): `number` (one number from its param), `add`, `subtract`,
  `multiply`, `divide` (two numbers in, one out), `vector` (three numbers in, a vector out),
  `vector_constant` (a vector from three params), `separate` (a vector in, its three numbers
  out on sockets 0, 1, 2), `vector_add` and `scale` (a vector times a number).

`outputs` (at most 64) are `{node, socket, path}`: the node's output (socket 0 unless given) is
written to the property path, a number or `[x, y, z]`, with `{key}` filled in from the
parameters.

Each entry of `features` (option set `feature`) is a call: `type` (a name of
`feature_types`) and `params`. Whenever an operator changes the document (MCP edit tools, the
app's inspector), every call is evaluated again and its outputs written: the calls are ordered
by the document's dependency graph, so a call that reads what another writes comes after it,
and a cycle is refused with the cycle named ("features/0 -> features/1 -> features/0"), as is
a call that reads what it writes, a call of an unknown type and parameters its type refuses.
The operator that caused it is then refused as a whole and the document stays as it was.
Paths are compared as written, so name a list entry the same way (by name or by index) in
reads and outputs.

A body is a node graph only. Script bodies are not supported: a script language for them is a
later decision, taken with a licence check.

```json
"feature_types": [{
  "name": "lift", "title": "Lift probe",
  "options": [
    {"key": "probe", "type": "name", "required": true},
    {"key": "factor", "type": "number", "unit": "m", "min": 0, "max": 0.001, "default": 0.0001}
  ],
  "body": {
    "nodes": [
      {"id": "f", "kind": "parameter", "parameter": "factor"},
      {"id": "steps", "kind": "read", "path": "time/steps"},
      {"id": "z", "kind": "multiply", "inputs": ["f", "steps"]}
    ],
    "outputs": [{"node": "z", "path": "probes/{probe}/position/2"}]
  }
}],
"features": [{"type": "lift", "params": {"probe": "p", "factor": 0.0002}}]
```

## capabilities

A project shows only the capabilities it has turned on (DESIGN.md, "One tool, not a bundle"):
Modelling, Electronics, Drawings, Project management, each physics (`physics.em`,
`physics.particles`, `physics.heat`, `physics.acoustics`, `physics.fluid`,
`physics.structures`), World, Generate and Content. Turning one off hides it in the app and
refuses its operators; nothing in the document is deleted.

| Key | Type | Meaning |
| --- | --- | --- |
| `on` | array of strings | The capability ids that are on, besides `core`, which every project has. |
| `dismissed` | array of strings | Suggestions the person answered with Not now, by their key (the capability and its reason, `physics.heat:thermal:copper`); a suggestion comes back only when its reason changes. |

```json
"capabilities": { "on": ["physics.heat", "physics.fluid", "world", "project"] }
```

A document without `capabilities` has the capabilities its contents use: sources, ports, probes,
monitors, a plane wave, a far-field box or an S-parameter sweep (or no world modules at all,
as every scene made before the world engine) give `physics.em`; particle species, particle
sources or photon detectors `physics.particles`; each world module its physics (`heat`,
`acoustics`, `fluid`, `struct` and `rigid`: Structures, `em`, `particles`); frames or an
environment `world`. So every existing scene and project opens with what it uses, and nothing
disappears.

The key is changed by the operator `project.capability.set` (File > Capabilities in the app,
MCP `op_call`). It is written only while the set differs from what the contents use: turning a
capability off and on again gives the document back byte for byte. Ids are checked for their
form (lower-case letters, digits, `.` and `_`), so a capability a newer HEM or a plugin adds is
kept by this one. `.hem` projects keep it in their scene chunk.

## Version 2: world and material physics

Version 2 keeps every version 1 key and adds what the world engine needs (docs/world.md):
material properties beyond electromagnetics, the built-in material library, and the description
of a multiphysics world. Today's solver runs the electromagnetic part; the world block is read,
checked and saved so that physics modules can use it as they arrive. In a version 1 file these
keys are ignored, as unknown keys always are.

Unlike the rest of the format, the physics groups are strict: an unknown key inside `thermal`,
`fluid`, `mechanical`, `acoustic` or `phase_change` is an error, so a misspelled property is
never silently dropped.

### Material physics groups

Each entry of `materials` may add these groups. Values are SI. A **property** is a number, an
object `{"value": x}`, or a table against temperature
`{"T": [K, ...], "value": [...]}` (2 to 16 points, temperatures increasing; linear between points,
held constant beyond the ends). A `"source"` key beside a value is allowed and ignored.

| Group | Keys |
| --- | --- |
| `thermal` | `density` (kg/m³), `conductivity` (W/(m K)), `heat_capacity` (J/(kg K)), `emissivity` (0–1): properties |
| `fluid` | `eos` (`"incompressible"` or `"ideal_gas"`), `viscosity` (Pa s, property), `density` (property), `molar_mass` (kg/mol), `gamma`, `surface_tension` (N/m), `expansion` (1/K: volumetric thermal expansion of a liquid, for buoyancy) |
| `mechanical` | `density`, `youngs_modulus` (Pa), `poisson_ratio`, `thermal_expansion` (1/K, linear), `yield_strength` (Pa): properties; `loss_factor` and `shear_loss_factor` (1: damping `1/Q` of compressional and shear deformation) |
| `acoustic` | `density`, `sound_speed` (m/s), `attenuation` (Np/m): properties; `relaxation_frequency` (Hz) and `relaxation_strength` (1): up to four relaxation processes; `absorption` (1): of the material's surfaces where it is a wall to sound |
| `phase_change` | `melting_point` (K), `latent_fusion` (J/kg), `boiling_point` (K), `latent_vaporization` (J/kg): numbers |

Density is one value shared by all groups: it may be given in any of them, HEM writes it in
every group present, and setting or removing it in one group (app, `prop_set`,
`material_physics`) sets or removes it in all. Checks: density, conductivity, heat capacity,
viscosity, Young's modulus, yield strength and sound speed > 0; emissivity ([ISO 80000-7:2019](standards.md#emissivity)) 0–1; Poisson's ratio
between −1 and 0.5; attenuation and phase-change values ≥ 0; an ideal gas needs `molar_mass` > 0
and `gamma` > 1.

### Material library

`"library": "<name>"` in a material entry starts it from the built-in library; the keys given in
the entry then override the library's (electromagnetic keys one by one, physics groups key by
key). The saved file holds the resulting values, not the library reference. The library is
`data/materials/library.json`, built into HEM; every value in it names its source. Materials:
`air`, `water`, `copper`, `aluminium`, `stainless_steel_304`, `glass`, `concrete`
(`hem_material_library_count` / `_name` / `_get` in the C API).

```json
"materials": [
  { "name": "pan", "library": "stainless_steel_304" },
  { "name": "food", "eps_r": 40, "sigma": 1.2,
    "thermal": { "density": 1000, "heat_capacity": 3600,
                 "conductivity": { "T": [273, 373], "value": [0.5, 0.6] } } }
]
```

### world

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `end_time` | number | not set | Simulated time to reach, s (≥ 0). |
| `window` | number | chosen by the world | Synchronisation window between modules, s (≥ 0). |
| `playback_rate` | number | 1 | Simulated seconds per second of playback (> 0). |
| `time_offset` | number | 0 | Playback time at which the simulation starts, s. |
| `auto_couplings` | boolean | true | Wire the couplings two modules that share an object obviously need (one publishes a heat source the other reads) when the world is built; `false`: only the `couplings` listed. docs/world.md, "Couplings found, not only declared". |
| `dismissed` | list | empty | Coupling advice set aside with Not now: `{"id": "suggest:heat@slab", "key": "e+01"}`, the advice's id and the order of magnitude of its estimate then (at most 64). It stays hidden until the estimate changes by an order of magnitude; a wired coupling listed here is not wired. |

There is one time axis: animation and timeline (playback) time is
`time_offset + simulation time / playback_rate`, so a simulation of a microsecond can be shown
over a second of animation, and scrubbing either one moves the other.

### regions

Boxes with their own grids, for modules that do not run on the electromagnetic domain. At most

64. The name `domain` is reserved for the electromagnetic domain.

| Key | Type | Meaning |
| --- | --- | --- |
| `name` | string | Letters, digits, `_` or `-`; unique. |
| `entity` | string | An object the region belongs to: its box is the object's bounds, and follows the object when it changes (then `min` and `max` are not given). |
| `min`, `max` | vec3 | Extent, m; `max` > `min`. Required unless `entity` is given. |
| `cell` | vec3 | Cell size, m; > 0. Same grid limits as `domain`. |

A region with `entity` is the object's **physics aspect**: the modules on it are the physics the
object takes part in. The reference must name an object of the scene; removing the object
without removing the region is refused (the `entity.remove` operator removes both).

### physics

The modules of the world. At most 64. The whole entry is kept as the module's configuration, so
each kind of module documents its own further keys.

| Key | Type | Meaning |
| --- | --- | --- |
| `name` | string | Unique; fields are named `name.field`. |
| `kind` | string | The module: `em`, `heat`, ... (letters, digits, `_`, `-`). |
| `region` | string | A region name, or `domain` (the default). |

When an entry gives `name`, `kind` or `region` more than once, the first is read and a saved
scene keeps only that one, so the file reads back the same.

Module kinds and their own keys: `source` and `relaxation` (reference modules, docs/world.md)
and `heat` (heat conduction: `scheme`, `initial_temperature`, `background`, `boundaries`,
`sources`, `contacts`, `anisotropy`, ...; docs/physics/heat.md) and `acoustics` (linear
acoustics: `background`, `temperature_source`, `air_absorption`, `boundaries`, `sources`,
`probes`, `monitors`, ...; docs/physics/acoustics.md) and `fluid` (fluid flow: `background`,
`lattice`, `collision`, `turbulence`, `velocity_scale`, `mach`, `body_force`, `boundaries`,
`forces`, `probes`, `planes`, ...; docs/physics/fluids.md) and `struct` (structural mechanics:
`analysis`, `background`, `attenuation`, `boundaries`, `sources`, `probes`, ...;
docs/physics/structures.md) and `rigid` (rigid bodies: `gravity`, `time_step`, `ground`,
`bodies`, `joints`, ...; docs/physics/rigid.md) and `lagrangian` (particles: `time_step`,
`gravity`, `device`, `seed`, `max_particles`, `mpm_cfl`, `species` (method `tracer`,
`ballistic`, `droplet`, `mpm`, `sph`, `sph_boundary` or `dem`, `drag`, for the material point
method ([Sulsky et al. 1994](standards.md#mpm)) `model`, `youngs_modulus`, `poisson_ratio`,
`friction_angle`, ..., and for grains `youngs_modulus`, `poisson_ratio`, `restitution`,
`friction`, `rolling_friction`), `sources` (`fill` random or `lattice` with `spacing`;
`size_spread` for grains), `boundaries` (`type`, `mpm_wall`, `friction`), `ground`,
`ground_height`, `ground_center`, `ground_radius`, the `wall_*` material, `sph_spacing` and
the other `sph_*` options of SPH ([Monaghan 2005](standards.md#sph)), `carrier_density`,
`carrier_viscosity`, `record_interval`, ...; docs/physics/particles.md). `world_schema` (MCP) lists
every key of every kind with its unit, range and default.

### couplings

How fields move between modules (docs/world.md). At most 128.

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `from`, `to` | string | required | `"module.field"`; two different modules of `physics`. |
| `kind` | string | `direct` | `direct`, `time_averaged` or `picard`. |
| `transfer` | string | `trilinear` | `trilinear` or `conservative` (keeps integrals of cell densities). |
| `fill` | number | 0 | Value where the destination is outside the source region. |
| `max_iterations` | number | 0 (= 20) | Picard iterations per window, 0–1000. |
| `tolerance` | number | 0 (= 1e-6) | Picard relative change that ends a window. |
| `theta` | number | 0 (= 0.5) | Picard weight of the end-of-window value, 0–1. |

### outputs

At most 64. `file` is a relative path inside the output folder: no `..`, no root, no drive.

| Key | Type | Meaning |
| --- | --- | --- |
| `field` | string | `"module.field"` of a module in `physics`. |
| `kind` | string | `series` (needs `at`, a vec3), `slice` (needs `axis` `x`/`y`/`z` and `position`) or `volume`. |
| `every` | number | Interval, s (≥ 0; 0 = every window). |
| `file` | string | Output file. |

### frames

The world's reference frames (docs/world.md), each placed in a parent defined before it (absent
`parent`: the root). At most 63. Strict: unknown keys are errors.

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `name` | string | required | Unique; not `root`. |
| `parent` | string | root | An earlier frame. |
| `kind` | string | `fixed` | `fixed`, `rotating`, `moving` or `enu`. |
| `origin` | vec3 | 0 | m, in the parent at `epoch` (not for `enu`). |
| `rotation_axis`, `rotation_angle` | vec3, number | z, 0 | Orientation in the parent: axis and degrees. |
| `axis`, `rate` | vec3, number | z, 0 | `rotating`: spin axis and rad/s. |
| `velocity` | vec3 | 0 | `moving`: m/s in the parent. |
| `epoch` | number | 0 | s: when origin and orientation hold. |
| `lat`, `lon`, `height` | number | 0 | `enu`: degrees, degrees, m. |
| `equatorial_radius`, `flattening` | number | WGS84 | `enu`: the parent body's ellipsoid. |

`regions[].frame` and `objects[].frame` place a region or an object in a frame.

### environment

What the modules see around them. Strict at every level.

| Key | Contents |
| --- | --- |
| `frame` | Frame the vectors and centres are given in (default: root). |
| `gravity` | `model` (`none`, `uniform`, `point_mass`), `vector` (m/s²), `mu` (G M, m³/s²), `center` (m), `radius` (m), `j2`. |
| `ambient` | `pressure` (Pa), `temperature` (K), `density` (kg/m³), `composition` (`{"N2": 0.78, ...}`, mole fractions adding up to at most 1). |
| `radiation` | `irradiance` (W/m²), `direction` (towards the source), `background_temperature` (K). |
| `magnetic_field` | `model` (`none`, `uniform`, `dipole`), `vector` (T), `moment` (A m²), `center` (m). |

### physics units

`physics[].units` gives a module its own units: `length` (m), `time` (s), `energy` (J), each
> 0, default 1 (SI). The world converts at couplings; reads and outputs are SI.

### Version 2 example

```json
{
  "schema_version": 2,
  "name": "Microwave heating",
  "domain": { "min": 0, "max": 0.3, "cell": 0.01 },
  "time": { "steps": 2000 },
  "materials": [ { "name": "food", "eps_r": 40, "sigma": 1.2,
                   "thermal": { "density": 1000, "conductivity": 0.5, "heat_capacity": 3600 } } ],
  "objects": [ { "type": "box", "material": "food", "min": [0.1, 0.1, 0.1], "max": [0.2, 0.2, 0.15] } ],
  "world": { "end_time": 60 },
  "regions": [ { "name": "cavity", "min": 0, "max": 0.3, "cell": 0.005 } ],
  "physics": [ { "name": "em", "kind": "em" },
               { "name": "heat", "kind": "heat", "region": "cavity" } ],
  "couplings": [ { "from": "em.loss_density", "to": "heat.source",
                   "kind": "time_averaged", "transfer": "conservative" } ],
  "outputs": [ { "field": "heat.T", "kind": "series", "at": [0.15, 0.15, 0.12],
                 "every": 1, "file": "temperature.csv" } ]
}
```

## Version 3: design (variables, datums, sketches)

Version 3 adds the design sections of the CAD foundation ([docs/suite/cad.md](suite/cad.md)):
`variables`, `datums` and `sketches`. They are top-level lists; the solvers do not read them,
and a scene keeps them through loading and saving (`HemScene.design`). A document that has any
of the three is written as version 3. The option schema describes every key (sets `variable`,
`datum`, `sketch`, `sketch.entity`, `sketch.constraint`, `sketch.solve`), so MCP
`options_schema`, the app's Properties and this page agree.

Rules for all three:

- Every item, and every entity and constraint of a sketch, has an `id` (16 lower-case hex
  digits, see [ids](#ids)) and a `name` (1 to 63 characters, no `/`, unique in its list). Ids
  are unique across the document.
- References between items are stored by id (a sketch's `plane`, an offset plane's `base`, an
  entity's `points`, a constraint's `of`). Paths and operators accept a name or an id.
- Lengths are metres and angles radians; an **expression** is a string with units over the
  variables (`"25 mm"`, `"width / 2 + 3 mm"`, `"30 deg"`), evaluated by `src/cad/expr.c`.
- The design sections are strict: an unknown key, a reference that does not resolve, a kind
  that does not fit, an expression that does not evaluate or has the wrong dimension (an angle
  where a length is needed), or a cycle between variables is an error naming the item
  (`sketches/Sketch1/constraints/D1: 'depth': unknown variable`).

### variables

| Key | Type | Meaning |
| --- | --- | --- |
| `id`, `name` | string | The name is what expressions use: letters, digits and `_`, not a digit first, not `pi`, a unit (`mm`, `deg`, ...) or a function (`sin`, `sqrt`, ...). |
| `expression` | string | Required. Its value, an expression that may use other variables. |
| `description` | string | Optional. |

### datums

| Key | Type | Meaning |
| --- | --- | --- |
| `id`, `name` | string | |
| `kind` | string | Required: `plane`, `axis`, `point` or `csys` (coordinate system). |
| `method` | string | `fixed` (default); planes also `offset` or `three_points`; axes also `two_points`. |
| `origin` | vec3 | Fixed: origin (a point: where it is). Default `[0, 0, 0]`. |
| `normal`, `x_axis` | vec3 | Fixed plane or coordinate system: the normal (z axis, default +z) and the x axis (made perpendicular to the normal, default +x). |
| `direction` | vec3 | Fixed axis: its direction (default +z). |
| `p1`, `p2`, `p3` | vec3 | Through points: the plane's origin is `p1`, its x axis points to `p2`; `p3` must be off that line. |
| `base` | string | Offset plane: `XY`, `YZ`, `ZX` or the id of a plane or coordinate-system datum (default `XY`); not itself, no loops. |
| `offset` | string | Offset plane: an expression, a length along the base's normal. |
| `frame` | string | Optional: the name of a world frame (`frames[]`) it is placed in. |
| `description` | string | Optional. |

The built-in planes are `XY` (x along +x, normal +z), `YZ` (x along +y, normal +x) and `ZX`
(x along +z, normal +y); all are right-handed ([ISO 80000-2:2019](standards.md#iso-80000-2)).

### sketches

| Key | Type | Meaning |
| --- | --- | --- |
| `id`, `name` | string | |
| `plane` | string | `XY` (default), `YZ`, `ZX` or the id of a plane or coordinate-system datum. Geometry is in the plane's 2D coordinates, metres. |
| `entities` | list | Points, lines, arcs, circles, ellipses and splines (below). |
| `constraints` | list | Geometric constraints and dimensions (below). |
| `solve` | object | Written by HEM: the solver's report (below). Read only. |
| `description` | string | Optional. |

**Entities** (`sketch.entity`): `id`, `name`, `kind`, `construction` (true: used by constraints,
not by features) and:

| Kind | Keys |
| --- | --- |
| `point` | `at`: `[x, y]` |
| `line` | `points`: start and end point ids |
| `arc` | `points`: centre, start and end ids; counter-clockwise from start to end |
| `circle` | `points`: the centre id; `radius` (m, > 0) |
| `ellipse` | `points`: centre and end of the major semi-axis; `radius`: the minor semi-axis |
| `spline` | `points`: 2 to 1000 control point ids; `degree` (1 to 15, at most points − 1, default 3); `weights` (one positive number per point, default 1); `knots` (points + degree + 1, not decreasing; default clamped and uniform) |

**Constraints** (`sketch.constraint`): `id`, `name`, `kind`, `of` (1 to 3 entity ids). Geometric
kinds: `coincident`, `point_on`, `horizontal`, `vertical`, `parallel`, `perpendicular`,
`collinear`, `tangent`, `curvature` (G2), `concentric`, `equal`, `symmetric` (two points about a
line), `midpoint`, `fix` (with `at`: `[x, y]`, default where the point is). Dimensions:
`distance`, `hdistance`, `vdistance`, `length`, `radius`, `diameter`, `angle`, `arc_length`,
with `value` (an expression; required when driving) and `driving` (default true; false makes a
driven dimension that only measures). HEM writes `measured` (the value in the solved sketch,
m or rad), and for tangent, curvature and distance constraints `sense` and `ends` (which of the
two solutions is kept, chosen from the geometry when the constraint was made).

**Solve report** (`sketch.solve`, read only): `status` (`well`: fully defined; `under`: degrees
of freedom left; `over_redundant`: some constraints repeat others; `over_conflicting`: some
contradict others, the geometry stays as it was; `failed`), `dof`, `unknowns`, `equations`,
`components`, `redundant` and `conflicting` (constraint ids) and `free` (`[{entity, dof}]`).
Every operator leaves every sketch solved: the ones whose content changed, or that use a
variable whose value changed, are solved again before the operator returns.

### Version 3 example

```json
{
  "schema_version": 3, "name": "bracket",
  "domain": { "min": 0, "max": 0.1, "cell": 0.001 }, "time": { "steps": 100 },
  "ids": { "seed": "00000000000c0ffe", "next": 8 },
  "variables": [ { "id": "1b2f9a0c44d1e7a3", "name": "w", "expression": "30 mm" } ],
  "sketches": [ {
    "id": "5d0e3a91c07b2f44", "name": "Sketch1", "plane": "XY",
    "entities": [
      { "id": "a1c3e5f7092b4d6f", "name": "P1", "kind": "point", "at": [0, 0] },
      { "id": "b2d4f6a8103c5e7a", "name": "P2", "kind": "point", "at": [0.03, 0] },
      { "id": "c3e5a7b9214d6f8b", "name": "L1", "kind": "line",
        "points": ["a1c3e5f7092b4d6f", "b2d4f6a8103c5e7a"] } ],
    "constraints": [
      { "id": "d4f6b8ca325e7a9c", "name": "K1", "kind": "horizontal", "of": ["c3e5a7b9214d6f8b"] },
      { "id": "e5a7c9db436f8bad", "name": "D1", "kind": "length", "of": ["c3e5a7b9214d6f8b"],
        "value": "w", "measured": 0.03 } ],
    "solve": { "status": "under", "dof": 2, "unknowns": 4, "equations": 2, "components": 1,
               "redundant": [], "conflicting": [],
               "free": [ { "entity": "a1c3e5f7092b4d6f", "dof": 2 },
                         { "entity": "b2d4f6a8103c5e7a", "dof": 2 } ] } } ]
}
```

## Security

A scene file, like a project ([docs/hem-format.md](hem-format.md#security)), may come from
anyone, so HEM reads it as data and nothing else:

- **No executable content.** A scene holds numbers, names and choices only. Nothing in it is
  run, evaluated or loaded as code, and it names no program, script or URL to fetch.
- **Mesh files stay in the document's folder.** A mesh object's `file` is followed only when
  the path, resolved with every symbolic link and every `.` and `..` (`realpath`;
  `GetFinalPathNameByHandleW` on Windows), lies in the folder of the scene file or project, or
  below it. This closes path traversal ([CWE-22](standards.md#cwe)) and link following
  (CWE-59): `../`, an absolute path elsewhere, a drive letter or network share elsewhere, and a
  link inside the folder that leads out of it are all "outside". A project's embedded meshes
  are allowed too: their copies in the mesh cache are named by their SHA-256 and checked
  against it ([docs/hem-format.md](hem-format.md#project-contents)).
- **Outside files only when the person opening it says so, for that open.** The app shows
  "Load mesh files from outside the folder?" naming the document and the resolved path of each
  file; **Don't load** is the default (Enter and Esc), and the scene then opens without those
  mesh objects, with a notice and a line in the log. **Load once** loads them for this open
  only; nothing is remembered, and there is no setting that allows them always. `hem-cli`
  refuses them with an error that names each file, unless the command has
  `--allow-outside-meshes`; MCP's `scene_open` and `project_open` (and `app_control`'s
  `open` and `project_open`) refuse them unless the call has `allow_outside_meshes: true`
  (also in the option set `op.project.open`). The MCP server's `--root` still bounds every
  path, allowed or not.
- **Cross-section files follow the same rule.** The LXCat file of a collision set
  (`particles.collisions`) must lie in the document's folder or below it and be a regular
  file; outside it the scene does not open unless the person opening it allowed outside files
  for that open. Its text is only parsed as numbers.
- **Mesh files are regular files.** A device (`/dev/zero`, `NUL`), a pipe, a socket or a
  folder is never read as a mesh, wherever the path comes from; the file is opened without
  waiting on it and checked on the open handle. The size limits stay: 1 GiB for an STL file,
  512 MiB for a mesh embedded in a project.
- **Privacy.** A project embeds the bytes of its mesh files when it is saved, so sharing it
  shares them. HEM embeds only a file it loaded as a mesh in this session with permission (from
  the document's folder, picked by the user in Insert > Mesh, or allowed for that open); any
  other path in the scene text fails the save, so opening and saving someone else's document
  cannot copy other files of yours into it (CWE-200). Saved paths can show folder and user
  names: use `meshes: embed` (the default) to share a project, and look at what a scene names
  before sending it.

The rule applies to paths that come from a document. Paths the user picks in the app (Insert >
Mesh) and the mesh paths an MCP client writes in a scene's JSON (`scene_open` with `json`,
item edits) are the user's or the client's own choice and are not limited to a folder (the
MCP `--root` still applies to the latter).

## Minimal example

A dipole in free space with absorbing boundaries and one probe:

```json
{
  "schema_version": 1,
  "name": "Minimal dipole",
  "domain": { "min": [-0.03, -0.03, -0.03], "max": [0.03, 0.03, 0.03], "cell": 0.001 },
  "time": { "steps": 400 },
  "boundaries": "cpml",
  "sources": [
    { "component": "Ez", "position": [0, 0, 0],
      "waveform": { "type": "ricker", "f0": 6.0e9 } }
  ],
  "probes": [
    { "component": "Ez", "position": [0.01, 0, 0] }
  ]
}
```

The smallest valid file needs only `schema_version`, `domain` and `time`.

## Examples

The `examples/` directory has complete scenes:

| File | Shows |
| --- | --- |
| `dipole_freespace.json` | Current source, CPML, probes. |
| `dielectric_sphere.json` | User material, sphere, `duration`, PEC box. |
| `pec_cavity.json` | PEC cavity, several current sources. |
| `fresnel_halfspace.json` | Periodic axes, one-sided TF/SF box, DFT plane monitor. |
| `plane_wave_sphere.json` | Plane-wave scattering, `far_field`, monitor. |
| `pec_sphere_conformal.json` | `domain.conformal`, plane wave, `far_field`. |
| `stl_corner_reflector.json` | STL `mesh` with `scale` and `translate`. |
| `thin_wire_dipole.json` | `wire`, resistive `sheet`, port, `sparams`. |
| `parallel_plate_ports.json` | Per-face boundaries, periodic axis, two ports, `sparams`. |
| `demo_tactical.json` | Sphere, box and cylinder objects with an H-field probe. |
| `double_slit.json` | Two slits in a PEC screen, periodic axis (2-D scene), `photon_detector`. |
| `nano_gold_sphere.json` | The nanometre scale: a 100 nm Drude (gold) sphere on 5 nm cells at visible frequencies. |
| `electron_beam_cavity.json` | Charged particles: a bunched electron `beam` (sine current) from a metal gun through a PEC cavity, focused by `particles.static_b`. |
| `plasma_slab.json` | Charged particles: a warm electron `plasma` slab in front of a dipole. |
| `argon_diode_breakdown.json` | Gas breakdown: a 1 cm argon diode at 1 Torr and 300 V (held), collisions of electrons and ions with the gas, ion-induced `secondary_emission` at the cathode (the Ar⁺ fit for practical cathodes); the discharge grows (the printed breakdown verdict). |

### Scale

Nothing in the solver assumes a length scale: a scene with 10 nm cells and a 500 THz source
behaves exactly like the same scene with 1 mm cells and a 5 GHz source (lengths times
1e-5, frequencies times 1e5; the `unit.scale` test checks this step for step). Lengths
from 1 pm to 10 km work. Two values are absolute and should be scaled with the scene when
moving it between scales: conductivities (`sigma`, and `pml.alpha_max` in S/m, which go
as 1/length), and a current source's `amplitude` (a current in A: the same field in a
cell 1e5 times smaller needs 1e-5 times the current).
