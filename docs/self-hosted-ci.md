# Self-hosted CI switch

Every workflow can move its jobs between GitHub-hosted runners and the project's own machines
with one repository variable, `CI_RUNNERS` (Settings › Secrets and variables › Actions ›
Variables).

- **Unset, or any value other than `self`:** every job runs on the hosted runner it names
  today. Nothing changes.
- **`self`:** the jobs below run on the project's self-hosted runners instead.

| Hosted runner | Self-hosted labels | Machine |
| --- | --- | --- |
| `ubuntu-24.04` | `self-hosted`, `Linux`, `X64`, `gpu-4090-wsl` | Ubuntu in WSL2 on the RTX 4090 PC |
| `windows-latest` | `self-hosted`, `Windows`, `X64`, `gpu-4090` | the same PC, native Windows |
| `macos-15`, `macos-latest` | `self-hosted`, `macOS`, `ARM64`, `hem-mac` | the project's Apple Silicon Mac |
| `macos-15-intel` | `self-hosted`, `macOS`, `ARM64`, `hem-mac` | the same Mac; x86_64 builds run under Rosetta |

The x86_64 macOS jobs (`build (macos-x64)` in `ci.yml`, `package (macos-x86_64)` in
`release.yml`) keep building x86_64: on the self-hosted path a step sets
`CMAKE_OSX_ARCHITECTURES=x86_64` for the rest of the job, and the binaries run under Rosetta.
Hosted runs skip that step.

Check names don't change: the job and matrix names are the same on both paths, so the
required checks still match.

## How a workflow picks its runner

A job with a fixed runner:

```yaml
runs-on: ${{ vars.CI_RUNNERS == 'self' && fromJSON('["self-hosted","Linux","X64","gpu-4090-wsl"]') || 'ubuntu-24.04' }}
```

A matrix job gives each entry a `self` field with its labels as a JSON array
([RFC 8259](standards.md#json)):

```yaml
runs-on: ${{ vars.CI_RUNNERS == 'self' && fromJSON(matrix.self) || matrix.os }}
```

`runner.os` is `Linux`, `Windows` or `macOS` on both paths, so steps that test it behave the
same. A new job should follow the same pattern.

## Jobs that stay hosted

These keep their hosted runner whatever `CI_RUNNERS` says:

- `.github/workflows/gpu-4090.yml`: already self-hosted, from main only
  ([gpu-runner.md](gpu-runner.md)).
- The fuzzing workflows `cflite_pr.yml` and `cflite_batch.yml`: they build and run in
  containers.
- `scorecard.yml`: it uploads its results to GitHub code scanning.

## Trying the self-hosted machines by hand

While the repository is public, `CI_RUNNERS` stays unset, so pull requests keep running on hosted
runners. To run a workflow on the project machines anyway, start it by hand from main with the
`runners` input:

```sh
gh workflow run ci.yml --ref main -f runners=self
```

Every workflow that checks `CI_RUNNERS` has this input, and `self` there acts like
`CI_RUNNERS=self` for that one run. Only people with write access can start a workflow, and the
runner groups admit these workflows only from main and from the branch `ci/self-test`, so a
start on any other branch waits for a runner that never comes. Pull request and push runs have
no inputs and are unaffected.

To try a fix on the machines before it merges, push the fix's commit to `ci/self-test` as well
and start the run there:

```sh
git push origin HEAD:refs/heads/ci/self-test
gh workflow run ci.yml --ref ci/self-test -f runners=self
```

Only people with write access can push that branch; pull requests from forks run from their
own refs, which the groups never admit. A manual start cancels an earlier run of the same
workflow on the same branch (the workflows' `concurrency` groups), so wait for one to finish
before starting the next on that branch.

## Checking a machine

`tools/runner/check-tools.sh` lists every tool the workflows need on the machine it runs on
and marks the missing ones, all at once, instead of one failed job at a time. It installs
nothing. Run it as the runner account, so it sees the PATH jobs get:

```sh
sudo -u hem-runner -H bash tools/runner/check-tools.sh   # WSL and the Mac
bash tools/runner/check-tools.sh                         # Windows, from Git Bash
```

On Windows it reads the PATH from `C:\hem-runner\.env` and also checks that `bash` is Git's
and that the C++ tools are Visual Studio 2026, the version on GitHub's `windows-latest`.

## Keep it unset while the repository is public

A self-hosted runner runs whatever code a job gives it, on the machine. Pull requests,
including those from forks, start most of these workflows, so with `CI_RUNNERS=self` a pull
request's code would run on the project's machines. While the repository is public:

- `CI_RUNNERS` stays unset.
- The organization's runner groups admit only workflows on `refs/heads/main` (the `gpu-4090`
  group admits only `gpu-4090.yml`), so a job from another workflow or a pull request can't get
  a self-hosted runner even if the variable is set.

The variable is meant for a private repository, where only project members can open pull
requests.

## What the self-hosted machines need

The hosted images come with tools the jobs assume. The runner accounts have no admin rights
and no sudo, so the self-hosted machines have those tools preinstalled, and on the self path
the workflows don't install them:

- **Packages.** Every `sudo apt-get` step, or the `apt-get` lines inside a bigger step, is
  skipped when `CI_RUNNERS` is `self`, and so is `release.yml`'s `choco install` of the
  installer compiler.
- **Python packages.** The pinned Python tools (`.github/requirements/`) can't go into the
  system Python there: Ubuntu marks it as externally managed, Homebrew's likewise, and the
  runner account can't write its site-packages. Before each `pip install`, the step
  `.github/actions/self-venv` creates a virtual environment in `RUNNER_TEMP` and puts it first
  on `PATH`, so pip installs there. In `release.yml` it takes the place of
  `actions/setup-python`, which needs a writable tool cache. Hosted runs skip both changes.

What each machine has, and the script that sets it up:

| Machine | Script | Preinstalled |
| --- | --- | --- |
| WSL on the RTX 4090 PC | `tools/runner/setup-wsl.sh` | build-essential, cmake, ninja-build, pkg-config, git, python3, python3-pip, python3-venv, curl, jq, file; the X11 and Wayland `-dev` libraries and wayland-protocols; mesa-vulkan-drivers, libvulkan1, vulkan-tools; clang, clang-tidy-18, cppcheck, ccache; xvfb, weston, x11-xserver-utils; at-spi2-core, dbus-x11, python3-pyatspi; ffmpeg; shared-mime-info, desktop-file-utils, libxml2-utils |
| Windows on the RTX 4090 PC | `tools/runner/setup-windows.ps1` | Git, CMake, Ninja, Python 3.12, Inno Setup, 7-Zip, PowerShell 7, Visual Studio 2026 Build Tools with C++; the runner's `.env` puts Git's `bash` ahead of `System32\bash.exe` (the WSL launcher) |
| The Mac (`hem-mac`) | `tools/runner/setup-mac.sh` | Xcode, Rosetta, and from Homebrew: cmake, ccache, Python 3.12 |

A workflow that starts installing a new package needs it added to the machine's script, and
the machine set up again, before it can run with `CI_RUNNERS=self`.

## The Mac runner

`tools/runner/setup-mac.sh` sets up the Mac. Run it as an administrator (not with sudo; it
asks when it needs to), with `gh` signed in as an organization admin and Homebrew installed.
Install Xcode and Rosetta (`softwareupdate --install-rosetta`) first.

1. It installs cmake, ccache and Python 3.12 with Homebrew.
2. It creates a hidden user `hem-runner`: no admin rights, no password (it can't sign in), a
   home folder only it can open (mode 700).
3. It downloads the latest GitHub Actions runner for macOS on Apple Silicon and checks it
   against the SHA-256 the runner's release publishes.
4. It registers the runner with the organization, in the runner group `hem-mac`, with the
   label `hem-mac`. Since the home folder is private, `config.sh` runs in a shell started as
   `hem-runner` that changes into the runner folder itself.
5. It writes the runner's `.env`: Homebrew first on `PATH`, and `LANG=en_US.UTF-8`.
6. It installs the launchd daemon `com.harcorp.hem-runner`, which runs the runner as
   `hem-runner` at boot and restarts it if it stops.

The runner group `hem-mac` is set up by an organization admin, like `gpu-4090`
([gpu-runner.md](gpu-runner.md#setup)). To remove the runner, unload the daemon
(`sudo launchctl bootout system /Library/LaunchDaemons/com.harcorp.hem-runner.plist`), run
`config.sh remove` in its folder with a new token, then delete the `hem-runner` user.
