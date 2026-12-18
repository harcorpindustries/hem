#!/usr/bin/env bash
# Build an AppImage with linuxdeploy (pinned release, checksum-verified download).
#
# usage: make_appimage.sh BUILD_DIR ICON_DIR VERSION OUT_DIR
set -euo pipefail
build=$1 icons=$2 version=$3 out=$4
mkdir -p "$out"
out=$(cd "$out" && pwd) # the script changes directory below
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)

LD_TAG=1-alpha-20251107-1
work=$(mktemp -d)
curl -fsSL -o "$work/linuxdeploy" \
  "https://github.com/linuxdeploy/linuxdeploy/releases/download/$LD_TAG/linuxdeploy-x86_64.AppImage"
if [ -n "${LINUXDEPLOY_SHA256:-}" ]; then
  echo "$LINUXDEPLOY_SHA256  $work/linuxdeploy" | sha256sum -c -
fi
chmod +x "$work/linuxdeploy"

appdir="$work/AppDir"
mkdir -p "$appdir/usr/bin" "$appdir/usr/share/hem"
cp "$build/hem" "$build/hem-cli" "$build/hem-mcp" "$appdir/usr/bin/"
cp -R "$root/examples" "$appdir/usr/share/hem/examples"
cp "$root/README.md" "$root/LICENSE" "$root/THIRD_PARTY_NOTICES.md" "$appdir/usr/share/hem/"
cp "$icons/icon_256.png" "$work/hem.png"
# the .hem file type, for the user's AppImage integration tool to register (the AppImage
# itself registers nothing; docs/hem-format.md)
mkdir -p "$appdir/usr/share/mime/packages" "$appdir/usr/share/icons/hicolor/256x256/mimetypes"
cp "$here/harcorp-hem.xml" "$appdir/usr/share/mime/packages/"
cp "$icons/doc_256.png" "$appdir/usr/share/icons/hicolor/256x256/mimetypes/application-vnd.harcorp.hem.png"

# the screen-reader library (AccessKit) goes in with hem's other libraries
extra=()
if [ -f "$build/libaccesskit.so" ]; then
  extra=(--library "$(cd "$build" && pwd)/libaccesskit.so") # absolute: the script cds below
fi

cd "$work"
LINUXDEPLOY_OUTPUT_VERSION="$version" ARCH=x86_64 \
  ./linuxdeploy --appimage-extract-and-run --appdir "$appdir" "${extra[@]}" \
  --desktop-file "$here/hem.desktop" --icon-file "$work/hem.png" --output appimage
mv HEM-*.AppImage "$out/hem-v$version-linux-x86_64.AppImage"
echo "wrote $out/hem-v$version-linux-x86_64.AppImage"
