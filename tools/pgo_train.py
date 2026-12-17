#!/usr/bin/env python3
"""Train a profile-guided build of HEM on the reference workloads (PLAN.md Phase 12f item 10).

  cmake -S . -B build-pgo-gen -DCMAKE_BUILD_TYPE=Release -DHEM_PGO=GENERATE
  cmake --build build-pgo-gen --target hem-cli
  python3 tools/pgo_train.py build-pgo-gen          # writes build-pgo-gen/pgo/hem.profdata
  cmake -S . -B build-pgo -DCMAKE_BUILD_TYPE=Release -DHEM_PGO=USE \\
        -DHEM_PGO_PROFILE=$PWD/build-pgo-gen/pgo/hem.profdata     (Clang)
        -DHEM_PGO_PROFILE=$PWD/build-pgo-gen/pgo                  (GCC)

The training runs hem-cli on the reference workloads: the demo scene on the GPU and on the CPU
reference solver, and every world scene in tests/bench/workloads/ (heat, acoustics, fluid);
where that folder does not exist yet, the world examples it is made from. With Clang, the raw
profiles are merged with llvm-profdata (found next to the compiler, through xcrun on macOS,
or on PATH); with GCC the .gcda files in <build>/pgo are the profile.

Dependency-free; Python 3.8+.
"""

import glob
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))


def cli(build):
    for p in ("hem-cli", "hem-cli.exe", "Release/hem-cli.exe"):
        f = os.path.join(build, p)
        if os.path.exists(f):
            return f
    sys.exit("pgo_train: no hem-cli in %s (build it with -DHEM_PGO=GENERATE first)" % build)


def runs():
    demo = os.path.join(ROOT, "examples", "demo_tactical.json")
    yield ["run", demo, "--steps", "300"]
    yield ["run", demo, "--cpu", "--steps", "60"]
    worlds = sorted(glob.glob(os.path.join(ROOT, "tests", "bench", "workloads", "*.json")))
    worlds = [w for w in worlds if '"physics"' in open(w, encoding="utf-8").read()]
    if worlds:
        for w in worlds:
            yield ["world", w]
    else:
        ex = os.path.join(ROOT, "examples", "world")
        yield ["world", os.path.join(ex, "heat_board.json"), "--until", "10"]
        yield ["world", os.path.join(ex, "acoustics_room.json"), "--until", "0.05"]
        yield ["world", os.path.join(ex, "fluid_cavity.json"), "--until", "2"]
        yield ["world", os.path.join(ex, "heat_board.json"), "--heat-device", "cpu", "--until", "10"]


def llvm_profdata():
    for name in ("llvm-profdata",):
        p = shutil.which(name)
        if p:
            return [p]
    if sys.platform == "darwin" and shutil.which("xcrun"):
        return ["xcrun", "llvm-profdata"]
    sys.exit("pgo_train: llvm-profdata not found")


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: pgo_train.py <build directory configured with -DHEM_PGO=GENERATE>")
    build = os.path.abspath(sys.argv[1])
    exe = cli(build)
    pgo = os.path.join(build, "pgo")
    os.makedirs(pgo, exist_ok=True)
    for f in glob.glob(os.path.join(pgo, "*.profraw")):
        os.remove(f)
    work = tempfile.mkdtemp(prefix="hem-pgo-")
    env = dict(os.environ, HEM_CONFIG_DIR=os.path.join(work, "config"))
    for args in runs():
        print("pgo_train: hem-cli " + " ".join(os.path.relpath(a, ROOT) if os.path.isabs(a)
                                               else a for a in args), flush=True)
        r = subprocess.run([exe] + args, cwd=work, env=env, stdout=subprocess.DEVNULL)
        if r.returncode != 0:
            sys.exit("pgo_train: hem-cli failed (%d)" % r.returncode)
    shutil.rmtree(work, ignore_errors=True)
    raw = glob.glob(os.path.join(pgo, "*.profraw"))
    if raw:
        out = os.path.join(pgo, "hem.profdata")
        subprocess.run(llvm_profdata() + ["merge", "-o", out] + raw, check=True)
        print("pgo_train: wrote %s (HEM_PGO_PROFILE)" % out)
    elif glob.glob(os.path.join(pgo, "**", "*.gcda"), recursive=True):
        print("pgo_train: GCC profile in %s (HEM_PGO_PROFILE)" % pgo)
    else:
        sys.exit("pgo_train: no profile was written: was the build configured with "
                 "-DHEM_PGO=GENERATE?")


if __name__ == "__main__":
    main()
