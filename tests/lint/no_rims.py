#!/usr/bin/env python3
"""No rim, border, edge, outline, hairline or stroke on glass, switches or any control.

DESIGN.md ("No rims, no borders") and the design-token map (docs/design/harc-tokens.json):
surfaces separate from what is behind them by tint, blur, fill and the floating-layer shadow
only, and a 3:1 boundary (WCAG 2.2 1.4.11) is a solid fill, never a line. This check fails a
change that brings one back:

1. Tokens. No generated theme token (src/app/theme_tokens.h) is named for a rim, border,
   edge, outline, hairline or stroke, and no code in src/app uses HEM_COL_BORDER.
2. The Nuklear theme (src/app/ui_theme.c). Every border width is 0, and NK_COLOR_BORDER is
   fully transparent.
3. Glass and switches. The functions that draw a glass container, a floating layer or a
   switch (DRAWERS below) draw no outline or rule: no nk_stroke_rect, _circle, _line, _arc,
   _polygon or _curve in their bodies (an icon glyph such as a check mark may be a stroke).
4. Shaders. The glass shader (shaders/glass.wgsl, once it exists) has no rim, edge, outline,
   border, stroke or highlight term.

The focus ring is a stroke on purpose (WCAG 2.2 2.4.7, 2.4.13): it is drawn around a control
that has focus, not as the edge of a surface, and is not in DRAWERS.

Usage: no_rims.py <source dir>
"""
import pathlib
import re
import sys

WORDS = r"(?:RIM|BORDER|EDGE|OUTLINE|HAIRLINE|STROKE)"
TOKEN = re.compile(r"#define\s+(HEM_\w*(?:^|_)" + WORDS + r"(?:_\w*)?)\b")
SHADER_WORDS = re.compile(r"\b\w*(?:rim|edge_light|outline|border|stroke|highlight)\w*\b", re.I)

# file -> functions that draw glass, floating layers or switches
DRAWERS = {
    "src/app/ui_widgets.c": ["hem_ui_toggle"],
    "src/app/menu.c": ["draw_list"],
    "src/app/sheets.c": ["hem_sheet_card"],
    "src/app/panels.c": ["hem_confirm_dialog"],
    "src/app/glass.c": ["*"],
}
SHADERS = ["shaders/glass.wgsl"]
# outlines and rules; icon glyphs drawn as strokes (a check mark, a chevron) are not edges
OUTLINE_CALLS = r"\bnk_stroke_(?:rect|circle|line|arc|polygon|curve)\b"


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def function_body(code, name):
    """The body of the function `name` defined in code, or None."""
    m = re.search(r"^[A-Za-z][^;{}()]*\b" + re.escape(name) + r"\s*\([^;{]*\)\s*\{", code, re.M)
    if not m:
        return None
    depth, i = 0, m.end() - 1
    for j in range(i, len(code)):
        if code[j] == "{":
            depth += 1
        elif code[j] == "}":
            depth -= 1
            if depth == 0:
                return code[i:j + 1]
    return code[i:]


def main():
    root = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else ".")
    errors = []
    tokens = root / "src" / "app" / "theme_tokens.h"
    if tokens.exists():
        for name in TOKEN.findall(tokens.read_text(encoding="utf-8")):
            errors.append(f"src/app/theme_tokens.h: {name}: a rim, border or stroke token")
    for path in sorted((root / "src" / "app").glob("*.c")):
        code = strip_comments(path.read_text(encoding="utf-8"))
        if "HEM_COL_BORDER" in code:
            errors.append(f"src/app/{path.name}: uses HEM_COL_BORDER (retired: no borders)")
    theme = root / "src" / "app" / "ui_theme.c"
    code = strip_comments(theme.read_text(encoding="utf-8"))
    for m in re.finditer(r"(\w+(?:\.\w+)*)\.border\s*=\s*([^;]+);", code):
        if not re.fullmatch(r"0(?:\.0*)?f?", m.group(2).strip()):
            errors.append(f"src/app/ui_theme.c: {m.group(1)}.border = {m.group(2).strip()}: "
                          f"borders are 0")
    m = re.search(r"t\[NK_COLOR_BORDER\]\s*=\s*hem_nk\([^,]+,\s*([^)]+)\)", code)
    if not m or m.group(1).strip() != "0":
        errors.append("src/app/ui_theme.c: NK_COLOR_BORDER must be fully transparent")
    for rel, names in DRAWERS.items():
        path = root / rel
        if not path.exists():
            continue
        code = strip_comments(path.read_text(encoding="utf-8"))
        bodies = [(rel, code)] if names == ["*"] else []
        for name in names if names != ["*"] else []:
            body = function_body(code, name)
            if body is None:
                errors.append(f"{rel}: {name}() not found: update DRAWERS in {__file__}")
                continue
            bodies.append((f"{rel}: {name}()", body))
        for where, body in bodies:
            for call in re.findall(OUTLINE_CALLS, body):
                errors.append(f"{where}: {call}: no strokes on glass, floating layers or switches")
    for rel in SHADERS:
        path = root / rel
        if not path.exists():
            continue
        code = strip_comments(path.read_text(encoding="utf-8"))
        for word in sorted(set(SHADER_WORDS.findall(code))):
            errors.append(f"{rel}: '{word}': glass has no rim, edge, outline or highlight")
    for e in errors:
        print(e)
    print(f"no rims: {len(errors)} problems")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
