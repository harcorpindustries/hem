"""Thousands of point sources in the views: a Rodin coil (two bifilar windings of a torus
knot, 12 pins, skip 5) laid on the grid's edges as 2638 point current sources, with 4 probes
and a DFT monitor on the midplane, opened in 3D and switched to the XY slice half way
(hem --draw-check).

- no frame's UI draw data overflows (32-bit indices; nothing joins unrelated vertices);
- no two labels drawn on the view cover each other on the last frame, the axis caption
  included (marker names are left out where they would collide, and above a density
  threshold);
- the screenshot is written (smoke_many_sources.png).

usage: many_sources.py HEM_EXE OUT_DIR
Standard library only. Needs a display (CI: xvfb).
"""
import json
import math
import os
import re
import subprocess
import sys
from collections import defaultdict

exe, out = sys.argv[1], sys.argv[2]
failures = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        failures.append(what)


def coil_sources(cell=1e-3, big_r=0.030, small_r=0.018, skip=5, pins=12, f0=300e6):
    """Each winding walked in cell steps along the grid's edges; an edge's net current
    becomes one point source on that edge's E component."""
    edges = defaultdict(float)
    for w in range(2):
        off = 2 * math.pi * w / pins
        n = 20000
        node = None
        start = None
        for k in range(n + 1):
            t = 2 * math.pi * k / n
            ph, th = skip * t + off, pins * t
            rr = big_r + small_r * math.cos(th)
            p = (rr * math.cos(ph), rr * math.sin(ph), small_r * math.sin(th))
            tgt = tuple(int(round(c / cell)) for c in p)
            if node is None:
                node = start = tgt
                continue
            while node != tgt:
                d = [tgt[i] - node[i] for i in range(3)]
                a = max(range(3), key=lambda i: abs(d[i]))
                s = 1 if d[a] > 0 else -1
                nxt = list(node)
                nxt[a] += s
                nxt = tuple(nxt)
                lo = node if s > 0 else nxt
                edges[(a,) + lo] += s
                node = nxt
        assert node == start, "the winding does not close"
    sources = []
    for (a, i, j, k), amp in sorted(edges.items()):
        if abs(amp) < 1e-12:
            continue
        pos = [i * cell, j * cell, k * cell]
        pos[a] += cell / 2
        sources.append({"name": "w%d" % len(sources), "component": "E" + "xyz"[a],
                        "position": [round(v, 6) for v in pos],
                        "waveform": {"type": "sine", "f0": f0, "amplitude": amp}})
    return sources


sources = coil_sources()
scene = {
    "schema_version": 1,
    "name": "Rodin coil (many sources)",
    "domain": {"min": [-0.07, -0.07, -0.045], "max": [0.07, 0.07, 0.045],
               "cell": [1e-3, 1e-3, 1e-3]},
    "time": {"steps": 10500},
    "boundaries": "cpml",
    "sources": sources,
    "probes": [{"name": "Hz_centre", "component": "Hz", "position": [0, 0, 0]},
               {"name": "Hz_axis_30mm", "component": "Hz", "position": [0, 0, 0.03]},
               {"name": "Hphi_in_core", "component": "Hy", "position": [0.03, 0, 0]},
               {"name": "Hz_in_core", "component": "Hz", "position": [0.03, 0, 0]}],
    "monitors": [{"name": "E_midplane", "normal": "z", "position": 0.0,
                  "frequencies": [300e6]}],
}
check(2500 <= len(sources) <= 3500, "the coil has about 3000 sources (%d)" % len(sources))
os.makedirs(out, exist_ok=True)
path = os.path.join(out, "many_sources.json")
with open(path, "w") as fh:
    json.dump(scene, fh)

shot = os.path.join(out, "smoke_many_sources.png")
if os.path.exists(shot):
    os.remove(shot)
cmd = [exe, path, "--view", "3d", "--plane", "z", "--draw-check", "--smoke-test", "60",
       "--smoke-steps", "2", "--size", "1600x900", "--screenshot", shot]
p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                   timeout=900)
log = p.stdout
sys.stdout.write(log)
check(p.returncode == 0, "hem --draw-check exits 0 (%d)" % p.returncode)
check("from the 3D view to the slice" in log, "the run switched from 3D to the slice")
m = re.search(r"at most (\d+) UI vertices \((\d+) indices\).*?(\d+) frames not drawn whole",
              log)
check(m is not None, "the draw data is reported")
if m:
    check(int(m.group(3)) == 0, "no frame's draw data overflowed (%s)" % m.group(3))
m = re.search(r"(\d+) labels on the view checked for overlap, (\d+) overlap", log)
check(m is not None and int(m.group(2)) == 0, "no labels on the view overlap")
check(os.path.exists(shot) and os.path.getsize(shot) > 0, "the screenshot is written")

if failures:
    print("%d failures" % len(failures))
    sys.exit(1)
print("all checks passed")
