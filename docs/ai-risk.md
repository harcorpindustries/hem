# AI agents: risk management

HEM lets AI agents drive it through the Model Context Protocol
([MCP 2026-07-28](standards.md#mcp)): the `hem-mcp` server (stdio or HTTP) and the app's agent
link (docs/mcp.md). This page maps what HEM does about the risks of that to the NIST AI Risk
Management Framework, AI RMF ([NIST AI 100-1 (AI RMF 1.0)](standards.md#ai-rmf), January 2023), and its
Generative AI Profile ([NIST AI 600-1 (2024)](standards.md#genai-profile), July 2024). HEM
follows their structure as guidance; neither is a certification, and HEM claims none.

**What HEM is in this picture.** HEM contains no AI model. It does not train, fine-tune, host
or ship a model, and it sends no data to one. The model runs in the user's own client, which
the user chooses and configures; HEM is a tool that client calls. So the NIST SSDF profile for
model developers ([NIST SP 800-218A (2024)](standards.md#ssdf-ai)) does not apply. The
interface agents use is built under SSDF 1.1 ([NIST SP 800-218 (SSDF 1.1)](standards.md#ssdf);
[secure-development.md](secure-development.md)), and its security threats are in the
[threat model](threat-model.md). The AI RMF's newer draft (NIST SP 2400-101, initial public
draft, 9 December 2026) is tracked and not adopted until it is final.

## What an agent can do

| Surface | Reach | Can change |
| --- | --- | --- |
| `hem-mcp` over stdio | Scenes, projects, worlds and jobs of its own session; files the user can reach, or only below `--root` | Its own scenes and worlds, files it saves or exports, solver jobs (GPU and CPU time) |
| `hem-mcp` over HTTP | The same, for any local client that has the token | The same |
| The app's agent link | Everything above, plus the scene open in the app, the app's view and run (`app_control`), a screenshot (`app_screenshot`), and every control in the interface through the accessibility tree (`app_ui_tree`, `app_ui_act`) | The user's open scene and its undo history, the run, the layout and settings a control changes |

What no agent can do: run code inside HEM (no tool evaluates scripts; documents carry no
executable content), answer a question the app is asking the user, read the agent link's
token, or reach the app through `hem-mcp` (the app tools exist only on the agent link).

## Govern

AI RMF section 5.1: policies, accountability and the processes around the system.

| What HEM does | Where |
| --- | --- |
| The agent interface is a documented, versioned product surface: every tool, its arguments, limits and protocol revision are in docs/mcp.md, and changes go through the same reviewed pull requests, CHANGELOG and release process as the rest of HEM | [mcp.md](mcp.md), CHANGELOG.md, CONTRIBUTING.md |
| UI and MCP parity is a rule: every option is editable in the app and over MCP through one option schema, so an agent never has a hidden capability the user lacks, and the user can see and undo what an agent set | [architecture.md](architecture.md), `unit.option_parity`, `unit.operator_parity` |
| Who is accountable: the user who starts the server or the link decides which client gets the token and where files may go (`--root`); the documentation says so in plain words ("give the token only to agents you would let read the screen") | [mcp.md](mcp.md#the-ui-tree-app-link-only) |
| Vulnerabilities in the agent interface are in scope of the security policy | [SECURITY.md](../SECURITY.md) |

## Map

AI RMF section 5.2: the context, the uses and the risks. The risks of the Generative AI Profile
(its section 2) that apply to a tool an agent drives:

| AI 600-1 risk | How it arises with HEM | Response |
| --- | --- | --- |
| Confabulation | An agent states results HEM did not produce, or misreads them (wrong units, a field at the wrong point) | Every tool answers in structured JSON ([RFC 8259](standards.md#json)) with SI units ([SI Brochure 9th ed.](standards.md#si-units)) and the scene it ran; the validation report gives errors and uncertainties (`validation_run`) for an agent to quote rather than invent; the user can rerun or open the same scene in the app |
| Information security | An agent (or a prompt injected into what it reads) uses HEM's tools to read or overwrite files, or exhausts the computer | `--root`, the mesh-path gate, the token and loopback-only HTTP, the safety limits; see the [threat model](threat-model.md) |
| Human–AI configuration (automation bias, over-reliance) | A user trusts an agent's simulation set-up or conclusion without checking it | The app shows the agent's edits live, each as an undo step, with "Agent on" in the top bar; `scene_check` warnings are returned to the agent and shown to the user; the docs say HEM is not certified and results need the user's own V&V ([ASME VVUQ 1-2022](standards.md#vv-terminology)) ([validation.md](validation.md)) |
| Information integrity | Simulation output presented as validated when it is not | Results carry their solver, grid and settings; validation cases state their reference and tolerance, and uncertainty per [validation.md](validation.md) |
| Data privacy | Text fields, file paths and screenshots can hold what the user typed | Screenshots and the UI tree exist only on the token-protected app link; password-like fields and the token are redacted; HEM itself sends nothing anywhere |
| Value chain and component integration | HEM's behaviour depends on the client and model the user picks | Out of HEM's control; HEM's own components are pinned and listed in the SBOM ([ECMA-424 2nd ed. (CycloneDX 1.7)](standards.md#cyclonedx)) ([secure-development.md](secure-development.md)) |
| CBRN information, dangerous or hateful content, obscene content, harmful bias, intellectual property, environmental impacts | HEM generates no text or images from a model | Not applicable to HEM itself; they are properties of the user's model and client. Simulation runs use the user's own computer, and long runs are bounded by `--jobs` and the limits |

## Measure

AI RMF section 5.3: assess and track the risks.

| What HEM measures | Where |
| --- | --- |
| The agent interface is tested on every pull request: tool behaviour, limits, protocol revisions, the UI tree and the app link (`unit.mcp`, `unit.mcp_limits`, `unit.mcp_modern`, `unit.mcp_ui`, the GUI agent tests in `tests/gui/agent_*.py`) | `tests/unit/`, `tests/gui/`, `ci.yml` |
| MCP messages are fuzzed on every change and daily (`tests/fuzz/fuzz_mcp.c`) | `cflite_pr.yml`, `cflite_batch.yml` |
| The physics an agent relies on is checked against references with stated tolerances and uncertainties, nightly and on demand (`validation_run`) | [validation.md](validation.md) |
| The limits in force are reported to every client (`capabilities.experimental.hem.limits`) | [mcp.md](mcp.md#safety-limits-paging-and-subscriptions) |

## Manage

AI RMF section 5.4: act on the risks. The controls an agent meets:

| Control | What it does | Where |
| --- | --- | --- |
| Capability gates | App tools (`app_control`, `app_screenshot`, `app_ui_tree`, `app_ui_act`, `project_recovery`, the context-menu tools) exist only on the app's agent link; `hem-mcp` never offers them. `--root` confines files. Meshes outside a document's folder need `allow_outside_meshes: true` | `src/mcp/internal.h` (`MCP_HOST_ONLY`), docs/mcp.md |
| Tool annotations | Each tool says whether it is read-only, destructive or idempotent (`readOnlyHint`, `destructiveHint`, `idempotentHint`), so a client can ask the user before a destructive call | `src/mcp/server.c` |
| Limits and caps | Calls in progress, jobs, file size, worlds, windows per call, library size, subscriptions, page size, HTTP connections, body size and timeouts, all with defaults and flags; `--jobs` bounds solvers running at once | `src/mcp/limits.c`, docs/mcp.md |
| Locking | Each world is locked while a call uses it; the agent link handles one request at a time on the app's main loop; while the app waits for the user to answer a question (Save changes?, Discard this run?), every agent request that changes something is refused, so an agent cannot answer for the user | `src/app/agent.c`, `src/app/main_app.c` |
| Undo | On the app link every agent edit is one step of the app's undo history; the document tools (`undo`, `redo`, `history`) make each edit tool one undo step | docs/mcp.md ("How the tools fit together") |
| Visibility and audit trail | The app shows "Agent on" while an agent is active and logs agent edits to the log panel; the server sends its log to the client as MCP log notifications; jobs, worlds and scenes can be listed and read back | `src/app/panels.c`, `src/mcp/server.c` |
| Confirmation of destructive actions | Destructive tools are annotated for the client to confirm; the app's own confirmations cannot be answered by an agent | as above |
| Turning it off | The agent link is off until the user starts it (**Agent** in the top bar, then **Start link**, or `--agent-port`) and stops with **Stop** on the Agent card or when the app closes; `hem-mcp` runs only when a client starts it | docs/mcp.md |

## Gaps

What is not there yet, so a user can judge the residual risk:

- **No read-only or tool allow-list mode.** A token grants every tool of its surface; there is
  no option to offer an agent only the read-only tools, or only some.
- **No persistent audit record.** The log panel and MCP log notifications show what happened
  during a session, but HEM writes no lasting record of each agent call (tool, arguments,
  result, time) that a user could review afterwards.
- **Overwrites are not confirmed by HEM.** `scene_save` and `export` replace an existing file
  when told to; the protection is the client's confirmation (the `destructiveHint`) and
  `--root`. HEM does not use the protocol's way of asking the user itself (elicitation).
- **Undo covers the document, not files.** A file an agent wrote or a job it ran cannot be
  undone from the app.
- **No per-agent identity.** HEM sees one token per link; two agents sharing it cannot be told
  apart in the log.
