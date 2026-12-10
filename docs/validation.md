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

### From the app and from agents

The same cases run everywhere:

- **App:** Help ▸ Validation report lists every case with its standard and latest result.
  "Run quick checks" runs the quick level on a worker thread and writes the report to the
  settings folder (`validation/`). "Nightly reports" opens the nightly workflow, where the full
  report is an artifact.
- **MCP:** `validation_list` returns the cases, the standards and editions as JSON.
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

## Known limits

- Correctness is measured on the CPU reference solvers, and on GPUs where a case has a GPU
  path. In CI the GPU runs use software adapters (Mesa lavapipe on Linux, WARP on Windows)
  and the macOS virtual GPU. **Runs on real GPU hardware are not yet part of the report.**
- The report runs nightly on standard GitHub-hosted runners. Grids are sized to fit there.
  Larger studies (finer grids, 3-D antenna benchmarks) would need larger machines.
- IEEE 1597.2-2010 is inactive-reserved; its canonical problems are used as a catalogue.
- No NASA-STD-7009B credibility assessment has been made yet.
- IEC 61260-1:2014 class 1 acceptance limits (its Table 1 and Annex F) are not publicly
  available. The filters' attenuation curves are reported, not scored against them. The report
  records a finding: the zero-phase band filters attenuate about 6 dB at the band edges, against
  about 3 dB for a conventional design.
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
|---|---|---|
| Traceability analysis | Each validation case names the standard and procedure it follows, its reference, quantity and tolerance source, and the ctest it mirrors | `src/validation/vv_registry.c`, `tests/validation/cases/*.c`, `hem-cli validate --list` |
| Code verification (component and integration test) | Exact-solution tests with observed order of accuracy; GPU kernels against the CPU reference on small grids | `ctest -L unit`, `ctest -L gpu`, report studies |
| Solution verification | Grid convergence index (Celik 2008) with observed order and extrapolated value | report studies, nightly |
| Validation (comparison with references) | FSV (IEEE 1597.1-2022), errors against tolerances, E and u_val (ASME V&V 20) | report checks and series |
| Regression test | Every pull request runs the unit, GPU and GUI suites on five platform builds | `.github/workflows/ci.yml` |
| Static analysis and robustness | -Werror on three compilers, ASan/UBSan, TSan, cppcheck, clang-tidy, MSVC /analyze | `ci.yml` jobs |
| Configuration management | GitHub Flow, reviewed pull requests, Conventional Commits, versioned releases | `CHANGELOG.md`, `release.yml` |
| Anomaly reporting | Failing cases are reported, never hidden; tolerances are not loosened | nightly job summary, issues |
| V&V reporting | Markdown, HTML and JSON report per run | `validation-report` artifact |
| Independence | Partial: references are independent (exact solutions, published tables, standards), and the V&V is done by the development team | (no independent V&V organisation) |
