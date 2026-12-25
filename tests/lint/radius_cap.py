#!/usr/bin/env python3
"""No corner radius above 8 px at 1x (DESIGN.md, "Corner radii").

A user exception to Harc's larger radii, like Inter and no rims: every component (panels and
glass, cards, sheets, menus, buttons, fields, segments, the timeline row, chart backgrounds,
tooltips, the slider knob) keeps its corners at 8 px or less, scaled with the interface size.
Only true circles of that size or less stay round. This check fails a change that goes past it:

1. Tokens. Every radius token in docs/design/harc-tokens.json and src/app/theme_tokens.h
   (HEM_UI_RADIUS_MAX, HEM_UI_R*) is 8 px or less.
2. Code. In src/app, a corner radius written as a number (the rounding argument of
   nk_fill_rect, nk_stroke_rect and hem_ui_glass, and every Nuklear style `rounding`) is 8 or
   less, bare, in S(n) or times the scale. A radius worked out at run time (half a control's
   height and so on) is held by the renderer's cap (3).
3. The renderer. hem_ui_convert holds every rounded rectangle to the cap and draws a circle
   larger than it as a square at the cap (src/app/ui_drawdata.c), and the glass layers are
   held to it too (src/app/glass.c), so nothing on screen can pass 8 px times the scale.

Usage: radius_cap.py <source dir>
"""
import json
import pathlib
import re
import sys

CAP = 8.0


def args_of(text, start):
    """The comma-separated arguments of the call whose '(' ends at start."""
    depth, cur, out, i = 1, "", [], start
    while i < len(text) and depth:
        c = text[i]
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
        if depth == 1 and c == ",":
            out.append(cur.strip())
            cur = ""
        elif depth:
            cur += c
        i += 1
    out.append(cur.strip())
    return out


LITERAL = re.compile(
    r"^(?:S\(\s*)?(\d+(?:\.\d+)?)f?\s*\)?(?:\s*\*\s*(?:scale|s|app->w->scale|\(?float\)?\s*scale))?$")


def literal(expr):
    m = LITERAL.match(" ".join(expr.split()))
    return float(m.group(1)) if m else None


def main(root):
    root = pathlib.Path(root)
    problems = []

    tokens = json.loads((root / "docs/design/harc-tokens.json").read_text(encoding="utf-8"))
    for t in tokens.get("sizes", []):
        if t.get("section", "").startswith("radius") and t.get("decision") != "retired":
            if float(t["value"]) > CAP:
                problems.append("harc-tokens.json: %s is %s px" % (t["hem"], t["value"]))
    header = (root / "src/app/theme_tokens.h").read_text(encoding="utf-8")
    for name, value in re.findall(r"#define\s+(HEM_UI_R(?:ADIUS_MAX|\w*))\s+([\d.]+)f?", header):
        if float(value) > CAP:
            problems.append("theme_tokens.h: %s is %s px" % (name, value))

    calls = re.compile(r"\b(nk_fill_rect|nk_stroke_rect|hem_ui_glass)\s*\(")
    styles = re.compile(r"\b(\w*rounding\w*)\s*=\s*([^;]+);")
    n_checked = 0
    for path in sorted((root / "src/app").glob("*.c")):
        text = path.read_text(encoding="utf-8")
        for m in calls.finditer(text):
            a = args_of(text, m.end())
            if len(a) < 3:
                continue
            n_checked += 1
            v = literal(a[2])
            if v is not None and v > CAP:
                line = text.count("\n", 0, m.start()) + 1
                problems.append("%s:%d: %s with a %g px radius" % (path.name, line, m.group(1), v))
        for m in styles.finditer(text):
            n_checked += 1
            v = literal(m.group(2))
            if v is not None and v > CAP:
                line = text.count("\n", 0, m.start()) + 1
                problems.append("%s:%d: %s = %g px" % (path.name, line, m.group(1), v))

    conv = (root / "src/app/ui_drawdata.c").read_text(encoding="utf-8")
    rbox = conv[conv.find("static void rbox("):conv.find("static void circle(")]
    circ = conv[conv.find("static void circle("):conv.find("static void segment(")]
    if "g_radius_cap" not in rbox:
        problems.append("ui_drawdata.c: rbox() does not hold the radius to the cap")
    if "g_radius_cap" not in circ:
        problems.append("ui_drawdata.c: circle() does not square a circle past the cap")
    if "hem_ui_radius_cap()" not in (root / "src/app/glass.c").read_text(encoding="utf-8"):
        problems.append("glass.c: glass layers are not held to the radius cap")

    for p in problems:
        print("radius cap: " + p)
    print("radius cap: %d radii in src/app checked, %d problems" % (n_checked, len(problems)))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "."))
