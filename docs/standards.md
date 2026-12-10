# Standards registry

This file is the one place that maps HEM's technical terms to the standard (or, where none
exists, the defining paper or specification) that fixes their meaning. Every other document
links here on a term's first use, for example
`reverberation time T30 ([ISO 3382-1:2009](standards.md#reverberation-time))`.

HEM *follows the procedure of* the standards below where it says so. No body certifies
simulation software, and HEM claims no certification or compliance. Definitions here are
short paraphrases in our own words; the standards themselves are the authority, and most of them
are sold by their publishers, so no standard text is reproduced here.

## How to read and keep this file

Each entry has a stable anchor (`<a id="...">`) and these fields:

- **Standard**: the document, its publisher and full title.
- **Edition**: the latest edition we know of; HEM always follows the latest edition.
- **Status**: `current`, `reaffirmed` (confirmed or reaffirmed without change), `superseded`,
  `inactive-reserved`, `revision in progress` (a newer draft exists; the edition above still
  applies) or `no formal standard` (a defining paper or vendor specification is cited instead).
- **Last checked**: the date (YYYY-MM-DD) the edition and status were last checked against the
  publisher.
- **Clause**: where in the document the term is defined, when that is publicly known.
- **Definition**: one line, in our own words.
- **Terms**: the words in our docs that refer to this entry (read by `tools/check_citations.py`).
  Terms written in capitals (`RCS`, `T30`, `JSON`) match case-sensitively; others match
  case-insensitively as whole words. `—` means the entry is cited by hand and not linted.
- **Cite as**: the short citation used as the link text.

Rules:

- **First use cites.** In every Markdown file (except this one and third-party notices), the
  first use of a term listed here carries its citation: a link to `docs/standards.md#<anchor>`
  (relative to the file) or the **Cite as** text, in the same paragraph, list item or table row.
  Later uses stay plain. CI (`.github/workflows/docs.yml`) checks every changed Markdown file;
  `python3 tools/check_citations.py --all` checks them all locally.
- **New term, new entry.** A document that introduces a term with a standard adds the entry
  here in the same pull request.
- **Edition changes move together.** When a standard's edition changes, one pull request
  updates this registry, the code and tests that depend on it (reference values, tolerances,
  procedures) and every document that cites it.
- **Monthly review.** On the first of each month `.github/workflows/standards-review.yml` runs
  `tools/standards_review.py`, which opens or updates one issue titled "Standards review"
  listing the entries not checked in the last six months and the entries with a revision in
  progress. Checking an entry means updating its edition, status and **Last checked** date.
  See [CONTRIBUTING.md](../CONTRIBUTING.md).

## Quantities and units

<a id="si-units"></a>
### SI units

- **Standard:** BIPM, *The International System of Units (SI)* (the SI Brochure)
- **Edition:** 9th edition (2019), updated text version 4.01 (2026)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** Chapter 2 (the SI and its defining constants), Chapter 4 (non-SI units)
- **Definition:** The coherent system of units built on seven defining constants with fixed numerical values; HEM stores and reports every quantity in SI units.
- **Terms:** SI units, SI unit, SI base units, International System of Units
- **Cite as:** SI Brochure 9th ed.

<a id="iso-80000-1"></a>
### Quantities and units: general

- **Standard:** ISO 80000-1, *Quantities and units — Part 1: General*
- **Edition:** ISO 80000-1:2022 (Edition 2)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Rules for writing quantity symbols, units, numbers and equations (italic quantity symbols, upright units, a space before the unit).
- **Terms:** —
- **Cite as:** ISO 80000-1:2022

<a id="space-time-quantities"></a>
### Space and time quantities

- **Standard:** ISO 80000-3, *Quantities and units — Part 3: Space and time*
- **Edition:** ISO 80000-3:2019 (Edition 2)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Names, symbols and units for length, area, volume, angle, time, frequency, velocity and acceleration.
- **Terms:** —
- **Cite as:** ISO 80000-3:2019

<a id="mechanics-quantities"></a>
### Mechanics quantities

- **Standard:** ISO 80000-4, *Quantities and units — Part 4: Mechanics*
- **Edition:** ISO 80000-4:2019
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Names, symbols and units for mass, density, force, pressure, stress, viscosity, energy and power.
- **Terms:** —
- **Cite as:** ISO 80000-4:2019

<a id="thermodynamic-quantities"></a>
### Thermodynamic quantities

- **Standard:** ISO 80000-5, *Quantities and units — Part 5: Thermodynamics*
- **Edition:** ISO 80000-5:2019
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Names, symbols and units for temperature, heat, heat flow rate, thermal conductivity, heat capacity, entropy and enthalpy.
- **Terms:** thermal conductivity, specific heat capacity, specific heat, thermal diffusivity
- **Cite as:** ISO 80000-5:2019

<a id="em-quantities"></a>
### Electromagnetic quantities

- **Standard:** IEC 80000-6, *Quantities and units — Part 6: Electromagnetism*
- **Edition:** IEC 80000-6:2022 (Edition 2)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Names, symbols and units for charge, current, fields, potentials, permittivity, permeability, conductivity and electromagnetic energy.
- **Terms:** permittivity
- **Cite as:** IEC 80000-6:2022

<a id="radiation-quantities"></a>
### Light and radiation quantities

- **Standard:** ISO 80000-7, *Quantities and units — Part 7: Light and radiation*
- **Edition:** ISO 80000-7:2019 (Edition 2)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Names, symbols and units for radiant and luminous quantities such as radiant flux, irradiance, radiance and luminance.
- **Terms:** irradiance, radiance
- **Cite as:** ISO 80000-7:2019

<a id="emissivity"></a>
### Emissivity

- **Standard:** ISO 80000-7, *Quantities and units — Part 7: Light and radiation*
- **Edition:** ISO 80000-7:2019 (Edition 2)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The ratio of the radiant exitance of a surface to that of a black body at the same temperature (0 to 1); HEM uses the hemispherical total value of a gray surface.
- **Terms:** emissivity
- **Cite as:** ISO 80000-7:2019

<a id="acoustic-quantities"></a>
### Acoustic quantities

- **Standard:** ISO 80000-8, *Quantities and units — Part 8: Acoustics*
- **Edition:** ISO 80000-8:2020 (Edition 2) with Amd 1:2025
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Names, symbols and units for sound pressure, sound particle velocity, acoustic impedance, sound power and the levels derived from them.
- **Terms:** sound pressure, acoustic impedance
- **Cite as:** ISO 80000-8:2020

<a id="stefan-boltzmann"></a>
### Stefan–Boltzmann constant

- **Standard:** CODATA Task Group on Fundamental Constants, *CODATA Recommended Values of the Fundamental Physical Constants: 2022* (Rev. Mod. Phys. 97, 025002, 2025)
- **Edition:** CODATA 2022 adjustment
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** σ = 2π⁵k⁴/(15h³c²) = 5.670374419… × 10⁻⁸ W m⁻² K⁻⁴, exact since the 2019 SI because h, k and c are fixed; a black body radiates σT⁴ per unit area.
- **Terms:** Stefan–Boltzmann, Stefan-Boltzmann
- **Cite as:** CODATA 2022

## Electromagnetics

<a id="s-parameters"></a>
### S-parameters

- **Standard:** no formal standard for the definition; K. Kurokawa, "Power waves and the scattering matrix", IEEE Trans. Microwave Theory Tech. 13(2), 194–202 (1965). File conventions: [Touchstone](#touchstone).
- **Edition:** 1965 paper
- **Status:** no formal standard
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The matrix that maps the incident waves at a network's ports to the reflected and transmitted waves, each normalised to the port's reference impedance (S11 reflection, S21 transmission).
- **Terms:** S-parameters, S-parameter, scattering parameters, scattering matrix
- **Cite as:** Kurokawa 1965

<a id="touchstone"></a>
### Touchstone files

- **Standard:** IBIS Open Forum, *Touchstone® File Format Specification*
- **Edition:** Version 2.1 (ratified 2024-01-26); HEM writes the version 1 `.sNp` layout, which 2.1 still accepts
- **Status:** current; version 3.0 draft in progress
- **Last checked:** 2026-12-10
- **Clause:** option line (`#`), network data, `[Version]` and `[Reference]` keywords
- **Definition:** A plain-text format for N-port network data: an option line (frequency unit, parameter type, number format, reference resistance) followed by one row of complex values per frequency.
- **Terms:** Touchstone
- **Cite as:** Touchstone 2.1

<a id="rcs"></a>
### Radar cross-section

- **Standard:** IEEE Std 686, *IEEE Standard for Radar Definitions*
- **Edition:** IEEE Std 686-2024
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The area that, scattering the intercepted incident power equally in all directions, would give the same far-field scattered power density as the target in a given direction: σ = lim 4πr²|E_s|²/|E_i|².
- **Terms:** radar cross-section, radar cross section, RCS
- **Cite as:** IEEE Std 686-2024

<a id="far-field"></a>
### Far field and near-to-far-field transformation

- **Standard:** IEEE Std 145, *IEEE Standard for Definitions of Terms for Antennas* (far-field region). The near-to-far-field transformation itself has no formal standard: A. Taflove and S. C. Hagness, *Computational Electrodynamics: The Finite-Difference Time-Domain Method*, 3rd ed., Artech House (2005), ch. 8.
- **Edition:** IEEE Std 145-2025 (supersedes 145-2013)
- **Status:** current (transformation: no formal standard)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The far field is the region where the angular field distribution no longer depends on distance and fields fall off as 1/r; the near-to-far-field transformation obtains it from equivalent surface currents on a closed surface around the sources.
- **Terms:** far field, far-field, near-to-far-field, near-to-far field
- **Cite as:** IEEE Std 145-2025

<a id="antenna-terms"></a>
### Antenna terms

- **Standard:** IEEE Std 145, *IEEE Standard for Definitions of Terms for Antennas*
- **Edition:** IEEE Std 145-2025
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Directivity is the radiation intensity in a direction relative to the average over all directions; gain also counts the antenna's losses, realized gain also its mismatch.
- **Terms:** directivity, realized gain, antenna gain, radiation pattern
- **Cite as:** IEEE Std 145-2025

<a id="propagation-terms"></a>
### Radio-wave propagation terms

- **Standard:** IEEE Std 211, *IEEE Standard Definitions of Terms for Radio Wave Propagation*
- **Edition:** IEEE Std 211-2018
- **Status:** current; revision in progress (P211 PAR approved 2024)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Vocabulary for propagation: path loss, free-space loss, attenuation, refraction, ducting, ionospheric effects.
- **Terms:** path loss, free-space loss, free-space path loss
- **Cite as:** IEEE Std 211-2018

<a id="itu-r-propagation"></a>
### ITU-R propagation recommendations

- **Standard:** ITU-R Recommendations, P series: P.525 (free-space attenuation), P.526 (diffraction), P.527 (electrical characteristics of the surface of the Earth), P.676 (attenuation by atmospheric gases), P.838 (rain attenuation model)
- **Edition:** P.525-5 (11/2024), P.526-16 (11/2025), P.527-6 (09/2021), P.676-13 (08/2022), P.838-3 (03/2005)
- **Status:** current (in force)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Internationally agreed prediction methods for radio propagation over the Earth and through the atmosphere.
- **Terms:** —
- **Cite as:** ITU-R P.525-5

<a id="sar"></a>
### Specific absorption rate (SAR)

- **Standard:** IEC/IEEE 62704-1, *Determining the peak spatial-average specific absorption rate (SAR) in the human body from wireless communications devices, 100 kHz to 10 GHz — Part 1: General requirements for using the finite-difference time-domain (FDTD) method for SAR calculations*
- **Edition:** IEC/IEEE 62704-1:2026 (Edition 2.0, supersedes 2017)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** Annex A (FDTD fundamentals), Annex B (SAR Star), code-verification tests
- **Definition:** SAR is the absorbed power per unit mass of tissue (W/kg), σ|E|²/ρ for RMS fields; the standard sets how an FDTD code computes and averages it and how its implementation is verified.
- **Terms:** SAR, specific absorption rate
- **Cite as:** IEC/IEEE 62704-1:2026

<a id="cem-validation"></a>
### Validation of computational electromagnetics and FSV

- **Standard:** IEEE Std 1597.1, *IEEE Standard for Validation of Computational Electromagnetics Computer Modeling and Simulations*
- **Edition:** IEEE Std 1597.1-2022 (published 2023, supersedes 1597.1-2008)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** Feature Selective Validation (FSV) method
- **Definition:** A procedure for comparing two data sets (simulation and reference) with the Feature Selective Validation method: amplitude, feature and global difference measures (ADM, FDM, GDM) graded into a qualitative scale (GRADE) with a confidence spread (SPREAD).
- **Terms:** FSV, feature selective validation
- **Cite as:** IEEE Std 1597.1-2022

<a id="cem-benchmarks"></a>
### Canonical CEM validation problems

- **Standard:** IEEE Std 1597.2, *IEEE Recommended Practice for Validation of Computational Electromagnetics Computer Modeling and Simulations*
- **Edition:** IEEE Std 1597.2-2010
- **Status:** inactive-reserved (since 2021-03-25); HEM uses it only as a catalogue of canonical problems
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Worked example problems (canonical geometries with reference results) for exercising CEM validation.
- **Terms:** —
- **Cite as:** IEEE Std 1597.2-2010

<a id="cpml"></a>
### CPML and PML absorbing boundaries

- **Standard:** no formal standard. J.-P. Berenger, "A perfectly matched layer for the absorption of electromagnetic waves", J. Comput. Phys. 114, 185–200 (1994); J. A. Roden and S. D. Gedney, "Convolution PML (CPML): an efficient FDTD implementation of the CFS-PML for arbitrary media", Microw. Opt. Technol. Lett. 27(5), 334–339 (2000).
- **Edition:** 1994 and 2000 papers
- **Status:** no formal standard
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** An absorbing layer around the domain whose graded loss and complex-frequency-shifted stretching (κ, σ, α) absorbs outgoing waves at any angle with little reflection; the convolutional form keeps it as recursive memory variables.
- **Terms:** CPML, PML, CFS-PML, perfectly matched layer, convolutional PML
- **Cite as:** Roden and Gedney 2000

<a id="pic"></a>
### Particle-in-cell (PIC)

- **Standard:** no formal standard. C. K. Birdsall and A. B. Langdon, *Plasma Physics via Computer Simulation*, McGraw-Hill (1985; IOP reprint 1991).
- **Edition:** 1991 reprint
- **Status:** no formal standard
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Charged macro-particles move through a grid; their charge and current are deposited on the grid, the fields are advanced there and then interpolated back to push the particles.
- **Terms:** particle-in-cell, PIC
- **Cite as:** Birdsall and Langdon

<a id="child-langmuir"></a>
### Child–Langmuir law

- **Standard:** no formal standard. C. D. Child, "Discharge from hot CaO", Phys. Rev. (Series I) 32, 492–511 (1911); I. Langmuir, "The effect of space charge and residual gases on thermionic currents in high vacuum", Phys. Rev. 2, 450–486 (1913).
- **Edition:** 1911 and 1913 papers
- **Status:** no formal standard
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The largest current density a planar diode can carry when the emitted charge itself screens the cathode: J = (4ε₀/9)(2e/m)^½ V^{3/2}/d².
- **Terms:** Child–Langmuir, Child-Langmuir, space-charge-limited
- **Cite as:** Child 1911, Langmuir 1913

## Verification, validation and uncertainty

<a id="vv-20"></a>
### Code verification, solution verification and validation (ASME V&V 20)

- **Standard:** ASME V&V 20, *Standard for Verification and Validation in Computational Fluid Dynamics and Heat Transfer*; supplement ASME VVUQ 20.1, *Multivariate Metric for Validation*
- **Edition:** ASME V&V 20-2009 (R2021); ASME VVUQ 20.1-2024
- **Status:** reaffirmed (V&V 20); current (VVUQ 20.1)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Code verification shows the code solves its equations correctly (observed order equals the design order); solution verification estimates the numerical error of one solution; validation compares the simulation with experiment through the comparison error E = S − D and the validation uncertainty u_val (numerical, input and experimental parts), so the model error lies in E ± k·u_val.
- **Terms:** code verification, solution verification, validation uncertainty, comparison error, u_val
- **Cite as:** ASME V&V 20-2009 (R2021)

<a id="gci"></a>
### Grid convergence index (GCI)

- **Standard:** no formal standard (adopted by ASME V&V 20). I. B. Celik, U. Ghia, P. J. Roache, C. J. Freitas, H. Coleman and P. E. Raad, "Procedure for estimation and reporting of uncertainty due to discretization in CFD applications", J. Fluids Eng. 130(7), 078001 (2008); P. J. Roache, J. Fluids Eng. 116, 405–413 (1994).
- **Edition:** 2008 procedure
- **Status:** no formal standard
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** From three systematically refined grids: the observed order of accuracy, the Richardson-extrapolated value, and the GCI, a safety-factored band (1.25 for three grids) on the relative discretisation error of the fine-grid result.
- **Terms:** GCI, grid convergence index, Richardson extrapolation, observed order
- **Cite as:** Celik et al. 2008

<a id="vv-terminology"></a>
### V&V terminology

- **Standard:** ASME VVUQ 1, *Verification, Validation, and Uncertainty Quantification Terminology in Computational Modeling and Simulation*
- **Edition:** ASME VVUQ 1-2022
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The shared vocabulary for verification (are the equations solved right), validation (are they the right equations for the purpose) and uncertainty quantification.
- **Terms:** V&V, VVUQ, uncertainty quantification
- **Cite as:** ASME VVUQ 1-2022

<a id="vv-process"></a>
### V&V process and traceability

- **Standard:** IEEE Std 1012, *IEEE Standard for System, Software, and Hardware Verification and Validation*
- **Edition:** IEEE Std 1012-2024 (supersedes 1012-2016)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The V&V process over the life cycle: integrity levels, planned V&V tasks, and traceability from each requirement to the tests and reports that verify it.
- **Terms:** —
- **Cite as:** IEEE Std 1012-2024

<a id="vv-10"></a>
### V&V in computational solid mechanics

- **Standard:** ASME V&V 10, *Standard for Verification and Validation in Computational Solid Mechanics*; ASME V&V 10.1, *An Illustration of the Concepts of Verification and Validation in Computational Solid Mechanics*
- **Edition:** ASME V&V 10-2019 (R2025); ASME V&V 10.1-2012 (R2022)
- **Status:** reaffirmed
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The V&V procedure for structural models, from the validation plan and hierarchy to validation metrics; 10.1 works it through on a simple example.
- **Terms:** —
- **Cite as:** ASME V&V 10-2019

<a id="vv-40"></a>
### Credibility for medical-device models

- **Standard:** ASME V&V 40, *Assessing Credibility of Computational Modeling through Verification and Validation: Application to Medical Devices*
- **Edition:** ASME V&V 40-2018
- **Status:** current (stabilized maintenance)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** A risk-informed framework: the model's context of use and its influence on a decision set how much verification and validation evidence is needed.
- **Terms:** —
- **Cite as:** ASME V&V 40-2018

<a id="nasa-7009"></a>
### Models and simulations (NASA)

- **Standard:** NASA-STD-7009, *Standard for Models and Simulations*
- **Edition:** NASA-STD-7009B (2024-03-05)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Requirements for documenting, using and reporting the credibility of models and simulations that inform decisions.
- **Terms:** —
- **Cite as:** NASA-STD-7009B

## Thermodynamic properties

<a id="iapws-if97"></a>
### IAPWS-IF97 (water and steam, industrial)

- **Standard:** IAPWS R7-97(2012), *Revised Release on the IAPWS Industrial Formulation 1997 for the Thermodynamic Properties of Water and Steam*
- **Edition:** R7-97(2012)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** regions 1, 2, 4 (HEM); Tables 5, 15, 35 and 36 (computer-program verification values)
- **Definition:** Fast explicit equations for water and steam properties in five regions of temperature and pressure, fitted to IAPWS-95.
- **Terms:** IAPWS-IF97, IF97
- **Cite as:** IAPWS R7-97(2012)

<a id="iapws-95"></a>
### IAPWS-95 (water, scientific)

- **Standard:** IAPWS R6-95(2018), *Revised Release on the IAPWS Formulation 1995 for the Thermodynamic Properties of Ordinary Water Substance for General and Scientific Use*
- **Edition:** R6-95(2018)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The reference Helmholtz-energy equation of state for fluid water, from which IF97 is fitted.
- **Terms:** IAPWS-95
- **Cite as:** IAPWS R6-95(2018)

<a id="ice-sublimation"></a>
### Sublimation pressure of ice

- **Standard:** IAPWS R14-08(2011), *Revised Release on the Pressure along the Melting and Sublimation Curves of Ordinary Water Substance*
- **Edition:** R14-08(2011)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** sublimation-pressure equation
- **Definition:** A correlation for the vapour pressure over ice Ih from 50 K to the triple point (273.16 K, 611.657 Pa).
- **Terms:** sublimation pressure, sublimation equation
- **Cite as:** IAPWS R14-08(2011)

<a id="psychrometrics"></a>
### Psychrometrics (moist air)

- **Standard:** ASHRAE Handbook — Fundamentals, Chapter 1 "Psychrometrics"; formulation of R. W. Hyland and A. Wexler, "Formulations for the thermodynamic properties of the saturated phases of H₂O from 173.15 K to 473.15 K" and "... of dry air from 173.15 K to 473.15 K, and of saturated moist air from 173.15 K to 372.15 K, at pressures to 5 MPa", ASHRAE Trans. 89(2A), 500–519 and 520–535 (1983)
- **Edition:** ASHRAE Handbook — Fundamentals 2025 (HEM's equations were taken from the 2017 chapter)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** Chapter 1 (humidity ratio, relative humidity, dew point, thermodynamic wet bulb, enthalpy of moist air)
- **Definition:** Properties of moist air treated as an ideal mixture of dry air and water vapour: humidity ratio, relative humidity, dew point, wet bulb, enthalpy and specific volume.
- **Terms:** psychrometrics, psychrometric, relative humidity, dew point, humidity ratio, wet bulb, wet-bulb
- **Cite as:** ASHRAE Fundamentals ch. 1

<a id="peng-robinson"></a>
### Peng–Robinson equation of state

- **Standard:** no formal standard. D.-Y. Peng and D. B. Robinson, "A new two-constant equation of state", Ind. Eng. Chem. Fundam. 15(1), 59–64 (1976).
- **Edition:** 1976 paper
- **Status:** no formal standard
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** A cubic equation of state with a temperature-dependent attraction term (through the acentric factor) for real gases and liquids.
- **Terms:** Peng–Robinson, Peng-Robinson
- **Cite as:** Peng and Robinson 1976

<a id="nist-data"></a>
### NIST reference data

- **Standard:** NIST Standard Reference Data: REFPROP (SRD 23), Chemistry WebBook (SRD 69), NIST-JANAF Thermochemical Tables (4th ed., 1998), CODATA constants
- **Edition:** REFPROP 10; WebBook online; JANAF 4th ed. (1998)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Evaluated reference values for fluid properties and thermochemistry that HEM's property and chemistry modules are checked against.
- **Terms:** —
- **Cite as:** NIST SRD

## Acoustics

<a id="reverberation-time"></a>
### Reverberation time (T20, T30)

- **Standard:** ISO 3382-1, *Acoustics — Measurement of room acoustic parameters — Part 1: Performance spaces*; ISO 3382-2, *— Part 2: Reverberation time in ordinary rooms*
- **Edition:** ISO 3382-1:2009; ISO 3382-2:2008 (confirmed 2022)
- **Status:** current; ISO 3382-1 revision in progress (draft for Edition 2)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The time for the sound energy in a room to fall by 60 dB after the source stops, extrapolated from the slope of the backward-integrated (Schroeder) decay between −5 and −25 dB (T20) or −5 and −35 dB (T30).
- **Terms:** reverberation time, T20, T30, T60, RT60, Schroeder decay, Schroeder integration
- **Cite as:** ISO 3382-1:2009

<a id="edt"></a>
### Early decay time (EDT)

- **Standard:** ISO 3382-1, *Acoustics — Measurement of room acoustic parameters — Part 1: Performance spaces*
- **Edition:** ISO 3382-1:2009
- **Status:** current; revision in progress
- **Last checked:** 2026-12-10
- **Clause:** Annex A
- **Definition:** Six times the time the backward-integrated decay takes to fall from 0 to −10 dB: a reverberation time weighted to what listeners perceive.
- **Terms:** EDT, early decay time
- **Cite as:** ISO 3382-1:2009

<a id="clarity"></a>
### Clarity (C50, C80)

- **Standard:** ISO 3382-1, *Acoustics — Measurement of room acoustic parameters — Part 1: Performance spaces*
- **Edition:** ISO 3382-1:2009
- **Status:** current; revision in progress
- **Last checked:** 2026-12-10
- **Clause:** Annex A
- **Definition:** The ratio in dB of the impulse-response energy arriving in the first 50 ms (speech, C50) or 80 ms (music, C80) to the energy arriving later.
- **Terms:** C50, C80
- **Cite as:** ISO 3382-1:2009

<a id="definition-d50"></a>
### Definition (D50)

- **Standard:** ISO 3382-1, *Acoustics — Measurement of room acoustic parameters — Part 1: Performance spaces*
- **Edition:** ISO 3382-1:2009
- **Status:** current; revision in progress
- **Last checked:** 2026-12-10
- **Clause:** Annex A
- **Definition:** The fraction (0 to 1) of the impulse-response energy that arrives in the first 50 ms.
- **Terms:** D50
- **Cite as:** ISO 3382-1:2009

<a id="centre-time"></a>
### Centre time (Ts)

- **Standard:** ISO 3382-1, *Acoustics — Measurement of room acoustic parameters — Part 1: Performance spaces*
- **Edition:** ISO 3382-1:2009
- **Status:** current; revision in progress
- **Last checked:** 2026-12-10
- **Clause:** Annex A
- **Definition:** The first moment in time of the squared impulse response: the energy's centre of gravity, in seconds.
- **Terms:** centre time, center time
- **Cite as:** ISO 3382-1:2009

<a id="octave-bands"></a>
### Octave and fractional-octave bands

- **Standard:** IEC 61260-1, *Electroacoustics — Octave-band and fractional-octave-band filters — Part 1: Specifications*
- **Edition:** IEC 61260-1:2014 (Edition 1.0)
- **Status:** current (stability date 2026)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Base-10 band edges and mid-band frequencies for octave and 1/N-octave bands, and the tolerance classes (class 1, class 2) a band filter's attenuation must meet.
- **Terms:** octave band, octave bands, octave-band, third-octave, third octave, third octaves, one-third-octave, fractional-octave
- **Cite as:** IEC 61260-1:2014

<a id="preferred-frequencies"></a>
### Preferred frequencies

- **Standard:** ISO 266, *Acoustics — Preferred frequencies*
- **Edition:** ISO 266:1997 (Edition 2, confirmed 2023)
- **Status:** reaffirmed
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The nominal frequencies used to label acoustic measurements (…, 125, 250, 500, 1000 Hz, …), from the R10 series about the 1000 Hz reference.
- **Terms:** preferred frequencies, nominal frequencies
- **Cite as:** ISO 266:1997

<a id="sound-pressure-level"></a>
### Sound pressure level and reference values

- **Standard:** ISO 1683, *Acoustics — Preferred reference values for acoustical and vibratory levels*; level quantities from ISO 80000-8
- **Edition:** ISO 1683:2015 (Edition 3, confirmed 2025)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Sound pressure level L_p = 20 log₁₀(p_rms / p₀) dB with p₀ = 20 µPa in air (1 µPa in water).
- **Terms:** sound pressure level, SPL
- **Cite as:** ISO 1683:2015

<a id="sound-absorption"></a>
### Sound absorption coefficient

- **Standard:** ISO 354, *Acoustics — Measurement of sound absorption in a reverberation room*
- **Edition:** ISO 354:2003 (Edition 2, confirmed 2024)
- **Status:** reaffirmed
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The fraction of incident sound power a surface absorbs under random (diffuse) incidence, found from the change of a reverberation room's decay; also the equivalent absorption area of objects.
- **Terms:** absorption coefficient, sound absorption, equivalent absorption area, random-incidence absorption
- **Cite as:** ISO 354:2003

<a id="sabine-eyring"></a>
### Sabine and Eyring formulas

- **Standard:** no formal standard (Sabine's formula is used by ISO 354). W. C. Sabine, *Collected Papers on Acoustics*, Harvard University Press (1922); C. F. Eyring, "Reverberation time in 'dead' rooms", J. Acoust. Soc. Am. 1, 217–241 (1930).
- **Edition:** 1922 and 1930
- **Status:** no formal standard
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Diffuse-field estimates of reverberation time from volume, surface and mean absorption: Sabine T = 24 ln10 V/(c S ā), Eyring with −ln(1 − ā) in place of ā for absorbent rooms.
- **Terms:** Sabine, Eyring
- **Cite as:** Sabine 1922, Eyring 1930

<a id="air-absorption"></a>
### Air absorption

- **Standard:** ISO 9613-1, *Acoustics — Attenuation of sound during propagation outdoors — Part 1: Calculation of the absorption of sound by the atmosphere*; outdoor propagation in ISO 9613-2
- **Edition:** ISO 9613-1:1993 (confirmed); ISO 9613-2:2024 (Edition 2)
- **Status:** reaffirmed (Part 1); current (Part 2)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The attenuation of sound by the air itself (oxygen and nitrogen relaxation plus classical absorption), in dB per metre, as a function of frequency, temperature, humidity and pressure.
- **Terms:** air absorption, atmospheric absorption
- **Cite as:** ISO 9613-1:1993

## Other physics references (future phases)

<a id="fluid-benchmarks"></a>
### Fluid benchmarks

- **Standard:** no formal standard. U. Ghia, K. N. Ghia and C. T. Shin, J. Comput. Phys. 48, 387–411 (1982) (lid-driven cavity); M. Schäfer and S. Turek, "Benchmark computations of laminar flow around a cylinder", Notes Numer. Fluid Mech. 52 (1996); NASA Langley Turbulence Modeling Resource (online).
- **Edition:** as cited
- **Status:** no formal standard
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Published reference solutions used to validate incompressible and turbulent flow solvers.
- **Terms:** —
- **Cite as:** Ghia 1982; Schäfer–Turek 1996; NASA TMR

<a id="nafems"></a>
### NAFEMS benchmarks

- **Standard:** NAFEMS, *The Standard NAFEMS Benchmarks* (and later benchmark publications)
- **Edition:** as published by NAFEMS
- **Status:** no formal standard (industry benchmark set)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Reference problems with target values for structural and thermal finite-element solvers.
- **Terms:** —
- **Cite as:** NAFEMS benchmarks

<a id="optics-drawings"></a>
### Optics drawings and colorimetry

- **Standard:** ISO 10110 series, *Optics and photonics — Preparation of drawings for optical elements and systems*; CIE 015, *Colorimetry*
- **Edition:** ISO 10110-1:2019 (other parts as current); CIE 015:2018 (4th edition)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** How optical elements are specified (surface form, imperfections, materials) and how colour is computed from spectra (standard observers and illuminants).
- **Terms:** —
- **Cite as:** ISO 10110-1:2019

## File formats and project conventions

<a id="vtk"></a>
### VTK XML image data (.vti)

- **Standard:** no formal standard. Kitware, *VTK File Formats* (VTK User's Guide and online documentation), XML `ImageData` format.
- **Edition:** current Kitware documentation
- **Status:** no formal standard (vendor specification)
- **Last checked:** 2026-12-10
- **Clause:** XML file formats, ImageData
- **Definition:** An XML file holding a uniform grid (origin, spacing, extent) and its point or cell arrays, read by ParaView and other VTK tools.
- **Terms:** VTK, .vti
- **Cite as:** Kitware VTK file formats

<a id="wav"></a>
### WAV (RIFF WAVE)

- **Standard:** no formal standard. IBM and Microsoft, *Multimedia Programming Interface and Data Specifications 1.0* (1991) defines RIFF and WAVE; IETF RFC 2361, *WAVE and AVI Codec Registries* (1998, informational) lists the format tags.
- **Edition:** 1991 specification; RFC 2361
- **Status:** no formal standard (vendor specification; RFC is informational)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** A RIFF container with a `fmt ` chunk (format tag, channels, rate, bits) and a `data` chunk of interleaved samples.
- **Terms:** WAV, WAVE, RIFF
- **Cite as:** RIFF WAVE 1991

<a id="png"></a>
### PNG

- **Standard:** W3C, *Portable Network Graphics (PNG) Specification (Third Edition)*; also ISO/IEC 15948:2004 (second edition text)
- **Edition:** W3C Recommendation, 2025-06-24 (Third Edition)
- **Status:** current; Fourth Edition in progress
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** A lossless raster image format of chunks (IHDR, IDAT, IEND, …) with DEFLATE-compressed, filtered scanlines.
- **Terms:** PNG
- **Cite as:** PNG 3rd ed. (W3C 2025)

<a id="csv"></a>
### CSV

- **Standard:** IETF RFC 4180, *Common Format and MIME Type for Comma-Separated Values (CSV) Files*
- **Edition:** RFC 4180 (2005, informational)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Records on lines, fields separated by commas, an optional header line, and fields quoted with double quotes when they hold commas, quotes or line breaks.
- **Terms:** CSV
- **Cite as:** RFC 4180

<a id="json"></a>
### JSON

- **Standard:** IETF RFC 8259 (STD 90), *The JavaScript Object Notation (JSON) Data Interchange Format*; Ecma ECMA-404, *The JSON Data Interchange Syntax*
- **Edition:** RFC 8259 (2017); ECMA-404 2nd edition (2017)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** A text format of objects, arrays, strings, numbers, booleans and null, in UTF-8.
- **Terms:** JSON
- **Cite as:** RFC 8259

<a id="gltf"></a>
### glTF 2.0

- **Standard:** ISO/IEC 12113, *Information technology — Runtime 3D asset delivery format — Khronos glTF 2.0*; Khronos glTF 2.0 specification (living version)
- **Edition:** ISO/IEC 12113:2022 (Edition 1)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** A JSON-plus-binary format for 3D scenes: meshes, PBR materials, textures, node hierarchies, skins and animations.
- **Terms:** glTF
- **Cite as:** ISO/IEC 12113:2022

<a id="step"></a>
### STEP (ISO 10303)

- **Standard:** ISO 10303, *Industrial automation systems and integration — Product data representation and exchange*; Part 21 (clear-text encoding), AP242 (managed model-based 3D engineering)
- **Edition:** ISO 10303-21:2016; ISO 10303-242 (latest edition published by ISO)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The neutral exchange format for CAD product data: exact geometry (B-rep), assemblies, and product and manufacturing information.
- **Terms:** STEP
- **Cite as:** ISO 10303

<a id="mcp"></a>
### Model Context Protocol (MCP)

- **Standard:** no formal standard. *Model Context Protocol Specification* (open specification, modelcontextprotocol.io)
- **Edition:** revision 2025-11-25 (hem-mcp also accepts 2025-06-18, 2025-03-26 and 2024-11-05)
- **Status:** no formal standard (open specification)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** A JSON-RPC 2.0 protocol by which AI clients discover and call a server's tools, read its resources and use its prompts.
- **Terms:** MCP, Model Context Protocol
- **Cite as:** MCP 2025-11-25

<a id="semver"></a>
### Semantic Versioning

- **Standard:** no formal standard. *Semantic Versioning 2.0.0* (semver.org)
- **Edition:** 2.0.0
- **Status:** no formal standard (open specification)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** MAJOR.MINOR.PATCH: incompatible changes raise MAJOR, compatible features MINOR, fixes PATCH.
- **Terms:** Semantic Versioning, SemVer
- **Cite as:** Semantic Versioning 2.0.0

<a id="keep-a-changelog"></a>
### Keep a Changelog

- **Standard:** no formal standard. *Keep a Changelog* (keepachangelog.com)
- **Edition:** 1.1.0
- **Status:** no formal standard (open convention)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** A human-written changelog, newest version first, with an Unreleased section and Added / Changed / Deprecated / Removed / Fixed / Security groups.
- **Terms:** Keep a Changelog
- **Cite as:** Keep a Changelog 1.1.0
