"""Frames at their real size on a Mac's display, Retina or not (docs/testing.md "HiDPI displays").

Run by hand on a Retina Mac before tagging a release, against the build that will ship:

    python3 tests/gui/hidpi_mac.py /path/to/HEM.app OUT_DIR
    python3 tests/gui/hidpi_mac.py build/hem OUT_DIR

It also runs on macOS CI, whose displays are 1x, where it must pass too. It launches the main
window, the welcome screen and the Settings sheet (hidpi_layout.py), reads each --layout-out
file and fails unless:

- the platform is Cocoa and the layout reports the window's backingScaleFactor and its
  CAMetalLayer's contentsScale;
- contentsScale == backingScaleFactor (v1.8.2 left the layer at 1 on Retina: each frame showed
  at twice its size, cropped at the top left);
- framebuffer == window size in points x backingScaleFactor, and == the requested size x the
  UI scale, and the UI scale == backingScaleFactor;
- every area and UI window lies inside the framebuffer, and each screenshot has its size.

--expect-scale 2 makes a 1x display fail, so a release check cannot pass on the wrong screen
(for example a Mac with only an external 1x monitor attached).

usage: hidpi_mac.py HEM.app|HEM_EXE OUT_DIR [--expect-scale S] [--size WxH]
Standard library only.
"""
import argparse
import json
import os
import plistlib
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hidpi_layout  # noqa: E402


def resolve(path):
    """The executable inside a .app bundle, or `path` itself."""
    if path.rstrip("/").endswith(".app") and os.path.isdir(path):
        with open(os.path.join(path, "Contents", "Info.plist"), "rb") as f:
            name = plistlib.load(f)["CFBundleExecutable"]
        return os.path.join(path, "Contents", "MacOS", name)
    return path


def main():
    if sys.platform != "darwin":
        print("hidpi_mac.py runs on macOS only")
        sys.exit(2)
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("app", help="HEM.app or the hem executable")
    ap.add_argument("out")
    ap.add_argument("--expect-scale", type=float, default=None,
                    help="the display's backingScaleFactor (2 on Retina); default: whatever"
                    " the window reports, which must then agree everywhere")
    ap.add_argument("--size", default="1024x640")
    a = ap.parse_args()
    exe = resolve(a.app)
    if not os.access(exe, os.X_OK):
        print("not an executable: %s" % exe)
        sys.exit(2)
    c = hidpi_layout.Checker()
    hidpi_layout.run_screens(c, exe, a.out, hidpi_layout.parse_size(a.size), a.expect_scale,
                             "cocoa")
    # the UI scale is the backing scale here (no interface size preference in this run)
    seen = set()
    for name, _, _ in hidpi_layout.SCREENS:
        p = os.path.join(a.out, "hidpi_%s.json" % name)
        if not os.path.exists(p):
            continue
        with open(p) as f:
            lay = json.load(f)
        b = lay.get("backing_scale_factor")
        if b is not None:
            seen.add(b)
            c.check(abs(lay["scale"] - b) < 0.01, "%s: UI scale %.3f == backingScaleFactor %.3f"
                    % (name, lay["scale"], b))
    if seen and max(seen) < 1.5:
        print("note: this display is 1x (backingScaleFactor %s); the release check needs a"
              " Retina display (--expect-scale 2)" % sorted(seen))
    if c.failures:
        print("%d check(s) failed" % len(c.failures))
        sys.exit(1)
    print("hidpi mac: all checks passed (backingScaleFactor %s)" % sorted(seen))


if __name__ == "__main__":
    main()
