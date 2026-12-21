"""The view tabs show their whole names (DESIGN.md, "Results views").

The tabs (Slice, 3D, Far field, S-parameters, Photons, Sound, Flow, Structures) are sized to
their names and stay in one row while the view has room for all eight; in a narrower view they
wrap into two rows of four. A name is never shortened or cut. hem is launched at several
window sizes and interface sizes, each with --layout-out (the tabs' rows, and each name's width
beside its segment) and --screenshot, and the run fails unless, for each:

1. hem exits 0 and writes the layout and the screenshot;
2. the tabs are the eight full names, each no wider than its segment, the segments side by
   side inside the tab bar, the bar inside the view (hidpi_layout.check_view_tabs);
3. at the default window size (1600x900) at interface size 1x and 2x, the tabs take one row;
   in a 900x640 window (a view of about 480 px, the least the layout gives it) at 1x and 1.5x,
   two.

usage: view_tabs.py HEM_EXE OUT_DIR
Standard library only. Needs a display (CI: xvfb; locally on a Mac through maclock).
"""
import json
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hidpi_layout  # noqa: E402

# (tag, window size, UI scale or None for the display's, rows wanted or None)
CASES = [
    ("default", None, None, 1),
    ("default_2x", None, "2", 1),
    ("1280x800", "1280x800", None, None),
    ("1024x640", "1024x640", None, None),
    ("900x640", "900x640", None, 2),
    ("900x640_1.5x", "900x640", "1.5", 2),
    ("structures", "1366x768", None, None),
]


def main():
    exe, out = sys.argv[1], os.path.abspath(sys.argv[2])
    os.makedirs(out, exist_ok=True)
    env = dict(os.environ)
    env["HEM_CONFIG_DIR"] = os.path.join(out, "config")  # no saved layout or interface size
    c = hidpi_layout.Checker()
    for tag, size, scale, rows in CASES:
        lay_path = os.path.join(out, "tabs_%s.json" % tag)
        shot = os.path.join(out, "tabs_%s.png" % tag)
        for f in (lay_path, shot):
            if os.path.exists(f):
                os.remove(f)
        # every capability on: all eight views are tabs (a project shows only the views of
        # its capabilities, DESIGN.md "One tool, not a bundle")
        args = [exe, "--capabilities", "all", "--smoke-test", "24", "--smoke-steps", "2",
                "--layout-out", lay_path, "--screenshot", shot]
        if size:
            args += ["--size", size]
        if scale:
            args += ["--scale", scale]
        if tag == "structures":
            args += ["--view", "structures"]  # a results view, its tab selected
        print("$ " + " ".join(args), flush=True)
        r = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                           timeout=600, env=env)
        with open(os.path.join(out, "tabs_%s.log" % tag), "w") as f:
            f.write(r.stdout)
        c.check(r.returncode == 0, "%s: hem exits 0 (exit %d)" % (tag, r.returncode))
        if r.returncode != 0:
            print(r.stdout[-3000:], flush=True)
        if not c.check(os.path.exists(lay_path), "%s: the layout was written" % tag):
            continue
        with open(lay_path) as f:
            lay = json.load(f)
        print("%s: framebuffer %s, UI scale %.2f, view %s, tabs %s in %d row(s)"
              % (tag, lay["framebuffer"], lay["scale"], lay["rects"]["view"],
                 lay["view_tabs"]["bounds"] if "view_tabs" in lay else None,
                 lay.get("view_tabs", {}).get("rows", 0)), flush=True)
        # a window larger than the display shrinks to it: the row count then follows the view
        want = rows
        if rows == 1 and lay["framebuffer"][0] / lay["scale"] < 1600 - 1:
            want = None
        hidpi_layout.check_view_tabs(c, lay, tag, want)
        c.check(os.path.exists(shot), "%s: the screenshot was written" % tag)
    if c.failures:
        print("%d check(s) failed" % len(c.failures))
        sys.exit(1)
    print("view tabs: all checks passed")


if __name__ == "__main__":
    main()
