#!/usr/bin/env python3
"""Check which GPU adapter HEM gets, per backend, before the real-GPU jobs run.

usage: gpu_adapter_check.py BUILD_DIR [--expect TEXT] [--backends B ...] [--report-only]

Runs bench_gpu's smallest case (readback) once per backend and reads the adapter line it logs,
"gpu: NAME [BACKEND, TYPE] vendor='...'". Fails when the adapter is a software one (TYPE cpu)
or its name lacks --expect, so a driver problem cannot pass as a real-GPU run on a software
rasterizer. With --report-only it only prints. Standard library only; used by
.github/workflows/gpu-4090.yml (docs/gpu-runner.md).
"""
import argparse
import os
import re
import subprocess
import sys

LINE = re.compile(r"gpu: (?P<name>.+?) \[(?P<backend>[^,\]]+), (?P<type>[^\]]+)\] vendor='(?P<vendor>[^']*)'")


def find_bench(build):
    for rel in ("tests/Release/bench_gpu.exe", "tests/bench_gpu.exe", "tests/bench_gpu",
                "Release/bench_gpu.exe", "bench_gpu"):
        path = os.path.join(build, rel)
        if os.path.isfile(path):
            return path
    sys.exit("gpu_adapter_check: no bench_gpu in %s" % build)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("build")
    ap.add_argument("--expect", default="")
    ap.add_argument("--backends", nargs="+", default=["vulkan"])
    ap.add_argument("--report-only", action="store_true")
    args = ap.parse_args()
    exe = find_bench(args.build)
    bad = 0
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    rows = ["| Backend | Adapter | Type | Vendor | Result |", "| --- | --- | --- | --- | --- |"]
    for backend in args.backends:
        env = dict(os.environ, HEM_GPU_BACKEND=backend, HEM_BENCH_STEPS="1")
        env.pop("HEM_FORCE_FALLBACK_ADAPTER", None)
        try:
            run = subprocess.run([exe, "readback"], env=env, capture_output=True, text=True,
                                 timeout=600)
            out = run.stdout + run.stderr
        except subprocess.TimeoutExpired:
            out = ""
        m = LINE.search(out)
        if not m:
            result = "no adapter line"
            rows.append("| %s | — | — | — | %s |" % (backend, result))
            bad += 1
            print("%s: no adapter line; last output:\n%s" % (backend, out[-1500:]))
            continue
        ok = m["type"] != "cpu" and args.expect.lower() in m["name"].lower()
        result = "ok" if ok else ("software adapter" if m["type"] == "cpu" else
                                  "not '%s'" % args.expect)
        bad += 0 if ok else 1
        rows.append("| %s | %s | %s | %s | %s |" % (backend, m["name"], m["type"], m["vendor"],
                                                    result))
        print("%s: %s [%s, %s] vendor=%s -> %s" % (backend, m["name"], m["backend"], m["type"],
                                                   m["vendor"], result))
    if summary:
        with open(summary, "a", encoding="utf-8") as f:
            f.write("### GPU adapters\n\n" + "\n".join(rows) + "\n\n")
    if bad and not args.report_only:
        sys.exit(1)


if __name__ == "__main__":
    main()
