"""Nothing over the view but the content (DESIGN.md "One tool, not a bundle", rule B; PLAN.md
12g.7). The slice no longer draws a header and a hint line at the view's top: the plane, the
field, its range and the zoom are the corner label at the bottom left, as the 3D view's view
and projection are, and the navigation keys are in the command search and the Keyboard
shortcuts sheet. hem is launched in the slice and the 3D view at interface sizes 75 %, 100 %
and 200 % with --layout-out, and for each the texts drawn over the view (`view_texts`) are
checked:

1. none is the old hint ("drag or ...", "pinch to zoom", "Space to run");
2. no text in the view's top half names the plane or the projection (the corner label's words);
3. the corner label is there, in the bottom left quarter of the view;
4. every text lies inside the view, and in the slice the corner label covers none of it.

usage: view_clear.py HEM_EXE OUT_DIR
Standard library only. Needs a display (CI: xvfb; locally on a Mac through maclock).
"""
import json
import os
import subprocess
import sys

CASES = [  # (tag, view, interface size)
    ("slice_75", None, "75"), ("slice_100", None, "100"), ("slice_200", None, "200"),
    ("3d_75", "3d", "75"), ("3d_100", "3d", "100"), ("3d_200", "3d", "200"),
]
HINT = ("drag or", "pinch to zoom", "Space to run", "two-finger")
failures = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        failures.append(what)
    return cond


def main():
    exe, out = sys.argv[1], os.path.abspath(sys.argv[2])
    os.makedirs(out, exist_ok=True)
    for tag, view, size in CASES:
        env = dict(os.environ, HEM_CONFIG_DIR=os.path.join(out, "config_" + tag))
        os.makedirs(env["HEM_CONFIG_DIR"], exist_ok=True)
        with open(os.path.join(env["HEM_CONFIG_DIR"], "prefs.txt"), "w") as f:
            f.write("ui_size=%s\nshow_start=0\n" % size)
        lay = os.path.join(out, "clear_%s.json" % tag)
        shot = os.path.join(out, "clear_%s.png" % tag)
        if os.path.exists(lay):
            os.remove(lay)
        args = [exe, "--smoke-test", "24", "--smoke-steps", "2", "--size", "1600x900",
                "--layout-out", lay, "--screenshot", shot]
        if view:
            args += ["--view", view]
        r = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                           timeout=600, env=env)
        if not check(r.returncode == 0 and os.path.exists(lay), "%s: hem ran and wrote its layout"
                     % tag):
            print(r.stdout[-3000:])
            continue
        with open(lay) as f:
            d = json.load(f)
        v = d["rects"]["view"]
        texts = d.get("view_texts", [])
        words = ("plane", "Perspective", "Orthographic")
        check(not [t for t in texts if any(h in t["text"] for h in HINT)],
              "%s: no hint line over the view" % tag)
        top = [t["text"] for t in texts if t["bounds"][1] < v[1] + v[3] * 0.5 and
               any(w in t["text"] for w in words)]
        check(not top, "%s: nothing at the view's top names the plane or the projection (%s)"
              % (tag, top))
        corner = [t for t in texts if any(w in t["text"] for w in words) and
                  t["bounds"][0] < v[0] + v[2] * 0.5 and t["bounds"][1] > v[1] + v[3] * 0.5]
        check(bool(corner), "%s: the corner label is at the bottom left (%s)"
              % (tag, [t["text"] for t in corner]))
        sl = d["rects"].get("slice")
        if sl and not view:  # at zoom 1 the corner label covers no part of the slice
            over = [t["text"] for t in corner if not (
                t["bounds"][0] + t["bounds"][2] <= sl[0] or t["bounds"][0] >= sl[0] + sl[2] or
                t["bounds"][1] + t["bounds"][3] <= sl[1] or t["bounds"][1] >= sl[1] + sl[3])]
            check(not over, "%s: the corner label covers none of the slice (%s)" % (tag, over))
        tol = 1.0
        outside = [t["text"] for t in texts if t["bounds"][2] > 0 and not (
            t["bounds"][0] >= v[0] - tol and t["bounds"][1] >= v[1] - tol and
            t["bounds"][0] + t["bounds"][2] <= v[0] + v[2] + tol and
            t["bounds"][1] + t["bounds"][3] <= v[1] + v[3] + tol)]
        check(not outside, "%s: every text inside the view (outside: %s)" % (tag, outside))
    if failures:
        print("%d check(s) failed" % len(failures))
        sys.exit(1)
    print("all checks passed")


if __name__ == "__main__":
    main()
