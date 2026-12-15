#!/usr/bin/env bash
# The interface on high-density displays under Linux (docs/testing.md "HiDPI displays"):
#
# 1. Wayland at scale 2: a headless Weston (no screen, no GPU; pixman renderer) whose output
#    has scale 2, as a 2x laptop panel has. GLFW 3.4 is built with Wayland and X11 here and
#    picks Wayland when XDG_SESSION_TYPE=wayland and WAYLAND_DISPLAY are set; the check fails
#    if the app ends up on X11 instead. On Wayland the window is sized in logical pixels and
#    the framebuffer is twice that, as on a Retina Mac.
# 2. X11 at 200 % and 150 %: Xvfb with Xft.dpi 192 and 144 in the resource database, which
#    GLFW reads as the content scale (X11 has no per-output scale); with GLFW_SCALE_TO_MONITOR
#    the window itself grows, as on Windows, and framebuffer == window size.
#
# usage: tests/gui/hidpi_linux.sh HEM_EXE OUT_DIR
# Needs weston, xvfb (xvfb-run) and xrdb (x11-xserver-utils); software Vulkan (lavapipe) with
# HEM_FORCE_FALLBACK_ADAPTER=1 on CI.
set -euo pipefail

exe=$(realpath "$1")
out=$(realpath -m "$2")
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$out"
status=0

# ---------------------------------------------------------------- 1. Wayland, scale 2
runtime=$(mktemp -d)
chmod 700 "$runtime"
socket=hem-hidpi
renderer=--renderer=pixman
weston --help 2>&1 | grep -q -- '--renderer' || renderer=--use-pixman
XDG_RUNTIME_DIR="$runtime" weston --backend=headless "$renderer" --width=2560 --height=1600 \
    --scale=2 --socket="$socket" --idle-time=0 > "$out/weston.log" 2>&1 &
weston_pid=$!
for _ in $(seq 1 100); do
    [ -S "$runtime/$socket" ] && break
    sleep 0.2
done
if [ ! -S "$runtime/$socket" ]; then
    echo "FAIL Weston did not start:"
    cat "$out/weston.log"
    exit 1
fi
echo "== Wayland (headless Weston $(weston --version 2>&1 | head -1), output scale 2)"
# GLFW draws window decorations through libdecor when it is installed, and libdecor's GTK
# plugin crashes (SIGSEGV after "gdk_seat_get_keyboard: assertion failed") on a compositor
# without a seat, which the headless backend is. A desktop session always has one. An empty
# plugin folder leaves libdecor without a plugin, so GLFW draws its own decorations; the
# window, its framebuffer and its scale are the same either way.
ls /usr/lib/*/libdecor/plugins-1 2> /dev/null || true
no_plugins=$(mktemp -d)
env -u DISPLAY XDG_RUNTIME_DIR="$runtime" WAYLAND_DISPLAY="$socket" XDG_SESSION_TYPE=wayland \
    LIBDECOR_PLUGIN_DIR="$no_plugins" \
    python3 "$here/hidpi_layout.py" "$exe" "$out/wayland-2x" --expect-scale 2 \
    --platform wayland || { status=1; tail -n 40 "$out/weston.log"; }
kill "$weston_pid" 2> /dev/null || true
wait "$weston_pid" 2> /dev/null || true

# ---------------------------------------------------------------- 2. X11, Xft.dpi
for pair in 192:2 144:1.5; do
    dpi=${pair%%:*}
    scale=${pair##*:}
    echo "== X11 (Xvfb, Xft.dpi $dpi)"
    env -u WAYLAND_DISPLAY XDG_SESSION_TYPE=x11 xvfb-run -a -s "-screen 0 3840x2160x24" \
        bash -c 'echo "Xft.dpi: $1" | xrdb -nocpp -merge &&
                 xrdb -query | grep -qx "Xft.dpi:[[:space:]]*$1" &&
                 exec python3 "$2" "$3" "$4" --expect-scale "$5" --platform x11' \
        _ "$dpi" "$here/hidpi_layout.py" "$exe" "$out/x11-$dpi" "$scale" || status=1
done

if [ "$status" -ne 0 ]; then
    echo "hidpi linux: FAILED"
else
    echo "hidpi linux: all checks passed"
fi
exit "$status"
