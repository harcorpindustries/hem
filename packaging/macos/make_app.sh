#!/usr/bin/env bash
# Build HEM.app and a drag-to-install DMG.
#
# usage: make_app.sh BUILD_DIR ICON_DIR VERSION OUT_DIR ARCH
#
# Signing: with MACOS_SIGN_IDENTITY set (a "Developer ID Application" identity in the
# keychain) the app is signed with the hardened runtime; otherwise it is ad-hoc signed, which
# runs locally but shows a Gatekeeper prompt on other Macs. Notarization: with
# APPLE_ID, APPLE_TEAM_ID and APPLE_APP_PASSWORD set the DMG is notarized and stapled.
set -euo pipefail
build=$1 icons=$2 version=$3 out=$4 arch=$5
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)

stage=$(mktemp -d)
app="$stage/HEM.app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
cp "$build/hem" "$build/hem-cli" "$build/hem-mcp" "$app/Contents/MacOS/"
# the screen-reader library (AccessKit), found through hem's rpath @executable_path/../Frameworks
if [ -f "$build/libaccesskit.dylib" ]; then
  mkdir -p "$app/Contents/Frameworks"
  cp "$build/libaccesskit.dylib" "$app/Contents/Frameworks/"
fi
cp -R "$root/examples" "$app/Contents/Resources/examples"
sed "s/@VERSION@/$version/g" "$here/Info.plist.in" > "$app/Contents/Info.plist"
iconutil -c icns "$icons/hem.iconset" -o "$app/Contents/Resources/hem.icns"
# the .hem document icon (Info.plist: UTTypeIconFile and CFBundleTypeIconFile hem-doc)
iconutil -c icns "$icons/hem-doc.iconset" -o "$app/Contents/Resources/hem-doc.icns"
plutil -lint "$app/Contents/Info.plist"

if [ -n "${MACOS_SIGN_IDENTITY:-}" ]; then
  echo "signing with Developer ID"
  codesign --force --timestamp --options runtime --sign "$MACOS_SIGN_IDENTITY" \
    "$app/Contents/MacOS/hem-cli" "$app/Contents/MacOS/hem-mcp"
  if [ -d "$app/Contents/Frameworks" ]; then
    codesign --force --timestamp --options runtime --sign "$MACOS_SIGN_IDENTITY" \
      "$app"/Contents/Frameworks/*.dylib
  fi
  codesign --force --timestamp --options runtime --sign "$MACOS_SIGN_IDENTITY" "$app"
else
  echo "no signing identity: ad-hoc signature"
  codesign --force --deep --sign - "$app"
fi
codesign --verify --deep --strict "$app"

# DMG: the app, a link to /Applications, the examples and the docs
dmgroot="$stage/dmg"
mkdir -p "$dmgroot"
mv "$app" "$dmgroot/"
ln -s /Applications "$dmgroot/Applications"
cp -R "$root/examples" "$dmgroot/Examples"
cp "$root/README.md" "$root/LICENSE" "$root/THIRD_PARTY_NOTICES.md" "$dmgroot/"
mkdir -p "$out"
dmg="$out/hem-v$version-macos-$arch.dmg"
# hdiutil create fails now and then with "Resource busy" (a disk-image service still holding
# the previous volume, seen on CI runners); a later try succeeds, so try up to 5 times
try=1
until hdiutil create -volname "HEM $version" -srcfolder "$dmgroot" -ov -format UDZO "$dmg" >/dev/null; do
  if [ "$try" -ge 5 ]; then
    echo "hdiutil create failed $try times" >&2
    exit 1
  fi
  echo "hdiutil create failed (try $try), trying again in $((try * 10)) s" >&2
  sleep $((try * 10))
  try=$((try + 1))
done

if [ -n "${MACOS_SIGN_IDENTITY:-}" ]; then
  codesign --force --timestamp --sign "$MACOS_SIGN_IDENTITY" "$dmg"
fi
if [ -n "${APPLE_ID:-}" ] && [ -n "${APPLE_TEAM_ID:-}" ] && [ -n "${APPLE_APP_PASSWORD:-}" ]; then
  echo "notarizing"
  xcrun notarytool submit "$dmg" --apple-id "$APPLE_ID" --team-id "$APPLE_TEAM_ID" \
    --password "$APPLE_APP_PASSWORD" --wait
  xcrun stapler staple "$dmg"
fi
echo "wrote $dmg"
