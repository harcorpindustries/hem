#!/usr/bin/env python3
"""Check a pull request title against Conventional Commits 1.0.0.

HEM squash-merges pull requests, so the title becomes the commit subject on main and must
follow the commit-message grammar: ``type(scope)!: description``. Types are the ones the
project uses (see CONTRIBUTING.md). Dependency-free; reads the title from the first
argument or the PR_TITLE environment variable.

    tools/check_pr_title.py "feat(mcp): protocol revision 2026-07-28"
    tools/check_pr_title.py --self-test
"""

import os
import re
import sys

TYPES = ("feat", "fix", "perf", "refactor", "docs", "test", "ci", "build", "chore", "style",
         "revert")
MAX_LEN = 100

# type, optional (scope), optional !, colon, one space, description
PATTERN = re.compile(
    r"^(?P<type>[a-z]+)"
    r"(?:\((?P<scope>[a-z0-9][a-z0-9._/-]*)\))?"
    r"(?P<breaking>!)?"
    r": (?P<desc>\S.*)$"
)


def problems(title):
    """Return a list of problems with the title; empty when it is valid."""
    out = []
    if title != title.strip():
        out.append("remove leading or trailing spaces")
        title = title.strip()
    m = PATTERN.match(title)
    if not m:
        out.append("use `type(scope): description` or `type: description`, "
                   "with a lowercase type and one space after the colon")
        return out
    if m.group("type") not in TYPES:
        out.append(f"type `{m.group('type')}` is not one of: {', '.join(TYPES)}")
    desc = m.group("desc")
    if desc.endswith("."):
        out.append("drop the full stop at the end")
    if len(title) > MAX_LEN:
        out.append(f"keep it to {MAX_LEN} characters (it has {len(title)})")
    if re.match(r"^(WIP|wip)\b", desc):
        out.append("a work-in-progress title cannot be merged; mark the PR as a draft instead")
    return out


def self_test():
    good = [
        "feat(mcp): protocol revision 2026-07-28 alongside the handshake revisions",
        "fix: base-ten octave bands as IEC 61260-1:2014 defines them",
        "ci(docs): keep docs and standards current",
        "feat(api)!: remove the deprecated entry point",
        "docs: add a conformance audit against current standards",
        "test(pic): check the two-stream instability growth rate",
    ]
    bad = [
        "Add a thing",
        "feat:missing space",
        "feat(Scope): uppercase scope",
        "Feat: uppercase type",
        "feature: unknown type",
        "fix: ends with a full stop.",
        "fix(app):  ",
        " fix: leading space",
        "fix: " + "x" * 120,
        "chore: WIP rework",
    ]
    ok = True
    for t in good:
        if problems(t):
            print(f"self-test: rejected a valid title: {t!r}: {problems(t)}")
            ok = False
    for t in bad:
        if not problems(t):
            print(f"self-test: accepted an invalid title: {t!r}")
            ok = False
    print("self-test passed" if ok else "self-test FAILED")
    return 0 if ok else 1


def main(argv):
    if len(argv) > 1 and argv[1] == "--self-test":
        return self_test()
    title = argv[1] if len(argv) > 1 else os.environ.get("PR_TITLE", "")
    found = problems(title)
    if not found:
        print(f"PR title follows Conventional Commits 1.0.0: {title}")
        return 0
    print(f"::error title=PR title::{title!r} does not follow Conventional Commits 1.0.0")
    for p in found:
        print(f"  - {p}")
    print("See https://www.conventionalcommits.org/en/v1.0.0/ and CONTRIBUTING.md.")
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
