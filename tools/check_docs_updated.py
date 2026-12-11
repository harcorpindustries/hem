#!/usr/bin/env python3
"""Check that a pull request which changes a module's code also changes its docs and CHANGELOG.

The module -> docs map is tools/docs_map.json. For every module whose paths the pull request
touches, at least one of the module's docs must change too, and CHANGELOG.md must gain text in
its [Unreleased] section.

Escape hatch, for refactors only: the `no-docs` label, together with a line in the pull request
body that starts with `no-docs:` and gives the reason.

Usage:
  check_docs_updated.py --base origin/main [--labels a,b] [--body-file FILE]
In GitHub Actions the labels and body are read from the event payload ($GITHUB_EVENT_PATH)
when they are not given.

Dependency-free; Python 3.8+.
"""

import argparse
import json
import os
import re
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
MAP = os.path.join(ROOT, "tools", "docs_map.json")


def git(*args, check=True):
    r = subprocess.run(["git", "-C", ROOT] + list(args), capture_output=True, text=True)
    if check and r.returncode != 0:
        sys.exit("git %s failed: %s" % (" ".join(args), r.stderr.strip()))
    return r.stdout


def unreleased(text):
    m = re.search(r"^## \[Unreleased\][^\n]*\n(.*?)(?=^## \[|\Z)", text, re.S | re.M)
    return m.group(1).strip() if m else ""


def event_payload():
    path = os.environ.get("GITHUB_EVENT_PATH")
    if not path or not os.path.exists(path):
        return {}
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--base", required=True, help="git ref of the pull request's base")
    ap.add_argument("--labels", help="comma-separated pull request labels")
    ap.add_argument("--body-file", help="file holding the pull request body")
    args = ap.parse_args()

    pr = event_payload().get("pull_request", {})
    if args.labels is not None:
        labels = [l.strip() for l in args.labels.split(",") if l.strip()]
    else:
        labels = [l.get("name", "") for l in pr.get("labels", [])]
    if args.body_file:
        with open(args.body_file, encoding="utf-8") as f:
            body = f.read()
    else:
        body = pr.get("body") or ""

    with open(MAP, encoding="utf-8") as f:
        modules = json.load(f)["modules"]

    changed = [p for p in git("diff", "--name-only", args.base + "...HEAD").split("\n") if p]
    changed_set = set(changed)

    touched = []
    for m in modules:
        files = [p for p in changed if any(p.startswith(prefix) for prefix in m["paths"])]
        if files:
            touched.append((m, files))
    if not touched:
        print("no mapped module code changed; nothing to check")
        return 0

    if "no-docs" in labels:
        reason = re.search(r"^\s*no-docs:\s*(\S.*)$", body, re.M)
        if not reason:
            print("::error::the no-docs label is set but the pull request body has no "
                  "'no-docs: <reason>' line. Add one (refactors only), or update the docs.")
            return 1
        print("no-docs label set: %s" % reason.group(1).strip())
        return 0

    problems = []
    for m, files in touched:
        if not any(d in changed_set for d in m["docs"]):
            problems.append("%s code changed (%s) but none of its docs did: %s"
                            % (m["name"], ", ".join(files[:3]) + (", ..." if len(files) > 3 else ""),
                               " or ".join(m["docs"])))

    head_log = unreleased(open(os.path.join(ROOT, "CHANGELOG.md"), encoding="utf-8").read())
    base_log = unreleased(git("show", args.base + ":CHANGELOG.md", check=False))
    if "CHANGELOG.md" not in changed_set or head_log == base_log or not head_log:
        problems.append("CHANGELOG.md has no new entry under [Unreleased]")

    for m, _ in touched:
        print("module %s: code changed" % m["name"])
    if problems:
        for p in problems:
            print("::error::" + p)
        print("\nEvery code change updates its module's docs and CHANGELOG.md [Unreleased] in the "
              "same pull request (see CONTRIBUTING.md and tools/docs_map.json). For a pure "
              "refactor, add the no-docs label and a 'no-docs: <reason>' line to the body.")
        return 1
    print("docs and CHANGELOG updated")
    return 0


if __name__ == "__main__":
    sys.exit(main())
