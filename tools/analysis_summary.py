#!/usr/bin/env python3
"""Summarise the static-analysis findings of the CI analyze job.

Reads the cppcheck XML report (its own checks plus the MISRA add-on) and the clang-tidy
log of the SEI CERT C checks, then writes a Markdown summary: findings per CERT check,
per MISRA C guideline and per CWE, with the CWE entries that are on the CWE Top 25 marked.

With --gate FILE, the CERT checks matched by FILE must have no findings: the script exits 1
if any of them has one. FILE holds one pattern per line ('cert-*'), a leading '!' excludes
('!cert-err33-c'), the last matching line wins, and '#' starts a comment. The other CERT checks and the MISRA
add-on are report-only; docs/coding-standard.md records why.

Dependency-free Python 3. No MISRA or CERT rule text is used or printed: only identifiers.
"""

import argparse
import collections
import fnmatch
import re
import sys
import xml.etree.ElementTree as ET

READ_ERRORS = []

# 2025 CWE Top 25 Most Dangerous Software Weaknesses (MITRE and CISA, December 2025).
CWE_TOP25_YEAR = 2025
CWE_TOP25 = {
    79: 1, 89: 2, 352: 3, 862: 4, 787: 5, 22: 6, 416: 7, 125: 8, 78: 9, 94: 10,
    120: 11, 434: 12, 476: 13, 121: 14, 502: 15, 122: 16, 863: 17, 20: 18, 284: 19,
    200: 20, 306: 21, 918: 22, 77: 23, 639: 24, 770: 25,
}

TIDY_LINE = re.compile(r"^(/[^:]+):(\d+):(\d+): (warning|error): (.*) \[([\w.,-]+)\]$")


def first_party(path):
    return "/_deps/" not in path and ("/src/" in path or "/include/" in path)


def read_cppcheck(path):
    """Return (misra, other): lists of (rule, file, line, cwe)."""
    misra, other = [], []
    try:
        root = ET.parse(path).getroot()
    except (OSError, ET.ParseError) as e:
        READ_ERRORS.append(f"cannot read {path}: {e}")
        return misra, other
    for err in root.iter("error"):
        rid = err.get("id", "")
        loc = err.find("location")
        file = loc.get("file", "") if loc is not None else ""
        line = int(loc.get("line", "0")) if loc is not None else 0
        if file and not first_party(file):
            continue
        cwe = int(err.get("cwe", "0") or 0)
        if rid.startswith("misra-"):
            misra.append((rid, file, line, cwe))
        elif rid not in ("missingIncludeSystem", "checkersReport", "normalCheckLevelMaxBranches"):
            other.append((rid, file, line, cwe))
    return misra, other


def read_tidy(path):
    """Return a list of (check, file, line)."""
    out, seen = [], set()
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            for raw in f:
                m = TIDY_LINE.match(raw.rstrip("\n"))
                if not m or not first_party(m.group(1)):
                    continue
                for check in m.group(6).split(","):
                    if check.startswith("cert-"):
                        key = (check, m.group(1), int(m.group(2)))
                        if key not in seen:
                            seen.add(key)
                            out.append(key)
    except OSError as e:
        READ_ERRORS.append(f"cannot read {path}: {e}")
    return out


def read_gate(path):
    if not path:
        return []
    with open(path, encoding="utf-8") as f:
        return [ln.split("#", 1)[0].strip() for ln in f if ln.split("#", 1)[0].strip()]


def gated(check, patterns):
    hit = False
    for pat in patterns:
        neg = pat.startswith("!")
        if fnmatch.fnmatchcase(check, pat.lstrip("!")):
            hit = not neg
    return hit


def misra_key(rid):
    # misra-c2012-10.4 -> (10, 4) for a natural sort
    nums = re.findall(r"\d+", rid.split("c2012-")[-1])
    return tuple(int(n) for n in nums) or (999,)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cppcheck", help="cppcheck XML report (version 2)")
    ap.add_argument("--tidy", help="clang-tidy log of the cert-* checks")
    ap.add_argument("--gate", help="file listing the CERT checks that must be clean")
    ap.add_argument("--root", default="", help="path prefix to strip from file names")
    args = ap.parse_args()

    misra, other = read_cppcheck(args.cppcheck) if args.cppcheck else ([], [])
    tidy = read_tidy(args.tidy) if args.tidy else []
    gate = read_gate(args.gate)

    def rel(p):
        return p[len(args.root):].lstrip("/") if args.root and p.startswith(args.root) else p

    w = sys.stdout.write
    w("### Static analysis: SEI CERT C, MISRA C and CWE\n\n")
    w("Policy and deviations: `docs/coding-standard.md`.\n\n")

    # CERT
    per_check = collections.Counter(c for c, _, _ in tidy)
    if args.tidy:
        w(f"#### SEI CERT C (clang-tidy `cert-*`): {len(tidy)} findings\n\n")
    if gate:
        w("Gated (must stay clean): " + ", ".join(f"`{g}`" for g in gate) + "\n\n")
    if per_check:
        w("| Check | Findings | Gated |\n|---|---:|:---:|\n")
        for check in sorted(per_check):
            w(f"| `{check}` | {per_check[check]} | {'yes' if gated(check, gate) else ''} |\n")
        w("\n")

    if not args.cppcheck:
        w("MISRA C guidelines and cppcheck's CWE ids: see the MISRA workflow (`misra.yml`).\n\n")
    else:
        report_cppcheck(w, misra, other)
    return finish(w, tidy, gate, rel)


def report_cppcheck(w, misra, other):
    # MISRA
    per_rule = collections.Counter(r for r, _, _, _ in misra)
    w(f"#### MISRA C:2012 guidelines (cppcheck add-on, guidance only): {len(misra)} findings\n\n")
    if per_rule:
        w("| Guideline | Findings |\n|---|---:|\n")
        for rid in sorted(per_rule, key=misra_key):
            w(f"| {rid.replace('misra-c2012-', '')} | {per_rule[rid]} |\n")
        w("\n")

    # CWE
    per_cwe = collections.Counter(c for _, _, _, c in other + misra if c)
    w(f"#### CWE ids reported by cppcheck (CWE Top 25 of {CWE_TOP25_YEAR} marked)\n\n")
    if per_cwe:
        w("| CWE | Findings | Top 25 rank |\n|---|---:|:---:|\n")
        for cwe in sorted(per_cwe, key=lambda c: (c not in CWE_TOP25, CWE_TOP25.get(c, 0), c)):
            rank = CWE_TOP25.get(cwe)
            w(f"| CWE-{cwe} | {per_cwe[cwe]} | {rank if rank else ''} |\n")
        w("\n")
    else:
        w("None.\n\n")


def finish(w, tidy, gate, rel):
    status = 0
    for msg in READ_ERRORS:
        # an analyser that did not run must not look like a clean report
        w(f"**Error:** {msg}\n\n")
        print(f"::error::{msg}", file=sys.stderr)
        status = 1

    # gate
    failed = [(c, f, l) for c, f, l in tidy if gated(c, gate)]
    if failed:
        w(f"#### Gated CERT checks with findings: {len(failed)}\n\n")
        for c, f, l in failed[:200]:
            w(f"- `{rel(f)}:{l}` `{c}`\n")
            print(f"::error file={rel(f)},line={l}::{c}", file=sys.stderr)
        return 1
    return status


if __name__ == "__main__":
    sys.exit(main())
