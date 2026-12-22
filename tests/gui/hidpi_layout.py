"""The interface on a high-density (HiDPI) display (docs/testing.md "HiDPI displays").

Launches hem three times on the display it is given (the main window with the demo scene, the
welcome screen, the Settings sheet), each with --layout-out and --screenshot, and checks:

1. the GLFW platform is the one asked for (--platform), so a run meant for Wayland cannot pass
   on X11 by mistake;
2. the system's content scale and the UI scale are the display's (--expect-scale; without it,
   the UI scale must follow the content scale, rounded to a quarter as the app does);
3. framebuffer == window size x pixels per screen coordinate, where that is the display scale
   on macOS and Wayland (the window is sized in points / logical pixels) and 1 on Windows and
   X11 (the window is sized in pixels and GLFW_SCALE_TO_MONITOR grows it instead);
4. framebuffer == the requested size (logical pixels) x the UI scale, unless the window had to
   shrink to fit the display's work area, and then it fits that area;
5. on macOS: the CAMetalLayer's contentsScale == the window's backingScaleFactor == the
   framebuffer's pixels per point (the v1.8.2 Retina regression: a layer left at 1 shows every
   frame at twice its size, cropped at the top left);
6. every area of the layout and every UI window built in the frame (the welcome screen and the
   Settings sheet included) lies inside the framebuffer;
7. the screenshot has the framebuffer's size;
8. the main window's view tabs show every name whole (view_tabs.py has the details).

usage: hidpi_layout.py HEM_EXE OUT_DIR [--expect-scale S] [--platform NAME] [--size WxH]
Standard library only. Needs a display (CI: a headless Wayland compositor at scale 2, Xvfb
with Xft.dpi, Windows at 150 % and 200 %; macOS through hidpi_mac.py).
"""
import argparse
import json
import os
import struct
import subprocess
import sys

TOL = 0.5  # layout coordinates are floats; half a pixel is a rounding, not an overflow

# (name, extra arguments, the UI window that must be there)
SCREENS = [
    ("main", [], "viewport"),
    ("welcome", ["--start"], "start"),
    ("settings", ["--sheet", "settings"], "sheet"),
]


class Checker:
    def __init__(self):
        self.failures = []

    def check(self, cond, what):
        print(("ok   " if cond else "FAIL ") + what, flush=True)
        if not cond:
            self.failures.append(what)
        return cond


def png_size(path):
    with open(path, "rb") as f:
        head = f.read(24)
    if len(head) < 24 or head[:8] != b"\x89PNG\r\n\x1a\n":
        return None
    return list(struct.unpack(">II", head[16:24]))


def fits(box, fb):
    x, y, w, h = box
    return x >= -TOL and y >= -TOL and x + w <= fb[0] + TOL and y + h <= fb[1] + TOL


def check_layout(c, lay, tag, size, expect_scale=None, platform=None, need_window=None):
    """The checks above on one --layout-out file `lay` (a dict) of a run at `size` (w, h)."""
    fb, win, scale = lay["framebuffer"], lay["window"], lay["scale"]
    cs = lay["content_scale"]
    plat = lay["platform"]
    print("%s: %s, window %s, framebuffer %s, UI scale %.3f, content scale %s, work area %s"
          % (tag, plat, win, fb, scale, cs, lay.get("workarea")), flush=True)
    if platform:
        c.check(plat == platform, "%s: GLFW platform %s (want %s)" % (tag, plat, platform))
    if expect_scale is not None:
        c.check(abs(scale - expect_scale) < 0.01,
                "%s: UI scale %.3f == display scale %.3f" % (tag, scale, expect_scale))
        c.check(abs(cs[0] - expect_scale) < 0.01 and abs(cs[1] - expect_scale) < 0.01,
                "%s: content scale %s == %.3f" % (tag, cs, expect_scale))
    else:
        want = max(1.0, round(cs[0] * 4.0) / 4.0)
        c.check(abs(scale - want) < 0.01,
                "%s: UI scale %.3f follows the content scale %s" % (tag, scale, cs))
    c.check(win[0] > 0 and win[1] > 0, "%s: window size %s" % (tag, win))
    if win[0] <= 0 or win[1] <= 0:
        return

    # 3. framebuffer pixels per screen coordinate
    per = scale if plat in ("cocoa", "wayland") else 1.0
    if plat == "cocoa" and lay.get("backing_scale_factor"):
        per = lay["backing_scale_factor"]
    want_fb = [round(win[0] * per), round(win[1] * per)]
    c.check(abs(fb[0] - want_fb[0]) <= 1 and abs(fb[1] - want_fb[1]) <= 1,
            "%s: framebuffer %s == window %s x %.2f px per coordinate"
            % (tag, fb, win, per))

    # 4. the requested logical size at the UI scale, or shrunk to the work area
    req = [round(size[0] * scale), round(size[1] * scale)]
    wa = lay.get("workarea") or [0, 0, 0, 0]
    wa_px = [round(wa[2] * per), round(wa[3] * per)]
    shrunk = wa[2] > 0 and wa[3] > 0 and (req[0] > wa_px[0] or req[1] > wa_px[1])
    if shrunk:
        c.check(fb[0] <= wa_px[0] + 1 and fb[1] <= wa_px[1] + 1,
                "%s: the window (%s px at %.2fx is more than the work area %s px) shrank to fit:"
                " framebuffer %s" % (tag, req, scale, wa_px, fb))
    else:
        c.check(abs(fb[0] - req[0]) <= 1 and abs(fb[1] - req[1]) <= 1,
                "%s: framebuffer %s == requested %dx%d x UI scale %.2f = %s"
                % (tag, fb, size[0], size[1], scale, req))

    # 5. macOS: the layer shows one drawable pixel per backing pixel
    if plat == "cocoa":
        b, k = lay.get("backing_scale_factor"), lay.get("contents_scale")
        if c.check(b is not None and k is not None,
                   "%s: backingScaleFactor %s and contentsScale %s are reported" % (tag, b, k)):
            c.check(abs(k - b) < 1e-3,
                    "%s: CAMetalLayer contentsScale %.3f == NSWindow backingScaleFactor %.3f"
                    % (tag, k, b))
            c.check(abs(fb[0] - win[0] * b) <= 1,
                    "%s: framebuffer %s == window %s points x backingScaleFactor %.3f"
                    % (tag, fb, win, b))

    # 6. everything inside the framebuffer
    for name, r in sorted(lay["rects"].items()):
        if r[2] <= 0 or r[3] <= 0:
            continue  # a hidden area
        c.check(fits(r, fb), "%s: area %s %s inside the framebuffer %s" % (tag, name, r, fb))
    names = []
    for w in lay["windows"]:
        names.append(w["name"])
        c.check(fits(w["bounds"], fb), "%s: UI window %s %s inside the framebuffer %s"
                % (tag, w["name"], w["bounds"], fb))
    if need_window:
        c.check(need_window in names, "%s: UI window %r is shown (%s)" % (tag, need_window, names))


# the view tabs' names, never shortened (DESIGN.md, "Results views"); Sketch is there while
# Modelling is on, as it is with every capability on (DESIGN.md, "Sketcher")
TAB_NAMES = ["Slice", "3D", "Far field", "S-parameters", "Photons", "Sound", "Flow",
             "Structures", "Sketch"]


def check_view_tabs(c, lay, tag, want_rows=None):
    """The view tabs in a --layout-out file: all eight with their whole names, each name no
    wider than its segment, the segments side by side inside the tabs, the tabs inside the
    view, in one row or wrapped to two (and `want_rows` when given)."""
    vt = lay.get("view_tabs")
    if not c.check(vt is not None, "%s: the layout has the view tabs" % tag):
        return
    tabs = vt["tabs"]
    names = [t["name"] for t in tabs]
    c.check(names == TAB_NAMES, "%s: the view tabs are %s" % (tag, names))
    rows = vt["rows"]
    c.check(rows in (1, 2), "%s: the view tabs take %d row(s)" % (tag, rows))
    if want_rows is not None:
        c.check(rows == want_rows, "%s: the view tabs take %d row(s) (want %d)"
                % (tag, rows, want_rows))
    b = vt["bounds"]
    view = lay["rects"]["view"]
    c.check(b[0] >= view[0] - TOL and b[1] >= view[1] - TOL and
            b[0] + b[2] <= view[0] + view[2] + TOL and b[1] + b[3] <= view[1] + view[3] + TOL,
            "%s: the view tabs %s lie inside the view %s" % (tag, b, view))
    cut = [t["name"] for t in tabs if t["text_w"] > t["bounds"][2] + TOL]
    c.check(not cut, "%s: every tab's name fits its segment (cut: %s)" % (tag, cut))
    outside = [t["name"] for t in tabs
               if not (t["bounds"][0] >= b[0] - TOL and t["bounds"][1] >= b[1] - TOL and
                       t["bounds"][0] + t["bounds"][2] <= b[0] + b[2] + TOL and
                       t["bounds"][1] + t["bounds"][3] <= b[1] + b[3] + TOL)]
    c.check(not outside, "%s: every tab lies inside the tab bar (outside: %s)" % (tag, outside))
    over = []
    for i in range(len(tabs)):
        for j in range(i + 1, len(tabs)):
            p, q = tabs[i]["bounds"], tabs[j]["bounds"]
            if (p[0] < q[0] + q[2] - TOL and q[0] < p[0] + p[2] - TOL and
                    p[1] < q[1] + q[3] - TOL and q[1] < p[1] + p[3] - TOL):
                over.append((tabs[i]["name"], tabs[j]["name"]))
    c.check(not over, "%s: no two tabs overlap (%s)" % (tag, over))


def run_screens(c, exe, out, size, expect_scale=None, platform=None, env_extra=None):
    """Launch hem once per screen in SCREENS and check each layout."""
    os.makedirs(out, exist_ok=True)
    env = dict(os.environ)
    env["HEM_CONFIG_DIR"] = os.path.join(out, "config")  # no saved interface size or layout
    env.update(env_extra or {})
    for name, extra, need in SCREENS:
        lay_path = os.path.join(out, "hidpi_%s.json" % name)
        shot = os.path.join(out, "hidpi_%s.png" % name)
        for f in (lay_path, shot):
            if os.path.exists(f):
                os.remove(f)
        # every capability on, so every view has its tab (the checks below want all eight)
        args = [exe] + extra + ["--capabilities", "all", "--smoke-test", "24", "--smoke-steps", "2",
                                "--size", "%dx%d" % tuple(size),
                                "--layout-out", lay_path, "--screenshot", shot]
        print("$ " + " ".join(args), flush=True)
        r = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                           timeout=600, env=env)
        print(r.stdout[-4000:], flush=True)
        with open(os.path.join(out, "hidpi_%s.log" % name), "w") as f:
            f.write(r.stdout)  # kept with the layouts and screenshots (CI artifact)
        c.check(r.returncode == 0, "%s: hem exits 0 (exit %d)" % (name, r.returncode))
        if not c.check(os.path.exists(lay_path), "%s: the layout was written" % name):
            continue
        with open(lay_path) as f:
            lay = json.load(f)
        check_layout(c, lay, name, size, expect_scale, platform, need)
        if name == "main":
            check_view_tabs(c, lay, name)
        if c.check(os.path.exists(shot), "%s: the screenshot was written" % name):
            c.check(png_size(shot) == lay["framebuffer"], "%s: screenshot %s == framebuffer %s"
                    % (name, png_size(shot), lay["framebuffer"]))


def parse_size(s):
    w, h = s.lower().split("x")
    return [int(w), int(h)]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("exe")
    ap.add_argument("out")
    ap.add_argument("--expect-scale", type=float, default=None)
    ap.add_argument("--platform", default=None, help="cocoa, win32, wayland or x11")
    ap.add_argument("--size", default="1024x640", help="logical window size (default 1024x640,"
                    " the smallest the layout is made for)")
    a = ap.parse_args()
    c = Checker()
    run_screens(c, a.exe, a.out, parse_size(a.size), a.expect_scale, a.platform)
    if c.failures:
        print("%d check(s) failed" % len(c.failures))
        sys.exit(1)
    print("hidpi layout: all checks passed")


if __name__ == "__main__":
    main()
