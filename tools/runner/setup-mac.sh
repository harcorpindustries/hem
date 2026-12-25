#!/bin/bash
# Set up the macOS runner `hem-mac` for harcorpindustries/hem (docs/self-hosted-ci.md).
#
# Run on the Apple Silicon Mac as an administrator, not with sudo (it asks when it needs to),
# with gh signed in as an organization admin and Homebrew installed:
#   bash tools/runner/setup-mac.sh
#
# It installs the build tools with Homebrew, creates a hidden user `hem-runner` with no admin
# rights and no password (it can't sign in), installs the GitHub Actions runner in that user's
# home (download checked against its published SHA-256), registers it with the organization
# in the runner group `hem-mac` with the label `hem-mac`, and starts it at boot as a launchd
# daemon running as that user. Running it again replaces the registration. Install Xcode (or
# its command line tools) and Rosetta (`softwareupdate --install-rosetta`) first: the x86_64
# macOS jobs build x86_64 and run it under Rosetta.
set -euo pipefail
ORG="${ORG:-harcorpindustries}"
RUNNER_NAME="${RUNNER_NAME:-hem-mac}"
GROUP="${GROUP:-hem-mac}"
LABEL="${LABEL:-hem-mac}"
U=hem-runner
H=/Users/$U
DIR=$H/actions-runner
PLIST=/Library/LaunchDaemons/com.harcorp.hem-runner.plist

[ "$(id -u)" -ne 0 ] || { echo "Run as yourself, not with sudo; it asks when it needs to."; exit 1; }
command -v gh > /dev/null || { echo "gh is needed (brew install gh, then gh auth login)."; exit 1; }
command -v brew > /dev/null || { echo "Homebrew is needed."; exit 1; }

echo "1/6 Build tools"
# python@3.12: the CI Python tools are pinned for 3.12 (.github/requirements/)
brew install ccache cmake python@3.12

echo "2/6 Registration token (valid for one hour)"
TOKEN=$(gh api -X POST "orgs/$ORG/actions/runners/registration-token" -q .token)
sudo -v

echo "3/6 The runner user (hidden, no admin rights, no password)"
if ! dscl . -read "/Users/$U" > /dev/null 2>&1; then
    UID_NEW=$(( $(dscl . -list /Users UniqueID | awk '{print $2}' | sort -n | tail -1) + 1 ))
    [ "$UID_NEW" -lt 600 ] && UID_NEW=600
    sudo dscl . -create "/Users/$U"
    sudo dscl . -create "/Users/$U" UserShell /bin/zsh
    sudo dscl . -create "/Users/$U" RealName "HEM runner"
    sudo dscl . -create "/Users/$U" UniqueID "$UID_NEW"
    sudo dscl . -create "/Users/$U" PrimaryGroupID 20
    sudo dscl . -create "/Users/$U" NFSHomeDirectory "$H"
    sudo dscl . -create "/Users/$U" Password '*'
    sudo dscl . -create "/Users/$U" IsHidden 1
    sudo mkdir -p "$H"
    sudo chown "$U":staff "$H"
    sudo chmod 700 "$H"
fi

echo "4/6 The runner, checked against its SHA-256"
VER=$(gh api repos/actions/runner/releases/latest -q .tag_name | sed 's/^v//')
TGZ="actions-runner-osx-arm64-$VER.tar.gz"
SHA=$(gh api repos/actions/runner/releases/latest -q .body \
    | sed -n 's/.*<!-- BEGIN SHA osx-arm64 -->\([0-9a-f]\{64\}\)<!-- END SHA osx-arm64 -->.*/\1/p')
[ -n "$SHA" ] || { echo "no published SHA-256 for $TGZ"; exit 1; }
TMP=$(mktemp -d)
curl -fsSL -o "$TMP/$TGZ" "https://github.com/actions/runner/releases/download/v$VER/$TGZ"
echo "$SHA  $TMP/$TGZ" | shasum -a 256 -c -
# unpacked as root, then handed over: the home is mode 700 and the mktemp folder is private
sudo mkdir -p "$DIR"
sudo tar -xzf "$TMP/$TGZ" -C "$DIR"
sudo chown -R "$U":staff "$DIR"
rm -rf "$TMP"

echo "5/6 Register with the organization"
# the home is mode 700, so the invoking user can't cd into it: config.sh runs in a shell
# started as hem-runner, which changes into the folder itself
cd /tmp
if sudo test -f "$DIR/.runner"; then
    sudo launchctl bootout system "$PLIST" 2> /dev/null || true
fi
sudo -u "$U" HOME="$H" /bin/sh -c 'cd "$1" && shift && ./config.sh "$@"' sh "$DIR" \
    --unattended --replace --url "https://github.com/$ORG" --token "$TOKEN" \
    --name "$RUNNER_NAME" --runnergroup "$GROUP" --labels "$LABEL" --work _work
# the jobs' environment: Homebrew first on PATH, a UTF-8 locale
sudo -u "$U" /bin/sh -c 'printf "%s\n" \
    "PATH=/opt/homebrew/bin:/opt/homebrew/sbin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin" \
    "LANG=en_US.UTF-8" > "$1/.env"' sh "$DIR"

echo "6/6 Start at boot as $U (launchd daemon)"
sudo tee "$PLIST" > /dev/null <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>Label</key><string>com.harcorp.hem-runner</string>
  <key>UserName</key><string>$U</string>
  <key>GroupName</key><string>staff</string>
  <key>WorkingDirectory</key><string>$DIR</string>
  <key>ProgramArguments</key><array><string>$DIR/run.sh</string></array>
  <key>EnvironmentVariables</key><dict><key>HOME</key><string>$H</string></dict>
  <key>RunAtLoad</key><true/>
  <key>KeepAlive</key><true/>
  <key>ProcessType</key><string>Interactive</string>
  <key>StandardOutPath</key><string>$H/runner.log</string>
  <key>StandardErrorPath</key><string>$H/runner.log</string>
</dict></plist>
EOF
sudo chown root:wheel "$PLIST"
sudo chmod 644 "$PLIST"
sudo launchctl bootout system "$PLIST" 2> /dev/null || true
sudo launchctl bootstrap system "$PLIST"

sleep 5
echo
gh api "orgs/$ORG/actions/runners" \
    -q ".runners[] | select(.name == \"$RUNNER_NAME\") | \"\(.name): \(.status)\""
echo "Done. In GitHub > Organization settings > Actions > Runners, $RUNNER_NAME should be online."
