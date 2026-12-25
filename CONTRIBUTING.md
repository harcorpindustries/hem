# Contributing to HEM

HEM is developed with GitHub Flow: short-lived branches (`feat/`, `fix/`, `perf/`, `refactor/`,
`docs/`, `ci/`, `chore/`), squash-merged into `main` through pull requests whose titles follow
[Conventional Commits 1.0.0](docs/standards.md#conventional-commits). Every build and test runs on GitHub Actions on standard GitHub-hosted
runners. Versions follow [Semantic Versioning 2.0.0](docs/standards.md#semver) and the changelog
follows [Keep a Changelog 1.1.0](docs/standards.md#keep-a-changelog).

## Two rules

1. **HEM follows the latest and best standard everywhere.** Where a published standard defines
   a term, a quantity, a file format or a verification and validation procedure, HEM follows the
   latest edition of it, and says so honestly: "follows the procedure of *standard*", never
   "certified" or "compliant". Where no standard exists, the defining paper or specification is
   cited instead. The single list of standards, editions, statuses and definitions is
   [docs/standards.md](docs/standards.md).
2. **Every document is kept up to date.** A pull request that changes what HEM does changes its
   documentation and `CHANGELOG.md` (under `[Unreleased]`) in the same pull request.

## How the rules are checked

**Citation check** (`tools/check_citations.py`, job *standards citations* in
`.github/workflows/docs.yml`). Each entry of `docs/standards.md` lists the terms that refer to
it. In every Markdown file a pull request changes, the first use of each such term must carry
its citation in the same paragraph, list item or table row: a link to
`docs/standards.md#<anchor>` (relative to the file) or the entry's "Cite as" text. Later uses
stay plain. Code blocks, inline code, headings and URLs are ignored. Run it locally with
`python3 tools/check_citations.py --all`; `--fix` inserts the missing citations for you to
review. A new term with a standard behind it gets a registry entry in the same pull request.

**Docs-map check** (`tools/check_docs_updated.py`, job *docs and changelog updated*). The map
in `tools/docs_map.json` says which documents describe which code: for example `src/heat/` →
`docs/physics/heat.md`, `src/mcp/` → `docs/mcp.md`, `src/app/` → `DESIGN.md`,
`src/validation/` → `docs/validation.md`. When a pull request changes a mapped path, at least
one of that module's documents must change too, and `CHANGELOG.md` must gain an entry under
`[Unreleased]`. New modules add their line to the map.

**The `no-docs` label.** For a pure refactor that changes nothing a document describes, add the
`no-docs` label and a line in the pull request body that starts with `no-docs:` and says why.
The check fails if the label is set without that line. It is not for features or fixes.

**Monthly standards review** (`.github/workflows/standards-review.yml`). On the first of every
month a workflow opens, or updates, one issue titled "Standards review". It lists every registry
entry whose "Last checked" date is more than six months old and every entry whose standard has a
revision in progress. Whoever takes it checks each publisher, updates the entry's edition,
status and date, and closes the issue. When an edition changes, one pull request updates the
registry, the code and tests that depend on it, and every document that cites it, together.

## CI and merging

`.github/workflows/ci.yml` runs on every pull request, on every merge-queue entry
(`merge_group`) and on every push to `main`. The checks required to merge are `build
(linux-gcc)`, `build (linux-clang)`, `build (windows-msvc)`, `build (macos-arm64)`, `sanitize
(asan+ubsan)`, `sanitize (app, asan+ubsan)`, `tsan (threads)`, `analyze (clang-tidy,
cppcheck)` and `lint (clang-format)`. `build (macos-x64)`, `analyze (msvc)`, `bench` and the
`docs.yml` jobs are informational: they run on pull requests but do not block a merge.

- **Merge queue.** When a pull request is green and approved, add it to the merge queue
  instead of merging it by hand. The queue tests it on top of `main` and of the pull requests
  ahead of it, under the same check names, and squash-merges it when they pass. A pull request
  that breaks in the queue is removed from it; fix it and queue it again.
- **Docs-only changes.** The first job, `changes`, diffs the change against its base. If every
  changed file is documentation, the builds and tests are skipped and the required checks pass
  in about a minute. Documentation here means Markdown files, `docs/`, `assets/brand/`, the
  issue and pull request templates, licences and the docs workflows and their tools. Files that
  the build embeds or installs count as code: `docs/scene-format.md` and `docs/mcp.md` (served
  by the [MCP 2026-07-28](docs/standards.md#mcp) server), the four brand images in the app, `LICENSE` and
  `THIRD_PARTY_NOTICES.md`. If you add a file to `hem_embed_files` or an SDK install rule, add
  it to that list in `ci.yml`. The RTX 4090 runner's files (`.github/workflows/gpu-4090.yml`,
  `tools/runner/`, `tools/gpu_adapter_check.py`) skip the same way: they run only from `main`
  on the self-hosted PC (docs/gpu-runner.md), so the hosted matrix can't test them. Pushes to
  `main` always run everything.
- **Hosted or self-hosted runners.** Every job runs on a GitHub-hosted runner unless the
  repository variable `CI_RUNNERS` is `self`, which moves the jobs onto the project's own
  machines under the same check names ([docs/self-hosted-ci.md](docs/self-hosted-ci.md)). It
  stays unset while the repository is public.
- **Compiler cache.** The build, sanitize and tsan jobs compile through ccache (on Windows a
  copy of it stands in for `cl.exe`, with `/Z7` debug info). Each job's log shows the hit rate
  (`ccache -s`). Caches are saved on pushes to `main` and shared with every branch and
  merge-queue entry. A pull request saves its own cache only when it found none to restore.
  Each cache is capped at 500 MB, and `main` keeps only its newest entry per job. A cache
  never changes what is built: on a miss the compiler simply runs.

## Before you open a pull request

- Docs updated for every module you touched (see `tools/docs_map.json`).
- Standards cited on first use; new terms or editions added to `docs/standards.md`.
- `CHANGELOG.md` has your entry under `[Unreleased]`.
- Validation: physics changes keep their validation cases within the stated tolerances; see
  [docs/validation.md](docs/validation.md). Tolerances are never loosened to make a test pass.

## How the process maps to ISO/IEC/IEEE 12207

HEM's process follows the procedure of
[ISO/IEC/IEEE 12207:2017](docs/standards.md#iso-12207) (software life cycle processes). It
claims no certification. The table maps each technical process of the standard to what HEM
does and where.

| [ISO/IEC/IEEE 12207:2017](docs/standards.md#iso-12207) process | What HEM does | Where |
| --- | --- | --- |
| Business or mission analysis; stakeholder needs and requirements definition | The roadmap and its phases; users, tasks and usability goals | [PLAN.md](PLAN.md), [DESIGN.md](DESIGN.md) |
| System and software requirements definition | Requirements with IDs, each with a "shall" statement and a verification method | `docs/requirements.md` |
| Architecture definition | Stakeholders, concerns, viewpoints and views | [docs/architecture.md](docs/architecture.md) |
| Design definition | Module docs and the UI rules | `docs/`, [DESIGN.md](DESIGN.md) |
| Implementation | A short-lived branch per change; clang-format; warnings as errors on gcc, clang and MSVC | `.clang-format`, `cmake/HemWarnings.cmake` |
| Integration | Squash merge to `main` after review, with every required check green | GitHub pull requests |
| Verification | Unit, GPU, GUI, API and ABI tests; sanitizers; static analysis; coverage; traceability check | `.github/workflows/ci.yml`, `coverage.yml`, `traceability.yml` |
| Transition | Tagged releases with packages, checksums, SBOM ([ECMA-424 2nd ed. (CycloneDX 1.7)](docs/standards.md#cyclonedx)) and provenance | `.github/workflows/release.yml`, `SECURITY.md` |
| Validation | Physics checked against analytic solutions, benchmarks and standard procedures | `docs/validation.md` |
| Operation and maintenance | Issues, the monthly standards review, Dependabot for actions | GitHub issues, `.github/workflows/standards-review.yml` |

The supporting processes map the same way. Configuration management is git, with
[Semantic Versioning 2.0.0](docs/standards.md#semver) tags. Quality assurance is the pull
request checklist below, based on the product quality model of
[ISO/IEC 25010:2023](docs/standards.md#iso-25010). Documentation management is the docs-map
check and the standards registry.

### Pull request checklist (product quality)

The pull request template asks about each of these. Tick the ones the change affects and say
how they were checked.

- **Functional suitability**: the change does what its requirement says; tests cover it.
- **Performance efficiency**: no slowdown in the solver or the UI; the `bench` job compared.
- **Compatibility**: the C API, the ABI and the scene format only grow; MCP ([MCP 2026-07-28](docs/standards.md#mcp)) and the app stay
  in step (`unit.option_parity`).
- **Interaction capability** (usability and accessibility): DESIGN.md rules and its review
  checklist; keyboard access; contrast.
- **Reliability**: errors are reported, not crashes; sanitizers pass.
- **Security**: inputs from files, MCP and the network are checked; no new unpinned
  dependency.
- **Maintainability**: small modules, no duplication, docs updated.
- **Flexibility** (portability): builds and runs on Linux, Windows and macOS; WGSL compiles
  through D3D FXC.
- **Safety**: tolerances and safety limits are not loosened.

## Branching and releases

**GitHub Flow.** HEM follows [GitHub Flow](docs/standards.md#github-flow). `main` is always
releasable. Every change is made on a short-lived branch, opened as a pull request, checked by
CI and squash-merged into `main`. GitHub deletes the branch when it is merged.

**Trunk-based practice.** `main` is the trunk and stays green; branches live for days, not
weeks ([trunk-based development](docs/standards.md#trunk-based-development)). CI runs again on
`main` after every merge, so a problem that only appears when two changes meet is found at
once.

**Branch names** follow [Conventional Branch 1.1.0](docs/standards.md#conventional-branch):
`type/short-description`, in lowercase letters and digits, with words separated by single
hyphens. Dots are allowed for versions (`release/v1.7.0`), but a description never starts or
ends with a hyphen or a dot, and never has two of them in a row. The types are:

| Type | For |
| --- | --- |
| `feat` (or `feature`) | a new feature |
| `fix` (or `bugfix`), `hotfix` | a bug fix; `hotfix` for an urgent fix to a release |
| `docs` | documentation only |
| `ci` | CI workflows and checks |
| `test` | tests only |
| `refactor` | code changes that change no behaviour |
| `perf` | speed or memory |
| `build` | the build system and dependencies |
| `style` | formatting only |
| `chore` | upkeep that fits nowhere else |
| `release` | preparing a release |

Differences from Conventional Branch 1.1.0: HEM also allows `docs`, `ci`, `test`,
`refactor`, `perf`, `build` and `style`, so a branch name and the [Conventional Commits 1.0.0](docs/standards.md#conventional-commits) type of
its pull request match. HEM does not use the tool-specific prefixes that 1.1.0 adds for
automated agents: agents use the same types as people. `tools/check_branch_name.py` checks
every pull request's branch name in CI; Dependabot's `dependabot/...` branches are exempt.

**Pull request titles** follow [Conventional Commits 1.0.0](docs/standards.md#conventional-commits)
(`type(scope): summary`), because the title becomes the squash commit on `main`.

**Releases** are tagged `vX.Y.Z` after [Semantic Versioning 2.0.0](docs/standards.md#semver).
The release workflow builds the packages, the SBOM and the provenance from the tag.
Before tagging, run the HiDPI check on a Retina Mac against the build that will ship
(`python3 tests/gui/hidpi_mac.py /path/to/HEM.app out --expect-scale 2`) and tag only if it
passes. CI's macOS runners have 1x displays only, so this is the one check of the app on a
Retina display (docs/testing.md "HiDPI displays").

**Stacked pull requests.** When one change needs another that is not merged yet, its pull
request is based on the other's branch. Keep stacks to three or four deep at most. When the
lower pull request is squash-merged, merge `main` into the next branch and push; don't rebase
or force-push a branch that is under review.

**Protection on GitHub.**

- The `main` ruleset requires a pull request, allows squash merges only, keeps a linear
  history, and blocks force-pushes and deletion. Ten checks must pass: `build (linux-gcc)`,
  `build (linux-clang)`, `build (windows-msvc)`, `build (macos-arm64)`, `build (macos-x64)`,
  `sanitize (asan+ubsan)`, `sanitize (app, asan+ubsan)`, `tsan (threads)`,
  `analyze (clang-tidy, cppcheck)` and `lint (clang-format)`. Renaming one of these jobs
  needs the ruleset changed in the same step.
- The "release tags" ruleset blocks deleting or moving a `v*` tag, so a release always points
  at the commit it was built from.
