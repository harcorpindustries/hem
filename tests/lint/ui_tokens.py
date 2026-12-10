#!/usr/bin/env python3
"""The app's drawing code uses the design tokens of src/app/theme.h.

Visual presentation follows ISO 9241-112:2025 and ISO 9241-125:2017. A few type sizes, one
face per role, colours from one palette and spacing on a 4 px grid. The tokens in theme.h hold
these values (DESIGN.md: "Colour", "Typography", "Spacing and layout"). This check keeps the
code on them:

1. Type sizes (gating). No font size is written as a number in src/app/*.c: the base size is
   HEM_TYPE_BASE and each role is a HEM_TYPE_* multiple of it.
2. Colours (gating, ratchet). A six-digit hex colour in src/app/*.c belongs in theme.h. Files
   that still hold some are listed in ui_tokens_baseline.json with their count. The count
   may go down, but not up. A file not in the list gets a warning, so other work in flight
   doesn't break.
3. Spacing (report only, ratchet). A literal size in S(...) instead of a HEM_UI_* token gets a
   warning when a file holds more than its baseline. Small values (strokes, icon geometry,
   1 to 3 px offsets) are fine, so this is not gated.

Usage: ui_tokens.py <source dir> [--update]  (--update rewrites the baseline from the code)
"""
import json
import pathlib
import re
import sys

HEX = re.compile(r"\b0x[0-9A-Fa-f]{6}\b")
SPACING = re.compile(r"\bS\(\s*[0-9]+(?:\.[0-9]+)?f?\s*\)")
FONT = [
    (re.compile(r"(?<![0-9.])14(?:\.0)?f\b"), "the base type size is HEM_TYPE_BASE"),
    (re.compile(r"\bpx\s*\*\s*[0-9]+\.[0-9]+f?\b"), "type roles are HEM_TYPE_* multiples"),
]


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def main():
    root = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else ".")
    update = "--update" in sys.argv
    base_path = pathlib.Path(__file__).with_name("ui_tokens_baseline.json")
    baseline = json.loads(base_path.read_text(encoding="utf-8")) if base_path.exists() else {}
    files = sorted((root / "src" / "app").glob("*.c"))
    if not files:
        print(f"no sources under {root}/src/app", file=sys.stderr)
        return 2
    errors, warnings, now = [], [], {"hex": {}, "spacing": {}}
    for path in files:
        name = path.name
        code = strip_comments(path.read_text(encoding="utf-8"))
        for no, line in enumerate(code.splitlines(), 1):
            for rx, why in FONT:
                if rx.search(line):
                    errors.append(f"src/app/{name}:{no}: type size as a number ({why})")
        for kind, rx in (("hex", HEX), ("spacing", SPACING)):
            n = len(rx.findall(code))
            if n:
                now[kind][name] = n
            limit = baseline.get(kind, {}).get(name)
            if limit is None:
                if n:
                    warnings.append(f"src/app/{name}: {n} {kind} literal(s) in a file the baseline "
                                    f"does not list: use the tokens of theme.h")
            elif n > limit:
                msg = f"src/app/{name}: {n} {kind} literals, baseline {limit}: use the tokens of theme.h"
                (errors if kind == "hex" else warnings).append(msg)
            elif n < limit:
                print(f"src/app/{name}: {kind} literals down from {limit} to {n}; lower the baseline "
                      f"(ui_tokens.py --update)")
    if update:
        base_path.write_text(json.dumps(now, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        print(f"wrote {base_path}")
    for w in warnings:
        print(f"::warning::{w}")
    for e in errors:
        print(e)
    total_hex = sum(now["hex"].values())
    total_sp = sum(now["spacing"].values())
    print(f"ui tokens: {len(files)} files, {total_hex} hex colours and {total_sp} literal sizes left "
          f"outside theme.h, {len(errors)} errors, {len(warnings)} warnings")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
