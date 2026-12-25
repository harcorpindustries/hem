# Real-GPU runner

The standard GitHub-hosted runners have no GPU, so CI tests the GPU code on software adapters.
The workflow `.github/workflows/gpu-4090.yml` runs the same tests, the validation suite and the
benchmarks on a real NVIDIA GeForce RTX 4090: the project's own machine, with Windows and
Ubuntu in WSL2 on the same hardware.

| Runner | Labels | Backends | Runs |
| --- | --- | --- | --- |
| `hem-4090-win` | `self-hosted`, `Windows`, `X64`, `gpu-4090` | DX12 and Vulkan, native drivers | adapter check, unit tests, GPU tests on each backend, validation, benchmarks |
| `hem-4090-wsl` | `self-hosted`, `Linux`, `X64`, `gpu-4090-wsl` | Vulkan as WSL provides it | unit tests, GPU tests, validation |

Inside WSL2, Vulkan reaches the GPU through Mesa's Vulkan-on-DirectX 12 driver (dzn), not
NVIDIA's own Vulkan driver. Ubuntu's Mesa is built without it, so the setup script installs
the kisak-mesa builds, which include it; `vulkaninfo --summary` then lists "Microsoft
Direct3D12 (NVIDIA GeForce RTX 4090)". That's enough to check that results are correct on Linux, but its
speed is not representative, so the benchmarks run only on Windows. In the first run, wgpu
passed over dzn (it is not a conformant Vulkan driver) and found only the CPU renderer on
Vulkan; the GPU tests then reached the RTX 4090 through OpenGL on Direct3D 12. The adapter
check reports both, Vulkan and OpenGL, so each run shows which one WSL gave.

The repository variable `CI_RUNNERS` can also move the other workflows' jobs onto this PC
and the project's Mac; it stays unset while the repository is public
([self-hosted-ci.md](self-hosted-ci.md)).

## When it runs

- On every push to main that changes code, nightly at 02:30 UTC, and when started by hand
  (Actions › GPU (RTX 4090) › Run workflow, with a choice of tests, validation or benchmarks).
  The `selected` choice runs only the tests that match a ctest `-R` pattern, on the backends
  you list (`dx12 vulkan` by default; WSL skips dx12), one backend after the other: for
  chasing a failure on one backend, for example
  `gh workflow run gpu-4090.yml -f suite=selected -f tests=gpu.fluid_proj_full -f backends="dx12 vulkan"`.
  Add `-f ref=<branch>` to build a branch of this repository instead of main.
- Never for pull requests.
- It is not a merge gate. The hosted runners in `ci.yml` stay the required checks, so a
  machine that is off or asleep holds up nothing. Its jobs wait until the machine is back,
  and GitHub drops a job that waits more than 24 hours.

The first step, `tools/gpu_adapter_check.py`, fails the Windows job if the adapter is a
software one or isn't the RTX 4090, so a driver problem can't pass as a real-GPU run.

## Safety

The repository is public, and a self-hosted runner runs the code it's given on the machine.
These measures keep code from outside the project off it:

1. **No pull request triggers.** Only pushes to main, the schedule and manual starts by people
   with write access run the workflow. A manual start may name a branch of this repository
   (the `ref` input) to build instead of main, to try a fix on the real GPU before it merges.
   Only this repository's branches can be named, and only people with write access can push
   them, so code from a fork still can't reach the machine. The workflow file itself always
   comes from main.
2. **A runner group limited to one workflow.** The runners sit in the organization's runner
   group `gpu-4090`, which only this repository may use, and only
   `.github/workflows/gpu-4090.yml` on `refs/heads/main`. A pull request that adds a job for
   these labels to another workflow can't get a runner.
3. **Approval for outside contributors.** Workflows on pull requests from anyone outside the
   project wait for a maintainer's approval (repository setting: require approval for all
   outside collaborators).
4. **A separate, unprivileged account.** On Windows, the runner service runs as the local user
   `hem-runner`, without admin rights. In WSL, it runs as the user `hem-runner`, without sudo,
   in a distro used only for the runner. Neither account holds personal files, SSH keys,
   browser sessions or other credentials.
5. **No secrets.** The workflow uses none, its token is read-only (`contents: read`), and
   checkout doesn't keep it (`persist-credentials: false`).
6. **Checked downloads.** The setup scripts check the runner download against the SHA-256 that
   the runner's release publishes.

## Setup

You need administrator rights on the machine and admin rights in the GitHub organization.
Setup takes about 15 minutes.
The scripts also install every package the other workflows use, so they can run here with
`CI_RUNNERS=self` ([self-hosted-ci.md](self-hosted-ci.md#what-the-self-hosted-machines-need)).

1. **The runner group (once, by an organization admin).** Organization settings › Actions ›
   Runner groups › New runner group: name `gpu-4090`, repository access: only
   `harcorpindustries/hem`, allow public repositories, and under workflow access, only
   `harcorpindustries/hem/.github/workflows/gpu-4090.yml@refs/heads/main`.
2. **A registration token for the organization.** The runners register with the organization,
   not the repository, because only organization runners can join a runner group.
   Organization settings › Actions › Runners › New runner shows one, or run
   `gh api -X POST orgs/harcorpindustries/actions/runners/registration-token --jq .token`.
   A token expires after an hour.
3. **Windows.** Install the current NVIDIA Studio or Game Ready driver. Then, in an
   Administrator PowerShell (Windows PowerShell 5.1 or PowerShell 7), in the folder that holds
   the script:

   ```powershell
   Set-ExecutionPolicy -Scope Process Bypass -Force
   .\setup-windows.ps1 -Token <token>
   ```

   Restart the machine if the Visual Studio Build Tools installer asks for it. The script also
   turns on Windows time sync: the runner signs in with time-stamped tokens, and GitHub
   refuses them from a clock that is a few minutes off. Turn off sleep while the machine should
   take jobs (Settings › System › Power).
4. **WSL.** In Windows, create a distro for the runner, then run the script inside it:

   ```powershell
   wsl --install -d Ubuntu-24.04 --name hem-runner
   ```

   ```bash
   bash tools/runner/setup-wsl.sh <token>
   ```

   The first run turns on systemd and asks you to restart WSL (`wsl --shutdown`). Run it
   again after that. WSL stops a distro some time after its last terminal closes, which stops
   the runner too. To keep it up, add a Task Scheduler task that runs at sign-in:
   `wsl.exe -d hem-runner -- sleep infinity`.
5. **Check.** Both runners show as Idle under Settings › Actions › Runners. Start
   Actions › GPU (RTX 4090) › Run workflow on main and look at the GPU adapters table in the
   run's summary.

To remove a runner, run `config.cmd remove` (Windows) or `config.sh remove` (WSL) in its
folder with a new token, then delete the `hem-runner` user.
