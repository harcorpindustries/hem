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

- **Standard:** ISO 80000-1, *Quantities and units—Part 1: General*
- **Edition:** ISO 80000-1:2022 (Edition 2)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Rules for writing quantity symbols, units, numbers and equations (italic quantity symbols, upright units, a space before the unit).
- **Terms:** —
- **Cite as:** ISO 80000-1:2022

<a id="iso-80000-2"></a>

### Mathematics: signs, symbols and coordinate systems

- **Standard:** ISO 80000-2, *Quantities and units—Part 2: Mathematics*
- **Edition:** ISO 80000-2:2019 (Edition 2)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** the coordinate-systems clause (Cartesian, cylindrical and spherical coordinates)
- **Definition:** Mathematical signs and symbols, and coordinate systems; Cartesian axes x, y and z form a right-handed system, so the 3D view's axes and gizmo keep that orientation.
- **Terms:** right-handed
- **Cite as:** ISO 80000-2:2019

<a id="space-time-quantities"></a>

### Space and time quantities

- **Standard:** ISO 80000-3, *Quantities and units—Part 3: Space and time*
- **Edition:** ISO 80000-3:2019 (Edition 2)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Names, symbols and units for length, area, volume, angle, time, frequency, velocity and acceleration.
- **Terms:** —
- **Cite as:** ISO 80000-3:2019

<a id="mechanics-quantities"></a>

### Mechanics quantities

- **Standard:** ISO 80000-4, *Quantities and units—Part 4: Mechanics*
- **Edition:** ISO 80000-4:2019
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Names, symbols and units for mass, density, force, pressure, stress, viscosity, energy and power.
- **Terms:** —
- **Cite as:** ISO 80000-4:2019

<a id="thermodynamic-quantities"></a>

### Thermodynamic quantities

- **Standard:** ISO 80000-5, *Quantities and units—Part 5: Thermodynamics*
- **Edition:** ISO 80000-5:2019
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Names, symbols and units for temperature, heat, heat flow rate, thermal conductivity, heat capacity, entropy and enthalpy.
- **Terms:** thermal conductivity, specific heat capacity, specific heat, thermal diffusivity
- **Cite as:** ISO 80000-5:2019

<a id="em-quantities"></a>

### Electromagnetic quantities

- **Standard:** IEC 80000-6, *Quantities and units—Part 6: Electromagnetism*
- **Edition:** IEC 80000-6:2022 (Edition 2)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Names, symbols and units for charge, current, fields, potentials, permittivity, permeability, conductivity and electromagnetic energy.
- **Terms:** permittivity
- **Cite as:** IEC 80000-6:2022

<a id="physical-chemistry-quantities"></a>

### Physical chemistry quantities

- **Standard:** ISO 80000-9, *Quantities and units—Part 9: Physical chemistry and molecular physics*
- **Edition:** ISO 80000-9:2019 (Edition 2) with Amd 1:2022
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Names, symbols and units for amount of substance, amount-of-substance concentration, mass fraction and mole fraction of the species in a mixture.
- **Terms:** amount-of-substance concentration
- **Cite as:** ISO 80000-9:2019

<a id="characteristic-numbers"></a>

### Characteristic numbers

- **Standard:** ISO 80000-11, *Quantities and units—Part 11: Characteristic numbers*
- **Edition:** ISO 80000-11:2019 (Edition 2)
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Dimensionless numbers of transport phenomena, such as the Reynolds, Mach, Biot and Knudsen numbers, with their definitions.
- **Terms:** Biot number, Knudsen number
- **Cite as:** ISO 80000-11:2019

<a id="radiation-quantities"></a>

### Light and radiation quantities

- **Standard:** ISO 80000-7, *Quantities and units—Part 7: Light and radiation*
- **Edition:** ISO 80000-7:2019 (Edition 2)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Names, symbols and units for radiant and luminous quantities such as radiant flux, irradiance, radiance and luminance.
- **Terms:** irradiance, radiance
- **Cite as:** ISO 80000-7:2019

<a id="emissivity"></a>

### Emissivity

- **Standard:** ISO 80000-7, *Quantities and units—Part 7: Light and radiation*
- **Edition:** ISO 80000-7:2019 (Edition 2)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The ratio of the radiant exitance of a surface to that of a black body at the same temperature (0 to 1); HEM uses the hemispherical total value of a gray surface.
- **Terms:** emissivity
- **Cite as:** ISO 80000-7:2019

<a id="acoustic-quantities"></a>

### Acoustic quantities

- **Standard:** ISO 80000-8, *Quantities and units—Part 8: Acoustics*
- **Edition:** ISO 80000-8:2020 (Edition 2) with Amd 1:2025
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Names, symbols and units for sound pressure, sound particle velocity, acoustic impedance, sound power and the levels derived from them.
- **Terms:** sound pressure, acoustic impedance
- **Cite as:** ISO 80000-8:2020

<a id="codata"></a>

### Fundamental physical constants (CODATA)

- **Standard:** CODATA Task Group on Fundamental Constants, *CODATA Recommended Values of the Fundamental Physical Constants: 2022*, P. J. Mohr, D. B. Newell, B. N. Taylor and E. Tiesinga, Rev. Mod. Phys. 97, 025002 (2025), doi:10.1103/RevModPhys.97.025002; values as published by NIST at physics.nist.gov/cuu/Constants (the complete listing `Table/allascii.txt`, "2022 CODATA adjustment", read 2026-12-20)
- **Edition:** CODATA 2022 adjustment (released by NIST in May 2024)
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The internationally recommended values of the fundamental constants. Since the 2019 SI, h, e, k, N_A and c are exact, so constants built only from them (R = N_A k, σ, F) are exact too; the measured ones (μ₀, ε₀, the particle masses, α) change between adjustments. HEM uses CODATA 2022 values in code (`include/hem/scene.h`, `src/heat/heat.h`, `src/thermo/thermo.h`, `src/pic/mcc.c`, `shaders/fdtd.wgsl`), and `tools/check_constants.py` fails CI on a citation or a changed value of an older adjustment.
- **Terms:** CODATA
- **Cite as:** CODATA 2022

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

- **Standard:** IEC/IEEE 62704-1, *Determining the peak spatial-average specific absorption rate (SAR) in the human body from wireless communications devices, 100 kHz to 10 GHz—Part 1: General requirements for using the finite-difference time-domain (FDTD) method for SAR calculations*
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

<a id="philox"></a>

### Counter-based random numbers (Philox)

- **Standard:** no formal standard. J. K. Salmon, M. A. Moraes, R. O. Dror and D. E. Shaw, "Parallel random numbers: as easy as 1, 2, 3", Proc. SC11, ACM (2011).
- **Edition:** 2011 paper
- **Status:** no formal standard
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A random-number generator with no state: a counter and a key go through a fixed number of rounds of a bijection and give random words, so any thread can make the words of any (counter, key) and a run is reproducible whatever the thread count.
- **Terms:** Philox, Philox4x32-10, counter-based random numbers
- **Cite as:** Salmon et al. 2011

<a id="mcc"></a>

### Monte Carlo collisions (null-collision method)

- **Standard:** no formal standard. C. K. Birdsall, "Particle-in-cell charged-particle simulations, plus Monte Carlo collisions with neutral atoms, PIC-MCC", IEEE Trans. Plasma Sci. 19(2), 65–85 (1991); V. Vahedi and M. Surendra, "A Monte Carlo collision model for the particle-in-cell method: applications to argon and oxygen discharges", Comput. Phys. Commun. 87, 179–198 (1995).
- **Edition:** 1991 and 1995 papers
- **Status:** no formal standard
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Charged macro-particles collide with a background gas at random: each step a particle collides with probability 1 − exp(−ν_max Δt) for the largest total collision frequency, and the process is picked by its share of ν_max (the rest is a null collision), so the cross-sections set the rates exactly without checking every particle against every process.
- **Terms:** Monte Carlo collisions, MCC, PIC-MCC, null collision, null-collision
- **Cite as:** Vahedi and Surendra 1995

<a id="lxcat"></a>

### LXCat cross-section data

- **Standard:** no formal standard. L. C. Pitchford et al., "LXCat: an open-access, web-based platform for data needed for modeling low temperature plasmas", Plasma Process. Polym. 14, 1600098 (2017); E. Carbone et al., "Data needs for modeling low-temperature non-equilibrium plasmas: the LXCat project, history, perspectives and a tutorial", Atoms 9(1), 16 (2021).
- **Edition:** 2017 and 2021 papers; the text download format of the LXCat site (<https://www.lxcat.net>)
- **Status:** no formal standard
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A community database of electron and ion scattering cross-sections and swarm data for low-temperature plasmas, each database kept by its contributors under its own terms of use, with a plain-text format of blocks (ELASTIC, EFFECTIVE, EXCITATION, IONIZATION, ATTACHMENT) of energy and cross-section pairs.
- **Terms:** LXCat
- **Cite as:** Pitchford et al. 2017

<a id="phelps-argon"></a>

### Argon cross-sections from analytic fits (Phelps)

- **Standard:** no formal standard. A. V. Phelps, collision data compilation, JILA, University of Colorado (unpublished; formerly ftp://jila.colorado.edu/collision_data/): file `electronneutral/ELECTRON.TXT`, argon, "Analytic cross sections" (corrected 2002-04-27), the fits Qmel (elastic momentum transfer), Qex (total excitation, threshold 11.5 eV) and Qion (ionisation, threshold 15.8 eV); file `ionneutral/IONATOM.TXT`, "Argon ions elastic" (updated 2005-08-20), Qi = 21.6 / Erel^0.5 and Qb = 52 / Erel^0.08 / (1 + 0.08 / Erel) / (1 + Erel / 1000)^0.3 (10⁻²⁰ m², centre-of-mass energy in eV), revising A. V. Phelps, "The application of scattering cross sections to ion flux models in discharge sheaths", J. Appl. Phys. 76, 747–753 (1994), doi:10.1063/1.357820. Read from the web archive's copies of those files (2018 and 2010 captures).
- **Edition:** files as corrected 2002 (electrons) and updated 2005 (ions)
- **Status:** no formal standard; Phelps asks that unpublished material be cited as "A. V. Phelps, unpublished"; to be cross-checked against, or replaced by, the peer-reviewed A. V. Phelps and Z. Lj. Petrović, Plasma Sources Sci. Technol. 8, R21 (1999), doi:10.1088/0963-0252/8/3/201
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Analytic fits of the electron–argon elastic momentum-transfer, total excitation and ionisation cross-sections (the set Phelps used in two-term Boltzmann calculations whose ionisation coefficients are within 15 % of Kruithof's measurements from 30 to 300 Td) and of the Ar⁺–Ar isotropic and backward (charge-transfer) cross-sections; HEM tabulates them as its built-in argon set.
- **Terms:** Phelps argon fits
- **Cite as:** Phelps, unpublished (JILA compilation)

<a id="argon-swarm"></a>

### Electron swarm data in argon

- **Standard:** no formal standard. Y. Nakamura and M. Kurachi, "Electron transport parameters in argon and its momentum transfer cross section", J. Phys. D 21, 718–723 (1988), doi:10.1088/0022-3727/21/5/008 (drift velocity at 300 K); J. Dutton, "A survey of electron swarm data", J. Phys. Chem. Ref. Data 4, 577–856 (1975), doi:10.1063/1.555525 (Tables 1.5 and 2.3; Table 7.3, the Townsend ionisation coefficient α/N of argon from 14 to 4520 Td, all from J. B. Kruithof, Physica 7, 519 (1940)); A. V. Phelps, unpublished tabulation `electronneutral/eletrans.txt` (two-term Boltzmann transport coefficients of the analytic argon set).
- **Edition:** 1988 paper; 1975 survey
- **Status:** no formal standard
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Measured electron drift velocity in argon against the reduced field E/N (1 Td = 10⁻²¹ V m²), and the mean energy computed from the same analytic cross-sections, the references of HEM's argon swarm validation.
- **Terms:** swarm data
- **Cite as:** Nakamura and Kurachi 1988

<a id="paschen"></a>

### Paschen's law and Townsend breakdown

- **Standard:** no formal standard. F. Paschen, "Ueber die zum Funkenübergang in Luft, Wasserstoff und Kohlensäure bei verschiedenen Drucken erforderliche Potentialdifferenz", Ann. Phys. 273(5), 69–96 (1889); M. A. Lieberman and A. J. Lichtenberg, *Principles of Plasma Discharges and Materials Processing*, 2nd ed., Wiley (2005), section 14.3; Yu. P. Raizer, *Gas Discharge Physics*, Springer (1991), chapter 7.
- **Edition:** 1889 paper; 2005 and 1991 books
- **Status:** no formal standard
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** The breakdown voltage of a gas gap between parallel electrodes depends on the product of pressure and gap, V_b = B p d / ln(A p d / ln(1 + 1/γ)), from the Townsend ionisation coefficient α/p = A exp(−B p / E) and the secondary emission yield γ of the cathode; the curve has a minimum (the Paschen minimum).
- **Terms:** Paschen, Paschen curve, Paschen's law, Townsend breakdown, Townsend coefficient
- **Cite as:** Paschen 1889, Lieberman and Lichtenberg 2005

<a id="argon-see"></a>

### Secondary electron yields of argon ions (Phelps and Petrović)

- **Standard:** no formal standard. A. V. Phelps and Z. Lj. Petrović, "Cold-cathode discharges and breakdown in argon: surface and gas phase production of secondary electrons", Plasma Sources Sci. Technol. 8, R21–R44 (1999), doi:10.1088/0963-0252/8/3/201, Appendix B, with the correction of A. V. Phelps, L. C. Pitchford, C. Pédoussat and Z. Donkó, Plasma Sources Sci. Technol. 8, B1–B2 (1999). The fits as HEM uses them were read in A. Derzsi, I. Korolov, E. Schüngel, Z. Donkó and J. Schulze, Plasma Sources Sci. Technol. 24, 034002 (2015), doi:10.1088/0963-0252/24/3/034002, eq. (2) ("dirty" cathodes, corrected form), and in A. Bojarov, M. Radmilović-Radjenović and Z. Lj. Petrović, Publ. Astron. Obs. Belgrade 89, 131–134 (2010), eq. (1) (clean cathodes, eq. (B10) of the original); the 1999 paper itself is not openly available and was not read.
- **Edition:** 1999 review and correction; 2015 and 2010 reproductions
- **Status:** no formal standard
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Electrons released per Ar⁺ ion hitting a metal cathode against the ion's energy ε (eV): on practical ("dirty") surfaces γ = 0.006 ε / (1 + ε/10) + 1.05 × 10⁻⁴ (ε − 80)^1.2 / (1 + ε/8000)^1.5 (second term above 80 eV); on atomically clean surfaces γ = 0.07 + 10⁻⁵ (ε − 500)^1.2 / (1 + ε/70000)^0.7 (second term above 500 eV).
- **Terms:** argon ion yield fits
- **Cite as:** Phelps and Petrović 1999

<a id="vaughan"></a>

### Secondary emission yield of electron impact (Vaughan)

- **Standard:** no formal standard. J. R. M. Vaughan, "A new formula for secondary emission yield", IEEE Trans. Electron Devices 36(9), 1963–1967 (1989), doi:10.1109/16.34278; read in the reproduction of V. A. Ivanov et al., J. Phys.: Conf. Ser. 1094, 012026 (2018), eq. (5) (the original was not read). The threshold E₀ = 12.5 eV is the value commonly used with the formula; it was not verified in the original.
- **Edition:** 1989 paper (the 1993 revision, IEEE Trans. Electron Devices 40(4), 830, changes the exponents and is not used)
- **Status:** no formal standard
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Electrons released per electron hitting a surface at normal incidence: δ = δ_max (v e^(1−v))^k with v = (E − E₀)/(E_max − E₀), k = 0.62 for v < 1 and 0.25 for v > 1, and zero below E₀.
- **Terms:** Vaughan yield
- **Cite as:** Vaughan 1989

<a id="chung-everhart"></a>

### Energy of secondary electrons (Chung and Everhart)

- **Standard:** no formal standard. M. S. Chung and T. E. Everhart, "Simple calculation of energy distribution of low-energy secondary electrons emitted from metals under electron bombardment", J. Appl. Phys. 45(2), 707–709 (1974), doi:10.1063/1.1663306; the form read in S. Taioli and M. Dapor, arXiv:2404.07521, eq. (19) (the original was not read; its abstract gives the peak at φ/3).
- **Edition:** 1974 paper
- **Status:** no formal standard
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The energy distribution of true secondary electrons leaving a metal of work function φ: dN/dE ∝ E / (E + φ)⁴, peaking at E = φ/3; true secondaries are those below 50 eV.
- **Terms:** Chung–Everhart distribution
- **Cite as:** Chung and Everhart 1974

<a id="argon-paschen-data"></a>

### Measured breakdown voltage of argon (Lisovskiy et al.)

- **Standard:** no formal standard. V. A. Lisovskiy, S. D. Yakovin and V. D. Yegorenkov, "Low-pressure gas breakdown in uniform dc electric field", J. Phys. D: Appl. Phys. 33, 2722–2730 (2000), doi:10.1088/0022-3727/33/21/310, Fig. 1 ("our data": plane-parallel stainless-steel electrodes 1.1 cm apart in a tube of 5 cm radius, cathode conditioned in an argon glow, voltage within ±2 V). The paper gives the curve as a figure only; HEM's values were digitised from it (about ±3 % in voltage and ±4 % in pL).
- **Edition:** 2000 paper
- **Status:** no formal standard
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The dc breakdown voltage of argon between parallel plates against the product of pressure and gap, 0.19 to 9.2 Torr cm, with its minimum of about 216 V near 1.1 Torr cm.
- **Terms:** measured Paschen curve
- **Cite as:** Lisovskiy et al. 2000

<a id="dem"></a>

### Discrete element method (DEM)

- **Standard:** no formal standard. P. A. Cundall and O. D. L. Strack, "A discrete numerical model for granular assemblies", Géotechnique 29(1), 47–65 (1979); contact force laws after H. Hertz (1882), R. D. Mindlin and H. Deresiewicz (1953) and L. E. Silbert et al., Phys. Rev. E 64, 051302 (2001).
- **Edition:** 1979 paper
- **Status:** no formal standard
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Granular material as many rigid grains that touch through soft contacts: each contact pushes the grains apart with a force from their overlap (Hertz) and damping, resists sliding with friction (Mindlin, Coulomb) and rolling with a rolling resistance, and the grains move by Newton's laws.
- **Terms:** DEM, discrete element method, discrete element
- **Cite as:** Cundall and Strack 1979

<a id="dem-contact"></a>

### Contact laws and step limits of the discrete element method

- **Standard:** no formal standard. K. L. Johnson, *Contact Mechanics*, Cambridge University Press (1985), §4.2 and eq. 11.24 (the Hertz contact and the duration of an elastic impact); Y. Tsuji, T. Tanaka and T. Ishida, "Lagrangian numerical simulation of plug flow of cohesionless particles in a horizontal pipe", Powder Technology 71, 239–250 (1992) (the normal dashpot growing as the overlap to the 1/4); A. Di Renzo and F. P. Di Maio, "Comparison of contact-force models for the simulation of collisions in DEM-based granular flow codes", Chemical Engineering Science 59, 525–541 (2004) (the effective moduli); J. Ai, J.-F. Chen, J. M. Rotter and J. Y. Ooi, "Assessment of rolling resistance models in discrete element simulations", Powder Technology 206, 269–282 (2011) (the elastic-plastic rolling spring, model C); C. M. Wensrich and A. Katterfeld, "Rolling friction as a technique for modelling particle shape in DEM", Powder Technology 217, 409–417 (2012); C. Thornton and C. W. Randall, "Applications of theoretical contact mechanics to solid particle system simulation", Micromechanics of Granular Materials, Elsevier, 133–142 (1988) (the Rayleigh time).
- **Edition:** as cited
- **Status:** no formal standard
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The forces of a contact between two elastic spheres (or a sphere and a wall): Hertz's normal force from the overlap with a dashpot, Mindlin's tangential spring limited by Coulomb friction, an elastic-plastic rolling torque limited by the rolling friction; and the time a contact lasts (Hertz) and the time a surface (Rayleigh) wave takes across a grain, which bound the step of an explicit integration.
- **Terms:** Rayleigh time, Hertz contact time
- **Cite as:** Johnson 1985, Tsuji et al. 1992, Ai et al. 2011

<a id="repose-glass-beads"></a>

### Angle of repose of glass beads

- **Standard:** no formal standard. M. Elekes and E. J. R. Parteli, "An expression for the angle of repose of dry cohesive granular materials on Earth and in planetary environments", Proceedings of the National Academy of Sciences 118(38), e2107965118 (2021): heaps of millimetre glass beads poured from a hopper stand at about 20° to 25°, and DEM heaps poured onto a fixed base with sliding friction 0.5 and rolling friction 0.05 at about 24° without cohesion.
- **Edition:** as cited
- **Status:** no formal standard
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Measured and simulated angles of repose of dry, cohesionless glass beads, the reference of the granular pile's validation.
- **Terms:** —
- **Cite as:** Elekes and Parteli 2021

<a id="angle-of-repose"></a>

### Angle of repose

- **Standard:** ISO 4324, *Surface active agents—Powders and granules—Measurement of the angle of repose*
- **Edition:** ISO 4324:1977 (reviewed and confirmed 2024)
- **Status:** current (confirmed)
- **Last checked:** 2026-12-19
- **Clause:** the fixed-funnel method
- **Definition:** The angle to the horizontal of the side of a cone of a powder or granules poured through a funnel at a fixed height onto a flat base, measured from the cone's height and base diameter.
- **Terms:** angle of repose
- **Cite as:** ISO 4324:1977

<a id="sph"></a>

### Smoothed particle hydrodynamics (SPH)

- **Standard:** no formal standard. Robert A. Gingold and Joseph J. Monaghan, Mon. Not. R. Astron. Soc. 181, 375–389 (1977); L. B. Lucy, Astron. J. 82, 1013–1024 (1977); Joseph J. Monaghan, "Smoothed particle hydrodynamics", Rep. Prog. Phys. 68, 1703–1759 (2005); H. Wendland, Adv. Comput. Math. 4, 389–396 (1995) for the kernel.
- **Edition:** 2005 review
- **Status:** no formal standard
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A fluid as particles that carry mass and velocity; density, pressure forces and viscosity at a particle are sums over its neighbours weighted by a smoothing kernel, so free surfaces, splashes and breaking waves need no mesh.
- **Terms:** SPH, smoothed particle hydrodynamics, WCSPH
- **Cite as:** Monaghan 2005

<a id="dam-break"></a>

### Dam break (collapse of a liquid column)

- **Standard:** no formal standard. J. C. Martin and W. J. Moyce, "Part IV. An experimental study of the collapse of liquid columns on a rigid horizontal plane", Phil. Trans. R. Soc. Lond. A 244, 312–324 (1952).
- **Edition:** 1952 paper
- **Status:** no formal standard
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A column of water of width a and height 2a (or other ratios) released at rest on a dry floor: the position of the surge front against time, in units of a and (a/g)^½, is the measured reference for free-surface flow solvers.
- **Terms:** dam break, dam-break, Martin and Moyce
- **Cite as:** Martin and Moyce 1952

<a id="mpm"></a>

### Material point method (MPM)

- **Standard:** no formal standard. D. Sulsky, Z. Chen and H. L. Schreyer, "A particle method for history-dependent materials", Comput. Methods Appl. Mech. Eng. 118, 179–196 (1994); C. Jiang et al., "The affine particle-in-cell method", ACM Trans. Graph. 34(4), 51 (2015); Y. Hu et al., "A moving least squares material point method with displacement discontinuity and two-way rigid body coupling", ACM Trans. Graph. 37(4), 150 (2018); A. Stomakhin et al., "A material point method for snow simulation", ACM Trans. Graph. 32(4), 102 (2013); G. Klár et al., "Drucker-Prager elastoplasticity for sand animation", ACM Trans. Graph. 35(4), 103 (2016); A. P. Tampubolon et al., "Multi-species simulation of porous sand and water mixtures", ACM Trans. Graph. 36(4), 105 (2017).
- **Edition:** 1994 to 2018 papers
- **Status:** no formal standard
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** A continuum as material points that carry mass, velocity, deformation gradient and history; each step moves their momentum to a background grid, solves the momentum equation there, and moves the grid's velocity back to update the points, so very large deformation, fracture and flow of solids (snow, soil, sand) need no remeshing.
- **Terms:** MPM, material point method, APIC, MLS-MPM, Drucker-Prager, Drucker–Prager
- **Cite as:** Sulsky et al. 1994

<a id="column-collapse"></a>

### Granular column collapse

- **Standard:** no formal standard. G. Lube, H. E. Huppert, R. S. J. Sparks and M. A. Hallworth, "Axisymmetric collapses of granular columns", J. Fluid Mech. 508, 175–199 (2004); G. Lube et al., "Collapses of two-dimensional granular columns", Phys. Rev. E 72, 041301 (2005); E. Lajeunesse, A. Mangeney-Castelnau and J. P. Vilotte, "Spreading of a granular mass on a horizontal plane", Phys. Fluids 16, 2371–2381 (2004).
- **Edition:** 2004 and 2005 papers
- **Status:** no formal standard
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A column of dry grains of height H and width (or radius) L released on a rough floor spreads to a final run-out and height that depend, in the experiments, almost only on the aspect ratio a = H/L (for a plane column, run-out ≈ 1.2 a L for a < 1.8 and ≈ 1.9 a^{2/3} L above).
- **Terms:** column collapse, granular column collapse, sand column collapse
- **Cite as:** Lube et al. 2005

<a id="mu-i-rheology"></a>

### μ(I) rheology of dense granular flow

- **Standard:** no formal standard. P. Jop, Y. Forterre and O. Pouliquen, "A constitutive law for dense granular flows", Nature 441, 727–730 (2006); S. Dunatunga and K. Kamrin, "Continuum modelling and simulation of granular flows through their many phases", J. Fluid Mech. 779, 483–513 (2015), for its use in the material point method.
- **Edition:** 2006 and 2015 papers
- **Status:** no formal standard
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** A friction coefficient of flowing grains that rises with the inertial number I = γ̇ d / √(p / ρ) from a static value μs to a limit μ2, μ(I) = μs + (μ2 − μs) / (I0 / I + 1); it makes the flow rate dependent, which gives column-collapse run-outs that depend on the grid far less than a constant friction does.
- **Terms:** μ(I) rheology, mu(I) rheology, inertial number
- **Cite as:** Jop et al. 2006

<a id="stokes-drag"></a>

### Stokes drag and drag correlations

- **Standard:** no formal standard. George G. Stokes, "On the effect of the internal friction of fluids on the motion of pendulums", Trans. Camb. Phil. Soc. 9, 8–106 (1851); L. Schiller and A. Naumann, "Über die grundlegenden Berechnungen bei der Schwerkraftaufbereitung", Z. Ver. Dtsch. Ing. 77, 318–320 (1933); C. T. Crowe, J. D. Schwarzkopf, M. Sommerfeld and Y. Tsuji, *Multiphase Flows with Droplets and Particles*, 2nd ed., CRC Press (2011).
- **Edition:** 1851 and 1933 papers; 2011 book
- **Status:** no formal standard
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** The drag on a small sphere at low Reynolds number is F = 3π μ d (u − v); it settles at the terminal velocity v_t = (ρ_p − ρ_f) g d² / (18 μ) after the relaxation time τ_p = ρ_p d² / (18 μ). Above Re ≈ 1 the Schiller–Naumann factor 1 + 0.15 Re^0.687 corrects it up to Re ≈ 1000.
- **Terms:** Stokes drag, Stokes settling, Schiller–Naumann, Schiller-Naumann, terminal velocity
- **Cite as:** Stokes 1851, Schiller and Naumann 1933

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

<a id="gum"></a>

### Expression of uncertainty in measurement (GUM)

- **Standard:** JCGM 100:2008, *Evaluation of measurement data: Guide to the expression of uncertainty in measurement* (GUM 1995 with minor corrections), Joint Committee for Guides in Metrology, published by the BIPM, doi:10.59161/JCGM100-2008E
- **Edition:** JCGM 100:2008 (September 2008)
- **Status:** current (the BIPM's publications page, read 2026-12-20, lists no replacement; it lists JCGM GUM-1:2023, the introduction to the GUM series, and JCGM 100:2008/Amd.1:2026, *Nonlinearity in measurement models*, which HEM has not yet reviewed)
- **Last checked:** 2026-12-20
- **Clause:** 2.3 (terms), 4.2 (Type A evaluation), 4.3 (Type B evaluation), 5.1 (combined standard uncertainty, uncorrelated inputs), 6 (expanded uncertainty), 7 (reporting)
- **Definition:** A standard uncertainty is an uncertainty written as a standard deviation, evaluated by statistics (Type A) or by other means (Type B); the combined standard uncertainty is their root sum square through the sensitivity coefficients; the expanded uncertainty U = k u_c defines an interval with a stated coverage. docs/validation.md ("Measurement uncertainty") applies it to every u in V&V 20's u_val.
- **Terms:** standard uncertainty, combined standard uncertainty, expanded uncertainty, coverage factor, GUM
- **Cite as:** JCGM 100:2008 (GUM)

<a id="nist-tn-1297"></a>

### NIST guidelines for expressing uncertainty

- **Standard:** B. N. Taylor and C. E. Kuyatt, *Guidelines for Evaluating and Expressing the Uncertainty of NIST Measurement Results*, NIST Technical Note 1297, doi:10.6028/NIST.TN.1297
- **Edition:** 1994 Edition (dated September 1994 in NIST's record; supersedes the January 1993 edition)
- **Status:** current (NIST's TN 1297 pages, read 2026-12-20, show no later edition)
- **Last checked:** 2026-12-20
- **Clause:** sections 2 to 6 (components, Type A and Type B evaluation, combined and expanded uncertainty), 7 (reporting); the NIST policy of coverage factor k = 2
- **Definition:** NIST's statement of the GUM for its own results: report the expanded uncertainty U = k u_c with k = 2 unless stated otherwise, list the components and say how each was evaluated.
- **Terms:** TN 1297
- **Cite as:** NIST TN 1297 (1994)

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

- **Standard:** ASHRAE Handbook—Fundamentals, Chapter 1 "Psychrometrics"; formulation of R. W. Hyland and A. Wexler, "Formulations for the thermodynamic properties of the saturated phases of H₂O from 173.15 K to 473.15 K" and "... of dry air from 173.15 K to 473.15 K, and of saturated moist air from 173.15 K to 372.15 K, at pressures to 5 MPa", ASHRAE Trans. 89(2A), 500–519 and 520–535 (1983)
- **Edition:** ASHRAE Handbook—Fundamentals 2025 (HEM's equations were taken from the 2017 chapter)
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

- **Standard:** NIST Standard Reference Data (SRD). The databases HEM's data come from or are checked against: the *NIST Chemistry WebBook*, NIST Standard Reference Database Number 69, P. J. Linstrom (general editor) and W. G. Mallard (editor emeritus), doi:10.18434/T4D303, its "Thermophysical Properties of Fluid Systems" section (data computed from the reference equations of state, for water IAPWS-95); the *Fundamental Physical Constants* (CODATA 2022, see [CODATA 2022](#codata)). Planned, not yet used: REFPROP (SRD 23) and the NIST-JANAF Thermochemical Tables (4th ed., 1998, J. Phys. Chem. Ref. Data Monograph 9).
- **Edition:** Chemistry WebBook: the site shows no release number; its pages read "Last update to data: 2025" and "Last update to the site: March, 2025" (read 2026-12-20)
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Evaluated reference values for fluid properties, thermochemistry and constants. Where HEM's numbers come from a NIST database, the citation names the database, its SRD number, the release or update date shown and the date it was read; the uses are listed in docs/conformance.md ("NIST reference data").
- **Terms:** —
- **Cite as:** NIST SRD

## Acoustics

<a id="reverberation-time"></a>

### Reverberation time (T20, T30)

- **Standard:** ISO 3382-1, *Acoustics—Measurement of room acoustic parameters—Part 1: Performance spaces*; ISO 3382-2, *— Part 2: Reverberation time in ordinary rooms*
- **Edition:** ISO 3382-1:2009; ISO 3382-2:2008 (confirmed 2022)
- **Status:** current; ISO 3382-1 revision in progress (draft for Edition 2)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The time for the sound energy in a room to fall by 60 dB after the source stops, extrapolated from the slope of the backward-integrated (Schroeder) decay between −5 and −25 dB (T20) or −5 and −35 dB (T30).
- **Terms:** reverberation time, T20, T30, T60, RT60, Schroeder decay, Schroeder integration
- **Cite as:** ISO 3382-1:2009

<a id="edt"></a>

### Early decay time (EDT)

- **Standard:** ISO 3382-1, *Acoustics—Measurement of room acoustic parameters—Part 1: Performance spaces*
- **Edition:** ISO 3382-1:2009
- **Status:** current; revision in progress
- **Last checked:** 2026-12-10
- **Clause:** Annex A
- **Definition:** Six times the time the backward-integrated decay takes to fall from 0 to −10 dB: a reverberation time weighted to what listeners perceive.
- **Terms:** EDT, early decay time
- **Cite as:** ISO 3382-1:2009

<a id="clarity"></a>

### Clarity (C50, C80)

- **Standard:** ISO 3382-1, *Acoustics—Measurement of room acoustic parameters—Part 1: Performance spaces*
- **Edition:** ISO 3382-1:2009
- **Status:** current; revision in progress
- **Last checked:** 2026-12-10
- **Clause:** Annex A
- **Definition:** The ratio in dB of the impulse-response energy arriving in the first 50 ms (speech, C50) or 80 ms (music, C80) to the energy arriving later.
- **Terms:** C50, C80
- **Cite as:** ISO 3382-1:2009

<a id="definition-d50"></a>

### Definition (D50)

- **Standard:** ISO 3382-1, *Acoustics—Measurement of room acoustic parameters—Part 1: Performance spaces*
- **Edition:** ISO 3382-1:2009
- **Status:** current; revision in progress
- **Last checked:** 2026-12-10
- **Clause:** Annex A
- **Definition:** The fraction (0 to 1) of the impulse-response energy that arrives in the first 50 ms.
- **Terms:** D50
- **Cite as:** ISO 3382-1:2009

<a id="centre-time"></a>

### Centre time (Ts)

- **Standard:** ISO 3382-1, *Acoustics—Measurement of room acoustic parameters—Part 1: Performance spaces*
- **Edition:** ISO 3382-1:2009
- **Status:** current; revision in progress
- **Last checked:** 2026-12-10
- **Clause:** Annex A
- **Definition:** The first moment in time of the squared impulse response: the energy's centre of gravity, in seconds.
- **Terms:** centre time, center time
- **Cite as:** ISO 3382-1:2009

<a id="octave-bands"></a>

### Octave and fractional-octave bands

- **Standard:** IEC 61260-1, *Electroacoustics—Octave-band and fractional-octave-band filters—Part 1: Specifications*
- **Edition:** IEC 61260-1:2014 (Edition 1.0)
- **Status:** current (stability date 2026)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Base-10 band edges and mid-band frequencies for octave and 1/N-octave bands, and the tolerance classes (class 1, class 2) a band filter's attenuation must meet.
- **Terms:** octave band, octave bands, octave-band, third-octave, third octave, third octaves, one-third-octave, fractional-octave
- **Cite as:** IEC 61260-1:2014

<a id="preferred-frequencies"></a>

### Preferred frequencies

- **Standard:** ISO 266, *Acoustics—Preferred frequencies*
- **Edition:** ISO 266:1997 (Edition 2, confirmed 2023)
- **Status:** reaffirmed
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The nominal frequencies used to label acoustic measurements (…, 125, 250, 500, 1000 Hz, …), from the R10 series about the 1000 Hz reference.
- **Terms:** preferred frequencies, nominal frequencies
- **Cite as:** ISO 266:1997

<a id="sound-pressure-level"></a>

### Sound pressure level and reference values

- **Standard:** ISO 1683, *Acoustics—Preferred reference values for acoustical and vibratory levels*; level quantities from ISO 80000-8
- **Edition:** ISO 1683:2015 (Edition 3, confirmed 2025)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Sound pressure level L_p = 20 log₁₀(p_rms / p₀) dB with p₀ = 20 µPa in air (1 µPa in water).
- **Terms:** sound pressure level, SPL
- **Cite as:** ISO 1683:2015

<a id="sound-absorption"></a>

### Sound absorption coefficient

- **Standard:** ISO 354, *Acoustics—Measurement of sound absorption in a reverberation room*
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

- **Standard:** ISO 9613-1, *Acoustics—Attenuation of sound during propagation outdoors—Part 1: Calculation of the absorption of sound by the atmosphere*; outdoor propagation in ISO 9613-2
- **Edition:** ISO 9613-1:1993 (confirmed); ISO 9613-2:2024 (Edition 2)
- **Status:** reaffirmed (Part 1); current (Part 2)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The attenuation of sound by the air itself (oxygen and nitrogen relaxation plus classical absorption), in dB per metre, as a function of frequency, temperature, humidity and pressure.
- **Terms:** air absorption, atmospheric absorption
- **Cite as:** ISO 9613-1:1993

## Structural mechanics

<a id="velocity-stress"></a>

### Velocity-stress staggered grid for elastic waves

- **Standard:** no formal standard. J. Virieux, "P-SV wave propagation in heterogeneous media: velocity-stress finite-difference method", Geophysics 51(4), 889–901 (1986); R. W. Graves, "Simulating seismic wave propagation in 3D elastic media using staggered-grid finite differences", Bull. Seismol. Soc. Am. 86(4), 1091–1106 (1996).
- **Edition:** 1986 and 1996 papers
- **Status:** no formal standard
- **Last checked:** 2026-12-16
- **Clause:** —
- **Definition:** Elastodynamics as first-order equations in particle velocity and stress, with velocities and normal and shear stresses on staggered points of the grid and leapfrogged in time (the elastic form of the Yee scheme).
- **Terms:** velocity-stress
- **Cite as:** Virieux 1986

<a id="elastic-cpml"></a>

### CPML for elastic waves

- **Standard:** no formal standard. D. Komatitsch and R. Martin, "An unsplit convolutional perfectly matched layer improved at grazing incidence for the seismic wave equation", Geophysics 72(5), SM155–SM167 (2007).
- **Edition:** 2007 paper
- **Status:** no formal standard
- **Last checked:** 2026-12-16
- **Clause:** —
- **Definition:** The convolutional, complex-frequency-shifted PML applied to every spatial derivative of the velocity-stress equations, absorbing body and surface waves leaving the grid.
- **Terms:** —
- **Cite as:** Komatitsch and Martin 2007

<a id="constant-q"></a>

### Constant-Q attenuation by standard linear solids

- **Standard:** no formal standard. H. Emmerich and M. Korn, "Incorporation of attenuation into time-domain computations of seismic wave fields", Geophysics 52(9), 1252–1264 (1987); J. O. A. Robertsson, J. O. Blanch and William W. Symes, "Viscoelastic finite-difference modeling", Geophysics 59(9), 1444–1456 (1994).
- **Edition:** 1987 and 1994 papers
- **Status:** no formal standard
- **Last checked:** 2026-12-16
- **Clause:** —
- **Definition:** A viscoelastic solid made of several relaxation mechanisms (generalised standard linear solid, memory variables in time) whose weights are fitted so that the quality factor Q, the inverse of the loss factor, is nearly constant over a frequency band.
- **Terms:** quality factor, standard linear solid, loss factor
- **Cite as:** Emmerich and Korn 1987

<a id="lamb-problem"></a>

### Lamb's problem

- **Standard:** no formal standard. H. Lamb, "On the propagation of tremors over the surface of an elastic solid", Phil. Trans. R. Soc. Lond. A 203, 1–42 (1904); C. L. Pekeris, "The seismic surface pulse", Proc. Natl. Acad. Sci. 41(7), 469–480 (1955); E. Kausel, *Fundamental Solutions in Elastodynamics*, Cambridge University Press (2006).
- **Edition:** 1904 paper (with the later closed forms)
- **Status:** no formal standard
- **Last checked:** 2026-12-16
- **Clause:** —
- **Definition:** The motion of the free surface of an elastic half-space under a point force on the surface: P, S and Rayleigh waves with an exact solution, the classic verification case of elastic-wave codes.
- **Terms:** Lamb's problem
- **Cite as:** Lamb 1904

<a id="incompatible-modes"></a>

### Incompatible-mode brick elements

- **Standard:** no formal standard. E. L. Wilson, R. L. Taylor, W. P. Doherty and J. Ghaboussi, "Incompatible displacement models", in *Numerical and Computer Methods in Structural Mechanics*, Academic Press, 43–57 (1973); R. L. Taylor, P. J. Beresford and E. L. Wilson, "A non-conforming element for stress analysis", Int. J. Numer. Methods Eng. 10(6), 1211–1219 (1976).
- **Edition:** 1973 and 1976 papers
- **Status:** no formal standard
- **Last checked:** 2026-12-16
- **Clause:** —
- **Definition:** An 8-node brick enriched with internal quadratic "bubble" displacement modes, condensed out per element, so that the brick bends without the shear locking of plain trilinear bricks; on rectangular bricks it passes the patch test.
- **Terms:** incompatible modes
- **Cite as:** Wilson et al. 1973

<a id="beam-plate-theory"></a>

### Beam and plate theory references

- **Standard:** no formal standard. S. P. Timoshenko, "On the correction for shear of the differential equation for transverse vibrations of prismatic bars", Phil. Mag. 41, 744–746 (1921); G. R. Cowper, "The shear coefficient in Timoshenko's beam theory", J. Appl. Mech. 33(2), 335–340 (1966); A. W. Leissa, *Vibration of Plates*, NASA SP-160 (1969).
- **Edition:** as cited
- **Status:** no formal standard
- **Last checked:** 2026-12-16
- **Clause:** Leissa chapter 4 (rectangular plates, all edges clamped)
- **Definition:** Closed-form deflections of beams with shear deformation (Timoshenko, with Cowper's shear coefficient of a cross-section) and the natural frequencies of thin plates (Kirchhoff theory), the references of the cantilever and plate-mode verification cases.
- **Terms:** Timoshenko, Kirchhoff plate
- **Cite as:** Leissa 1969

<a id="subspace-iteration"></a>

### Subspace iteration for natural frequencies

- **Standard:** no formal standard. K.-J. Bathe and E. L. Wilson, "Large eigenvalue problems in dynamic analysis", J. Eng. Mech. Div. ASCE 98(6), 1471–1485 (1972); K.-J. Bathe, *Finite Element Procedures*, 2nd ed. (2014), 11.6.
- **Edition:** as cited
- **Status:** no formal standard
- **Last checked:** 2026-12-16
- **Clause:** —
- **Definition:** The lowest eigenpairs of K phi = w^2 M phi from a block of vectors improved by solves with K and projected (Rayleigh–Ritz) at each step.
- **Terms:** subspace iteration
- **Cite as:** Bathe and Wilson 1972

<a id="eurocodes"></a>

### Eurocode and EN material values

- **Standard:** CEN, EN 1992-1-1 *Eurocode 2: Design of concrete structures*; EN 1993-1-1 *Eurocode 3: Design of steel structures, general rules*; EN 1993-1-2 *Eurocode 3, structural fire design*; EN 572-1 *Glass in building, basic soda lime silicate glass products*.
- **Edition:** EN 1992-1-1:2004; EN 1993-1-1:2005; EN 1993-1-2:2005; EN 572-1:2012+A1:2016 (second-generation Eurocodes, EN 1992-1-1:2023 and EN 1993-1-1:2022, are published and being adopted nationally)
- **Status:** revision in progress
- **Last checked:** 2026-12-16
- **Clause:** EN 1992-1-1 3.1.3 and Table 3.1; EN 1993-1-1 3.2.6 and Table 3.1; EN 1993-1-2 3.2 and 3.4; EN 572-1 4.2
- **Definition:** Design values of the elastic modulus, Poisson's ratio, thermal expansion, yield strength, density and thermal properties of structural steel, concrete and glass.
- **Terms:** Eurocode
- **Cite as:** EN 1993-1-1:2005

<a id="rattle"></a>

### Velocity Verlet and RATTLE

- **Standard:** no formal standard. W. C. Swope, H. C. Andersen, P. H. Berens and K. R. Wilson, "A computer simulation method for the calculation of equilibrium constants for the formation of physical clusters of molecules", J. Chem. Phys. 76(1), 637–649 (1982); H. C. Andersen, "Rattle: a velocity version of the Shake algorithm for molecular dynamics calculations", J. Comput. Phys. 52(1), 24–34 (1983).
- **Edition:** 1982 and 1983 papers
- **Status:** no formal standard
- **Last checked:** 2026-12-17
- **Clause:** —
- **Definition:** A second-order, time-reversible and symplectic step (half kick, drift, half kick) and its form with holonomic constraints, whose constraint forces make the positions satisfy the constraints after the drift and the velocities satisfy them after the second half kick.
- **Terms:** velocity Verlet, RATTLE
- **Cite as:** Andersen 1983

<a id="rigid-splitting"></a>

### Splitting of the free rigid body

- **Standard:** no formal standard. A. Dullweber, B. Leimkuhler and R. McLachlan, "Symplectic splitting methods for rigid body molecular dynamics", J. Chem. Phys. 107(15), 5840–5851 (1997); J. Touma and J. Wisdom, "Lie–Poisson integrators for rigid body dynamics in the solar system", Astron. J. 107(3), 1189–1202 (1994).
- **Edition:** 1997 and 1994 papers
- **Status:** no formal standard
- **Last checked:** 2026-12-17
- **Clause:** —
- **Definition:** The free rotation of a rigid body split into exact rotations about its principal axes (each the exact flow of one term of the kinetic energy), composed symmetrically; the scheme is second order, symplectic and time-reversible and keeps the angular momentum vector exactly.
- **Terms:** DLM splitting
- **Cite as:** Dullweber et al. 1997

<a id="rigid-contact"></a>

### Impulse-based contact, friction and joints

- **Standard:** no formal standard. D. E. Stewart, "Rigid-body dynamics with friction and impact", SIAM Review 42(1), 3–39 (2000); E. Catto, "Iterative dynamics with temporal coherence", Game Developers Conference (2005); J. Bender and A. Schmitt, "Fast dynamic simulation of multi-body systems using impulses", Virtual Reality Interactions and Physical Simulations (VRIPHYS), 81–90 (2006).
- **Edition:** as cited
- **Status:** no formal standard
- **Last checked:** 2026-12-17
- **Clause:** —
- **Definition:** Contacts between rigid bodies as velocity-level impulses: Newton's coefficient of restitution on the normal velocity, Coulomb friction bounded by the friction cone, solved by projected Gauss–Seidel sweeps over the contacts (sequential impulses); joints held by impulses computed from the positions the bodies would reach.
- **Terms:** coefficient of restitution, Coulomb friction, projected Gauss–Seidel
- **Cite as:** Stewart 2000

<a id="elliptic-integrals"></a>

### Complete elliptic integrals

- **Standard:** NIST, *Digital Library of Mathematical Functions* (DLMF), chapter 19, Elliptic Integrals (B. C. Carlson)
- **Edition:** DLMF release 1.2.4 (2025)
- **Status:** current
- **Last checked:** 2026-12-17
- **Clause:** 19.2 (definitions), 19.8 (the arithmetic-geometric mean)
- **Definition:** K(k), the complete elliptic integral of the first kind, which gives the exact period 4 sqrt(I / (m g d)) K(sin(theta0 / 2)) of a rigid pendulum swinging through theta0; computed by the arithmetic-geometric mean.
- **Terms:** complete elliptic integral
- **Cite as:** DLMF 19

<a id="tennis-racket"></a>

### Rotation about the intermediate axis

- **Standard:** no formal standard. M. S. Ashbaugh, C. C. Chicone and R. H. Cushman, "The twisting tennis racket", J. Dyn. Differ. Equ. 3(1), 67–85 (1991); L. D. Landau and E. M. Lifshitz, *Mechanics*, 3rd ed., section 37 (1976).
- **Edition:** as cited
- **Status:** no formal standard
- **Last checked:** 2026-12-17
- **Clause:** —
- **Definition:** A free rigid body spinning about its axis of intermediate moment of inertia is unstable: the spin turns over and back periodically (the Dzhanibekov or tennis-racket effect), while spins about the largest and smallest axes are stable.
- **Terms:** Dzhanibekov
- **Cite as:** Ashbaugh et al. 1991

## Geometry and design (CAD)

<a id="robust-predicates"></a>

### Exact adaptive geometric predicates

- **Standard:** no formal standard. J. R. Shewchuk, "Adaptive precision floating-point arithmetic and fast robust geometric predicates", *Discrete & Computational Geometry* 18(3), 305–363 (1997)
- **Edition:** 1997
- **Status:** no formal standard
- **Last checked:** 2026-12-19
- **Clause:** Sections 2–4 (expansion arithmetic, adaptive orient and in-circle tests)
- **Definition:** Orientation and in-circle tests whose sign is exact for floating-point inputs: a fast filtered evaluation with an error bound, and exact expansion arithmetic only when the filter cannot decide.
- **Terms:** —
- **Cite as:** Shewchuk 1997

<a id="nurbs"></a>

### NURBS curves and surfaces

- **Standard:** no formal standard. L. Piegl and W. Tiller, *The NURBS Book*, 2nd edition, Springer (1997); the representation is also the one ISO 10303-42 uses for B-spline geometry
- **Edition:** 2nd edition (1997)
- **Status:** no formal standard
- **Last checked:** 2026-12-19
- **Clause:** Chapters 2–5 (B-spline basis, rational curves, fundamental algorithms)
- **Definition:** Non-uniform rational B-splines: piecewise rational polynomial curves and surfaces defined by control points, weights, a degree and a knot vector; they represent conics and free-form shapes exactly in one form.
- **Terms:** NURBS
- **Cite as:** Piegl and Tiller 1997

<a id="levenberg-marquardt"></a>

### Levenberg–Marquardt method

- **Standard:** no formal standard. K. Levenberg, *Q. Appl. Math.* 2, 164–168 (1944); D. W. Marquardt, *J. SIAM* 11(2), 431–441 (1963); Jorge J. Moré, "The Levenberg–Marquardt algorithm: implementation and theory", *Lecture Notes in Mathematics* 630, 105–116 (1978)
- **Edition:** as cited
- **Status:** no formal standard
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A damped Gauss–Newton method for nonlinear least squares: the damping moves each step between a Gauss–Newton step and a short gradient step until the residual falls.
- **Terms:** —
- **Cite as:** Levenberg 1944, Marquardt 1963, Moré 1978

<a id="persistent-naming"></a>

### Persistent naming of topology

- **Standard:** no formal standard. J. Kripac, "A mechanism for persistently naming topological entities in history-based parametric solid models", *Computer-Aided Design* 29(2), 113–122 (1997)
- **Edition:** 1997
- **Status:** no formal standard
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Naming generated faces, edges and vertices by the operations and source elements that made them, so references to them survive when the model is regenerated.
- **Terms:** —
- **Cite as:** Kripac 1997

<a id="crdt"></a>

### Conflict-free replicated data types

- **Standard:** no formal standard. M. Shapiro, N. Preguiça, C. Baquero and M. Zawirski, "Conflict-free replicated data types", *Stabilization, Safety, and Security of Distributed Systems* (SSS 2011), LNCS 6976, 386–400 (2011)
- **Edition:** 2011
- **Status:** no formal standard
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Data structures that several sites edit at the same time without coordination, whose copies converge to the same state once every site has seen every operation.
- **Terms:** —
- **Cite as:** Shapiro et al. 2011

<a id="technical-drawings"></a>

### Technical drawings and dimensioning

- **Standard:** ISO 128-1, *Technical product documentation (TPD)—General principles of representation—Part 1: Introduction and fundamental requirements*; ISO 129-1, *Technical product documentation (TPD)—Presentation of dimensions and tolerances—Part 1: General principles*
- **Edition:** ISO 128-1:2020; ISO 129-1:2018
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** How views, lines, sections and dimensions are drawn on engineering drawings; used by Phase C3b drawings and the Sketcher's dimension display.
- **Terms:** —
- **Cite as:** ISO 128-1:2020, ISO 129-1:2018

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

<a id="compressible-flow"></a>

### Compressible-flow numerics and the shock tube

- **Standard:** no formal standard. G. A. Sod, "A survey of several finite difference methods for systems of nonlinear hyperbolic conservation laws", J. Comput. Phys. 27, 1–31 (1978) (the shock tube); E. F. Toro, M. Spruce and W. Speares, "Restoration of the contact surface in the HLL-Riemann solver", Shock Waves 4, 25–34 (1994) (HLLC); E. F. Toro, *Riemann Solvers and Numerical Methods for Fluid Dynamics*, 3rd ed., Springer (2009) (the exact Riemann solver, ch. 4); B. Einfeldt, SIAM J. Numer. Anal. 25, 294–318 (1988) (wave speeds); B. van Leer, J. Comput. Phys. 32, 101–136 (1979) (MUSCL); G.-S. Jiang and C.-W. Shu, J. Comput. Phys. 126, 202–228 (1996) (WENO5); C.-W. Shu and S. Osher, J. Comput. Phys. 77, 439–471 (1988) (SSP Runge–Kutta).
- **Edition:** as cited
- **Status:** no formal standard
- **Last checked:** 2026-12-16
- **Clause:** —
- **Definition:** The finite-volume methods of HEM's compressible solver and the exact solution of the Riemann problem its shock tube is validated against.
- **Terms:** HLLC, MUSCL, WENO, Sod shock tube, Sod's shock tube
- **Cite as:** Toro 2009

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

- **Standard:** ISO 10110 series, *Optics and photonics—Preparation of drawings for optical elements and systems*; CIE 015, *Colorimetry*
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
- **Definition:** A RIFF container with a `"fmt "` chunk (format tag, channels, rate, bits) and a `data` chunk of interleaved samples.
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

<a id="utf-8"></a>

### UTF-8

- **Standard:** IETF RFC 3629 (STD 63), *UTF-8, a transformation format of ISO 10646*
- **Edition:** RFC 3629 (2003)
- **Status:** current
- **Last checked:** 2026-12-18
- **Clause:** section 3 (the encoding, shortest form only, no surrogates U+D800..U+DFFF, nothing above U+10FFFF), section 4 (the byte-sequence syntax), section 10 (security: decoders reject invalid sequences rather than interpret them)
- **Definition:** Unicode text as sequences of 1 to 4 bytes per character, ASCII unchanged; the encoding RFC 8259 requires of JSON exchanged between systems.
- **Terms:** RFC 3629
- **Cite as:** RFC 3629

<a id="zstd"></a>

### Zstandard

- **Standard:** IETF RFC 8878, *Zstandard Compression and the 'application/zstd' Media Type*
- **Edition:** RFC 8878 (2021)
- **Status:** current
- **Last checked:** 2026-12-15
- **Clause:** —
- **Definition:** A lossless compression format of frames and blocks, with optional checksums and dictionaries; any level decodes with the same decoder.
- **Terms:** Zstandard
- **Cite as:** RFC 8878

<a id="sha2"></a>

### Secure Hash Standard (SHA-2)

- **Standard:** NIST FIPS 180-4, *Secure Hash Standard (SHS)*
- **Edition:** FIPS 180-4 (August 2015)
- **Status:** current
- **Last checked:** 2026-12-15
- **Clause:** 6.2 (SHA-256)
- **Definition:** The SHA-1 and SHA-2 hash functions; SHA-256 maps any message to a 256-bit digest.
- **Terms:** FIPS 180-4
- **Cite as:** FIPS 180-4

<a id="ieee-754"></a>

### Floating-point arithmetic

- **Standard:** IEEE Std 754, *IEEE Standard for Floating-Point Arithmetic*
- **Edition:** IEEE 754-2019
- **Status:** current
- **Last checked:** 2026-12-15
- **Clause:** 3.6 (interchange formats)
- **Definition:** Binary and decimal floating-point formats and operations; binary32 is the 32-bit format with a 24-bit significand.
- **Terms:** IEEE 754, binary32
- **Cite as:** IEEE 754-2019

<a id="media-types"></a>

### Media type registration

- **Standard:** IETF RFC 6838 (BCP 13), *Media Type Specifications and Registration Procedures*
- **Edition:** RFC 6838 (2013)
- **Status:** current
- **Last checked:** 2026-12-15
- **Clause:** 3.2 (vendor tree)
- **Definition:** How media types are named and registered with IANA; the vendor tree `vnd.` is for products of a company.
- **Terms:** RFC 6838
- **Cite as:** RFC 6838

<a id="shared-mime-info"></a>

### Shared MIME-info Database

- **Standard:** no formal standard. freedesktop.org, *Shared MIME-info Database* specification
- **Edition:** version 0.21 (2018-10-02)
- **Status:** no formal standard (freedesktop.org specification)
- **Last checked:** 2026-12-18
- **Clause:** "Adding MIME data" (the XML source files), "Recommended checking order" (globs and magic)
- **Definition:** How Linux desktops learn a file type: an XML file in `mime/packages` gives its media type, globs, magic bytes and icon; `update-mime-database` builds the database.
- **Terms:** Shared MIME-info
- **Cite as:** Shared MIME-info 0.21

<a id="desktop-entry"></a>

### Desktop Entry Specification

- **Standard:** no formal standard. freedesktop.org, *Desktop Entry Specification*
- **Edition:** version 1.5 (2020-04-27)
- **Status:** no formal standard (freedesktop.org specification)
- **Last checked:** 2026-12-18
- **Clause:** "Recognized desktop entry keys" (`Exec`, `MimeType`), "The Exec key" (field codes such as `%f`, quoting)
- **Definition:** The `.desktop` file that puts an application in the menu, says how to start it on a file and which media types it opens.
- **Terms:** Desktop Entry Specification
- **Cite as:** Desktop Entry Specification 1.5

<a id="uti"></a>

### Uniform Type Identifiers (macOS)

- **Standard:** no formal standard. Apple, *Uniform Type Identifiers* (developer documentation) and the Information Property List keys `UTExportedTypeDeclarations` and `CFBundleDocumentTypes`
- **Edition:** the current developer documentation
- **Status:** no formal standard (vendor specification)
- **Last checked:** 2026-12-18
- **Clause:** —
- **Definition:** A reverse-DNS name for a file type, conforming to broader types (`public.data`), with its extensions and media types; an app exports the types it defines and lists the ones it opens with a handler rank.
- **Terms:** Uniform Type Identifier, UTI
- **Cite as:** Apple Uniform Type Identifiers

<a id="progid"></a>

### File types and programmatic identifiers (Windows)

- **Standard:** no formal standard. Microsoft, *File Types and URI Associations* and *Programmatic Identifiers* (Win32 developer documentation)
- **Edition:** the current developer documentation
- **Status:** no formal standard (vendor specification)
- **Last checked:** 2026-12-18
- **Clause:** —
- **Definition:** A file name extension's key in `Software\Classes` names a programmatic identifier (ProgID), whose keys give the type's name, icon and verbs (`shell\open\command`).
- **Terms:** ProgID
- **Cite as:** Microsoft File Types and ProgIDs

<a id="utf-16"></a>

### UTF-16

- **Standard:** IETF RFC 2781, *UTF-16, an encoding of ISO 10646*; the encoding form as defined in The Unicode Standard, chapter 3 (D91)
- **Edition:** RFC 2781 (2000); The Unicode Standard, Version 16.0.0 (2024)
- **Status:** current (Informational RFC; the Unicode Standard is normative)
- **Last checked:** 2026-12-18
- **Clause:** RFC 2781 section 2.1 (encoding), 2.2 (decoding: a high surrogate must be followed by a low one); Unicode chapter 3, D91 and conformance clause C10 (ill-formed code unit sequences are not interpreted as characters)
- **Definition:** Unicode text in 16-bit code units: characters up to U+FFFF in one unit, the others in a surrogate pair (a high surrogate U+D800..U+DBFF then a low one U+DC00..U+DFFF). Windows keeps file names and the command line in it.
- **Terms:** RFC 2781
- **Cite as:** RFC 2781

<a id="utf8-code-page"></a>

### UTF-8 as the process code page (Windows)

- **Standard:** no formal standard. Microsoft, *Use UTF-8 code pages in Windows apps* (the `activeCodePage` application manifest setting) and *CommandLineToArgvW* (Win32 developer documentation)
- **Edition:** the current developer documentation; the setting needs Windows 10 version 1903 or later
- **Status:** no formal standard (vendor specification)
- **Last checked:** 2026-12-18
- **Clause:** —
- **Definition:** An executable's manifest can make UTF-8 its process code page, so the C runtime's narrow-character calls (`fopen`, `rename`) take UTF-8 paths; `GetCommandLineW` and `CommandLineToArgvW` give the command line in UTF-16, split as the C runtime splits it.
- **Terms:** activeCodePage
- **Cite as:** Microsoft UTF-8 code page

<a id="gltf"></a>

### glTF 2.0

- **Standard:** ISO/IEC 12113, *Information technology—Runtime 3D asset delivery format—Khronos glTF 2.0*; Khronos glTF 2.0 specification (living version)
- **Edition:** ISO/IEC 12113:2022 (Edition 1)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** A JSON-plus-binary format for 3D scenes: meshes, PBR materials, textures, node hierarchies, skins and animations.
- **Terms:** glTF
- **Cite as:** ISO/IEC 12113:2022

<a id="step"></a>

### STEP (ISO 10303)

- **Standard:** ISO 10303, *Industrial automation systems and integration—Product data representation and exchange*; Part 21 (clear-text encoding), AP242 (managed model-based 3D engineering)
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
- **Edition:** revision 2026-07-28, the current revision (stateless: per-request `_meta`, `server/discover`, `subscriptions/listen`). hem-mcp serves it alongside the handshake revisions 2025-11-25, 2025-06-18, 2025-03-26 and 2024-11-05, chosen per request.
- **Status:** no formal standard (open specification)
- **Last checked:** 2026-12-14
- **Clause:** —
- **Definition:** A JSON-RPC 2.0 protocol by which AI clients discover and call a server's tools, read its resources and use its prompts.
- **Terms:** MCP, Model Context Protocol
- **Cite as:** MCP 2026-07-28

<a id="semver"></a>

### Semantic Versioning

- **Standard:** no formal standard. *Semantic Versioning 2.0.0* (semver.org)
- **Edition:** 2.0.0
- **Status:** no formal standard (open specification)
- **Last checked:** 2026-12-11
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

## Software engineering, quality and security

These entries cover how HEM is built, tested and released. Where HEM does not follow the newest edition, the **Status** line says why.

<a id="iso-12207"></a>

### Software life cycle processes

- **Standard:** ISO/IEC/IEEE 12207, *Systems and software engineering—Software life cycle processes*
- **Edition:** 2017
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** Clause 6 (life cycle processes)
- **Definition:** The agreement, organisational, technical-management and technical processes of a software life cycle; CONTRIBUTING.md maps HEM's GitHub Flow and CI onto them.
- **Terms:** 12207
- **Cite as:** ISO/IEC/IEEE 12207:2017

<a id="iso-25010"></a>

### Product quality model

- **Standard:** ISO/IEC 25010, *Systems and software Quality Requirements and Evaluation (SQuaRE)—Product quality model*
- **Edition:** 2023 (2nd edition)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** Clause 3 (product quality model)
- **Definition:** Nine product quality characteristics (functional suitability, performance efficiency, compatibility, interaction capability, reliability, security, maintainability, flexibility, safety); HEM's pull-request checklist uses them.
- **Terms:** 25010
- **Cite as:** ISO/IEC 25010:2023

<a id="iso-29119"></a>

### Software testing

- **Standard:** ISO/IEC/IEEE 29119 series, *Software and systems engineering—Software testing*
- **Edition:** Part 1:2022 (concepts), Part 2:2021 (processes), Part 3:2021 (documentation), Part 4:2021 (techniques)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** Part 4 (test design techniques)
- **Definition:** Test processes, documentation and design techniques; HEM's test plan and per-module test design are in docs/testing.md.
- **Terms:** 29119
- **Cite as:** ISO/IEC/IEEE 29119

<a id="iso-29148"></a>

### Requirements engineering

- **Standard:** ISO/IEC/IEEE 29148, *Systems and software engineering—Life cycle processes—Requirements engineering*
- **Edition:** 2018 (2nd edition)
- **Status:** revision in progress (ISO/IEC/IEEE DIS 29148, 2026; the 2018 edition applies until the new one is published)
- **Last checked:** 2026-12-10
- **Clause:** Clause 5.2 (characteristics of requirements)
- **Definition:** Requirements written as single, verifiable "shall" statements with IDs and traced to their verification (docs/requirements.md).
- **Terms:** 29148
- **Cite as:** ISO/IEC/IEEE 29148:2018

<a id="iso-21502"></a>

### Project management

- **Standard:** ISO 21502, *Project, programme and portfolio management—Guidance on project management*
- **Edition:** 2020 (1st edition; replaced ISO 21500:2012)
- **Status:** revision in progress (ISO/CD 21502, Edition 2; the 2020 edition applies until it is published)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Practices for managing a project of any kind and size (life cycle, decision gates, scope, schedule, risk, stakeholders, deliverables); HEM plans its project-management capability's words to follow it (DESIGN.md, PLAN.md Phase 12g).
- **Terms:** 21502
- **Cite as:** ISO 21502:2020

<a id="iso-42010"></a>

### Architecture description

- **Standard:** ISO/IEC/IEEE 42010, *Software, systems and enterprise—Architecture description*
- **Edition:** 2022 (2nd edition)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** Clause 6 (architecture descriptions)
- **Definition:** An architecture description names stakeholders and their concerns and answers them with views governed by viewpoints (docs/architecture.md).
- **Terms:** 42010
- **Cite as:** ISO/IEC/IEEE 42010:2022

<a id="c-language"></a>

### C programming language

- **Standard:** ISO/IEC 9899, *Programming languages—C*
- **Edition:** 9899:2024 (C23) is the latest; HEM is written in C11 (9899:2011)
- **Status:** current (C23). Latest is not best here: HEM builds with warnings as errors on MSVC, gcc and clang, and MSVC supports C11 and C17 but not all of C23. Move when MSVC supports the C23 features HEM would use.
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The C language standard; C11 added threads, atomics, static assertions and anonymous structs, which HEM uses.
- **Terms:** C11, C17, C23
- **Cite as:** ISO/IEC 9899:2011 (C11)

<a id="sei-cert-c"></a>

### SEI CERT C Coding Standard

- **Standard:** no formal standard. Carnegie Mellon University Software Engineering Institute, *SEI CERT C Coding Standard: Rules for Developing Safe, Reliable, and Secure Systems*
- **Edition:** 2016 edition (book), with rules maintained on the SEI wiki
- **Status:** no formal standard (published coding standard)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Secure-coding rules and recommendations for C, each with an ID such as MEM30-C; clang-tidy's cert-* checks cover a subset (docs/coding-standard.md).
- **Terms:** SEI CERT C, CERT C
- **Cite as:** SEI CERT C (2016)

<a id="misra-c"></a>

### MISRA C

- **Standard:** no formal standard. MISRA, *MISRA C:2025—Guidelines for the use of the C language in critical systems*
- **Edition:** MISRA C:2025 (March 2025)
- **Status:** no formal standard (industry guideline); HEM uses it as guidance only. cppcheck's MISRA add-on checks the MISRA C:2012 rules and amendments, not every 2025 change.
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Guidelines restricting C to a safer subset for critical systems; HEM records deliberate deviations in docs/coding-standard.md.
- **Terms:** MISRA C
- **Cite as:** MISRA C:2025

<a id="cwe-top-25"></a>

### CWE Top 25

- **Standard:** no formal standard. MITRE and CISA, *CWE Top 25 Most Dangerous Software Weaknesses*
- **Edition:** 2025 list (December 2025)
- **Status:** no formal standard (annual list)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The 25 weakness types behind the most severe published vulnerabilities of the past year; HEM's static analysis reports findings against them.
- **Terms:** CWE Top 25
- **Cite as:** 2025 CWE Top 25

<a id="cwe"></a>

### Common Weakness Enumeration (CWE)

- **Standard:** no formal standard. MITRE, *Common Weakness Enumeration (CWE) List*: CWE-22
  "Improper Limitation of a Pathname to a Restricted Directory ('Path Traversal')", CWE-59
  "Improper Link Resolution Before File Access ('Link Following')" and CWE-200 "Exposure of
  Sensitive Information to an Unauthorized Actor"
- **Edition:** the CWE List's latest version (an entry keeps its number and meaning across versions)
- **Status:** no formal standard (a maintained list)
- **Last checked:** 2026-12-19
- **Clause:** the entries CWE-22, CWE-59 and CWE-200
- **Definition:** Named weakness types: a path from input that leaves the folder it is meant for (CWE-22), a link followed out of that folder (CWE-59), and information that reaches someone who should not have it (CWE-200). HEM's mesh-path rule (docs/scene-format.md, "Security") addresses these three.
- **Terms:** CWE-22, CWE-59, CWE-200
- **Cite as:** CWE List

<a id="ssdf"></a>

### Secure Software Development Framework (SSDF)

- **Standard:** NIST SP 800-218, *Secure Software Development Framework (SSDF) Version 1.1*
- **Edition:** Version 1.1 (February 2022)
- **Status:** revision in progress (SP 800-218 Rev. 1, SSDF 1.2, initial public draft December 2025; version 1.1 applies until the revision is final)
- **Last checked:** 2026-12-10
- **Clause:** Section 3 (practice groups PO, PS, PW, RV)
- **Definition:** Practices for preparing the organisation, protecting the software, producing well-secured software and responding to vulnerabilities (docs/secure-development.md).
- **Terms:** SSDF
- **Cite as:** NIST SP 800-218 (SSDF 1.1)

<a id="nistir-8397"></a>

### Developer verification of software

- **Standard:** P. E. Black, B. Guttman and V. Okun, *Guidelines on Minimum Standards for Developer Verification of Software*, NISTIR 8397, NIST, doi:10.6028/NIST.IR.8397
- **Edition:** October 2021 (final, with the October 2021 errata)
- **Status:** current (the CSRC page, read 2026-12-20, lists only the October 2021 final)
- **Last checked:** 2026-12-20
- **Clause:** section 2 (the eleven techniques, 2.1 threat modeling to 2.11 included software), section 3 (background)
- **Definition:** The minimum verification a developer does: threat modeling, automated testing, static analysis, a review for hardcoded secrets, language-provided checks and protections, black box, code-based and historical test cases, fuzzing, web application scanning where it applies, and checking included software. docs/secure-development.md maps each to what HEM does.
- **Terms:** NISTIR 8397
- **Cite as:** NISTIR 8397 (2021)

<a id="ai-rmf"></a>

### AI Risk Management Framework

- **Standard:** NIST AI 100-1, *Artificial Intelligence Risk Management Framework (AI RMF 1.0)*, doi:10.6028/NIST.AI.100-1
- **Edition:** 1.0 (January 2023)
- **Status:** revision in progress (the AI RMF page, read 2026-12-20, announces an initial public draft of its first update, NIST SP 2400-101, released 9 December 2026 with comments due 8 February 2027; AI RMF 1.0 applies until a final successor is published)
- **Last checked:** 2026-12-20
- **Clause:** sections 5.1 to 5.4 (the Govern, Map, Measure and Manage functions)
- **Definition:** A voluntary framework for managing the risks of AI systems through four functions: Govern (policies, roles, accountability), Map (context and risks), Measure (assess and track them) and Manage (prioritise and act). docs/ai-risk.md applies it to agents that use HEM over MCP.
- **Terms:** AI RMF
- **Cite as:** NIST AI 100-1 (AI RMF 1.0)

<a id="genai-profile"></a>

### Generative AI Profile

- **Standard:** NIST AI 600-1, *Artificial Intelligence Risk Management Framework: Generative Artificial Intelligence Profile*, doi:10.6028/NIST.AI.600-1
- **Edition:** July 2024
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** section 2 (twelve risks unique to or made worse by generative AI), section 3 (suggested actions by AI RMF subcategory)
- **Definition:** The AI RMF's profile for generative AI: its twelve risks (among them confabulation, information security, human–AI configuration and value chain and component integration) and actions to manage them.
- **Terms:** Generative AI Profile
- **Cite as:** NIST AI 600-1 (2024)

<a id="ssdf-ai"></a>

### SSDF community profile for AI models

- **Standard:** NIST SP 800-218A, *Secure Software Development Practices for Generative AI and Dual-Use Foundation Models: An SSDF Community Profile*, doi:10.6028/NIST.SP.800-218A
- **Edition:** July 2024
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** SSDF practices added for those who produce, train or fine-tune AI models. HEM trains, fine-tunes and ships no model, so the profile does not apply; HEM's agent interface is covered by SSDF 1.1 and docs/ai-risk.md.
- **Terms:** SP 800-218A
- **Cite as:** NIST SP 800-218A (2024)

<a id="slsa"></a>

### SLSA

- **Standard:** no formal standard. OpenSSF, *Supply-chain Levels for Software Artifacts (SLSA)*
- **Edition:** v1.2 (November 2025)
- **Status:** no formal standard (open specification)
- **Last checked:** 2026-12-10
- **Clause:** Build track
- **Definition:** Levels and a provenance format that let a user check how, and from which source, a release file was built.
- **Terms:** SLSA
- **Cite as:** SLSA v1.2

<a id="openssf-scorecard"></a>

### OpenSSF Scorecard

- **Standard:** no formal standard. OpenSSF, *Scorecard*
- **Edition:** scorecard-action v2.6.0 (November 2025)
- **Status:** no formal standard (open-source tool)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Automated checks of a repository's security practices (pinned dependencies, token permissions, branch protection and others), each scored 0 to 10.
- **Terms:** OpenSSF Scorecard
- **Cite as:** OpenSSF Scorecard

<a id="compiler-hardening"></a>

### Compiler options hardening

- **Standard:** no formal standard. OpenSSF, *Compiler Options Hardening Guide for C and C++*
- **Edition:** living document
- **Status:** no formal standard (guide)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Recommended gcc, clang and MSVC flags that make memory errors harder to exploit: stack protector, fortified calls, control-flow protection, read-only relocations.
- **Terms:** Compiler Options Hardening Guide
- **Cite as:** OpenSSF Compiler Options Hardening Guide

<a id="cyclonedx"></a>

### CycloneDX software bill of materials

- **Standard:** Ecma International, ECMA-424, *CycloneDX Bill of Materials Specification*
- **Edition:** 2nd edition (December 2025), CycloneDX 1.7
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** A machine-readable list of a product's components with versions, licences, hashes and dependencies; each HEM release carries one.
- **Terms:** CycloneDX, SBOM
- **Cite as:** ECMA-424 2nd ed. (CycloneDX 1.7)

<a id="spdx"></a>

### SPDX

- **Standard:** ISO/IEC 5962, *Information technology—SPDX Specification V2.2.1*
- **Edition:** 5962:2021 (SPDX 2.2.1)
- **Status:** revision in progress (ISO/IEC DIS 5962 for SPDX 3.0). HEM writes its SBOM in CycloneDX; docs/secure-development.md says why.
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Another SBOM format; HEM uses its licence identifiers (for example MIT, OFL-1.1) inside the CycloneDX SBOM.
- **Terms:** SPDX
- **Cite as:** ISO/IEC 5962:2021

<a id="cvss"></a>

### CVSS

- **Standard:** no formal standard. FIRST, *Common Vulnerability Scoring System*
- **Edition:** v4.0 (November 2023)
- **Status:** no formal standard (industry specification)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** A 0 to 10 severity score for a vulnerability; HEM rates reported vulnerabilities with it (SECURITY.md).
- **Terms:** CVSS
- **Cite as:** CVSS v4.0

<a id="conventional-commits"></a>

### Conventional Commits

- **Standard:** no formal standard. *Conventional Commits* (conventionalcommits.org)
- **Edition:** 1.0.0
- **Status:** no formal standard (open convention)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Commit subjects of the form type(scope): description; HEM's PR titles follow it because they become the squash-merge commit.
- **Terms:** Conventional Commits
- **Cite as:** Conventional Commits 1.0.0

<a id="conventional-branch"></a>

### Conventional Branch

- **Standard:** no formal standard. *Conventional Branch* (conventionalbranch.org)
- **Edition:** 1.1.0 (1.0.0 archived)
- **Status:** no formal standard (open specification). HEM also allows the Conventional Commits types `docs`, `ci`, `test`, `refactor`, `perf`, `build` and `style` as branch types, and does not use the tool-specific prefixes 1.1.0 adds for automated agents (CONTRIBUTING.md).
- **Last checked:** 2026-12-11
- **Clause:** —
- **Definition:** Branch names of the form type/description in lowercase letters, digits, single hyphens and dots, with `main` as the only unprefixed branch.
- **Terms:** Conventional Branch
- **Cite as:** Conventional Branch 1.1.0

<a id="github-flow"></a>

### GitHub Flow

- **Standard:** no formal standard. GitHub, *GitHub flow* (GitHub Docs)
- **Edition:** living document
- **Status:** no formal standard (vendor workflow)
- **Last checked:** 2026-12-11
- **Clause:** —
- **Definition:** A branching workflow with one always-deployable main branch, a short-lived branch and pull request per change, review and CI before merging, and the branch deleted after.
- **Terms:** GitHub Flow
- **Cite as:** GitHub Flow

<a id="trunk-based-development"></a>

### Trunk-based development

- **Standard:** no formal standard. P. Hammant, *Trunk Based Development* (trunkbaseddevelopment.com); DORA, *Capabilities: trunk-based development* (dora.dev)
- **Edition:** living documents
- **Status:** no formal standard (published practice)
- **Last checked:** 2026-12-11
- **Clause:** —
- **Definition:** Everyone integrates into one trunk at least daily through short-lived branches, and the trunk is kept releasable by CI.
- **Terms:** trunk-based development
- **Cite as:** trunk-based development

<a id="json-schema"></a>

### JSON Schema

- **Standard:** no formal standard. *JSON Schema* (json-schema.org; IETF Internet-Draft)
- **Edition:** 2020-12
- **Status:** no formal standard (published specification)
- **Last checked:** 2026-12-10
- **Clause:** Core and Validation vocabularies
- **Definition:** A vocabulary for describing and validating JSON documents; MCP tool input schemas use the 2020-12 dialect.
- **Terms:** JSON Schema
- **Cite as:** JSON Schema 2020-12

<a id="json-rpc"></a>

### JSON-RPC

- **Standard:** no formal standard. *JSON-RPC 2.0 Specification* (jsonrpc.org)
- **Edition:** 2.0
- **Status:** no formal standard (open specification)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** A remote-procedure-call protocol in JSON with request, response and notification messages; MCP is built on it.
- **Terms:** JSON-RPC
- **Cite as:** JSON-RPC 2.0

<a id="iso-8601"></a>

### Dates and times

- **Standard:** ISO 8601-1, *Date and time—Representations for information interchange—Part 1: Basic rules*
- **Edition:** 2019, with Amendment 1:2022
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** Clause 5 (date and time representations)
- **Definition:** Calendar dates as YYYY-MM-DD and times as hh:mm:ss; HEM writes every date this way.
- **Terms:** ISO 8601
- **Cite as:** ISO 8601-1:2019

## Documentation

<a id="iso-26514"></a>

### Design and development of information for users

- **Standard:** ISO/IEC/IEEE 26514, *Systems and software engineering—Design and development of information for users*
- **Edition:** 2022 (2nd edition)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** How to plan, structure and write information for users of software: audiences, topics, navigation.
- **Terms:** 26514
- **Cite as:** ISO/IEC/IEEE 26514:2022

<a id="iso-26513"></a>

### Testing and reviewing information for users

- **Standard:** ISO/IEC/IEEE 26513, *Systems and software engineering—Requirements for testers and reviewers of information for users*
- **Edition:** 2017 (1st edition)
- **Status:** revision in progress (2nd edition at final draft; the 2017 edition applies until it is published)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** How documentation is reviewed and tested before release; HEM's documentation review checklist follows it.
- **Terms:** 26513
- **Cite as:** ISO/IEC/IEEE 26513:2017

<a id="iso-26511"></a>

### Managing information for users

- **Standard:** ISO/IEC/IEEE 26511, *Systems and software engineering—Requirements for managers of information for users of systems, software, and services*
- **Edition:** 2018 (2nd edition), confirmed 2024
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Planning and managing documentation: audiences, plans, reviews and upkeep.
- **Terms:** 26511
- **Cite as:** ISO/IEC/IEEE 26511:2018

<a id="diataxis"></a>

### Diátaxis

- **Standard:** no formal standard. Daniele Procida, *Diátaxis* (diataxis.fr)
- **Edition:** living framework
- **Status:** no formal standard (published framework)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Documentation split by the reader's need into tutorials, how-to guides, reference and explanation.
- **Terms:** Diátaxis, Diataxis
- **Cite as:** Diátaxis

<a id="iso-24495-1"></a>

### Plain language

- **Standard:** ISO 24495-1, *Plain language—Part 1: Governing principles and guidelines*
- **Edition:** 2023 (1st edition)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** Clause 5 (principles: relevant, findable, understandable, usable)
- **Definition:** Writing that lets readers find what they need, understand it and use it.
- **Terms:** 24495-1
- **Cite as:** ISO 24495-1:2023

<a id="google-style"></a>

### Google developer documentation style guide

- **Standard:** no formal standard. Google, *Google developer documentation style guide* (developers.google.com/style)
- **Edition:** living document
- **Status:** no formal standard (style guide). Chosen over the Microsoft Writing Style Guide because HEM's docs are mostly developer docs (C SDK, CLI, MCP tools, scene format), which is this guide's scope, and its Vale package is maintained.
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Word choice, tone, formatting and code-in-text rules for developer documentation; Vale checks HEM's docs against it.
- **Terms:** Google developer documentation style guide
- **Cite as:** Google developer documentation style guide

<a id="asd-ste100"></a>

### Simplified Technical English

- **Standard:** ASD-STE100, *Simplified Technical English* (ASD, the Aerospace, Security and Defence Industries Association of Europe)
- **Edition:** Issue 9 (January 2025)
- **Status:** current; HEM uses it as guidance for procedures
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** A controlled vocabulary and writing rules for procedures: one meaning per word, short sentences, active voice, one instruction per step.
- **Terms:** ASD-STE100, Simplified Technical English
- **Cite as:** ASD-STE100 Issue 9

<a id="nist-sp-811"></a>

### NIST guide to the SI

- **Standard:** NIST Special Publication 811, *Guide for the Use of the International System of Units (SI)*
- **Edition:** 2008 edition
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** Chapter 7 (rules for writing quantities)
- **Definition:** Practical rules for writing numbers with units: a space before the unit symbol, upright symbols, no plural symbols.
- **Terms:** SP 811
- **Cite as:** NIST SP 811 (2008)

<a id="nist-sp-330"></a>

### NIST edition of the SI Brochure

- **Standard:** NIST Special Publication 330, *The International System of Units (SI)*, D. B. Newell and E. Tiesinga (eds.), doi:10.6028/NIST.SP.330-2019; the United States edition of the BIPM SI Brochure ([SI Brochure 9th ed.](#si-units)), with NIST SP 811 giving the rules for writing quantities with it
- **Edition:** 2019 edition (supersedes the 2008 edition)
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** Chapter 2 (the defining constants and the base units), Chapter 3 (prefixes), Chapter 5 (writing unit symbols and names)
- **Definition:** The SI as revised in 2019: seven defining constants with exact values, the base and derived units built on them, the prefixes and the rules for unit symbols. HEM's units and the exact constants in its code follow it.
- **Terms:** SP 330
- **Cite as:** NIST SP 330 (2019)

<a id="iso-690"></a>

### Bibliographic references

- **Standard:** ISO 690, *Information and documentation—Guidelines for bibliographic references and citations to information resources*
- **Edition:** 2021 (4th edition)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The elements and order of a reference (creator, title, edition, publisher, date, identifier); HEM's references use one format based on it.
- **Terms:** ISO 690
- **Cite as:** ISO 690:2021

<a id="commonmark"></a>

### CommonMark and GitHub Flavored Markdown

- **Standard:** no formal standard. *CommonMark Spec* (commonmark.org); GitHub, *GitHub Flavored Markdown Spec*
- **Edition:** CommonMark 0.31.2 (January 2024); GFM 0.29-gfm
- **Status:** no formal standard (open specifications)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** The Markdown syntax HEM's docs are written in; markdownlint checks it.
- **Terms:** CommonMark, GitHub Flavored Markdown
- **Cite as:** CommonMark 0.31.2

## User interface and accessibility

<a id="wcag"></a>

### Web Content Accessibility Guidelines (WCAG)

- **Standard:** W3C, *Web Content Accessibility Guidelines (WCAG) 2.2* (W3C Recommendation)
- **Edition:** 2.2 (October 2023, updated December 2024)
- **Status:** current. WCAG 3.0 is a W3C Working Draft: tracked, not adopted.
- **Last checked:** 2026-12-10
- **Clause:** Success criteria by number (for example 1.4.3, 2.4.11, 2.5.8)
- **Definition:** Testable success criteria at levels A, AA and AAA for perceivable, operable, understandable and robust interfaces; HEM's app follows the level AA criteria its tests cover.
- **Terms:** WCAG
- **Cite as:** WCAG 2.2

<a id="uax9"></a>

### Unicode Bidirectional Algorithm

- **Standard:** Unicode Standard Annex #9, *Unicode Bidirectional Algorithm*
- **Edition:** the revision for the Unicode version HEM ships with; pinned when right-to-left support is built
- **Status:** current
- **Last checked:** 2026-12-15
- **Clause:** —
- **Definition:** How text mixing left-to-right and right-to-left scripts (Arabic, Hebrew) is ordered for display.
- **Terms:** UAX #9
- **Cite as:** UAX #9

<a id="cldr"></a>

### Unicode Common Locale Data Repository

- **Standard:** no formal standard. Unicode Consortium, *Common Locale Data Repository (CLDR)* and UTS #35, *Unicode Locale Data Markup Language*
- **Edition:** the release current when localisation is built; pinned then
- **Status:** no formal standard (consortium data and specification)
- **Last checked:** 2026-12-15
- **Clause:** —
- **Definition:** Locale data (number and date formats, decimal separators, plural rules, translations of language and region names) used by most software.
- **Terms:** CLDR
- **Cite as:** Unicode CLDR

<a id="en-301-549"></a>

### EN 301 549

- **Standard:** ETSI, CEN and CENELEC, EN 301 549, *Accessibility requirements for ICT products and services*
- **Edition:** V4.1.1 (2026)
- **Status:** current (V3.2.1 stays the version cited in the EU Official Journal until V4.1.1 is cited)
- **Last checked:** 2026-12-10
- **Clause:** Clause 11 (software), including 11.7 (user preferences: the app follows the platform's settings)
- **Definition:** The European accessibility requirements for ICT under the European Accessibility Act; its software clause includes the WCAG 2.2 level AA criteria.
- **Terms:** EN 301 549
- **Cite as:** EN 301 549 V4.1.1

<a id="iso-9241-171"></a>

### Software accessibility

- **Standard:** ISO 9241-171, *Ergonomics of human-system interaction—Part 171: Software accessibility*
- **Edition:** 2025 (2nd edition)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Accessibility requirements for software: keyboard access, focus, user preferences and interfaces to assistive technology.
- **Terms:** 9241-171
- **Cite as:** ISO 9241-171:2025

<a id="wcag-3"></a>

### WCAG 3

- **Standard:** W3C, *W3C Accessibility Guidelines (WCAG) 3.0* (Working Draft)
- **Edition:** Working Draft (September 2026)
- **Status:** revision in progress (a draft; WCAG 2.2 stays the one HEM follows until WCAG 3 is a Recommendation)
- **Last checked:** 2026-12-11
- **Clause:** —
- **Definition:** The planned successor to WCAG 2, with outcomes and assessment methods in place of success criteria; tracked, not followed.
- **Terms:** WCAG 3
- **Cite as:** WCAG 3.0 (Working Draft)

<a id="wcag2ict"></a>

### WCAG for non-web software

- **Standard:** W3C, *Guidance on Applying WCAG 2 to Non-Web Information and Communications Technologies (WCAG2ICT)* (W3C Group Note)
- **Edition:** Group Note (first published October 2024, updated December 2025)
- **Status:** current (a Group Note: guidance, not a standard)
- **Last checked:** 2026-12-11
- **Clause:** The notes on each WCAG 2.2 success criterion for software
- **Definition:** How each WCAG success criterion reads for software that is not a web page, such as a desktop app; EN 301 549 clause 11 builds on it.
- **Terms:** WCAG2ICT
- **Cite as:** WCAG2ICT (W3C Group Note)

<a id="platform-accessibility-api"></a>

### Platform accessibility interfaces

- **Standard:** no formal standard. Apple, *NSAccessibility* (AppKit documentation); Microsoft, *UI Automation* (Windows documentation); Linux Foundation and GNOME, *AT-SPI 2* (Assistive Technology Service Provider Interface, D-Bus specification)
- **Edition:** the interfaces of macOS 15, Windows 11 and at-spi2-core 2.5x
- **Status:** no formal standard (vendor and project specifications)
- **Last checked:** 2026-12-11
- **Clause:** —
- **Definition:** The operating system's interfaces through which screen readers (VoiceOver, Narrator, NVDA, JAWS, Orca) read an app's controls and act on them; EN 301 549 clause 11.5.2 asks software to use them.
- **Terms:** NSAccessibility, UI Automation, AT-SPI
- **Cite as:** NSAccessibility, UI Automation, AT-SPI

<a id="accesskit"></a>

### AccessKit

- **Standard:** no formal standard. The AccessKit project, *AccessKit* and its C bindings (accesskit-c)
- **Edition:** accesskit-c 0.24.0 (December 2026)
- **Status:** no formal standard (an open-source library: MIT or Apache-2.0)
- **Last checked:** 2026-12-11
- **Clause:** —
- **Definition:** A cross-platform accessibility tree for apps that draw their own interface, which it hands to NSAccessibility, UI Automation and AT-SPI; HEM's screen-reader support is built on it.
- **Terms:** AccessKit
- **Cite as:** AccessKit 0.24.0

<a id="iso-9241-110"></a>

### Interaction principles

- **Standard:** ISO 9241-110, *Ergonomics of human-system interaction—Part 110: Interaction principles*
- **Edition:** 2020
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** Clause 5 (the seven interaction principles)
- **Definition:** Suitability for the user's tasks, self-descriptiveness, conformity with user expectations, learnability, controllability, use error robustness, user engagement.
- **Terms:** 9241-110
- **Cite as:** ISO 9241-110:2020

<a id="iso-9241-210"></a>

### Human-centred design

- **Standard:** ISO 9241-210, *Ergonomics of human-system interaction—Part 210: Human-centred design for interactive systems*
- **Edition:** 2019
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Design based on an understanding of users, tasks and environments, refined by evaluation with users.
- **Terms:** 9241-210
- **Cite as:** ISO 9241-210:2019

<a id="iso-9241-11"></a>

### Usability

- **Standard:** ISO 9241-11, *Ergonomics of human-system interaction—Part 11: Usability: Definitions and concepts*
- **Edition:** 2018
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Usability as effectiveness, efficiency and satisfaction for specified users, goals and contexts of use; DESIGN.md states HEM's usability goals this way.
- **Terms:** 9241-11
- **Cite as:** ISO 9241-11:2018

<a id="iso-9241-112"></a>

### Presentation of information

- **Standard:** ISO 9241-112, *Ergonomics of human-system interaction—Part 112: Principles for the presentation of information*
- **Edition:** 2025 (2nd edition; replaced the 2017 edition)
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Principles for presenting information: detectability, freedom from distraction, discriminability, interpretability, conciseness, consistency.
- **Terms:** 9241-112
- **Cite as:** ISO 9241-112:2025

<a id="iso-9241-125"></a>

### Visual presentation

- **Standard:** ISO 9241-125, *Ergonomics of human-system interaction—Part 125: Guidance on visual presentation of information*
- **Edition:** 2017
- **Status:** current
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Guidance on text size, spacing, alignment, colour and grouping on screens; HEM encodes it as design tokens.
- **Terms:** 9241-125
- **Cite as:** ISO 9241-125:2017

<a id="iso-9241-303"></a>

### Character height on electronic displays

- **Standard:** ISO 9241-303, *Ergonomics of human-system interaction—Part 303: Requirements for electronic visual displays*
- **Edition:** 2011 (2nd edition; reviewed and confirmed 2022)
- **Status:** reaffirmed
- **Last checked:** 2026-12-14
- **Clause:** 5.5.4 (character height, under 5.5 legibility and readability)
- **Definition:** Requirements for legible text on electronic displays, among them the least character height, given as the angle the capitals subtend at the eye; HEM keeps the HARCORP wordmark at least 16 px tall, twice the capitals of its smallest text.
- **Terms:** 9241-303
- **Cite as:** ISO 9241-303:2011

<a id="platform-hig"></a>

### Platform interface guidelines

- **Standard:** no formal standard. Apple, *Human Interface Guidelines*; Microsoft, *Fluent 2 Design System*; GNOME, *GNOME Human Interface Guidelines*
- **Edition:** living documents
- **Status:** no formal standard (vendor guidelines)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Each desktop platform's conventions for menus, shortcuts (Cmd on macOS, Ctrl elsewhere), dialogs and file pickers.
- **Terms:** Human Interface Guidelines, Fluent 2, GNOME HIG
- **Cite as:** Apple HIG, Fluent 2, GNOME HIG

<a id="harc-design"></a>

### Harc Design System

- **Standard:** no formal standard. Harc, *Harc Design System* (the company's house design system: tokens, the glass material, components and their rules), internal repository `Harc-Services/design-system`
- **Edition:** commit `1474c8fc7565ef9cb58cc512c746a5d469a8572a` (read 2026-12-14; rechecked at `ff7cc872675a81abb176c90931fd721e74261a02`, which adds a UX audit and leaves the tokens unchanged)
- **Status:** no formal standard (internal house design system; private, no public edition)
- **Last checked:** 2026-12-14
- **Clause:** `tokens.css` (colour, material, shape, motion tokens); the Material, Accessibility, Shape, Motion and Controls pages; `UX-AUDIT.md` (finding F1, control edges)
- **Definition:** The design system HEM's interface moves to; HEM takes its token values wherever they pass the standards HEM follows, and records each mapping in `docs/design/harc-tokens.json`.
- **Terms:** Harc Design System
- **Cite as:** Harc Design System

<a id="colormaps"></a>

### Perceptually uniform colour maps

- **Standard:** no formal standard. S. van der Walt and N. Smith, *mpl colormaps* (viridis, 2015); J. R. Nuñez, C. R. Anderton and R. S. Renslow, "Optimizing colormaps with consideration for color vision deficiency to enable accurate interpretation of scientific data", PLOS ONE 13(7), 2018 (cividis)
- **Edition:** —
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Colour maps whose lightness rises evenly and that stay readable with colour-vision deficiency; HEM's field views default to them.
- **Terms:** viridis, cividis
- **Cite as:** viridis (2015), cividis (Nuñez et al. 2018)

<a id="cvd-simulation"></a>

### Colour-vision deficiency simulation

- **Standard:** no formal standard. Gustavo M. Machado, Manuel M. Oliveira and Leandro A. F. Fernandes, "A physiologically-based model for simulation of color vision deficiency", IEEE TVCG 15(6), 2009
- **Edition:** —
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-10
- **Clause:** —
- **Definition:** Matrices that show how an image looks with protan, deutan or tritan colour-vision deficiency; HEM's CI applies them to screenshots and colour maps.
- **Terms:** colour-vision deficiency, color vision deficiency
- **Cite as:** Machado et al. 2009

## Design suite: CAD, manufacturing, 3D content and design optimisation

Planned uses in Part C and Phase 13 of PLAN.md; HEM does not implement these yet.

<a id="step-ap210"></a>

### STEP AP210 (electronic assembly, interconnect and packaging)

- **Standard:** ISO 10303-210, *Industrial automation systems and integration—Product data representation and exchange—Part 210: Application protocol: Electronic assembly, interconnect and packaging design*
- **Edition:** ISO 10303-210:2021 (Edition 4)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** The STEP application protocol for printed boards and assemblies: stack-up, layout, components and connectivity; HEM plans it as a board export to mechanical tools (Phase C5).
- **Terms:** —
- **Cite as:** ISO 10303-210

<a id="step-nc"></a>

### STEP-NC (ISO 10303-238)

- **Standard:** ISO 10303-238, *Industrial automation systems and integration—Product data representation and exchange—Part 238: Application protocol: Model based integrated manufacturing*
- **Edition:** ISO 10303-238:2022 (Edition 3)
- **Status:** current; revision in progress (ISO/DIS 10303-238, Edition 4; the 2022 edition applies until it is published)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Machining described by features, operations and tools rather than axis moves; HEM plans it as a CAM export beside G-code (Phase C3).
- **Terms:** —
- **Cite as:** ISO 10303-238

<a id="idx"></a>

### ECAD/MCAD collaboration (IDX)

- **Standard:** prostep ivip, Recommendation PSI 5, *ECAD/MCAD Collaboration* (the IDX exchange based on the EDMD schema)
- **Edition:** IDX schema V6.0 (2025); latest edition of PSI 5
- **Status:** no formal standard (industry recommendation)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Incremental exchange of board outlines, component placements, keep-outs and proposed changes between board and mechanical design; HEM plans it for board/enclosure exchange with external tools (Phase C5).
- **Terms:** —
- **Cite as:** ProSTEP iViP EDMD

<a id="jt"></a>

### JT file format

- **Standard:** ISO 14306, *Industrial automation systems and integration—JT file format specification for 3D visualization* (ISO 14306-3 for JT version 2, ISO 14306-4 for JT version 3)
- **Edition:** ISO 14306-3:2025; ISO 14306-4:2026 (Edition 1)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A compact format for 3D product visualisation with tessellated and exact geometry, product structure and PMI; HEM plans its import and export (Phase C3).
- **Terms:** —
- **Cite as:** ISO 14306

<a id="asme-y14-41"></a>

### Digital product definition data practices (ASME)

- **Standard:** ASME Y14.41, *Digital Product Definition Data Practices*
- **Edition:** ASME Y14.41-2026 (latest edition; replaces Y14.41-2019)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Rules for showing dimensions, tolerances and annotations directly on a 3D model (model-based definition); HEM plans assisted drawing creation from the model's semantic PMI to follow it (Phase C3b).
- **Terms:** —
- **Cite as:** ASME Y14.41

<a id="iso-16792"></a>

### Digital product definition data practices (ISO)

- **Standard:** ISO 16792, *Technical product documentation—Digital product definition data practices*
- **Edition:** ISO 16792:2021 (Edition 3)
- **Status:** current; revision in progress (Edition 4 draft; the 2021 edition applies until it is published)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** The ISO counterpart of ASME Y14.41 for annotated 3D models; HEM plans to follow it where a drawing uses ISO rules (Phase C3b).
- **Terms:** —
- **Cite as:** ISO 16792

<a id="din-6935"></a>

### Cold bending of flat steel products

- **Standard:** DIN 6935, *Kaltbiegen von Flacherzeugnissen aus Stahl* (Cold bending of flat rolled steel products), with Supplements 1 and 2
- **Edition:** DIN 6935:2011-10
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Bend allowance and minimum bend radii for sheet and strip steel through a correction factor; HEM plans it as one of the sheet-metal bend-allowance methods (Phase C2).
- **Terms:** —
- **Cite as:** DIN 6935:2011

<a id="iso-4762"></a>

### Hexagon socket head cap screws

- **Standard:** ISO 4762, *Hexagon socket head cap screws*
- **Edition:** ISO 4762:2004 (Edition 4); confirmed 2023
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Dimensions of metric socket head cap screws; HEM plans it in the standard-fastener library used to fill holes (Phase C3).
- **Terms:** —
- **Cite as:** ISO 4762:2004

<a id="asme-b18"></a>

### ASME B18 fastener series

- **Standard:** ASME B18 series of fastener standards, for example ASME B18.3, *Socket Cap, Shoulder, and Set Screws, and Hex and Spline Keys (Inch Series)*
- **Edition:** latest edition of each part (ASME B18.3-2026 as listed by ASME, to be confirmed against the publisher)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Dimensions of inch-series bolts, screws, nuts and washers; HEM plans it in the standard-fastener library (Phase C3).
- **Terms:** —
- **Cite as:** ASME B18

<a id="asme-b36-10"></a>

### Welded and seamless wrought steel pipe

- **Standard:** ASME B36.10, *Welded and Seamless Wrought Steel Pipe* (published as B36.10M until 2018)
- **Edition:** ASME B36.10-2022
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Outside diameters, wall thicknesses and schedules of steel pipe; HEM plans it as the pipe-size table for pipe routing (Phase C3).
- **Terms:** —
- **Cite as:** ASME B36.10-2022

<a id="asme-b31-3"></a>

### Process piping

- **Standard:** ASME B31.3, *Process Piping* (ASME Code for Pressure Piping, B31)
- **Edition:** ASME B31.3-2024
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Design, materials, fabrication and testing rules for process piping; HEM plans its design checks for routed pipe (Phase C3).
- **Terms:** —
- **Cite as:** ASME B31.3-2024

<a id="iso-13399"></a>

### Cutting tool data

- **Standard:** ISO 13399 series, *Cutting tool data representation and exchange* (Part 1: Overview, fundamental principles and general information model)
- **Edition:** ISO 13399-1:2006 (Edition 1, with Amendment 1); latest edition of each part
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A neutral data model for cutting tools, holders and inserts; HEM plans it for CAM tool libraries (Phase C3).
- **Terms:** —
- **Cite as:** ISO 13399

<a id="iso-6983"></a>

### Numerical control program format (G-code)

- **Standard:** ISO 6983-1, *Automation systems and integration—Numerical control of machines—Program format and definitions of address words—Part 1: Data format for positioning, line motion and contouring control systems*
- **Edition:** ISO 6983-1:2009 (Edition 2); confirmed 2025
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** The word-address program format (G and M codes) read by machine-tool controllers; HEM plans its CAM post-processors to write it (Phase C3).
- **Terms:** —
- **Cite as:** ISO 6983-1:2009

<a id="3mf"></a>

### 3MF (3D Manufacturing Format)

- **Standard:** 3MF Consortium, *3MF Core Specification*, with the *Beam Lattice Extension* and the *Volumetric Extension*; the core suite is also ISO/IEC 25422:2025
- **Edition:** Core 1.4.0 (2025); Beam Lattice 1.2.0 (2025); Volumetric 1.0.0 (2025)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A package format for 3D printing with meshes, materials, colours, beam lattices and volumetric (field) data; HEM plans lattice and graded-material export through it (Phases C3 and C15).
- **Terms:** —
- **Cite as:** 3MF Core 1.4.0

<a id="iso-astm-52910"></a>

### Additive manufacturing design: requirements and guidelines

- **Standard:** ISO/ASTM 52910, *Additive manufacturing—Design—Requirements, guidelines and recommendations*
- **Edition:** ISO/ASTM 52910:2018 (Edition 1)
- **Status:** current; revision in progress (ISO/ASTM DIS 52910; the 2018 edition applies until it is published)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Design rules for parts made by additive manufacturing (overhangs, minimum features, orientation, trapped material); HEM plans its 3D-print checks and topology-optimisation constraints to follow it (Phases C6 and C15).
- **Terms:** —
- **Cite as:** ISO/ASTM 52910:2018

<a id="iso-astm-52911"></a>

### Additive manufacturing design for powder bed fusion

- **Standard:** ISO/ASTM 52911, *Additive manufacturing—Design*: Part 1, laser-based powder bed fusion of metals; Part 2, laser-based powder bed fusion of polymers; Part 3, electron beam powder bed fusion of metals
- **Edition:** ISO/ASTM 52911-1:2019, 52911-2:2019, 52911-3:2023
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Process-specific design rules for powder bed fusion; HEM plans manufacturing constraints in topology optimisation to follow them (Phase C15).
- **Terms:** —
- **Cite as:** ISO/ASTM 52911

<a id="openvdb"></a>

### OpenVDB sparse volumes

- **Standard:** no formal standard. Academy Software Foundation, *OpenVDB* library and `.vdb` file format
- **Edition:** release 14.0.0 (2026)
- **Status:** no formal standard (open specification)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A hierarchical sparse voxel grid and its file format for volumes such as smoke, fog and level sets; HEM plans volume import and export in it (Phase C6).
- **Terms:** —
- **Cite as:** OpenVDB 14.0

<a id="osl"></a>

### Open Shading Language

- **Standard:** no formal standard. Academy Software Foundation, *Open Shading Language* (language specification shipped with each release)
- **Edition:** release 1.16 (2026)
- **Status:** no formal standard (open specification)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A C-like language for programmable shaders in renderers; HEM plans OSL shader nodes in its path tracer (Phase C8).
- **Terms:** —
- **Cite as:** OSL 1.16

<a id="openusd"></a>

### OpenUSD

- **Standard:** Alliance for OpenUSD, *OpenUSD Core Specification*
- **Edition:** version 1.0 (ratified 2025-12-17); version 1.1 in work
- **Status:** current; revision in progress (Core Specification 1.1)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Universal Scene Description: layered scene data with references, variants and composition; HEM plans USD import and export with export hooks (Phase C13).
- **Terms:** —
- **Cite as:** OpenUSD Core 1.0

<a id="x3d"></a>

### X3D

- **Standard:** ISO/IEC 19775-1, *Computer graphics, image processing and environmental data representation—Extensible 3D (X3D)—Part 1: Architecture and base components* (X3D 4.0)
- **Edition:** ISO/IEC 19775-1:2023 (Edition 4)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** An open scene format for interactive 3D on the web; HEM plans its import and export (Phase C13).
- **Terms:** —
- **Cite as:** ISO/IEC 19775-1:2023

<a id="iso-14067"></a>

### Carbon footprint of products

- **Standard:** ISO 14067, *Greenhouse gases—Carbon footprint of products—Requirements and guidelines for quantification*
- **Edition:** ISO 14067:2018 (Edition 1)
- **Status:** current; revision in progress (ISO/WD 14067, Edition 2; the 2018 edition applies until it is published)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** How to quantify the greenhouse-gas emissions of a product over its life cycle or part of it (for example cradle to gate); HEM plans its carbon estimate to follow it (Part C).
- **Terms:** —
- **Cite as:** ISO 14067:2018

<a id="topology-optimisation"></a>

### Topology optimisation

- **Standard:** no formal standard. M. P. Bendsøe and O. Sigmund, *Topology Optimization: Theory, Methods, and Applications*, Springer (2003), doi:10.1007/978-3-662-05086-6
- **Edition:** 2003
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-19
- **Clause:** Chapter 1 (density method, SIMP)
- **Definition:** Finding where material should be inside a design domain to best meet an objective under constraints, by density or level-set methods; HEM plans it on its adjoint solvers (Phase C15).
- **Terms:** —
- **Cite as:** Bendsøe and Sigmund 2003

<a id="iso-astm-52900"></a>

### Additive manufacturing terminology

- **Standard:** ISO/ASTM 52900, *Additive manufacturing—General principles—Fundamentals and vocabulary*
- **Edition:** ISO/ASTM 52900:2021 (Edition 2)
- **Status:** current (reviewed and confirmed 2025)
- **Last checked:** 2026-12-20
- **Clause:** Clause 3 (terms and definitions)
- **Definition:** The vocabulary of additive manufacturing: the seven process categories (powder bed fusion, directed energy deposition, material extrusion and the others), build orientation, layer, support and related terms; HEM's manufacturing text uses its terms (Phases C3 and C15).
- **Terms:** —
- **Cite as:** ISO/ASTM 52900:2021

<a id="iso-13314"></a>

### Compression test for porous and cellular metals

- **Standard:** ISO 13314, *Mechanical testing of metals—Ductility testing—Compression test for porous and cellular metals*
- **Edition:** ISO 13314:2011 (Edition 1)
- **Status:** current (reviewed and confirmed 2022)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Quasi-static compression of porous and cellular metal specimens (porosity of 50 % or more) to measure plateau stress, first maximum compressive strength and energy absorption; HEM compares its lattice results with data measured this way (Phase C15).
- **Terms:** —
- **Cite as:** ISO 13314:2011

<a id="am-bench"></a>

### Additive manufacturing benchmark measurements

- **Standard:** no formal standard. L. Levine et al., "Outcomes and conclusions from the 2018 AM-Bench measurements, challenge problems, modeling submissions, and conference", Integrating Materials and Manufacturing Innovation 9, 1–15 (2020), doi:10.1007/s40192-019-00164-1; the measurement data published by NIST
- **Edition:** 2018 benchmark set
- **Status:** no formal standard (published benchmark)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Measured part distortion, residual stress and melt-pool data from laser powder bed fusion builds, published as challenge problems for model validation; HEM validates its print distortion prediction against them (Phase C15).
- **Terms:** —
- **Cite as:** Levine et al. 2020

<a id="tpms"></a>

### Triply periodic minimal surfaces

- **Standard:** no formal standard. A. H. Schoen, *Infinite periodic minimal surfaces without self-intersections*, NASA Technical Note TN D-5541 (1970)
- **Edition:** 1970
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Surfaces of zero mean curvature that repeat in three directions (the gyroid, Schwarz P and D surfaces and others), used as sheet and network lattices; HEM approximates them by level sets of trigonometric functions (Phase C15).
- **Terms:** —
- **Cite as:** Schoen 1970

<a id="aperiodic-tilings"></a>

### Aperiodic tilings and quasicrystals

- **Standard:** no formal standard. N. G. de Bruijn, "Algebraic theory of Penrose's non-periodic tilings of the plane", Indagationes Mathematicae 84(1), 39–66 (1981); D. Smith, J. S. Myers, C. S. Kaplan and C. Goodman-Strauss, "An aperiodic monotile", Combinatorial Theory 4(1), 6 (2024); D. Shechtman, I. Blech, D. Gratias and J. W. Cahn, "Metallic phase with long-range orientational order and no translational symmetry", Phys. Rev. Lett. 53, 1951–1953 (1984)
- **Edition:** 1981, 2024, 1984
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Tilings that cover the plane with no translational period (Penrose tilings by the pentagrid and cut-and-project methods, single-tile aperiodic sets) and their three-dimensional quasi-crystalline counterparts; HEM generates them as patterns and lattices (Phase C15).
- **Terms:** —
- **Cite as:** de Bruijn 1981; Smith et al. 2024; Shechtman et al. 1984

<a id="rotation-minimising-frames"></a>

### Rotation-minimising frames

- **Standard:** no formal standard. W. Wang, B. Jüttler, D. Zheng and Y. Liu, "Computation of rotation minimizing frames", ACM Trans. Graph. 27(1), 2 (2008), doi:10.1145/1330511.1330513
- **Edition:** 2008
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Moving frames along a curve that do not twist about the tangent, computed by the double-reflection method; HEM uses them for sweeps along splines (Phase C15).
- **Terms:** —
- **Cite as:** Wang et al. 2008

<a id="level-sets"></a>

### Level sets and narrow-band signed distance fields

- **Standard:** no formal standard. S. Osher and R. Fedkiw, *Level Set Methods and Dynamic Implicit Surfaces*, Springer (2003), doi:10.1007/b98879; D. Adalsteinsson and J. A. Sethian, "A fast level set method for propagating interfaces", J. Comput. Phys. 118(2), 269–277 (1995)
- **Edition:** 2003, 1995
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** A surface held as the zero level of a signed distance function, stored and updated only in a thin band of cells around the surface; the basis of HEM's field geometry kernel (Phase C15).
- **Terms:** —
- **Cite as:** Osher and Fedkiw 2003; Adalsteinsson and Sethian 1995

<a id="fast-sweeping"></a>

### Fast sweeping for distance fields

- **Standard:** no formal standard. H. Zhao, "A fast sweeping method for eikonal equations", Math. Comp. 74(250), 603–627 (2005), doi:10.1090/S0025-5718-04-01678-3
- **Edition:** 2005
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Solving the eikonal equation |∇d| = 1 by Gauss–Seidel sweeps in alternating directions, used to restore a true distance field after an operation; HEM's re-distancing step (Phase C15).
- **Terms:** —
- **Cite as:** Zhao 2005

<a id="isosurface-extraction"></a>

### Isosurface extraction

- **Standard:** no formal standard. W. E. Lorensen and H. E. Cline, "Marching cubes: a high resolution 3D surface construction algorithm", Computer Graphics 21(4), 163–169 (1987); T. Ju, F. Losasso, S. Schaefer and J. Warren, "Dual contouring of Hermite data", ACM Trans. Graph. 21(3), 339–346 (2002)
- **Edition:** 1987, 2002
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Building a triangle mesh of a field's zero level from its samples, with sharp edges and corners kept when the field's gradients are used; HEM's mesh output and the first step of field to B-rep conversion (Phase C15).
- **Terms:** —
- **Cite as:** Lorensen and Cline 1987; Ju et al. 2002

<a id="homogenisation"></a>

### Homogenisation of periodic structures

- **Standard:** no formal standard. A. Bensoussan, J.-L. Lions and G. Papanicolaou, *Asymptotic Analysis for Periodic Structures*, North-Holland (1978); B. Hassani and E. Hinton, "A review of homogenization and topology optimization I", Computers & Structures 69(6), 707–717 (1998)
- **Edition:** 1978, 1998
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Effective properties of a periodic material (stiffness, conductivity, permeability) computed from unit-cell problems with periodic boundary conditions; HEM computes lattice properties this way (Phase C15).
- **Terms:** —
- **Cite as:** Bensoussan et al. 1978; Hassani and Hinton 1998

<a id="cellular-solids"></a>

### Cellular solids

- **Standard:** no formal standard. L. J. Gibson and M. F. Ashby, *Cellular Solids: Structure and Properties*, 2nd ed., Cambridge University Press (1997), doi:10.1017/CBO9781139878326
- **Edition:** 2nd ed. (1997)
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Scaling laws for the stiffness and strength of foams and lattices with relative density (bending- and stretching-dominated structures); HEM checks its lattice results against them (Phase C15).
- **Terms:** —
- **Cite as:** Gibson and Ashby 1997

## Electronics design, manufacturing and EMC

Planned uses in Phases C4, C5, C5b and C5c of PLAN.md; HEM does not implement these yet.

<a id="gerber"></a>

### Gerber Layer Format

- **Standard:** no formal standard. *The Gerber Layer Format Specification* (open specification, with X2 attributes and X3 component data)
- **Edition:** revision 2026.05
- **Status:** no formal standard (open specification)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** The image format for printed-board copper, mask, legend and drill layers, with attributes for the function of each object and the placed components; HEM plans its board outputs and CAM viewer on it (Phase C5).
- **Terms:** —
- **Cite as:** Gerber Layer Format 2026.05

<a id="odbpp"></a>

### ODB++ design format

- **Standard:** no formal standard. *ODB++ Design Format Specification* (vendor specification, freely available)
- **Edition:** release 8.1 update 4 (2024)
- **Status:** no formal standard (vendor specification)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A single structured database of a board for fabrication and assembly: layers, drills, netlist, components and stack-up; HEM plans it as a board output and CAM-viewer input (Phase C5).
- **Terms:** —
- **Cite as:** ODB++ 8.1

<a id="ipc-2581"></a>

### IPC-2581 (manufacturing description data)

- **Standard:** IPC, *IPC-2581, Generic Requirements for Printed Board Assembly Products Manufacturing Description Data and Transfer Methodology*
- **Edition:** IPC-2581C (2020)
- **Status:** current; revision in progress (IPC-2581 version 4.0.0 at ballot; revision C applies until it is published)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** An open XML description of a board and its assembly for fabrication, assembly and test, with control over what is exported; HEM plans it as a board output (Phase C5).
- **Terms:** —
- **Cite as:** IPC-2581C

<a id="ipc-d-356"></a>

### IPC-D-356 (bare board test data)

- **Standard:** IPC, *IPC-D-356, Bare Substrate Electrical Test Data Format*
- **Edition:** IPC-D-356B (2002)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A netlist format with test-point locations for electrical test of bare boards (flying probe, bed of nails); HEM plans it for test-point outputs (Phase C5).
- **Terms:** —
- **Cite as:** IPC-D-356B

<a id="ipc-2221"></a>

### IPC-2221 (printed board design, generic)

- **Standard:** IPC, *IPC-2221, Generic Standard on Printed Board Design*
- **Edition:** IPC-2221C (2023)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Generic design rules for printed boards: materials, clearances, conductor sizing, holes and lands; HEM plans board rules and checks to follow it (Phase C5).
- **Terms:** —
- **Cite as:** IPC-2221C

<a id="ipc-2222"></a>

### IPC-2222 (rigid organic printed boards)

- **Standard:** IPC, *IPC-2222, Sectional Design Standard for Rigid Organic Printed Boards*
- **Edition:** IPC-2222B (2020)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Design rules specific to rigid organic boards, used with IPC-2221; HEM plans board rules to follow it (Phase C5).
- **Terms:** —
- **Cite as:** IPC-2222B

<a id="ipc-2223"></a>

### IPC-2223 (flexible and rigid-flex boards)

- **Standard:** IPC, *IPC-2223, Sectional Design Standard for Flexible/Rigid-Flexible Printed Boards*
- **Edition:** IPC-2223F (2026)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Design rules for flexible and rigid-flex boards: bend radii, transition zones, stack-ups; HEM plans rigid-flex design to follow it (Phase C5).
- **Terms:** —
- **Cite as:** IPC-2223F

<a id="ipc-2226"></a>

### IPC-2226 (HDI boards)

- **Standard:** IPC, *IPC-2226, Sectional Design Standard for High Density Interconnect (HDI) Printed Boards*
- **Edition:** IPC-2226A (2017)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Design rules for high-density interconnect boards: microvia types, build-up structures and their limits; HEM plans HDI stack-ups to follow it (Phase C5).
- **Terms:** —
- **Cite as:** IPC-2226A

<a id="ipc-6012"></a>

### IPC-6012 (rigid board qualification)

- **Standard:** IPC, *IPC-6012, Qualification and Performance Specification for Rigid Printed Boards*
- **Edition:** IPC-6012F (2023)
- **Status:** current; revision in progress (amendment F-Am1 and revision G in draft; revision F applies until they are published)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Performance classes (1, 2, 3) and acceptance requirements for fabricated rigid boards; HEM plans fabrication classes in board rules from it (Phase C5).
- **Terms:** —
- **Cite as:** IPC-6012F

<a id="ipc-6013"></a>

### IPC-6013 (flexible board qualification)

- **Standard:** IPC, *IPC-6013, Qualification and Performance Specification for Flexible/Rigid-Flexible Printed Boards*
- **Edition:** IPC-6013F (2026)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Performance classes and acceptance requirements for fabricated flexible and rigid-flex boards; HEM plans fabrication classes in rigid-flex rules from it (Phase C5).
- **Terms:** —
- **Cite as:** IPC-6013F

<a id="ipc-7352"></a>

### Land pattern design (IPC-7352, formerly IPC-7351)

- **Standard:** IPC, *IPC-7352, Generic Guideline for Land Pattern Design* (replaces IPC-7351B, *Generic Requirements for Surface Mount Design and Land Pattern Standard*, and IPC-7251)
- **Edition:** IPC-7352 (2023)
- **Status:** current (IPC-7351B is superseded by it)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Land patterns for surface-mount and through-hole parts computed from package dimensions and tolerances, at most, nominal and least density levels; HEM plans its footprint generator and land-pattern checks on it (Phases C5 and C5c).
- **Terms:** —
- **Cite as:** IPC-7352

<a id="ipc-2152"></a>

### IPC-2152 (current-carrying capacity)

- **Standard:** IPC, *IPC-2152, Standard for Determining Current Carrying Capacity in Printed Board Design*
- **Edition:** IPC-2152 (2009)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Charts and method relating conductor size, current and temperature rise on printed boards; HEM plans trace and via current checks against it (Phase C5).
- **Terms:** —
- **Cite as:** IPC-2152

<a id="ipc-4761"></a>

### IPC-4761 (via protection)

- **Standard:** IPC, *IPC-4761, Design Guide for Protection of Printed Board Via Structures*
- **Edition:** IPC-4761 (2006)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** The via protection types (tented, plugged, filled, capped and their combinations, types I to VII); HEM plans via fill and protection settings to use them (Phase C5).
- **Terms:** —
- **Cite as:** IPC-4761

<a id="ipc-a-610"></a>

### IPC-A-610 (acceptability of assemblies)

- **Standard:** IPC, *IPC-A-610, Acceptability of Electronic Assemblies*
- **Edition:** IPC-A-610J (2024)
- **Status:** current; revision in progress (revision K in final draft; revision J applies until it is published)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Visual acceptance criteria for soldered electronic assemblies by product class; HEM plans assembly checks and drawings to refer to it (Phase C5).
- **Terms:** —
- **Cite as:** IPC-A-610J

<a id="ipc-1752"></a>

### IPC-1752 (materials declaration)

- **Standard:** IPC, *IPC-1752, Materials Declaration Management Standard*
- **Edition:** IPC-1752C (2026)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** An XML format for declaring the substances and materials in a product; HEM plans BOM materials declarations in it (Phase C5c).
- **Terms:** —
- **Cite as:** IPC-1752C

<a id="ipc-whma-a-620"></a>

### IPC/WHMA-A-620 (cable and harness assemblies)

- **Standard:** IPC and WHMA, *IPC/WHMA-A-620, Requirements and Acceptance for Cable and Wire Harness Assemblies*
- **Edition:** IPC/WHMA-A-620F (2025)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Workmanship and acceptance criteria for crimps, splices, shields, bundles and harness assemblies by product class; HEM plans harness design checks to refer to it (Phase C5b).
- **Terms:** —
- **Cite as:** IPC/WHMA-A-620F

<a id="sae-as50881"></a>

### SAE AS50881 (aerospace wiring)

- **Standard:** SAE International, *AS50881, Wiring Aerospace Vehicle*
- **Edition:** AS50881H (2023)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Selection, installation and protection of electrical wiring in aerospace vehicles; HEM plans aerospace harness checks to follow it (Phase C5b).
- **Terms:** —
- **Cite as:** SAE AS50881H

<a id="vda-kbl-vec"></a>

### Harness data exchange (KBL and VEC)

- **Standard:** VDA 4964, *Harness Description List (KBL)*, and VDA 4968, *Vehicle Electric Container (VEC)* (also prostep ivip PSI 21)
- **Edition:** KBL 2.5 SR-1; VEC 2.2.0 (2025)
- **Status:** current (KBL receives maintenance fixes only; VEC is actively maintained)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** XML formats for exchanging wiring harness data (connectors, wires, routing, variants) between design and manufacturing; HEM plans harness exchange through them (Phase C5b).
- **Terms:** —
- **Cite as:** VDA 4964, VDA 4968

<a id="ibis"></a>

### IBIS (I/O buffer models)

- **Standard:** IBIS Open Forum, *I/O Buffer Information Specification (IBIS)* (began as ANSI/EIA-656)
- **Edition:** version 8.0 (2025)
- **Status:** no formal standard (open specification, maintained by a standards forum)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Behavioural models of integrated-circuit drivers and receivers (and, with AMI, of SerDes equalisation) for signal-integrity simulation; HEM plans IBIS and IBIS-AMI models in its circuit and SI tools (Phase C4).
- **Terms:** —
- **Cite as:** IBIS 8.0

<a id="vhdl-ams"></a>

### VHDL-AMS

- **Standard:** IEEE 1076.1, *IEEE Standard VHDL Analog and Mixed-Signal Extensions* (also IEC/IEEE 61691-6:2021)
- **Edition:** IEEE 1076.1-2017
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** VHDL extended with continuous-time quantities and equations for analogue and mixed-signal models; HEM plans behavioural models in it (Phase C4).
- **Terms:** —
- **Cite as:** IEEE 1076.1-2017

<a id="verilog-ams"></a>

### Verilog-AMS

- **Standard:** Accellera Systems Initiative, *Verilog-AMS Language Reference Manual*
- **Edition:** VAMS-2023
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Verilog extended for analogue and mixed-signal behaviour; its analogue subset, Verilog-A, is the usual form of compact device models; HEM plans compact and behavioural models in it (Phase C4).
- **Terms:** —
- **Cite as:** Verilog-AMS 2023

<a id="systemverilog"></a>

### SystemVerilog

- **Standard:** IEEE 1800, *IEEE Standard for SystemVerilog—Unified Hardware Design, Specification, and Verification Language*
- **Edition:** IEEE 1800-2023
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** The hardware description and verification language that contains Verilog; HEM plans digital simulation of subsets of it (Phase C4).
- **Terms:** —
- **Cite as:** IEEE 1800-2023

<a id="ieee-315"></a>

### IEEE 315 (graphic symbols)

- **Standard:** IEEE 315 (ANSI Y32.2), *Graphic Symbols for Electrical and Electronics Diagrams*, with supplement 315A-1986
- **Edition:** IEEE 315-1975, reaffirmed 1993
- **Status:** inactive-reserved (since 2019; no replacement, still the common reference for the North American symbol style)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** The North American graphic symbols for schematic diagrams; HEM plans it as one of the alternate symbol styles (Phase C4).
- **Terms:** —
- **Cite as:** IEEE 315-1975

<a id="iec-60617"></a>

### IEC 60617 (graphical symbols for diagrams)

- **Standard:** IEC 60617, *Graphical symbols for diagrams* (database standard)
- **Edition:** IEC 60617 DB (continuously updated; 2026 release)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** The international graphical symbols for electrical diagrams; HEM plans it as the IEC symbol style for schematics (Phase C4).
- **Terms:** —
- **Cite as:** IEC 60617

<a id="jedec-jesd51"></a>

### JEDEC JESD51 (package thermal measurement)

- **Standard:** JEDEC, *JESD51, Methodology for the Thermal Measurement of Component Packages (Single Semiconductor Device)*, and the JESD51 series
- **Edition:** JESD51 (1995) and the latest edition of each part of the series
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Test environments and figures of merit (junction-to-ambient, junction-to-case, junction-to-board) for component packages, and compact thermal models; HEM plans package models for junction temperatures from them (Phase C5).
- **Terms:** —
- **Cite as:** JEDEC JESD51

<a id="jedec-ddr"></a>

### JEDEC JESD79 (DDR SDRAM)

- **Standard:** JEDEC, *JESD79 series, DDR SDRAM standards* (JESD79-5, *DDR5 SDRAM*, the latest generation)
- **Edition:** JESD79-5D (2025); latest edition of each generation
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Electrical, timing and signal-quality requirements for DDR memory interfaces, including the receiver eye masks; HEM plans memory-channel compliance checks against them (Phase C5).
- **Terms:** —
- **Cite as:** JEDEC JESD79

<a id="cispr-32"></a>

### CISPR 32 (emissions of multimedia equipment)

- **Standard:** IEC CISPR 32, *Electromagnetic compatibility of multimedia equipment—Emission requirements*
- **Edition:** CISPR 32:2015+AMD1:2019 (Edition 2.1)
- **Status:** current; revision in progress (Edition 3.0 at final approval; Edition 2.1 applies until it is published)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Limits and measurement set-ups for conducted and radiated emissions of multimedia equipment; HEM plans EMC pre-compliance results compared with its limit lines (Part C).
- **Terms:** —
- **Cite as:** CISPR 32:2015+AMD1:2019

<a id="fcc-15"></a>

### FCC Part 15 (radio frequency devices)

- **Standard:** United States, Code of Federal Regulations, Title 47, Part 15, *Radio Frequency Devices*
- **Edition:** current as amended (eCFR, checked 2026-12-19)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** US limits on unintentional and intentional radiators, including conducted and radiated emission limits; HEM plans EMC pre-compliance results compared with its limit lines (Part C).
- **Terms:** —
- **Cite as:** 47 CFR Part 15

<a id="iec-61000-4"></a>

### IEC 61000-4 (immunity test techniques)

- **Standard:** IEC 61000-4 series, *Electromagnetic compatibility (EMC)—Part 4: Testing and measurement techniques* (for example 61000-4-2, electrostatic discharge; 61000-4-3, radiated RF field immunity)
- **Edition:** IEC 61000-4-2:2025 (Edition 3); IEC 61000-4-3:2020 (Edition 4); latest edition of each part
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Standard immunity test set-ups and levels (ESD, radiated and conducted RF, fast transients, surges); HEM plans simulated immunity set-ups from them (Part C).
- **Terms:** —
- **Cite as:** IEC 61000-4

<a id="power-electronics"></a>

### Power converter design

- **Standard:** no formal standard. R. W. Erickson and D. Maksimović, *Fundamentals of Power Electronics*, 3rd ed., Springer (2020), doi:10.1007/978-3-030-43881-4
- **Edition:** 3rd edition (2020)
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Steady-state and small-signal analysis and design of switched-mode converters (buck, boost, buck-boost, isolated topologies), their magnetics and control; HEM's power-stage generator uses its design equations (Phase C15).
- **Terms:** —
- **Cite as:** Erickson and Maksimović 2020

<a id="microwave-engineering"></a>

### Microwave circuit design

- **Standard:** no formal standard. D. M. Pozar, *Microwave Engineering*, 4th ed., Wiley (2012)
- **Edition:** 4th edition (2012)
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** Chapters 5 (impedance matching and tuning, including the Bode–Fano criterion) and 8 (microwave filters)
- **Definition:** Impedance matching networks, multi-section transformers and tapers, and filter synthesis from low-pass prototypes; HEM's filter and matching-network generators follow its procedures (Phase C15).
- **Terms:** —
- **Cite as:** Pozar 2012

<a id="klopfenstein-taper"></a>

### Optimum transmission-line taper

- **Standard:** no formal standard. R. W. Klopfenstein, "A transmission line taper of improved design", Proceedings of the IRE 44(1), 31–35 (1956), doi:10.1109/JRPROC.1956.274847
- **Edition:** 1956
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The impedance taper with the lowest reflection in its pass band for a given length; HEM uses it as the reference for optimised tapers (Phase C15).
- **Terms:** —
- **Cite as:** Klopfenstein 1956

<a id="em-inverse-design"></a>

### Electromagnetic inverse design

- **Standard:** no formal standard. C. M. Lalau-Keraly, S. Bhargava, O. D. Miller and E. Yablonovitch, "Adjoint shape optimization applied to electromagnetic design", Optics Express 21(18), 21693–21701 (2013), doi:10.1364/OE.21.021693; S. Molesky, Z. Lin, A. Y. Piggott, W. Jin, J. Vučković and A. W. Rodriguez, "Inverse design in nanophotonics", Nature Photonics 12, 659–670 (2018), doi:10.1038/s41566-018-0246-9
- **Edition:** 2013, 2018
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Gradient-based design of electromagnetic and photonic devices with the adjoint method, which gives the derivative of an objective with respect to every design parameter from two field solves; HEM plans it on its adjoint FDTD (Phases 13 and C15).
- **Terms:** —
- **Cite as:** Lalau-Keraly et al. 2013; Molesky et al. 2018

<a id="metamaterials"></a>

### Metamaterials and metasurfaces

- **Standard:** no formal standard. D. R. Smith, W. J. Padilla, D. C. Vier, S. C. Nemat-Nasser and S. Schultz, "Composite medium with simultaneously negative permeability and permittivity", Phys. Rev. Lett. 84(18), 4184–4187 (2000), doi:10.1103/PhysRevLett.84.4184; N. Yu, P. Genevet, M. A. Kats, F. Aieta, J.-P. Tetienne, F. Capasso and Z. Gaburro, "Light propagation with phase discontinuities: generalized laws of reflection and refraction", Science 334(6054), 333–337 (2011), doi:10.1126/science.1210713
- **Edition:** 2000, 2011
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Structured materials whose sub-wavelength cells give effective properties not found in their constituents, and thin layers of such cells that shape a wave's phase; HEM plans generators for both (Phase C15).
- **Terms:** —
- **Cite as:** Smith et al. 2000; Yu et al. 2011

<a id="frequency-selective-surfaces"></a>

### Frequency-selective surfaces

- **Standard:** no formal standard. B. A. Munk, *Frequency Selective Surfaces: Theory and Design*, Wiley (2000), doi:10.1002/0471723770
- **Edition:** 2000
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Periodic arrays of conducting elements or apertures that pass or reflect bands of frequencies; HEM plans their generation and unit-cell analysis (Phase C15).
- **Terms:** —
- **Cite as:** Munk 2000

<a id="ebg"></a>

### Electromagnetic band-gap surfaces

- **Standard:** no formal standard. D. Sievenpiper, L. Zhang, R. F. J. Broas, N. G. Alexópolous and E. Yablonovitch, "High-impedance electromagnetic surfaces with a forbidden frequency band", IEEE Transactions on Microwave Theory and Techniques 47(11), 2059–2074 (1999), doi:10.1109/22.798001
- **Edition:** 1999
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Periodic textured surfaces (the mushroom structure) with a band of frequencies in which surface waves do not propagate, used to isolate antennas and suppress noise between planes; HEM plans their generation (Phase C15).
- **Terms:** —
- **Cite as:** Sievenpiper et al. 1999

<a id="aperiodic-arrays"></a>

### Random and aperiodic antenna arrays

- **Standard:** no formal standard. Y. T. Lo, "A mathematical theory of antenna arrays with randomly spaced elements", IEEE Transactions on Antennas and Propagation 12(3), 257–268 (1964), doi:10.1109/TAP.1964.1138220; V. Pierro, V. Galdi, G. Castaldi, I. M. Pinto and L. B. Felsen, "Radiation properties of planar antenna arrays based on certain categories of aperiodic tilings", IEEE Transactions on Antennas and Propagation 53(2), 635–644 (2005)
- **Edition:** 1964, 2005
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Arrays whose elements are not on a periodic lattice, which avoid the grating lobes of periodic arrays at large element spacing at the cost of a raised average side-lobe level; HEM plans their generation (Phase C15).
- **Terms:** —
- **Cite as:** Lo 1964; Pierro et al. 2005

## Integrated circuits and multiscale device simulation

Planned uses in Phase C5d of PLAN.md; HEM does not implement these yet.

<a id="vhdl"></a>

### VHDL

- **Standard:** IEEE 1076, *IEEE Standard for VHDL Language Reference Manual* (also IEC 61691-1-1:2023)
- **Edition:** IEEE 1076-2019
- **Status:** revision in progress (IEEE P1076, PAR approved 2026-03-26; the 2019 edition applies)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The VHSIC hardware description language for describing, simulating and synthesising digital hardware; HEM plans an editor, simulation and synthesis for it (Phase C5d).
- **Terms:** —
- **Cite as:** IEEE 1076-2019

<a id="verilog"></a>

### Verilog

- **Standard:** IEEE 1364, *IEEE Standard for Verilog Hardware Description Language*
- **Edition:** IEEE 1364-2005
- **Status:** superseded (merged into IEEE 1800 from IEEE 1800-2009; IEEE 1800-2023 is the current text)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The hardware description language that IEEE 1800 SystemVerilog now contains; HEM reads designs written to it through its IEEE 1800 support (Phase C5d).
- **Terms:** —
- **Cite as:** IEEE 1364-2005

<a id="upf"></a>

### Power intent (UPF)

- **Standard:** IEEE 1801, *IEEE Standard for Design and Verification of Low-Power, Energy-Aware Electronic Systems* (the Unified Power Format)
- **Edition:** IEEE 1801-2024
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** A format for the power intent of a design: power domains, supply networks, isolation, retention and level shifting; HEM plans to read, write and check it through the chip flow (Phase C5d).
- **Terms:** —
- **Cite as:** IEEE 1801-2024

<a id="ip-xact"></a>

### IP-XACT

- **Standard:** IEEE 1685, *IEEE Standard for IP-XACT, Standard Structure for Packaging, Integrating, and Reusing IP within Tool Flows* (also IEC 62014-4:2025)
- **Edition:** IEEE 1685-2022
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** XML descriptions of intellectual-property blocks for integration: components, bus interfaces, address maps and registers; HEM plans to read and write them (Phase C5d).
- **Terms:** —
- **Cite as:** IEEE 1685-2022

<a id="sdf"></a>

### Standard Delay Format

- **Standard:** IEEE 1497, *IEEE Standard for Standard Delay Format (SDF) for the Electronic Design Process*; adopted as IEC/IEEE 61523-3:2004
- **Edition:** IEEE 1497-2001 (as IEC/IEEE 61523-3:2004)
- **Status:** inactive-reserved under its own number (2021-03-25); the dual-logo IEC/IEEE 61523-3 is active
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** A text format for the delays and timing checks of a netlist, used to back-annotate logic simulation and timing analysis; HEM plans to read and write it (Phase C5d).
- **Terms:** —
- **Cite as:** IEEE 1497

<a id="spef"></a>

### Delay and power calculation, parasitic exchange

- **Standard:** IEEE 1481, *IEEE Standard for Integrated Circuit (IC) Open Library Architecture (OLA)* (contains the Standard Parasitic Exchange Format); also IEC 61523-1:2023
- **Edition:** IEEE 1481-2019
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** A library architecture for delay and power calculation, and the text format for a chip's extracted resistances, capacitances and inductances; HEM plans parasitic output in it (Phase C5d).
- **Terms:** —
- **Cite as:** IEEE 1481-2019

<a id="jtag"></a>

### Boundary scan (test access port)

- **Standard:** IEEE 1149.1, *IEEE Standard for Test Access Port and Boundary-Scan Architecture*
- **Edition:** IEEE 1149.1-2013
- **Status:** inactive-reserved (2024-03-21); no newer edition published, so the 2013 edition applies
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The test access port, its controller and the boundary-scan register for testing chips and their board connections; HEM plans boundary-scan insertion and description (Phase C5d).
- **Terms:** —
- **Cite as:** IEEE 1149.1-2013

<a id="ieee-1500"></a>

### Embedded core test

- **Standard:** IEEE 1500, *IEEE Standard Testability Method for Embedded Core-based Integrated Circuits*
- **Edition:** IEEE 1500-2022
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Test wrappers and a core test language for testing embedded cores inside a system on chip; HEM plans core wrapper insertion (Phase C5d).
- **Terms:** —
- **Cite as:** IEEE 1500-2022

<a id="ijtag"></a>

### Embedded instrument access (IJTAG)

- **Standard:** IEEE 1687, *IEEE Standard for Access and Control of Instrumentation Embedded within a Semiconductor Device*
- **Edition:** IEEE 1687-2014
- **Status:** inactive-reserved (2025-03-27); revision in progress (IEEE P1687), so the 2014 edition applies
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** A network and description languages for reaching on-chip instruments through a test access port; HEM plans instrument networks and their descriptions (Phase C5d).
- **Terms:** —
- **Cite as:** IEEE 1687-2014

<a id="oasis"></a>

### OASIS mask layout format

- **Standard:** SEMI P39, *Specification for OASIS®—Open Artwork System Interchange Standard*
- **Edition:** SEMI P39-0416
- **Status:** current (a revision was proposed in 2024; P39-0416 applies)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** A compact binary format for hierarchical integrated-circuit mask layout; HEM plans to read and write it (Phase C5d).
- **Terms:** —
- **Cite as:** SEMI P39-0416

<a id="ucie"></a>

### UCIe (chiplet interconnect)

- **Standard:** UCIe Consortium, *Universal Chiplet Interconnect Express (UCIe) Specification*
- **Edition:** version 4.0 (2026-11)
- **Status:** current (published specification of an industry consortium, available on request)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** A die-to-die interconnect for chiplets in one package: physical layer, protocols, bump maps and management; HEM plans die-to-die interfaces checked against it (Phase C5d).
- **Terms:** —
- **Cite as:** UCIe 4.0

<a id="ieee-2401"></a>

### Chip, package and board co-design format

- **Standard:** IEEE 2401, *IEEE Standard Format for LSI-Package-Board Interoperable Design* (also IEC 63055:2023)
- **Edition:** IEEE 2401-2019
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** A common format for the netlist, components, rules and geometry of a chip, its package and its board, for co-design across them; HEM plans to read and write it (Phase C5d).
- **Terms:** —
- **Cite as:** IEEE 2401-2019

<a id="jedec-jep122"></a>

### JEDEC JEP122 (semiconductor failure mechanisms)

- **Standard:** JEDEC, *JEP122, Failure Mechanisms and Models for Semiconductor Devices*
- **Edition:** JEP122H (2016)
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Failure mechanisms of chips (electromigration, stress migration, dielectric breakdown, bias-temperature instability, hot carriers and others) with their models and acceleration factors; HEM plans reliability and aging signoff on them (Phase C5d).
- **Terms:** —
- **Cite as:** JEDEC JEP122H

<a id="irds"></a>

### IRDS (device roadmap)

- **Standard:** IEEE, *International Roadmap for Devices and Systems (IRDS)*, More Moore chapter
- **Edition:** 2024 Edition
- **Status:** no formal standard (roadmap published by IEEE)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Projected logic and memory device parameters (dimensions, supply voltages, currents) for future technology generations; HEM plans its device sets as short-channel simulation benchmarks (Phase C5d).
- **Terms:** —
- **Cite as:** IRDS 2024

<a id="iscas-85"></a>

### ISCAS-85 benchmark circuits

- **Standard:** no formal standard. F. Brglez and H. Fujiwara, "A neutral netlist of 10 combinational benchmark circuits and a target translator in Fortran", *Proc. IEEE Int. Symp. Circuits and Systems* (1985)
- **Edition:** 1985
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Ten published combinational circuits used to compare logic simulation, test-pattern generation and fault coverage; HEM plans to validate its test flow on them (Phase C5d).
- **Terms:** —
- **Cite as:** Brglez and Fujiwara 1985

<a id="dft"></a>

### Density functional theory

- **Standard:** no formal standard. P. Hohenberg and W. Kohn, "Inhomogeneous electron gas", *Phys. Rev.* 136, B864 (1964), doi:10.1103/PhysRev.136.B864; W. Kohn and L. J. Sham, "Self-consistent equations including exchange and correlation effects", *Phys. Rev.* 140, A1133 (1965), doi:10.1103/PhysRev.140.A1133; W. Kohn, "Nobel Lecture: Electronic structure of matter—wave functions and density functionals", *Rev. Mod. Phys.* 71, 1253 (1999), doi:10.1103/RevModPhys.71.1253 (the exponential cost of exact many-electron wave functions); K. Lejaeghere et al., "Reproducibility in density functional theory calculations of solids", *Science* 351, aad3000 (2016), doi:10.1126/science.aad3000 (the Δ gauge)
- **Edition:** as cited
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Ground-state electronic structure from the electron density through the Kohn–Sham equations; HEM plans it for small systems (Phase 8e) and as level 1 of its multiscale chip simulation (Phase C5d), checked with the Δ gauge.
- **Terms:** —
- **Cite as:** Hohenberg and Kohn 1964; Kohn and Sham 1965

<a id="tight-binding"></a>

### Tight-binding band structure

- **Standard:** no formal standard. J. C. Slater and G. F. Koster, "Simplified LCAO method for the periodic potential problem", *Phys. Rev.* 94, 1498 (1954), doi:10.1103/PhysRev.94.1498; P. Vogl, H. P. Hjalmarson and J. D. Dow, "A semi-empirical tight-binding theory of the electronic structure of semiconductors", *J. Phys. Chem. Solids* 44, 365 (1983), doi:10.1016/0022-3697(83)90064-1 (the sp3s\* parameters)
- **Edition:** as cited
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Band structures from a few atomic orbitals per atom with fitted hopping parameters; HEM plans it for atomistic device transport (Phases 8e and C5d).
- **Terms:** —
- **Cite as:** Slater and Koster 1954

<a id="negf"></a>

### Non-equilibrium Green's functions and ballistic conductance

- **Standard:** no formal standard. S. Datta, *Quantum Transport: Atom to Transistor*, Cambridge University Press (2005), doi:10.1017/CBO9781139164313; B. J. van Wees et al., "Quantized conductance of point contacts in a two-dimensional electron gas", *Phys. Rev. Lett.* 60, 848 (1988), doi:10.1103/PhysRevLett.60.848
- **Edition:** as cited
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Quantum transport through a device between contacts from its Green's functions and self-energies; a perfect channel conducts 2e²/h per mode (Landauer); HEM plans it for single devices (Phase C5d).
- **Terms:** —
- **Cite as:** Datta 2005

<a id="ballistic-mosfet"></a>

### Ballistic MOSFET limit

- **Standard:** no formal standard. K. Natori, "Ballistic metal-oxide-semiconductor field effect transistor", *J. Appl. Phys.* 76, 4879 (1994), doi:10.1063/1.357263; M. Lundstrom, "Elementary scattering theory of the Si MOSFET", *IEEE Electron Device Lett.* 18(7), 361 (1997), doi:10.1109/55.596937
- **Edition:** as cited
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The drain current of a transistor with no scattering in its channel, and how scattering reduces it; HEM plans it as a validation case for its device levels (Phase C5d).
- **Terms:** —
- **Cite as:** Natori 1994; Lundstrom 1997

<a id="stillinger-weber"></a>

### Stillinger–Weber potential

- **Standard:** no formal standard. F. H. Stillinger and T. A. Weber, "Computer simulation of local order in condensed phases of silicon", *Phys. Rev. B* 31, 5262 (1985), doi:10.1103/PhysRevB.31.5262
- **Edition:** 1985
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** A two- and three-body interatomic potential for silicon; HEM plans it for molecular dynamics of silicon processing and its validation (Phases 8e and C5d).
- **Terms:** —
- **Cite as:** Stillinger and Weber 1985

<a id="kinetic-monte-carlo"></a>

### Kinetic Monte Carlo

- **Standard:** no formal standard. A. B. Bortz, M. H. Kalos and J. L. Lebowitz, "A new algorithm for Monte Carlo simulation of Ising spin systems", *J. Comput. Phys.* 17, 10 (1975), doi:10.1016/0021-9991(75)90060-1
- **Edition:** 1975
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Rejection-free simulation of rare atomic events chosen in proportion to their rates, with the clock advanced by the total rate; HEM plans it for growth, diffusion and etch at atomic scale (Phase C5d).
- **Terms:** —
- **Cite as:** Bortz, Kalos and Lebowitz 1975

<a id="deal-grove"></a>

### Deal–Grove oxidation

- **Standard:** no formal standard. B. E. Deal and A. S. Grove, "General relationship for the thermal oxidation of silicon", *J. Appl. Phys.* 36, 3770 (1965), doi:10.1063/1.1713945
- **Edition:** 1965
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The linear–parabolic law for the growth of thermal silicon dioxide; HEM plans it as an oxidation model and validation case (Phase C5d).
- **Terms:** —
- **Cite as:** Deal and Grove 1965

<a id="scharfetter-gummel"></a>

### Scharfetter–Gummel discretisation

- **Standard:** no formal standard. D. L. Scharfetter and H. K. Gummel, "Large-signal analysis of a silicon Read diode oscillator", *IEEE Trans. Electron Devices* 16(1), 64 (1969), doi:10.1109/T-ED.1969.16566
- **Edition:** 1969
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The exponentially fitted discretisation of the drift–diffusion current that keeps carrier densities positive; HEM plans its device solver on it (Phases 8b and C5d).
- **Terms:** —
- **Cite as:** Scharfetter and Gummel 1969

<a id="semiconductor-devices"></a>

### Semiconductor device physics

- **Standard:** no formal standard. S. M. Sze, Yiming Li and Kwok K. Ng, *Physics of Semiconductor Devices*, 4th ed., Wiley (2021)
- **Edition:** 4th ed. (2021)
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The standard analytic results for diodes, MOS capacitors and transistors used as device validation references (Phase C5d).
- **Terms:** —
- **Cite as:** Sze, Li and Ng 2021

<a id="silicon-gap"></a>

### Silicon band gap

- **Standard:** no formal standard. W. Bludau, A. Onton and W. Heinke, "Temperature dependence of the band gap of silicon", *J. Appl. Phys.* 45, 1846 (1974), doi:10.1063/1.1663501
- **Edition:** 1974
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The measured indirect band gap of silicon over temperature, 1.170 eV at 0 K; HEM plans it as an ab-initio validation reference (Phase C5d).
- **Terms:** —
- **Cite as:** Bludau et al. 1974

<a id="hopkins-imaging"></a>

### Partially coherent imaging

- **Standard:** no formal standard. Harold H. Hopkins, "On the diffraction theory of optical images", *Proc. R. Soc. Lond. A* 217, 408 (1953), doi:10.1098/rspa.1953.0071
- **Edition:** 1953
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Image formation under partially coherent illumination through the transmission cross-coefficients; HEM plans lithography simulation on it (Phase C5d).
- **Terms:** —
- **Cite as:** Hopkins 1953

<a id="black-electromigration"></a>

### Black's equation (electromigration)

- **Standard:** no formal standard. J. R. Black, "Electromigration—A brief survey and some recent results", *IEEE Trans. Electron Devices* 16(4), 338 (1969), doi:10.1109/T-ED.1969.16754
- **Edition:** 1969
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Median time to failure of a conductor from electromigration as a power of current density and an Arrhenius factor of temperature; HEM plans electromigration signoff on it (Phase C5d).
- **Terms:** —
- **Cite as:** Black 1969

<a id="quantum-simulation"></a>

### Simulating physics with quantum computers

- **Standard:** no formal standard. R. P. Feynman, "Simulating physics with computers", *Int. J. Theor. Phys.* 21, 467 (1982), doi:10.1007/BF02650179
- **Edition:** 1982
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The proposal that quantum systems are simulated efficiently by computers built from quantum parts; HEM plans an optional, networked quantum-computer backend for selected calculations (Phases C5d and 15).
- **Terms:** —
- **Cite as:** Feynman 1982

<a id="mos-matching"></a>

### Transistor matching

- **Standard:** no formal standard. M. J. M. Pelgrom, A. C. J. Duinmaijer and A. P. G. Welbers, "Matching properties of MOS transistors", IEEE Journal of Solid-State Circuits 24(5), 1433–1440 (1989), doi:10.1109/JSSC.1989.572629
- **Edition:** 1989
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The mismatch between nominally identical transistors falls with the square root of their area; HEM checks generated analogue cells against it (Phase C15).
- **Terms:** —
- **Cite as:** Pelgrom et al. 1989

## Cross-domain design, systems and lifecycle

<a id="model-reduction"></a>

### Projection-based model reduction

- **Standard:** no formal standard. P. Benner, S. Gugercin and K. Willcox, "A survey of projection-based model reduction methods for parametric dynamical systems", SIAM Review 57(4), 483–531 (2015), doi:10.1137/130932715
- **Edition:** 2015
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Small models projected from large simulations that stay accurate over a range of parameters, with error estimates; HEM plans reduced models with stated error bounds (Phase 13b).
- **Terms:** —
- **Cite as:** Benner et al. 2015

<a id="fmi"></a>

### Functional Mock-up Interface

- **Standard:** Modelica Association Project FMI, *Functional Mock-up Interface for Model Exchange, Co-Simulation and Scheduled Execution*
- **Edition:** FMI 3.0.2 (2024-11-27)
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** An open standard for exchanging dynamic models as packaged units with a C interface and a model description, for model exchange, co-simulation and scheduled execution; HEM plans import and export (Phase 13b).
- **Terms:** —
- **Cite as:** FMI 3.0.2

<a id="modelica"></a>

### Modelica language

- **Standard:** Modelica Association, *Modelica Language Specification*
- **Edition:** Version 3.7 (2026-05)
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** An open, equation-based, object-oriented language for modelling physical and control systems; HEM plans to read system models written in it (Phase 13b).
- **Terms:** —
- **Cite as:** Modelica 3.7

<a id="iso-14040"></a>

### Life cycle assessment: principles and framework

- **Standard:** ISO 14040, *Environmental management—Life cycle assessment—Principles and framework*
- **Edition:** ISO 14040:2006 (Edition 2) with Amd 1:2020
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The phases of a life-cycle assessment (goal and scope, inventory analysis, impact assessment, interpretation) and their principles; HEM's lifecycle studies follow it (Phase 13b).
- **Terms:** —
- **Cite as:** ISO 14040:2006

<a id="iso-14044"></a>

### Life cycle assessment: requirements and guidelines

- **Standard:** ISO 14044, *Environmental management—Life cycle assessment—Requirements and guidelines*
- **Edition:** ISO 14044:2006 (Edition 1) with Amd 1:2017 and Amd 2:2020
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The requirements of each life-cycle assessment phase: functional unit, system boundary, data quality, allocation, impact categories, critical review; HEM records these for every lifecycle study (Phase 13b).
- **Terms:** —
- **Cite as:** ISO 14044:2006

<a id="digital-twin"></a>

### Digital twins

- **Standard:** ISO/IEC 30173, *Digital twin—Concepts and terminology*; ISO 23247-1, *Automation systems and integration—Digital twin framework for manufacturing—Part 1: Overview and general principles*
- **Edition:** ISO/IEC 30173:2023 (Edition 1); ISO 23247-1:2021 (Edition 1)
- **Status:** current
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** A digital model of a real thing kept in step with it by measured data; the terms and, for manufacturing, the reference framework; HEM's digital twins use these terms (Phase 13b).
- **Terms:** —
- **Cite as:** ISO/IEC 30173:2023; ISO 23247-1:2021

<a id="fatigue-damage"></a>

### Cumulative fatigue damage

- **Standard:** no formal standard. M. A. Miner, "Cumulative damage in fatigue", Journal of Applied Mechanics 12(3), A159–A164 (1945)
- **Edition:** 1945
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The linear damage rule: a part fails when the sum over load levels of cycles applied divided by cycles to failure reaches one; HEM's fatigue estimates use it (Phase 13b).
- **Terms:** —
- **Cite as:** Miner 1945

<a id="heat-transfer-textbook"></a>

### Heat transfer fundamentals

- **Standard:** no formal standard. T. L. Bergman, A. S. Lavine, F. P. Incropera and D. P. DeWitt, *Fundamentals of Heat and Mass Transfer*, 8th ed., Wiley (2017)
- **Edition:** 8th edition (2017)
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** Chapter 3 (extended surfaces: fin solutions and efficiency)
- **Definition:** Analytic conduction and convection results, including the temperature and heat rate of fins; HEM checks its heat-sink generator against them (Phase C15).
- **Terms:** —
- **Cite as:** Bergman et al. 2017

<a id="ducts-and-mufflers"></a>

### Duct acoustics and mufflers

- **Standard:** no formal standard. M. L. Munjal, *Acoustics of Ducts and Mufflers*, 2nd ed., Wiley (2014)
- **Edition:** 2nd edition (2014)
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Plane-wave theory of ducts, expansion chambers, resonators and perforated elements, with transmission loss; HEM checks its muffler and absorber generators against it (Phase C15).
- **Terms:** —
- **Cite as:** Munjal 2014

<a id="compliant-mechanisms"></a>

### Compliant mechanism design

- **Standard:** no formal standard. O. Sigmund, "On the design of compliant mechanisms using topology optimization", Mechanics of Structures and Machines 25(4), 493–524 (1997), doi:10.1080/08905459708945415
- **Edition:** 1997
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Mechanisms that move by elastic deformation instead of joints, designed by topology optimisation, with the force-inverter benchmark; HEM uses that benchmark (Phase C15).
- **Terms:** —
- **Cite as:** Sigmund 1997

<a id="crash-structures"></a>

### Crushing of thin-walled tubes

- **Standard:** no formal standard. T. Wierzbicki and W. Abramowicz, "On the crushing mechanics of thin-walled structures", Journal of Applied Mechanics 50(4a), 727–734 (1983), doi:10.1115/1.3167137
- **Edition:** 1983
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** The mean crushing force of thin-walled tubes from a folding mechanism; HEM checks its crash-structure generator against it (Phase C15).
- **Terms:** —
- **Cite as:** Wierzbicki and Abramowicz 1983

<a id="reaction-engineering"></a>

### Chemical reaction engineering

- **Standard:** no formal standard. O. Levenspiel, *Chemical Reaction Engineering*, 3rd ed., Wiley (1999)
- **Edition:** 3rd edition (1999)
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-20
- **Clause:** —
- **Definition:** Ideal reactors (batch, plug flow, mixed flow), conversion and residence time; HEM checks its reactor generators against the analytic results (Phase C15).
- **Terms:** —
- **Cite as:** Levenspiel 1999

## Release, requirements, identity and integration

Planned uses in Phases 13, C14b and C14c of PLAN.md; HEM does not implement these yet.

<a id="iso-3534-3"></a>

### Design of experiments vocabulary

- **Standard:** ISO 3534-3, *Statistics—Vocabulary and symbols—Part 3: Design of experiments*
- **Edition:** ISO 3534-3:2013 (Edition 3); confirmed 2024
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Terms for designed experiments: factors, levels, factorial and fractional factorial designs, response surfaces; HEM plans its design-of-experiments tools to use them (Phase 13).
- **Terms:** —
- **Cite as:** ISO 3534-3:2013

<a id="iso-10007"></a>

### Configuration management (ISO)

- **Standard:** ISO 10007, *Quality management—Guidelines for configuration management*
- **Edition:** ISO 10007:2017 (Edition 3); confirmed 2023
- **Status:** current; revision in progress (ISO/WD 10007, Edition 4; the 2017 edition applies until it is published)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Identifying, controlling, recording and auditing the configuration of a product through its life; HEM plans release and change management to follow it (Phase C14b).
- **Terms:** —
- **Cite as:** ISO 10007:2017

<a id="eia-649"></a>

### Configuration management (SAE)

- **Standard:** SAE EIA-649, *Configuration Management Standard*
- **Edition:** EIA-649C (2019)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** The consensus principles of configuration management (planning, identification, change control, status accounting, verification); HEM plans release and change workflows to follow it (Phase C14b).
- **Terms:** —
- **Cite as:** SAE EIA-649C

<a id="reqif"></a>

### Requirements Interchange Format (ReqIF)

- **Standard:** Object Management Group, *Requirements Interchange Format (ReqIF)*
- **Edition:** version 1.2 (formal/16-07-01, 2016)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** An XML format for exchanging requirements, their attributes and relations between tools; HEM plans requirements import and export through it (Phase C14b).
- **Terms:** —
- **Cite as:** ReqIF 1.2

<a id="saml"></a>

### SAML 2.0

- **Standard:** OASIS, *Security Assertion Markup Language (SAML) V2.0*
- **Edition:** OASIS Standard (2005) with Approved Errata 05 (2012)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** An XML framework for single sign-on, in which an identity provider sends signed assertions about a user to a service; HEM plans it for single sign-on (Phase C14c).
- **Terms:** —
- **Cite as:** SAML 2.0

<a id="oidc"></a>

### OpenID Connect

- **Standard:** OpenID Foundation, *OpenID Connect Core 1.0* (also published as ISO/IEC 26131:2024 and ITU-T X.1285)
- **Edition:** Core 1.0 incorporating errata set 2 (2023); ISO/IEC 26131:2024
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** An identity layer on OAuth 2.0 in which a provider issues signed ID tokens about the signed-in user; HEM plans it for single sign-on (Phase C14c).
- **Terms:** —
- **Cite as:** OpenID Connect Core 1.0

<a id="scim"></a>

### SCIM 2.0

- **Standard:** IETF RFC 7643, *System for Cross-domain Identity Management: Core Schema*, and RFC 7644, *System for Cross-domain Identity Management: Protocol*
- **Edition:** RFC 7643 and RFC 7644 (2015), as updated by later RFCs
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A REST protocol and schema for creating, updating and removing user accounts and groups across systems; HEM plans it for user provisioning (Phase C14c).
- **Terms:** —
- **Cite as:** RFC 7643, RFC 7644

<a id="oauth2"></a>

### OAuth 2.0

- **Standard:** IETF RFC 6749, *The OAuth 2.0 Authorization Framework*
- **Edition:** RFC 6749 (2012), as updated by later RFCs
- **Status:** current; revision in progress (OAuth 2.1, draft-ietf-oauth-v2-1; RFC 6749 applies until it is published)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Delegated authorisation in which a client gets a scoped access token instead of a user's password; HEM plans it for its web API (Phase C14c).
- **Terms:** —
- **Cite as:** RFC 6749

<a id="openapi"></a>

### OpenAPI Specification

- **Standard:** OpenAPI Initiative, *OpenAPI Specification*
- **Edition:** version 3.2.0 (2025)
- **Status:** no formal standard (open specification)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A machine-readable description of HTTP APIs: paths, operations, parameters, schemas and security; HEM plans its web API description to be generated in it (Phase C14c).
- **Terms:** —
- **Cite as:** OpenAPI 3.2

<a id="oslc"></a>

### OSLC Core

- **Standard:** OASIS, *OSLC Core Version 3.0* (Open Services for Lifecycle Collaboration)
- **Edition:** OASIS Standard (2021)
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Linked-data conventions for connecting engineering lifecycle tools (requirements, change, quality, configuration); HEM plans integration connectors to use it where the other side supports it (Phase C14c).
- **Terms:** —
- **Cite as:** OSLC Core 3.0

<a id="iso-27001"></a>

### Information security management

- **Standard:** ISO/IEC 27001, *Information security, cybersecurity and privacy protection—Information security management systems—Requirements*
- **Edition:** ISO/IEC 27001:2022 (Edition 3) with Amendment 1:2024
- **Status:** current
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** Requirements for an information security management system; HEM plans the security of its sharing and hosting features to be managed per it (Phase C14c).
- **Terms:** —
- **Cite as:** ISO/IEC 27001:2022

<a id="nsga-ii"></a>

### NSGA-II multi-objective optimisation

- **Standard:** no formal standard. K. Deb, A. Pratap, S. Agarwal and T. Meyarivan, "A fast and elitist multiobjective genetic algorithm: NSGA-II", *IEEE Transactions on Evolutionary Computation* 6(2), 182–197 (2002), doi:10.1109/4235.996017
- **Edition:** 2002
- **Status:** no formal standard (published work)
- **Last checked:** 2026-12-19
- **Clause:** —
- **Definition:** A genetic algorithm that ranks candidates by non-dominated sorting and crowding distance to approximate a Pareto front; HEM plans multi-objective optimisation of this class (Phase 13).
- **Terms:** —
- **Cite as:** Deb et al. 2002
