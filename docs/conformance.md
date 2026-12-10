# Conformance audit

This table compares HEM's shipped features with the current edition of the standard or specification each one relies on. "Follows" means the implementation was checked against the published rules or definitions as far as the public parts of the document allow. It is not a certification. Where the full text is paywalled, the table says what was checked. No standard text is reproduced here; the links go to the publishers' pages.

Audit date: December 2026. Status values: **follows**, **gap**, **not applicable**.

| Feature | Standard and edition | Status | Fix PR |
|---|---|---|---|
| S-parameter export (`.sNp`) | [IBIS Open Forum Touchstone 2.1](https://ibis.org/touchstone_ver2.1/) (January 2024; the latest) | gap: version 1 output, mixed port impedances refused. Fixed: version 2 keywords (`[Version] 2.0`, `[Number of Ports]`, `[Two-Port Data Order] 21_12`, `[Number of Frequencies]`, `[Reference]`, `[Network Data]`, `[End]`), increasing frequencies | #131 |
| Far field / RCS (`rcs_m2`, `rcs_dbsm`) | [IEEE Std 145-2025](https://standards.ieee.org/ieee/145/7742/) (antenna terms), [IEEE Std 211-2018](https://standards.ieee.org/ieee/211/6669) (propagation terms) | follows: bistatic RCS is the far-field limit of 4 pi r^2 \|Es\|^2 / \|Ei\|^2 in m^2, and dBsm is 10 log10(sigma / 1 m^2). Gap: no directivity, gain or radiation-intensity output for antennas | open: needs a far-field pattern feature (normalised to the accepted or radiated power) |
| CPML reflection (`val_cpml`) and absorber (`val_absorber`) | [IEC/IEEE 62704-1:2026](https://webstore.iec.ch/en/publication/34411) (FDTD for SAR, code verification) | partial: CPML reflection is measured against a large reference domain at face, edge and corner probes and must be below -60 dB, and the Dallenbach layer is checked against the analytic reflection. The standard's exact absorbing-boundary test set-up and pass criteria were not checked against the full text, which is paywalled | open: needs the 2026 text for the prescribed set-up |
| PIC: Child-Langmuir current | Child (1911), Langmuir (1913): J = (4 eps0 / 9) sqrt(2 e / m) V^1.5 / d^2 | follows: `tests/gpu/test_pic_backends.c` (CPU and GPU), within 10 % | none needed |
| PIC: two-stream instability | cold-fluid dispersion relation (Birdsall & Langdon, *Plasma Physics via Computer Simulation*, 1991): growth wp / (2 sqrt 2) | gap: no check. Added: eigenmode load, growth rate within 3 % | #136 |
| Physical constants | [CODATA 2022](https://physics.nist.gov/cuu/Constants/) (NIST, 2024); [SI Brochure, 9th edition](https://www.bipm.org/en/publications/si-brochure) (2019) | gap: mu0, me, mp and u were CODATA 2018 values. Fixed. c, e and h are exact | #133 |
| Photon detectors | ISO 80000-7:2019 (light and radiation) | follows: spectral radiant energy per area in J/(m^2 Hz), radiant energy per hertz in J/Hz, photon number per hertz = energy / (h nu) with exact h | none needed |
| Unit display (`si_units.c`) | SI Brochure, 9th edition (2019); ISO 80000-1:2022 | follows: a space between number and unit, prefixes from a to E, the micro sign for µ, no prefix on zero. dB, dBsm and dBi are logarithmic levels outside the SI (ISO 80000-3) | none needed |
| VTK ImageData (`.vti`) | [VTK XML file formats](https://docs.vtk.org/en/latest/design_documents/VTKFileFormats.html) (VTK 9 documentation) | follows: `VTKFile type="ImageData" version="1.0"`, `header_type="UInt64"`, raw appended data after `_` with a UInt64 byte count per block, and offsets that match. `byte_order` is written as LittleEndian, which matches every supported target | none needed |
| WAV export | Microsoft RIFF/WAVE (Multimedia Programming Interface and Data Specifications 1.0, 1991; WAVE_FORMAT_EXTENSIBLE) | gap: float files had no `cbSize` or `fact` chunk, and more than two channels did not use WAVE_FORMAT_EXTENSIBLE. Fixed. 16-bit PCM was already correct | #132 |
| CSV export | [RFC 4180](https://www.rfc-editor.org/rfc/rfc4180) (2005, informational) | follows, except that lines end in LF where the RFC lists CRLF (common readers accept both). Cells holding a comma, quote or line break are quoted, and formula-like cells are guarded | none needed |
| PNG export | [PNG, W3C Recommendation, 3rd edition](https://www.w3.org/TR/png-3/) (2025); ISO/IEC 15948:2004 | follows: written by stb_image_write (8-bit RGBA, zlib, CRC), no colour-space chunks | none needed |
| Water and steam | [IAPWS R7-97(2012)](https://iapws.org/release) (IF97) | partial: regions 1, 2 and 4 follow the release. Gap: region 3 (near-critical), region 5 (above 1073.15 K) and the backward equations (supplementary releases SR2-01 to SR5-05) are missing, and inputs there are refused with a message. The code comment cites the 2007 revision; the region 1, 2 and 4 equations are unchanged in 2012 | open: a larger feature |
| Water reference EOS | IAPWS-95 (R6-95(2018)) | gap: not implemented (IF97 only) | open: a larger feature |
| Ice sublimation pressure | IAPWS R14-08(2011) | follows: 50 K to 273.16 K, NaN outside | none needed |
| Psychrometrics | ASHRAE Handbook, Fundamentals 2025, chapter 1 | partial: the equations follow the 2017 edition's chapter 1 (saturation over water from IF97, over ice from R14-08). The 2025 edition was not checked (paywalled) | open: needs the 2025 text |
| Room acoustics bands | IEC 61260-1:2014, ISO 266:1997, ISO 3382-1:2009 | owned by the validation stack (another work stream) | open: validation stack |

## How to keep this current

When a feature that writes a file format or uses a defined quantity changes, update its row. When a new edition of a listed standard appears, re-check the row and record the edition. Fixes go in their own pull requests, and the last column names them.
