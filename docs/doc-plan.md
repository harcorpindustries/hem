# Documentation plan

This is the plan for HEM's documentation: who reads it, what each reader needs, how the docs
are organised and written, and how they are reviewed. It follows the procedure of
ISO/IEC/IEEE 26511:2018 (managing information for users), 26514 ([ISO/IEC/IEEE 26514:2022](standards.md#iso-26514)):2022 (designing and
developing it) and 26513 ([ISO/IEC/IEEE 26513:2017](standards.md#iso-26513)):2017 (reviewing and testing it). HEM claims no certification.

## Audiences

| Audience | What they need | Main documents |
| --- | --- | --- |
| Users of the app | Get from install to a first result; then find how to do a task; understand what the physics means | README (install), a getting-started tutorial (planned), DESIGN.md (how the UI behaves), `docs/physics/` |
| Agents and their operators (MCP ([MCP 2026-07-28](standards.md#mcp))) | Set up the server; know every tool, its inputs and limits; worked sessions | [docs/mcp.md](mcp.md) |
| Automation users (`hem-cli`) | Flags, outputs, exit codes | README, `hem-cli --help` |
| SDK integrators | The C API, its stability rules, examples | [docs/api.md](api.md), [docs/scene-format.md](scene-format.md) |
| Contributors | How the code is organised, the process, the standards | [CONTRIBUTING.md](../CONTRIBUTING.md), [docs/architecture.md](architecture.md), [docs/testing.md](testing.md), [docs/requirements.md](requirements.md), [docs/standards.md](standards.md) |
| Validation and security reviewers | What is verified, against which reference; how releases are secured | `docs/validation.md`, [docs/secure-development.md](secure-development.md), [SECURITY.md](../SECURITY.md) |

## Structure

The docs are organised by what the reader is doing, following Diátaxis (a published
framework, no formal standard). The index, [docs/README.md](README.md), lists every page under
its kind:

| Kind | Reader is | Pages |
| --- | --- | --- |
| Tutorial | Learning by doing | `docs/tutorials/`: a first simulation in the app, a first agent session over MCP |
| How-to guide | Doing a task | `docs/how-to/` (export S-parameters ([Kurokawa 1965](standards.md#s-parameters)), run a world scene headless, verify a release, drive the app through its UI tree), install and build in the README, setting up MCP, running the validation report, contributing |
| Reference | Looking something up | Scene format, C API, MCP tools, the design guide, accessibility, standards, requirements, coding standard, conformance, changelog |
| Explanation | Understanding | Architecture, the world engine, numerics, the physics modules, validation, testing, secure development, the roadmap |

Each new page starts with a "Kind:" line. Pages that mix kinds today (docs/mcp.md: setting
up and reference; DESIGN.md: rules and reference) keep their sections in that order: the task
first, then the reference, so a reader doing the task can stop early.

## Writing rules

- **Plain language** after ISO 24495-1:2023: the reader can find what they need, understand
  it and use it. Short sentences; the main point first.
- **Style**: the Google developer documentation style guide, checked by Vale in CI (errors
  fail the check; warnings are shown for review). British
  spelling (colour, behaviour, metre) is HEM's house style and overrides the guide's US
  spelling.
- **Procedures** use ASD-STE100 Issue 9 as guidance: one instruction per numbered step,
  imperative mood, one meaning per word.
- **Units and numbers** follow the SI Brochure, ISO 80000 and NIST SP 811 ([NIST SP 811 (2008)](standards.md#nist-sp-811)): a space between a
  number and its unit symbol (`3 GHz`, `20 °C`; only the plane-angle degree, minute and
  second take no space: `45°`), unit symbols upright, no plural symbols, SI prefixes.
- **Dates** are written as ISO 8601 ([ISO 8601-1:2019](standards.md#iso-8601)) calendar dates: YYYY-MM-DD.
- **References** use one format based on ISO 690:2021: creator, title, edition or version,
  publisher, year, identifier or URL. Standards are cited through
  [docs/standards.md](standards.md) on first use.
- **Claims about standards** say "follows the procedure of X:year", never "certified" or
  "compliant".
- **Markdown** is CommonMark ([CommonMark 0.31.2](standards.md#commonmark)) with GitHub Flavored Markdown tables, checked by markdownlint;
  diagrams are Mermaid, which GitHub renders.

## Review checklist

Every pull request that changes a document is reviewed against this list (ISO/IEC/IEEE
26513). The reviewer ticks the items in the review.

1. **Accuracy**: what the page says matches what the code does in this pull request.
2. **Completeness**: every user-visible change has its doc change and a CHANGELOG entry.
3. **Audience**: the page serves the audience and the kind (tutorial, how-to, reference,
   explanation) it is filed under.
4. **Procedures**: each step can be followed as written; the expected result is stated.
5. **Standards**: terms are cited on first use; editions match the registry.
6. **Units, numbers and dates**: SI symbols and spacing; ISO 8601 dates.
7. **Links**: relative links resolve (lychee checks them); external links are to the
   publisher.
8. **Accessibility**: images have alt text; diagrams have a text summary nearby; tables have
   header rows; colour is never the only carrier of meaning.
9. **Style**: Vale findings are fixed or explained.

## Upkeep

- The docs-map check makes a code change bring its doc change.
- The monthly standards review keeps editions current.
- The weekly link check finds external links that broke.
- Docs are versioned with the code: the docs on a release tag describe that release.
