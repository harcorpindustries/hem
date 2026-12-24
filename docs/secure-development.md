# Secure development

This page maps how HEM is built and released to the practices of the NIST Secure Software
Development Framework (SSDF ([NIST SP 800-218 (SSDF 1.1)](standards.md#ssdf))), NIST SP 800-218 version 1.1 (February 2022). HEM follows the
procedure of SSDF 1.1; nobody certifies against it, and HEM claims no certification. The
draft SP 800-218 Rev. 1 (SSDF 1.2, December 2025) is tracked, not adopted, until it is
final.

Supply-chain integrity for the release files follows the SLSA v1.2 Build track, and the
repository is scored weekly by the OpenSSF Scorecard. How to report a vulnerability is in
[SECURITY.md](../SECURITY.md).

## Practices

The practice IDs are SSDF's; the descriptions are ours.

| SSDF practice | What HEM does | Where |
| --- | --- | --- |
| PO.1 Security requirements | The MCP ([MCP 2026-07-28](standards.md#mcp)) server's safety limits, the HTTP transport's loopback-only binding, Origin check and token, and the scene-file parsing rules are written requirements | [docs/mcp.md](mcp.md), [docs/scene-format.md](scene-format.md) |
| PO.2 Roles and responsibilities | Code owners review every change to `main` | `.github/CODEOWNERS` |
| PO.3 Supporting toolchains | Every build and test runs on GitHub-hosted runners from pinned workflows, except the real-GPU workflow, which runs on the project's own machine from main only, in a runner group limited to that workflow, as an unprivileged user and without secrets ([gpu-runner.md](gpu-runner.md)); actions are pinned by commit SHA, and the Python tools CI installs are pinned to exact versions with the SHA-256 of every file (`pip install --require-hashes`); Dependabot keeps both current | `.github/workflows/`, `.github/requirements/`, `.github/dependabot.yml` |
| PO.4 Security checks | CI gates on compiler warnings as errors (gcc, clang, MSVC), sanitizers (ASan, UBSan, TSan) and static analysis; Scorecard runs weekly | `ci.yml`, `scorecard.yml` |
| PO.5 Secure environments | Workflows get read-only tokens by default; only the release job can write, sign and publish | `release.yml` |
| PS.1 Protect the code | Branch protection on `main`, squash merges through reviewed pull requests, secret scanning with push protection | repository settings |
| PS.2 Integrity of releases | `SHA256SUMS.txt`, build provenance and an SBOM ([ECMA-424 2nd ed. (CycloneDX 1.7)](standards.md#cyclonedx)) attestation signed through GitHub artifact attestations (Sigstore) | `release.yml`, [SECURITY.md](../SECURITY.md#verifying-a-release) |
| PS.3 Archive and protect each release | Tagged releases with their files, checksums, SBOM and attestations are kept on GitHub | GitHub releases |
| PW.1 Secure design | Architecture and its trust boundaries (app, CLI, MCP over stdio or HTTP); the threat model | [docs/architecture.md](architecture.md), [docs/threat-model.md](threat-model.md) |
| PW.2 Design review | Pull-request review with the checklist in the PR template | `.github/pull_request_template.md` |
| PW.4 Reuse well-secured software | Few third-party components, each pinned by version and SHA-256 and listed in the SBOM | `cmake/`, `tools/make_sbom.py`, [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md) |
| PW.5 Secure coding | C11 ([ISO/IEC 9899:2011 (C11)](standards.md#c-language)) with warnings as errors on three compilers; SEI CERT C ([SEI CERT C (2016)](standards.md#sei-cert-c)) rules with MISRA C ([MISRA C:2025](standards.md#misra-c)) as guidance | [docs/coding-standard.md](coding-standard.md) |
| PW.6 Build settings | `-Werror`/`/WX`; sanitizer builds; hardening flags after the OpenSSF Compiler Options Hardening Guide for C and C++ (a guide, no formal standard): stack protector, `_FORTIFY_SOURCE=3`, stack-clash and control-flow protection, full RELRO and no executable stack on Linux, `/guard:cf` on MSVC (`HEM_HARDEN`, on by default) | `cmake/HemWarnings.cmake` |
| PW.7 Code review and analysis | clang-tidy (bug-prone and CERT checks), cppcheck (with the MISRA add-on, report only), MSVC `/analyze` | `ci.yml` analyze jobs |
| PW.8 Testing | Unit, GPU, GUI, SDK and validation tests on every pull request; sanitizers; nightly full validation; fuzzing of the parsers of outside input (scenes, STL, WAV ([RIFF WAVE 1991](standards.md#wav)), checkpoints, `.hem` project files, MCP messages) with ClusterFuzzLite on every code change and daily, each crash found kept as a regression input | `tests/`, `tests/fuzz/`, `ci.yml`, `nightly.yml`, `cflite_pr.yml`, `cflite_batch.yml`, [docs/testing.md](testing.md#fuzzing) |
| PW.9 Secure defaults | The MCP HTTP transport binds to 127.0.0.1, checks Origin and can require a token; safety limits are on by default | [docs/mcp.md](mcp.md) |
| RV.1 Find vulnerabilities | Private vulnerability reporting, Scorecard, secret scanning (the repository's push protection and `tools/check_secrets.py` in CI), daily fuzzing; dependency pins are reviewed when a component publishes an advisory | [SECURITY.md](../SECURITY.md) |
| RV.2 Assess and fix | Severity with CVSS v4.0, fix in a patch release, GitHub security advisory | [SECURITY.md](../SECURITY.md) |
| RV.3 Root causes | A regression test with each fix (for a fuzzer finding, its input under `tests/fuzz/regressions/`); recurring classes become analyser checks | `tests/`, [docs/coding-standard.md](coding-standard.md) |

## Developer verification (NISTIR 8397)

NISTIR 8397 ([NISTIR 8397 (2021)](standards.md#nistir-8397)), *Guidelines on Minimum Standards
for Developer Verification of Software* (October 2021), lists eleven verification techniques
in its section 2. Each is mapped below to what HEM does, with the workflow or file that does
it; the descriptions are ours.

| NISTIR 8397 technique | What HEM does | Where |
| --- | --- | --- |
| 2.1 Threat modeling | A written threat model: assets, trust boundaries (scene, project, mesh, LXCat ([Pitchford et al. 2017](standards.md#lxcat)) and checkpoint parsers; the MCP server over stdio and HTTP; the app's agent link; paths inside documents; the build), threats and mitigations with their code and tests, and the plan for plug-ins. Agent-specific risks are mapped to the NIST AI RMF ([NIST AI 100-1 (AI RMF 1.0)](standards.md#ai-rmf)) | [threat-model.md](threat-model.md), [ai-risk.md](ai-risk.md) |
| 2.2 Automated testing | Every pull request builds on five platform builds and runs the unit, GPU (software adapters), GUI, SDK and quick validation suites; the full validation report runs nightly | `ci.yml`, `nightly.yml`, `validation.yml` |
| 2.3 Code-based (static) analysis | clang-tidy (bug-prone and CERT checks), cppcheck, MSVC `/analyze`, warnings as errors on three compilers; the MISRA C add-on as guidance; clang-format and the docs checks | `ci.yml` jobs `analyze`, `analyze-msvc`, `lint`; `misra.yml` |
| 2.4 Review for hardcoded secrets | A heuristic scan (`tools/check_secrets.py`): private keys, tokens with a fixed shape, passwords in URLs and random-looking values assigned to secret-like names. It runs over every tracked file on every change and over the whole history on pushes to `main`; the repository's own secret scanning with push protection stays on | `ci.yml` job `secrets`, repository settings |
| 2.5 Language-provided checks and protection | AddressSanitizer, UndefinedBehaviorSanitizer and ThreadSanitizer builds of the library and the app; hardening flags (stack protector, `_FORTIFY_SOURCE=3`, stack-clash and control-flow protection, full RELRO, `/guard:cf`) | `ci.yml` jobs `sanitize`, `sanitize-app`, `tsan`; `cmake/HemWarnings.cmake` |
| 2.6 Black box test cases | Requirements-based tests traced to requirement IDs, boundary values and error guessing (damaged files, limits, refused inputs), and end-to-end tests that drive `hem-cli`, `hem-mcp` and the app as a user or agent would | [requirements.md](requirements.md), `traceability.yml`, [testing.md](testing.md), `tests/mcp/`, `tests/gui/` |
| 2.7 Code-based test cases | Line and branch coverage of the unit, GPU and GUI suites with gcov, reported on pull requests; GPU kernels tested against their CPU reference | `coverage.yml`, [testing.md](testing.md) |
| 2.8 Historical test cases | Each fixed bug gets a regression test; each fuzzer crash is kept as an input under `tests/fuzz/regressions/` and replayed | `tests/`, `tests/fuzz/regressions/` |
| 2.9 Fuzzing | Coverage-guided fuzzing of the parsers of outside input (scenes, `.hem` projects, STL, WAV, checkpoints, numbers, MCP messages) with sanitizers on every code change and daily | `cflite_pr.yml`, `cflite_batch.yml`, `tests/fuzz/` |
| 2.10 Web application scanning | Not applicable as such: HEM serves no web application. Its one HTTP surface, the MCP transport on 127.0.0.1, is tested directly (token, `Origin` and `Host` checks, body and connection limits) and fuzzed through its message parser | `tests/mcp/smoke.py`, `unit.mcp_limits`, `tests/fuzz/fuzz_mcp.c` |
| 2.11 Check included software components | Every third-party download pinned by version and SHA-256 and listed in a CycloneDX SBOM; actions pinned by commit SHA; Python tools installed with hashes; Dependabot updates; Scorecard weekly | `sbom.yml`, `pip-lock.yml`, `scorecard.yml`, `.github/dependabot.yml` |

Gaps found in this mapping, and what was done: there was no written threat model (added:
[threat-model.md](threat-model.md)) and no secrets check in CI (added: the `secrets` job).
Still open: the LXCat reader has no fuzz target, and HEM writes no persistent audit record of
agent calls ([ai-risk.md](ai-risk.md#gaps)).

## AI agents

HEM contains no AI model and trains none, so the SSDF profile for AI model developers
([NIST SP 800-218A (2024)](standards.md#ssdf-ai)) does not apply. Agents that drive HEM over
MCP are covered by [ai-risk.md](ai-risk.md), which maps the agent interface to the NIST AI
Risk Management Framework ([NIST AI 100-1 (AI RMF 1.0)](standards.md#ai-rmf)) and its
Generative AI Profile ([NIST AI 600-1 (2024)](standards.md#genai-profile)).

## Software bill of materials

Each release carries `hem-vX.Y.Z-sbom.cdx.json` in CycloneDX 1.7, the format standardised
as ECMA-424 2nd edition (December 2025). `tools/make_sbom.py` reads the component versions
and SHA-256 hashes from the pinned downloads in `cmake/`, so the SBOM can't drift from what
the build fetches; `.github/workflows/sbom.yml` checks it against the CycloneDX 1.7 schema on
every change to those files.

Why CycloneDX rather than SPDX: both are standards (SPDX 2.2.1 is ISO/IEC 5962:2021).
ECMA-424 2nd edition matches the current CycloneDX version, and its text is free to read.
The ISO edition for SPDX 3.0 was still a draft when this was chosen (December 2026), so
SPDX's ISO standard describes an older version of the format. CycloneDX also records
component hashes and the dependency graph in a form GitHub's SBOM attestation accepts. We
revisit this when ISO/IEC 5962 for SPDX 3.0 is published.

## Updating a dependency

1. Change the version and the SHA-256 in `cmake/` (the configure fails on a mismatch).
2. Update [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md) when the licence changes.
3. The SBOM workflow checks that `tools/make_sbom.py` still finds every pin.

## Python tools in CI

The Python packages CI installs (Pillow and NumPy for images and the colour-vision check,
gcovr for coverage, the CycloneDX library for the SBOM check) are listed in
`.github/requirements/*.in`. The `pip-lock` workflow compiles each one with uv into a `*.txt`
that pins every package, dependencies included, to one version and lists the SHA-256 of
each file pip may download on any runner. Every install uses `pip install --require-hashes`,
so a replaced file on the package index fails the job instead of running. The workflow also
fails a pull request whose committed `*.txt` no longer matches its `*.in`.
