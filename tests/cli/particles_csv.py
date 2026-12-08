"""hem-cli run on a scene with particles writes particles.csv, collected.csv and dumps.

usage: particles_csv.py HEM_CLI SCENE_JSON OUT_DIR
Standard library only.
"""
import csv
import os
import shutil
import subprocess
import sys

exe, scene, out = sys.argv[1], sys.argv[2], sys.argv[3]
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)
failures = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        failures.append(what)


p = subprocess.run([exe, "run", scene, "--cpu", "--out-dir", out, "--particle-dump", "100",
                    "-o", os.path.join(out, "probes.csv")], capture_output=True, text=True,
                   timeout=600)
check(p.returncode == 0, "hem-cli run exits 0")
if p.returncode != 0:
    print(p.stdout, p.stderr)
    sys.exit(1)

with open(os.path.join(out, "particles.csv"), newline="") as f:
    rows = list(csv.DictReader(f))
check(len(rows) >= 10, "particles.csv has a row per block (%d rows)" % len(rows))
check(rows[0]["step"] == "0" and rows[-1]["step"] == "300", "rows from step 0 to the end")
steps = [int(r["step"]) for r in rows]
check(steps == sorted(steps), "rows in step order")
check(int(rows[-1]["injected"]) > 0 and int(rows[-1]["count"]) > 0, "particles injected")
check(float(rows[-1]["kinetic_energy_j"]) > 0.0, "kinetic energy positive")
anode = [k for k in rows[0].keys() if k.startswith("collected_c:")]
check(anode == ["collected_c:anode, top"], "one collected column per object, names kept")

with open(os.path.join(out, "collected.csv"), newline="") as f:
    coll = list(csv.DictReader(f))
check(len(coll) == 1 and coll[0]["name"] == "anode, top", "collected.csv lists the object")
q = float(coll[0]["collected_charge_c"])
check(q < 0.0, "the anode collected electrons (%.3e C)" % q)
check(abs(q - float(rows[-1]["collected_c:anode, top"])) <= 1e-6 * abs(q),
      "collected.csv agrees with the last row of particles.csv")

with open(os.path.join(out, "particle_dump.csv"), newline="") as f:
    dump = list(csv.DictReader(f))
dsteps = sorted({int(r["step"]) for r in dump})
check(dsteps == [100, 200, 300], "dumps every 100 steps (%s)" % dsteps)
check(all(r["species"] == "e" for r in dump), "dump rows carry the species name")
zs = [float(r["z_m"]) for r in dump]
check(all(0.0 <= z <= 0.02 for z in zs), "dumped positions inside the domain")

print("%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)
