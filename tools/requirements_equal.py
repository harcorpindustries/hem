#!/usr/bin/env python3
"""Compare two hash-pinned requirements files by what pip installs from them.

Each package's pin, environment marker and set of --hash values must match; comments,
line breaks and order do not matter (Dependabot and uv write the same pins in slightly
different layouts). Exit 0 when equal, 1 with the differences otherwise. Dependency-free.

    tools/requirements_equal.py committed.txt compiled.txt
"""

import re
import sys


def entries(path):
    """{package name: (requirement without hashes, frozenset of hashes)}"""
    text = open(path, encoding="utf-8").read()
    text = re.sub(r"\\\n", " ", text)  # join continuation lines
    out = {}
    for line in text.splitlines():
        line = line.split(" #", 1)[0].strip()
        if not line or line.startswith("#"):
            continue
        hashes = frozenset(re.findall(r"--hash=(\S+)", line))
        req = re.sub(r"\s*--hash=\S+", "", line).strip()
        req = re.sub(r"\s+", " ", req)
        name = re.split(r"[=<>!~; \[]", req, 1)[0].lower().replace("_", "-")
        out[name] = (req, hashes)
    return out


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 2
    a, b = entries(argv[1]), entries(argv[2])
    problems = []
    for name in sorted(set(a) | set(b)):
        if name not in a:
            problems.append(f"{name}: only in {argv[2]}: {b[name][0]}")
        elif name not in b:
            problems.append(f"{name}: only in {argv[1]}: {a[name][0]}")
        elif a[name][0] != b[name][0]:
            problems.append(f"{name}: {a[name][0]} != {b[name][0]}")
        elif a[name][1] != b[name][1]:
            problems.append(f"{name}: the hashes differ ({len(a[name][1] ^ b[name][1])} not shared)")
    for p in problems:
        print(p)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
