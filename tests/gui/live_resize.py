"""The window redrawn while it is resized (DESIGN.md "Resizing a window").

1. hem --resize-test: at frame 20, inside one wait for events (as the OS's own loop for a
   drag on the window's edge), the window goes 1600x900 -> 1500x860 -> 1360x820 -> 1200x760
   -> 1280x800 and only the framebuffer-size and window-refresh callbacks draw. The app fails
   the run if a frame was presented at a size other than the framebuffer's, a frame was drawn
   inside another, a callback inside a frame was not refused, the refresh path drew nothing,
   or the solver stepped during the resize. --draw-check checks the last frame's labels and
   every frame's draw data. Screenshots of the first and last sizes, from frames drawn during
   the resize: smoke_resize_<W>x<H>.png.
2. A fresh launch at 1280x800 writes its layout at the same frame.
3. The last frame drawn during the resize has the fresh launch's layout: the same
   framebuffer, areas and UI windows, each within half a pixel.

usage: live_resize.py HEM_EXE OUT_DIR
Standard library only. Needs a display (CI: xvfb).
"""
import json
import os
import subprocess
import sys

exe, out = sys.argv[1], sys.argv[2]
failures = []
SIZES = "1500x860,1360x820,1200x760,1280x800"


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        failures.append(what)


def run(args):
    print("$ " + " ".join(args), flush=True)
    r = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                       timeout=600)
    print(r.stdout, flush=True)
    return r


resized = os.path.join(out, "resize_layout.json")
fresh = os.path.join(out, "resize_fresh_layout.json")
for f in (resized, fresh):
    if os.path.exists(f):
        os.remove(f)

r = run([exe, "--smoke-test", "40", "--smoke-steps", "6", "--size", "1600x900",
         "--resize-test", SIZES, "--resize-screenshot", os.path.join(out, "smoke_resize"),
         "--layout-out", resized, "--draw-check"])
check(r.returncode == 0, "the resize run passes its own checks (exit %d)" % r.returncode)
check("frames presented, 0 at a wrong size" in r.stdout,
      "every presented frame had the framebuffer's size")
check("; 0 nested;" in r.stdout, "no frame was drawn inside another")
shots = [f for f in os.listdir(out) if f.startswith("smoke_resize_") and f.endswith(".png")]
check(len(shots) >= 2, "screenshots at two sizes during the resize: %s" % sorted(shots))

r = run([exe, "--smoke-test", "40", "--smoke-steps", "6", "--size", "1280x800",
         "--layout-out", fresh])
check(r.returncode == 0, "the fresh launch at 1280x800 runs (exit %d)" % r.returncode)

if os.path.exists(resized) and os.path.exists(fresh):
    a = json.load(open(resized))
    b = json.load(open(fresh))
    check(a["framebuffer"] == b["framebuffer"],
          "framebuffer %s after the resize, %s at launch" % (a["framebuffer"], b["framebuffer"]))
    check(abs(a["scale"] - b["scale"]) < 1e-6, "the same UI scale")
    # the resize run keeps its window above others, so a covered window still presents its
    # frames (the system refuses drawables of a window it cannot see: "no frame reached the
    # screen"); a normal launch does not
    check(a.get("floating") is True and b.get("floating") is False,
          "the resize run's window floats above others, a normal launch's does not")

    def close(p, q):
        return len(p) == len(q) and all(abs(x - y) <= 0.5 for x, y in zip(p, q))

    for k, v in b["rects"].items():
        check(close(a["rects"].get(k, []), v),
              "area %s: %s after the resize, %s at launch" % (k, a["rects"].get(k), v))
    wa = {w["name"]: w["bounds"] for w in a["windows"]}
    wb = {w["name"]: w["bounds"] for w in b["windows"]}
    check(sorted(wa) == sorted(wb), "the same UI windows: %s / %s" % (sorted(wa), sorted(wb)))
    for k in sorted(set(wa) & set(wb)):
        check(close(wa[k], wb[k]), "window %s: %s after the resize, %s at launch"
              % (k, wa[k], wb[k]))
else:
    check(False, "both layouts were written")

if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("live resize: all checks passed")
