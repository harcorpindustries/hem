#!/usr/bin/env python3
"""Check the requirements traceability table in docs/requirements.md.

Each table row whose first cell is a requirement ID (REQ-<AREA>-<NNN>) must have a unique ID,
a verification method (T, A, I or D, comma-separated), and, for T, at least one test. Every
test named in backticks must exist: a CTest name registered in tests/CMakeLists.txt (a
trailing `*` matches a prefix; names built in foreach loops match their pattern), or a CI job
written as `ci:<job>` that exists in .github/workflows/. Dependency-free.

    tools/check_traceability.py            # check, exit 1 on problems
    tools/check_traceability.py --matrix   # also print requirement -> tests as Markdown
"""

import fnmatch
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REQ = re.compile(r"^REQ-[A-Z]+-\d{3}$")


def ctest_names():
    """Test names (or patterns, with ${var} as *) registered with add_test."""
    names = set()
    for path in glob.glob(os.path.join(ROOT, "tests", "**", "CMakeLists.txt"), recursive=True):
        with open(path, encoding="utf-8") as f:
            text = f.read()
        for m in re.finditer(r"add_test\(\s*NAME\s+([^\s)]+)", text):
            names.add(re.sub(r"\$\{[^}]+\}", "*", m.group(1)))
    return names


def ci_jobs():
    jobs = set()
    for path in glob.glob(os.path.join(ROOT, ".github", "workflows", "*.yml")):
        with open(path, encoding="utf-8") as f:
            in_jobs = False
            for line in f:
                if re.match(r"^jobs:\s*$", line):
                    in_jobs = True
                    continue
                if in_jobs:
                    m = re.match(r"^  ([A-Za-z0-9_-]+):\s*$", line)
                    if m:
                        jobs.add(m.group(1))
                    elif re.match(r"^\S", line):
                        in_jobs = False
    return jobs


def test_exists(name, names):
    for n in names:
        if fnmatch.fnmatchcase(n, name) or fnmatch.fnmatchcase(name, n):
            return True
    return False


def rows(path):
    with open(path, encoding="utf-8") as f:
        for lineno, line in enumerate(f, 1):
            if not line.startswith("|"):
                continue
            cells = [c.strip() for c in line.strip().strip("|").split("|")]
            if cells and REQ.match(cells[0].strip("~")):
                yield lineno, cells


def main(argv):
    doc = os.path.join(ROOT, "docs", "requirements.md")
    names, jobs = ctest_names(), ci_jobs()
    problems, seen, matrix = [], {}, []
    for lineno, cells in rows(doc):
        rid = cells[0].strip("~")
        where = f"docs/requirements.md:{lineno}: {rid}"
        if len(cells) != 5:
            problems.append(f"{where}: expected 5 columns, found {len(cells)}")
            continue
        if rid in seen:
            problems.append(f"{where}: ID already used on line {seen[rid]}")
        seen[rid] = lineno
        if cells[0].startswith("~~"):
            continue  # dropped requirement, kept for the record
        methods = {m.strip() for m in cells[3].split(",") if m.strip()}
        if not methods or not methods <= {"T", "A", "I", "D"}:
            problems.append(f"{where}: verification must be T, A, I or D, found {cells[3]!r}")
        tests = re.findall(r"`([^`]+)`", cells[4])
        if "T" in methods and not tests:
            problems.append(f"{where}: verified by test but names no test")
        for t in tests:
            if t.startswith("ci:"):
                if t[3:] not in jobs:
                    problems.append(f"{where}: CI job {t[3:]!r} not found in .github/workflows")
            elif not test_exists(t, names):
                problems.append(f"{where}: test {t!r} not found in tests/CMakeLists.txt")
        matrix.append((rid, tests))
    if not seen:
        problems.append("docs/requirements.md: no requirement rows found")
    # every requirement is traced back to the plan it comes from
    with open(os.path.join(ROOT, "PLAN.md"), encoding="utf-8") as f:
        in_plan = set(re.findall(r"\bREQ-[A-Z]+-\d{3}\b", f.read()))
    for rid in sorted(seen):
        if rid not in in_plan:
            problems.append(f"docs/requirements.md:{seen[rid]}: {rid} is not in PLAN.md")
    for rid in sorted(in_plan - set(seen)):
        problems.append(f"PLAN.md: {rid} is not a requirement in docs/requirements.md")
    for p in problems:
        print(f"::error::{p}")
    if "--matrix" in argv:
        print("| Requirement | Tests |\n|---|---|")
        for rid, tests in matrix:
            print(f"| {rid} | {', '.join(tests)} |")
    print(f"{len(seen)} requirements, {sum(len(t) for _, t in matrix)} trace links, "
          f"{len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
