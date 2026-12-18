#!/bin/sh
# Make the desktop know HEM from the Linux .tar.gz: the menu entry, the icon, and .hem project
# files (docs/hem-format.md), so a double click on one in the file manager opens it in HEM.
# For the user who runs it, in $XDG_DATA_HOME (default ~/.local/share); no root needed.
#
# usage: ./install-desktop.sh             install, for the hem next to this script
#        ./install-desktop.sh --uninstall remove what it installed
#
# It writes applications/hem.desktop (Exec: this folder's hem), mime/packages/harcorp-hem.xml
# (the freedesktop.org Shared MIME-info type application/vnd.harcorp.hem) and the icons under
# icons/hicolor, then updates the MIME, desktop and icon caches where their tools exist.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
data=${XDG_DATA_HOME:-$HOME/.local/share}
desktop="$data/applications/hem.desktop"
mime="$data/mime/packages/harcorp-hem.xml"
app_icon="$data/icons/hicolor/256x256/apps/hem.png"
doc_icon="$data/icons/hicolor/256x256/mimetypes/application-vnd.harcorp.hem.png"

refresh() {
  if command -v update-mime-database > /dev/null 2>&1; then
    update-mime-database "$data/mime"
  else
    echo "update-mime-database not found: install shared-mime-info and run this again for .hem files"
  fi
  if command -v update-desktop-database > /dev/null 2>&1; then
    update-desktop-database "$data/applications" || true
  fi
  if command -v gtk-update-icon-cache > /dev/null 2>&1 && [ -f "$data/icons/hicolor/index.theme" ]; then
    gtk-update-icon-cache -q "$data/icons/hicolor" || true
  fi
}

if [ "${1:-}" = "--uninstall" ]; then
  rm -f "$desktop" "$mime" "$app_icon" "$doc_icon"
  refresh
  echo "removed HEM's menu entry and .hem file type"
  exit 0
fi
if [ -n "${1:-}" ]; then
  echo "usage: $0 [--uninstall]" >&2
  exit 2
fi
if [ ! -x "$here/hem" ]; then
  echo "no hem next to this script ($here)" >&2
  exit 1
fi
# Exec quotes the path; the characters the desktop entry specification would make us escape
# (and & and |, special to sed below) are refused rather than escaped
case "$here" in
  *[\"\`\$\\%\&\|]* | *'
'*)
    echo "move the folder to a path without \" \` \$ \\ % & | or a line break: $here" >&2
    exit 1 ;;
esac
mkdir -p "$(dirname "$desktop")" "$(dirname "$mime")" "$(dirname "$app_icon")" "$(dirname "$doc_icon")"
sed "s|^Exec=.*|Exec=\"$here/hem\" %f|" "$here/share/applications/hem.desktop" > "$desktop"
cp "$here/share/mime/packages/harcorp-hem.xml" "$mime"
cp "$here/share/icons/hicolor/256x256/apps/hem.png" "$app_icon"
cp "$here/share/icons/hicolor/256x256/mimetypes/application-vnd.harcorp.hem.png" "$doc_icon"
refresh
echo "HEM is in the menu, and .hem files open in it ($desktop)"
