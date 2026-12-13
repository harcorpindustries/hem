#!/usr/bin/env python3
"""Check a pull request's branch name against Conventional Branch 1.1.0, as HEM uses it.

Names are `type/description`: the description is lowercase letters and digits, words
separated by single hyphens, dots allowed for versions (`release/v1.7.0`), and it never
starts or ends with, or doubles, a hyphen or a dot. HEM's types are the Conventional Commits
types plus Conventional Branch's own (CONTRIBUTING.md, "Branching and releases").
Dependabot branches (`dependabot/...`) are exempt. Dependency-free; reads the name from the
first argument or the BRANCH_NAME environment variable.

    tools/check_branch_name.py feat/mcp-2026-07-28
    tools/check_branch_name.py --self-test
"""

import os
import re
import sys

TYPES = ("feat", "feature", "fix", "bugfix", "hotfix", "docs", "ci", "test", "refactor",
         "perf", "chore", "build", "style", "release")
EXEMPT = ("dependabot/",)
DESC = re.compile(r"^[a-z0-9]+(?:[.-][a-z0-9]+)*$")


def problems(name):
    """Return a list of problems with the branch name; empty when it is valid."""
    if any(name.startswith(p) for p in EXEMPT):
        return []
    if "/" not in name:
        return [f"use `type/description`, for example `fix/{name.lower() or 'short-description'}`"]
    kind, desc = name.split("/", 1)
    out = []
    if kind not in TYPES:
        out.append(f"type `{kind}` is not one of: {', '.join(TYPES)}")
    if not desc:
        out.append("add a short description after the `/`")
    elif not DESC.match(desc):
        out.append("the description must be lowercase letters and digits, words separated by "
                   "single hyphens, dots only inside versions; no `/`, `_`, spaces, capitals, "
                   "or a hyphen or dot at either end or next to another")
    return out


def self_test():
    good = ["feat/mcp-2026-07-28", "fix/units-on-screen", "docs/process-standards",
            "ci/cert-misra", "release/v1.7.0", "chore/upgrade-node-v20.11",
            "feature/login", "dependabot/github_actions/actions-abc"]
    bad = ["main-fix", "Feat/x", "feat/Upper", "feat/two--hyphens", "feat/-start", "feat/end-",
           "feat/v1.-2", "feat/a_b", "feat/a/b", "wip/thing", "feat/", "feat/sp ace"]
    ok = True
    for n in good:
        if problems(n):
            print(f"self-test: rejected a valid name: {n!r}: {problems(n)}")
            ok = False
    for n in bad:
        if not problems(n):
            print(f"self-test: accepted an invalid name: {n!r}")
            ok = False
    print("self-test passed" if ok else "self-test FAILED")
    return 0 if ok else 1


def main(argv):
    if len(argv) > 1 and argv[1] == "--self-test":
        return self_test()
    name = argv[1] if len(argv) > 1 else os.environ.get("BRANCH_NAME", "")
    found = problems(name)
    if not found:
        print(f"branch name follows Conventional Branch 1.1.0 (HEM types): {name}")
        return 0
    print(f"::error title=Branch name::{name!r} does not follow Conventional Branch 1.1.0")
    for p in found:
        print(f"  - {p}")
    print("Rename the branch (open a new pull request from it) or see CONTRIBUTING.md, "
          "\"Branching and releases\".")
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
