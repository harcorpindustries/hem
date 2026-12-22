# Validation and verification report

HEM's validation report collects evidence that the solvers compute what they claim. Each case
follows the procedure of a recognised verification and validation (V&V; terms as in [ASME VVUQ 1-2022](standards.md#vv-terminology)) standard and compares
HEM with an exact solution, published tables or a published benchmark.

**What this report is not.** It is not a certification. No body certifies simulation software
against these standards, and HEM makes no compliance claim. The wording used throughout is
"follows the procedure of" a standard. The standards' texts are copyrighted; HEM implements
their procedures from public descriptions and the open literature cited below and quotes no
standard text.

**The ctest suite stays authoritative.** Every case names the ctest it mirrors. The report adds
evidence (errors against tolerances, Feature Selective Validation ([IEEE Std 1597.1-2022](standards.md#cem-validation)), grid convergence) and never
replaces a check. No tolerance is loosened to make a case pass: a failing case is reported as
a finding.

## Running it

```text
hem-cli validate --list                          # the cases and the standards they follow
hem-cli validate --quick --report out            # the cases that take seconds
hem-cli validate --case em. --report out         # one group on every grid (nightly level)
hem-cli validate --case heat.erfc_slab --gpu     # on the GPU solver where the case has one
hem-cli validate --quick --verbose               # also print every check, FSV result and study
```

The report is written as `report.md`, `report.html` (self-contained: SVG plots, no scripts, no
external files) and `report.json`. The exit status is 1 when a case fails or cannot run.
Plot ticks are computed from their index, so every axis gets the same ticks on every
platform, and the report's date is left empty rather than garbled if it cannot be formatted.

### From the app and from agents

The same cases run everywhere:

- **App:** Help ▸ Validation report lists every case with its standard and latest result.
  "Run quick checks" runs the quick level on a worker thread and writes the report to the
  settings folder (`validation/`). "Nightly reports" opens the nightly workflow, where the full
  report is an artifact.
- **MCP** ([MCP 2026-07-28](standards.md#mcp)): `validation_list` returns the cases, the standards and editions as
  JSON ([RFC 8259](standards.md#json)).
  `validation_run` runs a case, a group or all of them (`level` quick or full, `gpu`,
  `report_dir`) and returns the results as JSON (docs/mcp.md).

### Nightly

`.github/workflows/validation.yml` runs every night and on demand, on standard GitHub-hosted
runners only. On ubuntu-24.04 it runs:

- the authoritative `ctest -L validation` (CPU, plus the GPU path on Mesa lavapipe);
- the full report on the CPU reference solvers;
- the cases that have a GPU path, on lavapipe.

On windows-latest and macos-latest it runs the quick level. The reports are uploaded as the
`validation-report` artifacts, and a pass/fail table per case goes to the job summary.
Pull-request CI stays fast: it runs only the quick level (`unit.cli_validate_quick`) beside
the existing small ctest cases.

## Standards and editions

The editions were checked against the publishers' catalogues in December 2026. The latest
edition is followed in each case; the reason is given per standard.

| Area | Standard and edition followed | Why this edition |
| --- | --- | --- |
| Electromagnetics | IEEE Std 1597.1-2022, *Validation of Computational Electromagnetics Computer Modeling and Simulations* | Active edition (approved 2022, published 2023), superseding 1597.1-2008; no revision project open. Defines FSV. |
| Electromagnetics | IEEE Std 1597.2-2010, *Recommended Practice for Validation of CEM Computer Modeling and Simulations* | Inactive-reserved since 2021 with no successor. Still the published catalogue of canonical EM problems, so it is used for that role only. |
| EM, SAR-style checks | IEC/IEEE 62704-1:2026 (Edition 2.0) | Published October 2026, replacing the 2017 edition. Its FDTD code-verification tests are applied where they fit. |
| Heat transfer, fluids | ASME V&V 20-2009 (R2021), with ASME VVUQ 20.1-2024 | Current and reaffirmed in 2021. Code verification by order of accuracy, solution verification by the GCI ([Celik et al. 2008](standards.md#gci)), validation by E and u_val. |
| Discretisation uncertainty | Celik, Ghia, Roache, Freitas, *J. Fluids Eng.* 130(7) 078001 (2008); Roache (1994, 1998) | The ASME journal's required procedure: three grids, observed order, extrapolated value, GCI with factor of safety 1.25. |
| Water and steam | IAPWS R7-97(2012) (IF97); IAPWS R14-08(2011) (sublimation) | Latest revisions. The supplementary releases SR2-01(2014), SR3-03(2014), SR4-04(2014) and SR5-05(2016) define backward equations HEM does not implement yet. |
| Moist air | ASHRAE Handbook - Fundamentals (2025), Ch. 1 | Latest edition. Its formulation rests on Hyland and Wexler (1983), which HEM implements from the primary papers. |
| Real gas | Peng and Robinson, *Ind. Eng. Chem. Fundam.* 15(1) 59-64 (1976) | No formal standard governs the equation; the defining paper is cited. |
| Room acoustics | ISO 3382-1:2009; ISO 3382-2:2008 (confirmed 2022) | Current editions. A revision of Part 1 is at DIS stage (enquiry from November 2026); it will be followed when published. |
| Band filters | IEC 61260-1:2014 (identical to ANSI/ASA S1.11-2014 Part 1) | Current edition: base-ten band frequencies, class 1 acceptance limits. |
| Absorption | ISO 354:2003 | Current edition (Sabine's formula as used there; [Sabine 1922, Eyring 1930](standards.md#sabine-eyring)). |
| Software process | IEEE Std 1012-2024 | Active edition (approved 2024, published 2025), superseding 1012-2016. |
| Measurement uncertainty | JCGM 100:2008 (GUM) ([JCGM 100:2008 (GUM)](standards.md#gum)); NIST Technical Note 1297, 1994 Edition ([NIST TN 1297 (1994)](standards.md#nist-tn-1297)) | The GUM is the current international guide (the BIPM lists JCGM GUM-1:2023 as its introduction and an amendment, Amd.1:2026 on nonlinear measurement models, not yet reviewed here); TN 1297 is NIST's statement of it and fixes the reporting convention used below. See [Measurement uncertainty](#measurement-uncertainty). |

Also considered: NASA-STD-7009B (2024) is a domain-neutral credibility framework that suits a
multiphysics engine, and ASME VVUQ 1-2022 fixes V&V terminology. HEM uses VVUQ 1's vocabulary
and keeps the quantitative methods of V&V 20 and IEEE 1597.1; a 7009B credibility assessment
is listed under known limits.

## How to read the metrics

### Errors and tolerances

Each check records the computed value, the reference, the error (relative, absolute or in dB,
or the value itself for a limit such as a reflection level), the tolerance, and **where the
tolerance comes from**. That source is the reference's own precision (for example the nine
significant digits of the IF97 tables), a stated discretisation error bound, or the matching
ctest tolerance.

Physical constants in the cases are the CODATA 2022 values ([CODATA 2022](standards.md#codata))
from `include/hem/scene.h`; no case keeps its own copy of a measured constant, and
`tools/check_constants.py` fails CI on a value or citation of an older adjustment.

Every case runs at full precision: the cases build their own scenes, whose
`solver.precision` is always `"full"`, and the preview precision
([scene-format.md](scene-format.md#solver)) is never used for validation.

### Feature Selective Validation (FSV)

FSV compares two curves (computed and reference) the way an engineer would by eye. The method
is standardised in IEEE Std 1597.1-2022. HEM implements it from Duffy et al., *IEEE Trans.
EMC* 48(3) 449-459 (2006), Orlandi et al., ibid. 460-467 (2006), and the equations as written
out by Bongiorno and Mariscotti, *Electronics* 11(16) 2532 (2022):

1. Each data set is Fourier-transformed. Bins 0 to 4 are the DC part. The break point is the
   bin at which the running sum of |X| above the DC bins reaches 40 % of that sum (the DC
   part is set aside first, as in Duffy et al.); below it lies the low
   ("trend") part, above it the high ("feature") part. HEM takes the break point from the sum
   of both spectra, so the measure is symmetric in the two data sets.
2. The **amplitude difference measure** ADM compares the trends and offsets point by point:
   ADM = |lo| difference / mean + ODM exp(ODM).
3. The **feature difference measure** FDM compares first and second derivatives:
   FDM = 2 |FDM1 + FDM2 + FDM3|, normalised with the factors 2, 6 and 7.2.
4. The **global difference measure** GDM = sqrt(ADM^2 + FDM^2).
5. Each point is put in one of six categories: Excellent (<= 0.1), Very good (<= 0.2), Good
   (<= 0.4), Fair (<= 0.8), Poor (<= 1.6), Very poor. The **confidence histogram** is the share
   of points per category.
6. **GRADE** is the number of categories, counted from Excellent, needed to hold more than 85 %
   of the points (1 is best). **SPREAD** is the fewest adjacent categories that hold more than
   85 % (1: very consistent, 2: consistent, 3: moderately consistent, 4: inconsistent,
   5-6: very inconsistent).

The report gives the mean ADM, FDM and GDM with their category, GRADE and SPREAD, and the
histogram as a plot. FSV is evidence for the reader; pass/fail stays with the error checks.

### Grid convergence (GCI) and the observed order

A study runs one quantity phi on three grids with cell sizes h1 < h2 < h3. Following Celik et
al. (2008):

- r21 = h2/h1 and r32 = h3/h2; e21 = phi2 - phi1 and e32 = phi3 - phi2; s = sign(e32/e21).
- The observed order p solves p = |ln|e32/e21| + q(p)| / ln r21, with
  q(p) = ln((r21^p - s)/(r32^p - s)), by fixed-point iteration.
- The extrapolated value is phi_ext = (r21^p phi1 - phi2)/(r21^p - 1).
- The fine-grid index is GCI21 = 1.25 e_a21/(r21^p - 1), with e_a21 = |(phi1 - phi2)/phi1|.
  The factor 1.25 is Roache's factor of safety for three grids.
- The asymptotic ratio GCI32/(r21^p GCI21) is close to 1 in the asymptotic range.
- Oscillatory convergence (s < 0) is reported as such.

**Code verification.** Where an exact solution exists, the order is also computed from the
errors against it, p = ln(e2/e1)/ln r21. It is checked against the scheme's formal order. The
acceptance bound is stated per study with its source.

**Validation comparison.** Following ASME V&V 20, the comparison error is E = S - D: the
simulation S minus the reference D. The validation uncertainty is
u_val = sqrt(u_num^2 + u_input^2 + u_D^2), with u_num taken from the GCI, and the report also
gives the expanded U_val = 2 u_val (see [Measurement uncertainty](#measurement-uncertainty)). Where the reference
is an exact solution, u_D and u_input are zero; E is then the discretisation error, and

|E| <= u_val shows that the GCI bounds it.

## Measurement uncertainty

Every uncertainty in this report is evaluated and stated the way the GUM
([JCGM 100:2008 (GUM)](standards.md#gum)) and NIST Technical Note 1297
([NIST TN 1297 (1994)](standards.md#nist-tn-1297)) describe, inside the validation framework of
[ASME V&V 20-2009 (R2021)](standards.md#vv-20). The GUM and TN 1297 say how to evaluate and
combine uncertainties; V&V 20 says which uncertainties a simulation's validation needs.

### Terms

- **Standard uncertainty** u: an uncertainty written as a standard deviation (GUM 2.3.1; TN 1297
  section 2).
- **Type A evaluation**: from the statistics of repeated results, for example the standard
  deviation of the mean of batch means of a Monte Carlo or particle run (GUM 4.2; TN 1297
  section 3). The number of batches is stated, since it gives the degrees of freedom.
- **Type B evaluation**: by any other means, for example the precision of a published table,
  a reference's stated uncertainty, or a bound. A bound ±a with no other knowledge is taken as a
  rectangular distribution, u = a / √3 (GUM 4.3.7; TN 1297 section 4). A reference that states
  an expanded uncertainty U with coverage factor k contributes u = U / k.
- **Combined standard uncertainty** u_c: the root sum square of the components, each times
  its sensitivity coefficient, for uncorrelated inputs (the law of propagation of uncertainty,
  GUM 5.1.2; TN 1297 section 5). Correlated components are named and their correlation stated.
- **Coverage factor** k and **expanded uncertainty** U = k u_c (GUM 6.2; TN 1297 section 6).
  HEM uses **k = 2** throughout, as TN 1297 sets for NIST results; for a roughly normal
  distribution the interval ±U holds about 95 % of the values. A different k is stated with its
  reason (for example few degrees of freedom).

### The V&V 20 split

The validation uncertainty u_val is the combined standard uncertainty of three components:

```text
E      = S - D                                    comparison error (simulation minus reference)
u_val  = sqrt(u_num^2 + u_input^2 + u_D^2)        combined standard uncertainty, k = 1
U_val  = k u_val, k = 2                           expanded validation uncertainty
model error lies in  E ± U_val                    (about 95 %)
```

| Component | What it covers | How HEM evaluates it |
| --- | --- | --- |
| u_num (numerical) | discretisation, iteration and, for statistical methods, sampling error of the simulation | Type B from the grid convergence index: the fine-grid GCI divided by its factor of safety 1.25 ([Celik et al. 2008](standards.md#gci)), as an estimate of one standard uncertainty. For a Monte Carlo or particle method, a Type A sampling component (batch means) is added in quadrature. A single-resolution run has no u_num estimate, and its entry says so |
| u_input (inputs) | uncertainty of the simulation's inputs (material data, geometry, boundary values) carried to the result | sensitivity coefficients times the inputs' standard uncertainties, root sum square (or by sampling the inputs). Zero when the reference problem defines the inputs exactly |
| u_D (reference) | uncertainty of the reference value D | zero for an exact solution; Type B from the stated uncertainty or the printed precision of a table or measurement; for a numerical benchmark without a stated uncertainty, an estimate with its reasoning, never zero by default |

### How a result is reported

Each validation comparison in a report (`report.md`, `report.html`, `report.json`, and the
MCP ([MCP 2026-07-28](standards.md#mcp)) `validation_run` result) states:

1. the quantity, its unit, S, D and E = S − D;
2. u_num, u_input and u_D with how each was evaluated (Type A or Type B and the source; the
   `u_num_source` text), u_val (k = 1), and U_val = k u_val with k (`k`, `U_val` in JSON);
3. whether |E| ≤ U_val (E is then not distinguishable from zero at the stated coverage) and,
   for comparison with V&V 20's k = 1 wording, whether |E| ≤ u_val.

Written by hand (in a module's doc or a pull request), a result follows the same order and
rounds the uncertainty to at most two significant digits and the value to the same decimal
place (GUM 7.2.6), for example
"E = −0.0016, u_val = 0.0013 (u_num 0.0013, u_input 0, u_D 0; k = 1), U_val = 0.0026 (k = 2)".
A check against a tolerance ("within 3 %") is a pass/fail criterion, not an uncertainty
statement; where a case only has a tolerance, its entry says so.

### Cases without a complete uncertainty statement

These are the gaps on main as of December 2026. No result is invented to fill them; each is
closed by its own pull request with the evaluation described above.

| Case or result | What is stated today | What is missing |
| --- | --- | --- |
| `fluid.cavity` | E against [Ghia et al.](standards.md#fluid-benchmarks)'s value, u_num from the GCI | u_D is set to 0, but the reference is itself a 129 × 129 numerical solution without a stated uncertainty; a Type B estimate of u_D is needed |
| `fluid.natural_convection` | Nu within 3 % of de Vahl Davis (1983) | no grid study (u_num) and no u_D for the benchmark's own accuracy |
| `fluid.sod` | L1 error against the exact Riemann solution, three grids | no E and u_val (the order is informational at discontinuities, so the GCI does not apply as is) |
| `em.dipole`, `em.dispersive`, `em.absorber`, `em.sheet`, `em.ports`, `em.thinwire` | errors against exact or analytic references within tolerances, one grid | no u_num (one resolution); u_D = 0 holds for their exact references |
| `heat.contact`, `heat.radiation_plates` | errors against exact solutions within tolerances, one grid | no u_num (one resolution) |
| `thermo.if97`, `thermo.ice`, `thermo.peng_robinson`, `thermo.psychrometrics` | agreement with verification tables within tolerances | u_D from the tables' printed precision (Type B) is not stated |
| `acoustics.iso3382_decay`, `acoustics.reverberant_room`, `acoustics.sabine_eyring` | errors against analytic decay and room formulas within tolerances | no u_num and no statement of the references' own uncertainty |
| Two-stream instability growth rate (`unit.pic`, docs/physics/particles.md) | within 3 % of the cold-fluid rate | PLAN.md 6.2 asks for a V&V 20 statement; there is no u_num or sampling (Type A) component yet |
| Electron swarm in argon (6.2, open pull request) | drift velocity and mean energy with standard errors from 20 batch means (Type A) | u_D from the measurements' stated uncertainty, u_num for the time step and cell size, and the combination into u_val and U_val |
| SPH ([Monaghan 2005](standards.md#sph)) dam break ([Martin and Moyce 1952](standards.md#dam-break)) (6.6, open pull request) | one resolution in CI | no u_num (a single resolution) and no u_D for the measured surge front |

Not uncertainty statements by nature, and so not gaps: `heat.energy_budget` (a conservation
check), `em.cpml` (an upper limit on the reflection), `em.dft_decim` (two of HEM's own results
compared), `acoustics.iec61260_filters` (an acceptance mask), and the GPU-against-CPU tests.

The report generator prints U_val with k = 2 beside u_val; it does not yet record whether each
component was a Type A or Type B evaluation (only `u_num_source` as text), nor the degrees of
freedom of a Type A component. That is the next step for the generator.

## Electromagnetics cases

The EM cases follow IEEE Std 1597.1-2022: every curve comparison (spectra, RCS ([IEEE Std 686-2024](standards.md#rcs)) cuts, waveforms,
field profiles) is scored by FSV next to the error checks. Canonical problems are taken from the
IEEE Std 1597.2-2010 catalogue where they apply (sphere RCS), and the lossy half-space case
follows the FDTD code-verification approach of IEC/IEEE 62704-1:2026. Clause numbers of these
editions are not cited where they could not be confirmed; the case says which procedure it
follows instead. Where a reference curve is flat in frequency (a Fresnel coefficient, a
resistive sheet), FSV has no features to compare and its amplitude measure degenerates;
those cases apply FSV to the reflected and transmitted pulses, against r or t times the
incident pulse sampled at the equivalent free-space distance. Each case mirrors a validation ctest (`tests/validation/val_*.c`) with the same
scene and tolerance.

| Case | What is compared | Tolerance (source) | Grids (quick / full) |
| --- | --- | --- | --- |
| `em.cavity` | PEC box resonances 110, 101, 111 | 0.5 % analytic, 0.05 % Yee-exact (val_cavity) | 10 mm / 10, 5, 2.5 mm, GCI on f_110 |
| `em.mie_rcs` | dielectric sphere E- and H-plane RCS at 4, 6, 8 GHz, Mie at the volume-equivalent radius | 1 dB within 20 dB of the peak (val_rcs) | - / 1, 0.75, 0.5 mm, GCI on the backscatter |
| `em.pec_sphere_rcs` | PEC sphere RCS, conformal cells, PEC Mie series | 1 dB within 20 dB of the peak (val_rcs criterion) | - / 1, 0.75, 0.5 mm, GCI on the backscatter |
| `em.fresnel` | \|R(f)\|, \|T(f)\|, reflected and transmitted pulses (FSV), TF/SF leakage, DFT monitor | 2 %, -60 dB, 1e-3 (val_fresnel) | 1 mm / 2, 1, 0.5 mm, GCI on \|T\| at 6 GHz |
| `em.sar_halfspace` | \|E(z)\|, local SAR(z) ([IEC/IEEE 62704-1:2026](standards.md#sar)), alpha and surface SAR in a 900 MHz tissue half-space | derived from the Yee dispersion error + 0.5 % | 2, 1 mm / 2, 1, 0.5 mm, GCI |
| `em.dipole` | Ez(t) at 8, 14, 20 cells against the exact dipole | L2 6 %, 3 %, 3 %; decay 2 % (val_dipole) | 1 mm |
| `em.cpml` | reflection at face, edge, corner probes | below -60 dB (val_cpml) | - / 1 mm; GCI not applicable |
| `em.dispersive` | Drude, Lorentz, Debye \|R(f)\| | 0.02, 0.02, 0.03 (val_dispersive) | 1 mm |
| `em.absorber` | Dallenbach layer \|R(f)\| | 0.03 (val_absorber) | 0.5 mm |
| `em.sheet` | resistive and PEC sheet \|R\|, \|T\|, pulses (FSV) | 2 %, \|T\| < 1e-3 (val_sheet) | 1 mm |
| `em.ports` | \|S11\|, \|S21\|, arg S21 (arg S11 by FSV only) | 0.02, 2 degrees (val_ports) | 1 mm |
| `em.thinwire` | Z0 against 60 ln(R/r), stability | 2.5 %, 3 % (val_thinwire) | - / 1 mm; GCI not applicable |
| `em.conformal` | spherical cavity TM101, TE101, staircase and conformal | 0.2 %, better than staircase (val_conformal) | - / 2.5, 3.33, 5 mm, GCI for both |
| `em.dft_decim` | decimated against every-step DFT | 0.05 dB, 2e-3 (val_dft_decim) | - / 1 mm |

**The lossy half-space tolerance.** The Yee scheme with the semi-implicit conduction term
propagates a plane wave along an axis with the exact discrete wavenumber

```text
(2/d) sin(k d/2) = (W/c) sqrt(eps_r - j sigma cos(w dt/2) / (W eps0)),   W = (2/dt) sin(w dt/2).
```

With the tissue surface on an H-node plane, the Yee equations about the surface make E
continuous at the last vacuum and the first tissue E node; this fixes the discrete transmission.
The case checks the computed attenuation and surface field against these discrete-exact values
to 0.5 %, and against the continuum (t = 2/(1 + n), alpha = (w/c) |Im n|) to the derived
discrete error at that cell plus the same 0.5 %. SAR goes with |E|^2, so its tolerance is twice
that of |E|. At 900 MHz (eps_r 41.5, sigma 0.97 S/m) the derived alpha error is about 0.77 % at
2 mm, 0.19 % at 1 mm and 0.05 % at 0.5 mm.

**Run time.** The quick EM cases take about 15 s on a standard runner's CPU (about 45 s under
the sanitizers). The full EM level took 7.8 minutes on a standard GitHub Ubuntu runner
(4 vCPU): the PEC sphere study 3.9 minutes, the dielectric sphere study 2 minutes, the conformal
cavities 39 s and the 2.5 mm rectangular cavity 35 s. Larger cases are not included because they
would need larger machines: sphere studies below 0.5 mm, the 3-D antenna and electrically large
RCS benchmarks of IEEE 1597.2, and the full head models of 62704-1.

## Heat-transfer cases

The heat cases follow the procedure of ASME V&V 20-2009 (R2021). Scenes and tolerances are
those of the authoritative ctests `unit.heat` and `unit.heat_em`. u_num is the fine-grid GCI
divided by 1.25 (a standard uncertainty). Against exact references u_D = u_input = 0, so E is
the discretisation error.

| Case | Reference | Grids (full level) | Tolerance (source) |
| --- | --- | --- | --- |
| `heat.erfc_slab` | erfc solution of a semi-infinite solid | 50, 100, 200 cells, Crank-Nicolson, dt 0.005 s | 0.006 K on 200 cells; order >= 1.72 (`unit.heat`) |
| `heat.steady_3d` | triple Fourier series of the equivalent isotropic box | 11^3, 21^3, 41^3 | 0.25 % / 0.8 %; order >= 1.70 (`unit.heat`) |
| `heat.contact` | piecewise-linear profile with a contact resistance | 50 x 1 mm | 1e-4 K, 2e-4 K (float storage) |
| `heat.stefan` | Neumann's one-phase Stefan solution | 40, 80, 160 cells | 2 % on the melt front |
| `heat.radiation_plates` | gray parallel plates | 1 mm | 0.2 % |
| `heat.radiation_spheres` | concentric gray spheres | 5, 6.67, 10 mm | order >= 0.58 (`unit.heat`) |
| `heat.microwave` | transfer-matrix absorption; P t / (rho cp V) | 0.5, 1, 2 mm | 3 % on 1 mm and 0.5 mm (`unit.heat_em`); 2 mm feeds the study only |
| `heat.energy_budget` | energy in = lost + stored | 10 mm | 1e-10 of the budget |

Full-level results on a standard runner (December 2026):

- erfc slab: observed order 2.00 (2.002 against the exact solution). Heat content E = -1.1e-4
  K m, u_val 1.1e-4 K m.
- Steady cube: order 2.00. E = 0.0024 K against u_val 0.0024 K.
- Microwave heating: order about 1.6. E = -5.6e-5 W against u_val 6.0e-5 W. The 2 mm grid is
  4.3 % from the reference; no ctest covers that grid.
- Stefan problem: the front is within 1.1 % (limit 2 %), but E is far above u_val (3.4e-5). The
  mushy range is a modelling error that grid refinement does not remove.
- Concentric spheres: oscillatory convergence (staircased surfaces move with the grid);
  E = 0.047 against u_val 0.068.

## Fluid-flow cases

The fluid cases follow the procedure of ASME V&V 20-2009 (R2021) with the scenes and
tolerances of the authoritative ctests `unit.fluid_comp`, `unit.fluid_proj` and
`unit.fluid_proj_convection`; each has a GPU path (`--gpu`).

| Case | Reference | Grids (full level) | Tolerance (source) |
| --- | --- | --- | --- |
| `fluid.sod` | the exact solution of the Riemann problem ([Toro 2009](standards.md#compressible-flow), ch. 4) | 100, 200, 400 cells | L1 density error 0.006 kg/m^2 on 200 cells (`unit.fluid_comp`); the order is informational (discontinuities) |
| `fluid.cavity` | Ghia, Ghia and Shin (1982) | 16, 32, 64 cells across | 0.02 of the lid speed on 64; order >= 1.5 (`unit.fluid_proj`) |
| `fluid.natural_convection` | de Vahl Davis (1983), Nu 2.243 at Ra 1e4 | 48 x 48 | 3 % (`unit.fluid_proj_convection`) |

Full-level results on the CPU (Apple M3 Pro, December 2026):

- Sod: L1 density error 0.0028 kg/m^2 on 200 cells; observed order 1.07 over 100, 200 and 400
  cells (first order is expected with a shock and a contact). On the GPU the same within the
  tolerance.
- Cavity: observed order 2.02 of u(0.5, 0.4531), fine-grid GCI 0.77 %; E = -0.0016 against
  u_val = 0.0013 (u_num only): the 64-cell solution sits just outside its own discretisation
  band around Ghia's value, which is itself a 129 x 129 solution without a stated uncertainty.
- Natural convection: Nu 2.2529, 0.44 % from 2.243.

## Charged-particle collision cases

The electron swarm in argon (`validation.argon_swarm.cpu`, nightly; `val_argon_swarm --gpu` on a
GPU) runs electrons in a uniform field in a periodic box of argon with the built-in
cross-sections ([Phelps, unpublished (JILA compilation)](standards.md#phelps-argon)) and Monte Carlo collisions
([Vahedi and Surendra 1995](standards.md#mcc)); see
[physics/particles.md](physics/particles.md#monte-carlo-collisions-62).

| Case | Reference | Fields | Tolerance |
| --- | --- | --- | --- |
| drift velocity | measured, [Nakamura and Kurachi 1988](standards.md#argon-swarm) (300 K), linear between their points | nightly: 30 and 50 Td, 1000 electrons; `--full` (GPU): eight fields from 10 to 50 Td, 50000 electrons | 12 % each, standard error below 3 %; `--full`: FSV ([IEEE Std 1597.1-2022](standards.md#cem-validation)) GDM grade Good or better |
| mean energy | Phelps's two-term Boltzmann tabulation of the same cross-sections | 10 and 30 Td | 15 % |

Results (`--gpu --full`, Apple M3 Pro, December 2026): W within +0.7 % to +6.8 % of the
measured values from 10 to 50 Td (standard errors 0.2 % to 1.2 %), mean energy 5.33 eV at
10 Td and 5.81 eV at 30 Td (two-term 5.37 and 5.88); FSV ADM 0.013, FDM 0.007, GDM 0.015, all
Excellent. The nightly CPU run (1000 electrons): 27603 ± 483 m/s at 30 Td (+1.9 %), 42133 ± 678 m/s
at 50 Td (+2.3 %), mean energy 5.80 eV at 30 Td; 38 minutes on that machine. The table is in
[physics/particles.md](physics/particles.md#monte-carlo-collisions-62).

Below 10 Td the swarm needs millions of field-solver steps to relax (its energy relaxation
time is long and the null-collision test must stay near 0.1 per step at the highest collision
frequency), so those fields are not run.

## Breakdown of argon (Paschen curve)

`validation.paschen.cpu` (nightly; `val_paschen --gpu --full` on a GPU) runs parallel plates
in argon at 1 Torr with the built-in cross-sections, collisionless ions and a constant cathode
yield γ = 0.01, and finds the breakdown voltage by the growth of the secondary emission over
three generation times; see
[physics/particles.md](physics/particles.md#breakdown-and-secondary-emission-63). It also checks
the Townsend coefficient ([Paschen 1889, Lieberman and Lichtenberg 2005](standards.md#paschen)) α/N of electron swarms against Kruithof's measurements as tabulated by
Dutton ([Nakamura and Kurachi 1988](standards.md#argon-swarm) entry, Table 7.3).

Measured with `val_paschen --full` on the CPU (binary32, [IEEE 754-2019](standards.md#ieee-754)):

| pd (Torr cm) | V_b (V) | Measured (V) | Difference | γ f_e (M − 1) at V_b (u of ln) |
| --- | --- | --- | --- | --- |
| 0.6 | 273.0 | 268 | +1.9 % | 0.760 (0.149) |
| 0.8 | 263.2 | 230 | +14.5 % | 0.909 (0.123) |
| 1.1 | 254.3 | 217 | +17.5 % | 0.869 (0.125) |
| 1.8 | 259.1 | 227 | +14.4 % | 0.815 (0.126) |
| 3 | 289.1 | 255 | +13.5 % | 0.902 (0.106) |
| 5 | 331.9 | 299 | +11.0 % | 0.840 (0.105) |

Every point lies within the 25 % band of the measurements, and Townsend's criterion with the
gap's own multiplication and escape share, γ f_e (M − 1) = 1, holds at every V_b within its
expanded uncertainty (k = 2). **Known limitation:** FSV
([IEEE Std 1597.1-2022](standards.md#cem-validation)) of the curve against the measurements
gives GDM 0.615 (Poor), short of the GDM 0.4 that REQ-PIC-007 asks, so the `--full` run reports
its FSV check as failing. The case holds the cathode's yield at γ = 0.01, while a real cathode's
effective yield rises with E/N ([Phelps and Petrović 1999](standards.md#argon-see)); the
simulated curve is flatter than the measured one. An effective yield against E/N is PLAN.md
6.3b. The nightly run (`validation.paschen.cpu`) checks the swarm at 300 Td and the verdicts at
pd = 1 Torr cm, 25 % below and above the measured V_b.

## Known limits

- Correctness is measured on the CPU reference solvers, and on GPUs where a case has a GPU
  path. In CI the GPU runs use software adapters (Mesa lavapipe on Linux, WARP on Windows)
  and the macOS virtual GPU. **Runs on real GPU hardware are not yet part of the report.**
- The report runs nightly on standard GitHub-hosted runners. Grids are sized to fit there.
  Larger studies (finer grids, 3-D antenna benchmarks) would need larger machines.
- IEEE 1597.2-2010 is inactive-reserved; its canonical problems are used as a catalogue.
- No NASA-STD-7009B credibility assessment has been made yet.
- The band filters are scored against the IEC 61260-1:2014 class 1 acceptance limits. The
  standard's tables are paywalled; the mask values are those reproduced in the open-source pyfar
  library (`fractional_octave_filter_tolerance`, MIT licence), cited with each check. The
  filters before v1.7 failed this mask (the one-third-octave filters passed 3.06 times their
  band's energy); the sixth-order band-pass design of v1.7 passes it.
- Studies that need finer grids than a standard runner can hold in a nightly job are left out.
  They would need larger (paid) machines and are listed in the pull requests instead of being
  run.

## Keeping it current

HEM follows the latest and best-recognised standard everywhere, and every document is kept up
to date:

- The registry of standards (`docs/standards.md`) records each edition, its status and when it
  was last checked. A monthly workflow opens a "Standards review" issue for entries that are
  due or have a revision in progress.
- When an edition changes, one pull request updates the registry, this report's standards
  table (`src/validation/vv_registry.c`), the cases and tests that depend on it, and the docs.
- A change to a module's code changes its doc and the CHANGELOG (see CONTRIBUTING.md).

## Software V&V process (IEEE Std 1012-2024)

IEEE 1012 scales the V&V effort by an integrity level, from 1 (lowest) to 4 (highest), set by
the consequence and likelihood of a software error. HEM is an engineering simulation tool. Its
results inform design decisions; it does not control equipment or protect life. HEM therefore
works to **integrity level 2**. A user who relies on HEM for a safety-relevant decision should
run their own V&V at the level their application requires, for example a credibility assessment
under ASME V&V 40-2018 or NASA-STD-7009B.

| IEEE 1012 V&V activity | What HEM does | Evidence |
| --- | --- | --- |
| Traceability analysis | Each validation case names the standard and procedure it follows, its reference, quantity and tolerance source, and the ctest it mirrors | `src/validation/vv_registry.c`, `tests/validation/cases/*.c`, `hem-cli validate --list` |
| Code verification (component and integration test) | Exact-solution tests with observed order of accuracy; GPU kernels against the CPU reference on small grids | `ctest -L unit`, `ctest -L gpu`, report studies |
| Solution verification | Grid convergence index (Celik 2008) with observed order and extrapolated value | report studies, nightly |
| Validation (comparison with references) | FSV (IEEE 1597.1-2022), errors against tolerances, E and u_val (ASME V&V 20) | report checks and series |
| Regression test | Every pull request runs the unit, GPU and GUI suites on five platform builds | `.github/workflows/ci.yml` |
| Static analysis and robustness | -Werror on three compilers, ASan/UBSan, TSan, cppcheck, clang-tidy, MSVC /analyze | `ci.yml` jobs |
| Configuration management | GitHub Flow, reviewed pull requests, Conventional Commits ([Conventional Commits 1.0.0](standards.md#conventional-commits)), versioned releases | `CHANGELOG.md`, `release.yml` |
| Anomaly reporting | Failing cases are reported, never hidden; tolerances are not loosened | nightly job summary, issues |
| V&V reporting | Markdown, HTML and JSON report per run | `validation-report` artifact |
| Independence | Partial: references are independent (exact solutions, published tables, standards), and the V&V is done by the development team | (no independent V&V organisation) |
