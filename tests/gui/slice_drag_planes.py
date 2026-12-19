"""The Slice slider dragged by the pointer on each plane (hem --drag-slice-pointer): YZ, XZ and
XY, in the slice view or the 3D view, during a run.

Each run must pass on its own: the slider follows the pointer to the cell, the playback bar
stays on screen through the drag, and the drag's 95th-percentile frame time keeps the budget
hem itself checks (src/app/main_app.c, drag_time). Then YZ and XZ are compared with XY: their
dragging p95 must be within 1.5 times XY's plus 4 ms (software GPUs make single frames noisy),
so no plane drags slower than another.

usage: slice_drag_planes.py HEM_EXE VIEW (slice | 3d)
Standard library only. Needs a display (CI: xvfb).
"""
import re
import subprocess
import sys

exe, view = sys.argv[1], sys.argv[2]
failures = []
p95 = {}
for plane in ("z", "x", "y"):  # XY first: the others are compared with it
    cmd = [exe, "--smoke-test", "260", "--drag-slice-pointer", "--size", "1600x900",
           "--plane", plane, "--view", view]
    r = subprocess.run(cmd, stderr=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
                       timeout=600)
    log = r.stderr + r.stdout
    m = re.search(r"dragging ([0-9.]+) ms median, ([0-9.]+) ms p95", log)
    follow = re.search(r"off the pointer in (\d+) of (\d+) frames; the playback bar was gone "
                       r"in (\d+)", log)
    name = {"x": "YZ", "y": "XZ", "z": "XY"}[plane]
    if r.returncode != 0 or not m or not follow:
        failures.append("%s: hem exited %d" % (name, r.returncode))
        print("".join(log.splitlines(True)[-30:]))
        continue
    p95[plane] = float(m.group(2))
    print("%s: dragging %s ms median, %s ms p95; off the pointer in %s of %s frames, bar gone "
          "in %s" % (name, m.group(1), m.group(2), follow.group(1), follow.group(2),
                     follow.group(3)), flush=True)
if "z" in p95:
    for plane in ("x", "y"):
        if plane in p95 and p95[plane] > 1.5 * p95["z"] + 4.0:
            failures.append("%s drags slower than XY: p95 %.1f ms against %.1f ms" % (
                {"x": "YZ", "y": "XZ"}[plane], p95[plane], p95["z"]))
for f in failures:
    print("FAIL " + f)
sys.exit(1 if failures else 0)
