# HEM documentation

The docs are organised by what you are doing, after Diátaxis ([Diátaxis](standards.md#diataxis)):
learning, doing a task, looking something up, or understanding how HEM works. Who each part
is for, and the rules the docs follow, are in the [documentation plan](doc-plan.md).

## Tutorials: learn by doing

| Page | You will |
| --- | --- |
| [Your first simulation](tutorials/first-simulation.md) | Open, run and inspect an example in the app, then run it headless |
| [Your first agent session](tutorials/first-agent-session.md) | Connect an AI client to `hem-mcp` and run a simulation through it |

## How-to guides: do a task

| Page | Task |
| --- | --- |
| [Install HEM](../README.md#install) | Install the app, `hem-cli` and `hem-mcp` |
| [Build from source](../README.md#building) | Build HEM with CMake |
| [Set up the MCP server](mcp.md#setting-it-up) ([MCP 2026-07-28](standards.md#mcp)) | Connect an AI client |
| [Export S-parameters](how-to/export-s-parameters.md) ([Kurokawa 1965](standards.md#s-parameters)) | Get Touchstone ([Touchstone 2.1](standards.md#touchstone)) and CSV ([RFC 4180](standards.md#csv)) files |
| [Run a multiphysics scene headless](how-to/run-a-world-scene.md) | Run world modules from the command line |
| [Drive the app through its UI tree](how-to/drive-the-app-through-the-ui-tree.md) | Let an agent read the app's accessibility tree and use any control |
| [Verify a release download](how-to/verify-a-release.md) | Check hashes, provenance and the SBOM ([ECMA-424 2nd ed. (CycloneDX 1.7)](standards.md#cyclonedx)) |
| [Run the validation report](validation.md) | Check the physics against references |
| [Contribute a change](../CONTRIBUTING.md) | Branch, test, document and open a pull request |

## Reference: look something up

| Page | Contents |
| --- | --- |
| [Scene format](scene-format.md) | Every key of a scene file |
| [Project file format](hem-format.md) | The `.hem` container: layout, manifest, limits, how it is read and written |
| [C API](api.md) | The SDK's functions, types and stability rules |
| [MCP tools](mcp.md) | Every tool, resource and prompt, limits and the protocol |
| [Design guide](../DESIGN.md) | The app's colours, type, components, keyboard and accessibility |
| [Accessibility](accessibility.md) | What the app supports for assistive technology |
| [Standards registry](standards.md) | Each term's standard, edition and status |
| [Requirements](requirements.md) | Requirements with IDs, traced to tests |
| [Coding standard](coding-standard.md) | C rules, checks and recorded deviations |
| [Conformance audit](conformance.md) | Features against the standards they rely on |
| [Changelog](../CHANGELOG.md) | What changed in each release |

## Explanation: understand how HEM works

| Page | Topic |
| --- | --- |
| [Architecture](architecture.md) | The document, the option schema, the world runtime and their views |
| [The world engine](world.md) | Regions, fields, modules, couplings, time steps and checkpoints |
| [Numerics](numerics.md) | The shared GPU numerics library |
| [CAD: document foundation and sketching](suite/cad.md) | Ids, operators, history, the dependency graph, exact predicates, curves, the Sketcher and its constraint solver |
| [Native Metal kernels](metal-kernels.md) | Why the GPU kernels stay in WGSL on Macs: what wgpu-native shares with Metal, and the measurements |
| Physics modules: [heat](physics/heat.md), [acoustics](physics/acoustics.md), [fluids](physics/fluids.md), [structures](physics/structures.md), [rigid bodies](physics/rigid.md), [particles](physics/particles.md), [thermodynamics](physics/thermo.md) | Each module's equations, numerics and validation |
| [Validation](validation.md) | How each physics case is checked, and against which standard |
| [Testing](testing.md) | The test plan and test design |
| [Real-GPU runner](gpu-runner.md) | The RTX 4090 runner: what it runs, its safety measures and its setup |
| [Self-hosted CI switch](self-hosted-ci.md) | The `CI_RUNNERS` variable: moving every workflow between hosted and self-hosted runners |
| [Secure development](secure-development.md) | How HEM is built and released securely |
| [Threat model](threat-model.md) | What HEM protects, where untrusted data enters, and the mitigations |
| [AI agents: risk management](ai-risk.md) | What agents can do through MCP, the controls they meet, and the gaps |
| [Roadmap](../PLAN.md) | The phases planned, with their requirement IDs |
