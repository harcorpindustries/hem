# Contributing to HEM

HEM is developed with GitHub Flow: short-lived branches (`feat/`, `fix/`, `perf/`, `refactor/`,
`docs/`, `ci/`, `chore/`), squash-merged into `main` through pull requests whose titles follow
Conventional Commits. Every build and test runs on GitHub Actions on standard GitHub-hosted
runners. Versions follow [Semantic Versioning 2.0.0](docs/standards.md#semver) and the changelog
follows [Keep a Changelog 1.1.0](docs/standards.md#keep-a-changelog).

## Two rules

1. **HEM follows the latest and best standard everywhere.** Where a published standard defines
   a term, a quantity, a file format or a verification and validation procedure, HEM follows the
   latest edition of it, and says so honestly: "follows the procedure of <standard>", never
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

## Before you open a pull request

- Docs updated for every module you touched (see `tools/docs_map.json`).
- Standards cited on first use; new terms or editions added to `docs/standards.md`.
- `CHANGELOG.md` has your entry under `[Unreleased]`.
- Validation: physics changes keep their validation cases within the stated tolerances; see
  [docs/validation.md](docs/validation.md). Tolerances are never loosened to make a test pass.
