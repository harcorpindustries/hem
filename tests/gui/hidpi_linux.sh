#!/usr/bin/env bash
# The interface on high-density displays under Linux (docs/testing.md "HiDPI displays"):
#
# 1. Wayland at scale 2: Weston (pixman renderer) whose output has scale 2, as a 2x laptop
#    panel has, running as a window inside Xvfb (Weston's X11 backend), which gives it a seat
#    with a keyboard and a pointer. Weston's headless backend has no seat, and GLFW 3.4 then
#    crashes in glfwInit (wl_init.c: wl_seat_get_version on a NULL seat); every desktop
#    session has a seat, so the nested Weston is the faithful set-up. GLFW 3.4 is built with
#    Wayland and X11 here and picks Wayland when XDG_SESSION_TYPE=wayland and WAYLAND_DISPLAY
#    are set; the app gets no DISPLAY, and the check fails if it ends up on X11 anyway. On
#    Wayland the window is sized in logical pixels and the framebuffer is twice that, as on a
#    Retina Mac.
# 2. X11 at 200 % and 150 %: Xvfb with Xft.dpi 192 and 144 in the resource database, which
#    GLFW reads as the content scale (X11 has no per-output scale); with GLFW_SCALE_TO_MONITOR
#    the window itself grows, as on Windows, and framebuffer == window size.
#
# usage: tests/gui/hidpi_linux.sh HEM_EXE OUT_DIR
# Needs weston, xvfb (xvfb-run) and xrdb (x11-xserver-utils); software Vulkan (lavapipe) with
# HEM_FORCE_FALLBACK_ADAPTER=1 on CI.
set -euo pipefail

# ---------------------------------------------------------------- 1, inside Xvfb
if [ "${1:-}" = "--wayland-inside-x" ]; then
    exe=$2
    out=$3
    here=$4
    runtime=$(mktemp -d)
    chmod 700 "$runtime"
    socket=hem-hidpi
    renderer=--renderer=pixman
    weston --help 2>&1 | grep -q -- '--renderer' || renderer=--use-pixman
    # a 1600 x 1000 logical output, 3200 x 2000 pixels at scale 2
    XDG_RUNTIME_DIR="$runtime" weston --backend=x11 "$renderer" --width=1600 --height=1000 \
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
    st=0
    env -u DISPLAY XDG_RUNTIME_DIR="$runtime" WAYLAND_DISPLAY="$socket" \
        XDG_SESSION_TYPE=wayland python3 "$here/hidpi_layout.py" "$exe" "$out/wayland-2x" \
        --expect-scale 2 --platform wayland || st=1
    if [ "$st" -ne 0 ]; then
        tail -n 40 "$out/weston.log"
    fi
    kill "$weston_pid" 2> /dev/null || true
    wait "$weston_pid" 2> /dev/null || true
    exit "$st"
fi

exe=$(realpath "$1")
out=$(realpath -m "$2")
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$out"
status=0

# ---------------------------------------------------------------- 1. Wayland, scale 2
echo "== Wayland ($(weston --version 2>&1 | head -1), X11 backend in Xvfb, output scale 2)"
env -u WAYLAND_DISPLAY xvfb-run -a -s "-screen 0 3840x2160x24" \
    bash "$0" --wayland-inside-x "$exe" "$out" "$here" || status=1

# ---------------------------------------------------------------- 2. X11, Xft.dpi
for pair in 192:2 144:1.5; do
    dpi=${pair%%:*}
    scale=${pair##*:}
    echo "== X11 (Xvfb, Xft.dpi $dpi)"
    # -noreset: Xvfb otherwise resets when its last client (xrdb) leaves, and the reset
    # empties the resource database again
    env -u WAYLAND_DISPLAY XDG_SESSION_TYPE=x11 \
        xvfb-run -a -s "-screen 0 3840x2160x24 -noreset" \
        bash -c 'echo "Xft.dpi: $1" | xrdb -nocpp -merge
                 if ! xrdb -query | grep -qx "Xft.dpi:[[:space:]]*$1"; then
                     echo "FAIL Xft.dpi $1 is not in the resource database:"; xrdb -query
                     exit 1
                 fi
                 exec python3 "$2" "$3" "$4" --expect-scale "$5" --platform x11' \
        _ "$dpi" "$here/hidpi_layout.py" "$exe" "$out/x11-$dpi" "$scale" || status=1
done

if [ "$status" -ne 0 ]; then
    echo "hidpi linux: FAILED"
else
    echo "hidpi linux: all checks passed"
fi
exit "$status"
