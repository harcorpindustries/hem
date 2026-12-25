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

The hosted images come with tools the jobs assume. Before switching, each machine needs them
too:

- **WSL:** the jobs install packages with `sudo apt-get`, but the runner account has no sudo.
  Preinstall the packages the workflows list, or give the account password-less sudo for
  `apt-get` only.
- **Windows:** `release.yml` installs its installer compiler with `choco` when it's missing.
  Preinstall it, since the runner account isn't an administrator.
- **All:** `actions/setup-python` and `astral-sh/setup-uv` need a writable tool cache
  (`RUNNER_TOOL_CACHE`); the GUI tests on Linux need `xvfb-run`.
