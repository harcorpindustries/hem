#!/usr/bin/env bash
# Lists every tool the CI workflows need on this self-hosted machine and says which are
# missing, all in one go (docs/self-hosted-ci.md, "Checking a machine"). Read-only: it
# installs nothing. Run it as the runner account to see that account's PATH:
#   WSL:     sudo -u hem-runner -H bash tools/runner/check-tools.sh
#   Mac:     sudo -u hem-runner -H bash tools/runner/check-tools.sh
#   Windows: from Git Bash, bash tools/runner/check-tools.sh
#            (the runner's PATH comes from C:\hem-runner\.env; the script reads it)
# Exit status: 0 when nothing required is missing, 1 otherwise.

set -u
missing=0
ok()   { printf '  ok       %s\n' "$*"; }
miss() { printf '  MISSING  %s\n' "$*"; missing=$((missing + 1)); }
note() { printf '  note     %s\n' "$*"; }

need() {  # need <command> [what it is for]
  if command -v "$1" > /dev/null 2>&1; then ok "$1"; else miss "$1${2:+  ($2)}"; fi
}
want() {  # want <command> [what it is for]: optional, reported but not counted
  if command -v "$1" > /dev/null 2>&1; then ok "$1"; else note "not found (optional): $1${2:+  ($2)}"; fi
}
runner_path() {  # use the PATH the runner gives jobs, from its .env, when there is one
  local f=$1 p
  [ -r "$f" ] || return 0
  p=$(sed -n 's/^PATH=//p' "$f")
  [ -n "$p" ] && PATH=$p && note "PATH taken from $f"
  return 0
}

os=$(uname -s)
case "$os" in
  Linux)
    echo "Linux (WSL runner, label gpu-4090-wsl)"
    runner_path /opt/hem-runner/.env
    for c in cmake ninja pkg-config gcc g++ clang git curl jq unzip tar sha256sum base64 \
             timeout diff nm readelf file; do need "$c"; done
    need clang-format-18 "lint"
    need clang-tidy-18 "analyze"
    need run-clang-tidy-18 "analyze"
    need cppcheck "analyze"
    want ccache "the ccache action downloads its own copy"
    need python3
    if python3 -c 'import venv, ensurepip' 2> /dev/null; then ok "python3 venv"; else miss "python3-venv"; fi
    need xvfb-run "GUI smoke tests"
    need Xvfb "GUI smoke tests"
    need dbus-run-session "screen-reader tests (dbus-x11)"
    need busctl "screen-reader tests"
    if python3 -c 'import pyatspi' 2> /dev/null; then ok "pyatspi"; else miss "python3-pyatspi (screen-reader tests)"; fi
    need weston "HiDPI Wayland test"
    need xrandr "HiDPI X11 tests (x11-xserver-utils)"
    need ffmpeg "tour recording test"
    need desktop-file-validate "desktop entry check"
    need update-mime-database "MIME check (shared-mime-info)"
    need xmllint "MIME check (libxml2-utils)"
    need npx "docs lint, markdownlint (nodejs + npm)"
    need vulkaninfo "GPU tests (vulkan-tools)"
    if command -v vulkaninfo > /dev/null 2>&1; then
      dev=$(vulkaninfo --summary 2> /dev/null | sed -n 's/^[[:space:]]*deviceName[[:space:]]*=[[:space:]]*//p' | head -n 3 | paste -sd ';' -)
      note "Vulkan devices: ${dev:-none}"
    fi
    ;;
  Darwin)
    echo "macOS (Mac runner, label hem-mac)"
    runner_path /Users/hem-runner/actions-runner/.env
    for c in cmake git curl jq tar unzip shasum base64 nm otool plutil codesign security \
             hdiutil clang file; do need "$c"; done
    want ninja
    want ccache "the ccache action downloads its own copy"
    if command -v python3.12 > /dev/null 2>&1; then ok "python3.12"; else miss "python3.12 (brew install python@3.12)"; fi
    if xcode-select -p > /dev/null 2>&1; then ok "Xcode command line tools ($(xcode-select -p))"; else miss "Xcode command line tools"; fi
    if arch -x86_64 /usr/bin/true 2> /dev/null; then ok "Rosetta (macos-x64 builds)"; else miss "Rosetta (softwareupdate --install-rosetta)"; fi
    ;;
  MINGW* | MSYS* | CYGWIN*)
    echo "Windows (runner hem-4090-win, label gpu-4090)"
    envfile=/c/hem-runner/.env
    if [ -f "$envfile" ]; then
      p=$(sed -n 's/^PATH=//p' "$envfile")
      # Git's bin\bash.exe puts its own /usr/bin and /mingw64/bin first, so do the same
      [ -n "$p" ] && PATH=/mingw64/bin:/usr/bin:$(cygpath -u -p "$p") && note "PATH taken from C:\\hem-runner\\.env"
    else
      miss "C:\\hem-runner\\.env with Git's bin first in PATH"
    fi
    b=$(command -v bash 2> /dev/null || true)
    case "$(cygpath -w "$b" 2> /dev/null | tr 'A-Z' 'a-z')" in
      *\\git\\*) ok "bash is Git's ($b)" ;;
      *) miss "bash resolves to '${b:-nothing}', not Git's (System32\\bash.exe is the WSL launcher)" ;;
    esac
    for c in git cmake curl tar cygpath sha256sum; do need "$c"; done
    need 7z "ccache action (7-Zip)"
    need pwsh "PowerShell 7 steps"
    need python "Python 3.12"
    if command -v ISCC > /dev/null 2>&1 || [ -x "/c/Program Files (x86)/Inno Setup 6/ISCC.exe" ]; then
      ok "Inno Setup"
    else
      miss "Inno Setup (installer)"
    fi
    vswhere="/c/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe"
    if [ -x "$vswhere" ]; then
      vs=$("$vswhere" -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationVersion 2> /dev/null | tr -d '\r')
      # installationVersion 18.x is Visual Studio 2026 (17.x is 2022)
      if [ "${vs%%.*}" -ge 18 ] 2> /dev/null; then
        ok "Visual Studio C++ tools $vs (2026)"
      else
        miss "Visual Studio 2026 C++ Build Tools (found: ${vs:-none}, 17.x is 2022; GitHub's windows-latest uses 2026, and 2022 warns where it does not)"
      fi
    else
      miss "Visual Studio Build Tools (vswhere not found)"
    fi
    ;;
  *)
    echo "unknown system: $os"; exit 1 ;;
esac

if [ "$missing" -eq 0 ]; then
  echo "All required tools found."
else
  echo "$missing required tool(s) missing."
  exit 1
fi
