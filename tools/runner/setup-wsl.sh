#!/usr/bin/env bash
# Set up the Linux (WSL2) GPU runner for harcorpindustries/hem (docs/gpu-runner.md).
#
# Run inside a dedicated Ubuntu 24.04 WSL distro on the GPU machine, as a user with sudo:
#   bash setup-wsl.sh <organization registration token>
#
# It turns on systemd for the distro, installs the build tools and Vulkan, creates a separate
# user `hem-runner` with no sudo, installs the GitHub Actions runner in /opt/hem-runner
# (download checked against its published SHA-256) and registers it as a systemd service
# running as that user, with the label `gpu-4090-wsl` and the runner group `gpu-4090`.
set -euo pipefail
TOKEN="${1:?usage: setup-wsl.sh <registration token>}"
# RUNNER_NAME, not NAME: WSL sets NAME to the Windows computer name
RUNNER_NAME="${RUNNER_NAME:-hem-4090-wsl}"
GROUP="${GROUP:-gpu-4090}"
ROOT=/opt/hem-runner

echo "1/5 systemd"
if ! grep -qs '^systemd=true' /etc/wsl.conf; then
    printf '[boot]\nsystemd=true\n' | sudo tee -a /etc/wsl.conf >/dev/null
    echo "systemd was off: run 'wsl --shutdown' in Windows, reopen this distro and run the script again."
    exit 0
fi

echo "2/5 Build tools and Vulkan"
# also every package the hosted workflows install, for CI_RUNNERS=self (docs/self-hosted-ci.md):
# the runner user has no sudo, so those workflows skip apt-get here
# Vulkan reaches the GPU through Mesa's Direct3D 12 driver (dzn); Ubuntu's own Mesa is built
# without it, the kisak-mesa builds include it
if ! ls /usr/share/vulkan/icd.d/ 2>/dev/null | grep -q dzn; then
    sudo add-apt-repository -y ppa:kisak/kisak-mesa
fi
sudo apt-get update -qq
sudo apt-get upgrade -y -qq
sudo apt-get install -y -qq build-essential cmake ninja-build pkg-config git python3 curl jq unzip \
    libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev \
    libwayland-dev libxkbcommon-dev wayland-protocols \
    mesa-vulkan-drivers libvulkan1 vulkan-tools \
    clang clang-format-18 clang-tidy-18 cppcheck ccache xvfb file \
    at-spi2-core dbus-x11 python3-pyatspi python3-pip python3-venv \
    ffmpeg weston x11-xserver-utils \
    shared-mime-info desktop-file-utils libxml2-utils nodejs npm

echo "3/5 The runner user (no sudo)"
id hem-runner >/dev/null 2>&1 || sudo useradd --create-home --shell /bin/bash hem-runner

echo "4/5 The runner, checked against its SHA-256"
REL=$(curl -fsSL -H 'User-Agent: hem-runner-setup' https://api.github.com/repos/actions/runner/releases/latest)
VER=$(jq -r .tag_name <<<"$REL" | sed 's/^v//')
TGZ="actions-runner-linux-x64-$VER.tar.gz"
SHA=$(jq -r .body <<<"$REL" | sed -n 's/.*<!-- BEGIN SHA linux-x64 -->\([0-9a-f]\{64\}\)<!-- END SHA linux-x64 -->.*/\1/p')
[ -n "$SHA" ] || { echo "no published SHA-256 for $TGZ"; exit 1; }
sudo mkdir -p "$ROOT"
sudo chown hem-runner:hem-runner "$ROOT"
TMP=$(mktemp -d)
curl -fsSL -o "$TMP/$TGZ" "https://github.com/actions/runner/releases/download/v$VER/$TGZ"
echo "$SHA  $TMP/$TGZ" | sha256sum -c -
# unpacked as root: the mktemp folder is private to the user running this script
sudo tar -xzf "$TMP/$TGZ" -C "$ROOT"
sudo chown -R hem-runner:hem-runner "$ROOT"
rm -rf "$TMP"
sudo "$ROOT/bin/installdependencies.sh" >/dev/null

echo "5/5 Register as a systemd service running as hem-runner"
cd "$ROOT"
if [ -f .runner ]; then
    sudo ./svc.sh stop || true
    sudo ./svc.sh uninstall || true
    sudo -u hem-runner ./config.sh remove --token "$TOKEN"
fi
sudo -u hem-runner ./config.sh --unattended --url https://github.com/harcorpindustries \
    --token "$TOKEN" --name "$RUNNER_NAME" --labels gpu-4090-wsl --runnergroup "$GROUP" \
    --work _work --replace
sudo ./svc.sh install hem-runner
sudo ./svc.sh start

echo
echo "Done. In GitHub > Settings > Actions > Runners, $RUNNER_NAME should show as Idle."
echo "Vulkan here: $(vulkaninfo --summary 2>/dev/null | grep -m1 deviceName || echo 'vulkaninfo found no device')"
