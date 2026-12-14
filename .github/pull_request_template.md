## Summary

<!-- What does this change and why? -->

## Type

- [ ] feat
- [ ] fix
- [ ] perf
- [ ] refactor
- [ ] docs / ci / chore

## Validation

<!-- CI jobs, validation numbers, screenshots from the gui-smoke artifact -->

## Quality (ISO/IEC 25010)

<!-- Tick what this change affects and say how it was checked. See CONTRIBUTING.md. -->

- [ ] Functional suitability: behaviour matches its requirement (`docs/requirements.md` ID, if any); tests added or updated
- [ ] Performance efficiency: no slowdown (bench job, frame time)
- [ ] Compatibility: C API, ABI, scene format and MCP only grow; app and MCP stay in step
- [ ] Interaction capability: DESIGN.md rules and review checklist applied; keyboard access; contrast (UI changes: screenshots attached)
- [ ] Reliability: errors are reported, not crashes; sanitizers pass
- [ ] Security: untrusted input checked; no new unpinned dependency
- [ ] Maintainability: docs updated; no duplicated code
- [ ] Flexibility: Linux, Windows and macOS; WGSL compiles through FXC
- [ ] Safety: no tolerance, threshold or safety limit loosened

## Checklist

- [ ] PR title follows Conventional Commits (`type(scope): summary`)
- [ ] Docs updated for every module whose code changed (`tools/docs_map.json`: docs/physics/*.md, docs/mcp.md, DESIGN.md, README.md, ...)
- [ ] Standards cited: each term with a standard is cited on its first use in a doc, and new terms or editions are added to `docs/standards.md`
- [ ] `CHANGELOG.md` updated under `[Unreleased]` (user-visible changes)
- [ ] CI green on all platforms

<!-- Refactor with no doc impact only: add the no-docs label and a line here starting with
"no-docs:" that says why. -->
