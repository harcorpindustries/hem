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

```
hem-cli validate --list                          # the cases and the standards they follow
hem-cli validate --quick --report out            # the cases that take seconds
hem-cli validate --case em. --report out         # one group on every grid (nightly level)
hem-cli validate --case heat.erfc_slab --gpu     # on the GPU solver where the case has one
```

The report is written as `report.md`, `report.html` (self-contained: SVG plots, no scripts, no
external files) and `report.json`. The exit status is 1 when a case fails or cannot run.
Plot ticks are computed from their index, so every axis gets the same ticks on every
platform, and the report's date is left empty rather than garbled if it cannot be formatted.

## Standards and editions

The editions were checked against the publishers' catalogues in December 2026. The latest
edition is followed in each case; the reason is given per standard.

| Area | Standard and edition followed | Why this edition |
|---|---|---|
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
u_val = sqrt(u_num^2 + u_input^2 + u_D^2), with u_num taken from the GCI. Where the reference
is an exact solution, u_D and u_input are zero; E is then the discretisation error, and
|E| <= u_val shows that the GCI bounds it.

## Heat-transfer cases

The heat cases follow the procedure of ASME V&V 20-2009 (R2021). Scenes and tolerances are
those of the authoritative ctests `unit.heat` and `unit.heat_em`. u_num is the fine-grid GCI
divided by 1.25 (a standard uncertainty). Against exact references u_D = u_input = 0, so E is
the discretisation error.

| Case | Reference | Grids (full level) | Tolerance (source) |
|---|---|---|---|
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

## Known limits

- Correctness is measured on the CPU reference solvers, and on GPUs where a case has a GPU
  path. In CI the GPU runs use software adapters (Mesa lavapipe on Linux, WARP on Windows)
  and the macOS virtual GPU. **Runs on real GPU hardware are not yet part of the report.**
- The report runs nightly on standard GitHub-hosted runners. Grids are sized to fit there.
  Larger studies (finer grids, 3-D antenna benchmarks) would need larger machines.
- IEEE 1597.2-2010 is inactive-reserved; its canonical problems are used as a catalogue.
- No NASA-STD-7009B credibility assessment has been made yet.
