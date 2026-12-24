# Threat model

This is HEM's written threat model, the first verification technique of NISTIR 8397
([NISTIR 8397 (2021)](standards.md#nistir-8397), section 2.1). It names what HEM protects, where
untrusted data crosses into it, what could go wrong there, and the mitigation for each, with
the code and tests that hold it. It is reviewed when a new input, transport or file format is
added, and at least once per release. How it fits the rest of the secure development process
is in [secure-development.md](secure-development.md); how to report a vulnerability is in
[SECURITY.md](../SECURITY.md).

HEM is a desktop simulation engine. It runs with the rights of the user who starts it, has no
server of its own on the network, stores no accounts and asks for no credentials. The main
risks are therefore files and messages from someone else that make HEM misbehave on the
user's computer, and agents that do more than the user meant.

## Assets

| Asset | Why it matters |
| --- | --- |
| The user's files outside the document's folder | A scene or project must not read them, copy them into a saved project, or overwrite them without the user's choice |
| The user's open work (the scene in the app, unsaved edits, a running simulation) | An agent or a damaged file must not lose it silently |
| Results and the validation evidence | Wrong numbers that look right mislead design decisions ([validation.md](validation.md)) |
| The computer's resources (memory, GPU, disk, CPU time) | A file or a client must not exhaust them by accident or on purpose |
| The agent link's token and the MCP ([MCP 2026-07-28](standards.md#mcp)) HTTP token | They grant full control of the app or the server |
| The release files and the source repository | Users must be able to check that a download is the one this repository built |

## Trust boundaries

```text
 untrusted                             | HEM process (user's rights)
---------------------------------------+-------------------------------------------------
 scene JSON, .hem projects, meshes     | parsers -> document -> world model -> solvers
 (STL), LXCat tables, checkpoints, WAV | (src/scene, src/io, src/pic, src/world)
---------------------------------------+-------------------------------------------------
 MCP client over stdio (the process    | hem-mcp: tools, limits, --root (src/mcp)
 that started hem-mcp)                 |
---------------------------------------+-------------------------------------------------
 MCP client over HTTP on 127.0.0.1     | token, Origin and Host checks, then the same tools
 (any local program, web pages)        |
---------------------------------------+-------------------------------------------------
 agent link in the app (HTTP, token)   | the app's scene, undo history, UI tree (src/app)
---------------------------------------+-------------------------------------------------
 paths named inside documents          | mesh gate: the document's folder only
---------------------------------------+-------------------------------------------------
 the build: pinned downloads, actions, | CI on GitHub-hosted runners, release signing
 Python packages                       |
---------------------------------------+-------------------------------------------------
 the real-GPU runner (own machine)     | main-only workflow, runner group limited to it,
                                       | unprivileged user, no secrets (gpu-runner.md)
```

The process that starts `hem-mcp` over stdio is trusted as the user: it could run any program
anyway. Everything that arrives in a file, over HTTP or through the agent link is untrusted
until checked.

## Threats and mitigations

The threat kinds are the usual six: someone pretending to be another (spoofing), changing data
or code (tampering), denying an action (repudiation), reading what they should not
(information disclosure), stopping the service (denial of service) and gaining rights
(elevation of privilege).

### Files and parsers

| Threat | Kind | Mitigation | Evidence |
| --- | --- | --- | --- |
| A malformed scene JSON ([RFC 8259](standards.md#json)), `.hem` project, STL mesh, checkpoint or WAV ([RIFF WAVE 1991](standards.md#wav)) file corrupts memory or crashes HEM | tampering, denial of service | Every reader checks sizes and counts before it allocates, has fixed limits, and refuses with a message; strict number parsing (`src/io/parse_num.c`) | fuzz targets `tests/fuzz/fuzz_scene.c`, `fuzz_hemfile.c`, `fuzz_stl.c`, `fuzz_checkpoint.c`, `fuzz_wav.c`, `fuzz_parse_num.c` on every change and daily (`cflite_pr.yml`, `cflite_batch.yml`), each crash kept under `tests/fuzz/regressions/`; ASan and UBSan builds (`ci.yml`) |
| A `.hem` project's chunk is damaged or swapped | tampering | Each chunk is checked against its SHA-256 ([FIPS 180-4](standards.md#sha2)) digest; a save goes through a `.part` file that is read back before it replaces the old one | `unit.hemfile`; [hem-format.md](hem-format.md#security) |
| A project from someone else claims to come from a trusted author | spoofing | Not mitigated: projects are not signed; the digests detect damage, not authorship. Documented so users don't rely on it | [hem-format.md](hem-format.md#security) |
| A scene or project names a mesh path outside its folder (absolute path, `..`, a link), so HEM reads that file or copies it into a saved project ([CWE-22](standards.md#cwe), CWE-59, CWE-200) | information disclosure | The mesh gate follows the document's folder only, after resolving every link; the app asks (default Don't load), `hem-cli` and MCP refuse unless explicitly allowed; Save embeds only meshes loaded with permission | `src/scene/mesh_gate.c`, `unit.mesh_gate`; [scene-format.md](scene-format.md#security) |
| A mesh path names a device, pipe or socket and HEM blocks on it | denial of service | Only regular files are opened | `unit.mesh_gate` |
| A scene asks for a grid or step count that exhausts memory or time | denial of service | Scene-format limits (cells per axis, cells in total, steps); `scene_check` estimates memory first; MCP limits (below) | `include/hem/scene.h` limits, `unit.scene` |
| A cross-section table in the LXCat text format ([Pitchford et al. 2017](standards.md#lxcat)) is malformed | tampering, denial of service | `mcc_parse_lxcat` refuses unknown blocks, decreasing energies and unclosed tables with the line number | `unit.mcc`. Gap: no fuzz target yet |
| A CSV ([RFC 4180](standards.md#csv)) export carries a cell that a spreadsheet runs as a formula | tampering | Formula-like cells are guarded on export | `src/io/out_csv.c`, `src/io/text_safe.c` |
| A document carries code that runs when opened | elevation of privilege | Scene files and projects are data only: no scripts, macros or plug-ins are read from them | [scene-format.md](scene-format.md#security) |

### MCP server and the agent link

| Threat | Kind | Mitigation | Evidence |
| --- | --- | --- | --- |
| A web page or another local program sends requests to the HTTP transport | spoofing, elevation of privilege | Listens on 127.0.0.1 only; requests whose `Origin` or `Host` names another site are refused; a bearer token is required by default (random, from the operating system's source, compared in constant time; `--no-token` must be asked for); the agent link always needs its token | `src/mcp/http.c`, `src/mcp/token.c`; `tests/mcp/smoke.py`; [mcp.md](mcp.md#safety-limits-paging-and-subscriptions) |
| The token leaks through the log or the UI tree | information disclosure | The agent link's token is not written to the log, and `app_ui_tree` never returns it or a password-like field's value | `src/app/agent.c`; [mcp.md](mcp.md#the-ui-tree-app-link-only) |
| An agent reads or writes files anywhere the user can | information disclosure, tampering | `--root DIR` confines every path, checked after following links; the output folder is the default for relative paths. Without `--root`, the agent has the user's file rights: this is documented | `unit.mcp` (`test_root`); [mcp.md](mcp.md#options) |
| An agent overwrites a file (`scene_save`, `export`) | tampering | The tools are marked `destructiveHint` so clients can ask the user first; `--root` limits where. Gap: the server itself does not refuse to overwrite an existing file | `src/mcp/tools_scene.c`, `src/mcp/tools_results.c` |
| A runaway or hostile client exhausts the computer | denial of service | Safety limits on calls in progress, jobs, file size, worlds, windows, library size, subscriptions, page size, HTTP connections, body size and read timeout, each reported to the client | `src/mcp/limits.c`, `unit.mcp_limits` |
| A malformed MCP message crashes the server | denial of service | Strict JSON-RPC ([JSON-RPC 2.0](standards.md#json-rpc)) parsing and argument checks | `tests/fuzz/fuzz_mcp.c`, `unit.mcp`, `unit.mcp_modern` |
| An agent changes the user's open scene behind their back or answers their dialog | tampering, repudiation | Each agent edit is one undo step and is logged ("scene changed by the agent"); the top bar shows "Agent on" while an agent is active; while the app asks the user a question, every agent request that changes something is refused | `src/app/main_app.c` (`hem_app_agent_request`), `unit.mcp_ui`, `tests/gui/agent_smoke.py`; [ai-risk.md](ai-risk.md) |
| An agent's actions cannot be reconstructed afterwards | repudiation | Partial: the log panel and MCP log notifications record changes during a session. Gap: no persistent per-call audit record | [ai-risk.md](ai-risk.md#gaps) |

### Supply chain and releases

| Threat | Kind | Mitigation | Evidence |
| --- | --- | --- | --- |
| A dependency download is replaced upstream | tampering | Every download is pinned by version and SHA-256; the configure fails on a mismatch; the SBOM ([ECMA-424 2nd ed. (CycloneDX 1.7)](standards.md#cyclonedx)) lists each pin | `cmake/`, `tools/make_sbom.py`, `sbom.yml` |
| A CI action or Python package is replaced | tampering | Actions are pinned by commit SHA; Python packages are installed with `--require-hashes` | `.github/workflows/`, `pip-lock.yml` |
| A credential is committed to the repository | information disclosure | A heuristic secrets scan runs on every change and over the whole history on pushes to `main`; the repository also has secret scanning with push protection | `tools/check_secrets.py`, `ci.yml` job `secrets` |
| A download is not what this repository built | spoofing, tampering | `SHA256SUMS.txt`, build provenance and an SBOM attestation signed through GitHub artifact attestations | `release.yml`; [verify a release](how-to/verify-a-release.md) |

## Plug-ins and scripting (future)

HEM loads no plug-ins and runs no scripts today. Before either is added, this model gets a
section of its own: a plug-in runs with the user's rights unless it is isolated, so the plan
must say how plug-ins are isolated (separate process, no file access beyond what the host
grants), how they are identified (signatures or digests), how they reach the document (the
same operators and option schema agents use, with their limits and undo), and how a user sees
and removes one.

## Known gaps

- No fuzz target for the LXCat reader.
- `scene_save` and `export` overwrite an existing file without refusing; the protection is
  the client's confirmation and `--root`.
- No persistent audit record of agent calls (see [ai-risk.md](ai-risk.md#gaps)).
- Projects are not signed, so their author cannot be verified.
