#!/usr/bin/env python3
"""Numbers on screen follow ISO 80000-1 and the SI Brochure (9th edition).

The app's text goes through the helpers in src/io/si_units.h, which write a space before the
unit (also before % and degrees Celsius, none before the plane-angle signs), the minus sign
U+2212 and powers of ten as "x 10^n". This check fails on format strings in the app's
sources that would bypass them:

- "e" / "g" conversions (%e, %.3e, %g ...): they print 1.2e-03 and a hyphen-minus;
- a number right before a percent sign ("%d%%", "%.0f%%"): the SI Brochure puts a space;
- a hyphen written in front of a number conversion ("-%.1f"): use the minus sign;
- an explicit plus flag ("%+.3e"): use hem_format_si_signed() or hem_format_fixed().

Lines that write files, the clipboard or the log (fprintf, HEM_INFO ...) are machine-readable
text and are skipped, and so is a line marked "units-lint: ok" with its reason (on the line
itself or on the line above it).

Usage: units_on_screen.py <source dir>
"""
import pathlib
import re
import sys

CONV = r"%[-+ #0]*\d*(?:\.\d+)?"
RULES = [
    (re.compile(CONV + r"[eEgG]"), "e/g conversion: use hem_format_si/sci/number"),
    (re.compile(CONV + r"[dfiu]%%"), "no space before %: use hem_format_fixed(v, n, \"%\", ...)"),
    (re.compile(r"(?<![%\w])-" + CONV + r"[dfiueEgG]"), "hyphen before a number: use the minus sign"),
    (re.compile(r"%[- #0]*\+[- #0]*\d*(?:\.\d+)?[dfieEgG]"), "plus flag: use the signed helpers"),
]
SKIP = re.compile(r"fprintf|HEM_INFO|HEM_WARN|HEM_ERROR|HEM_DEBUG|hem_log|units-lint: ok")
STRING = re.compile(r'"(?:[^"\\]|\\.)*"')


def main() -> int:
    root = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else ".")
    files = sorted((root / "src" / "app").glob("*.c"))
    if not files:
        print(f"no sources under {root}/src/app", file=sys.stderr)
        return 2
    bad = []
    for path in files:
        lines = path.read_text(encoding="utf-8").splitlines()
        for no, line in enumerate(lines, 1):
            code = line.split("//", 1)[0]
            above = lines[no - 2] if no > 1 else ""
            if SKIP.search(line) or SKIP.search(above) or code.lstrip().startswith(("*", "/*")):
                continue
            for lit in STRING.findall(code):
                for rx, why in RULES:
                    if rx.search(lit):
                        bad.append(f"{path.relative_to(root)}:{no}: {why}: {lit}")
    for b in bad:
        print(b)
    print(f"units on screen: {len(files)} files, {len(bad)} findings")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
