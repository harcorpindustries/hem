#!/usr/bin/env python3
"""Every colour, radius, size and type size the app draws is a design token by role.

Visual presentation follows ISO 9241-112:2025 and ISO 9241-125:2017: a few type sizes, one
face per role, colours from one palette and spacing on a 4 px grid. PLAN.md Phase 12c item 3
asks that every one of them be a named role ("panel background", "control radius"), never a
raw value in code. The tokens live in src/app/theme.h, src/app/theme_tokens.h (generated from
the Harc map) and src/app/theme_roles.h (the component roles). This check is a gate with no
baseline: a literal in src/app fails it.

What fails, in src/app/*.c and the app's headers other than the three token headers (comments
and strings are ignored):

1. Colours. A hex colour (0xRRGGBB or 0xRRGGBBAA); a Nuklear colour made from numbers
   (nk_rgb, nk_rgba, nk_rgb_f, nk_rgba_f, nk_rgba_u32, nk_rgb_hex, nk_rgba_hex, nk_hsv*,
   (struct nk_color){...}); HEM_RGB() of a number; an alpha written as a number in
   hem_nk(colour, alpha) other than 255 (the token as it is) or 0 (nothing drawn): opacities
   are HEM_A_* tokens.
2. Sizes. A number inside S(...) (the app's "times the window's scale"), and a number
   multiplied by the scale (n * s, s * n, n * scale, n * app->w->scale ...). 0 is allowed.
   Sizes are HEM_UI_* tokens: the 4 px spacing scale (HEM_UI_S1 to HEM_UI_S10), the layout
   roles (HEM_UI_ROW, HEM_UI_GAP ...) and the component roles of theme_roles.h.
3. Radii. A number as the radius of nk_fill_rect, nk_stroke_rect or hem_ui_glass other than
   0 (square corners): radii are HEM_UI_R_* tokens.
4. Strokes. A number as the thickness of a Nuklear stroke (nk_stroke_line, _curve, _rect,
   _circle, _arc, _triangle, _polyline, _polygon) or of the float hem_vec_* strokes: stroke
   widths are HEM_UI_STROKE_* tokens.
5. Type sizes. A font size written as a number: the base is HEM_TYPE_BASE and each role a
   HEM_TYPE_* multiple of it.
6. Local sizes. A #define in a source file whose value is a float (300.0f): a size or a
   layout fraction belongs in theme_roles.h. Counts, times and constants of maths (no f
   suffix) are not sizes.

A line that must keep a number for a reason that is not a design value (a key code, a hash
constant, a data value) says so with "token-lint: ok: <reason>" on the line itself or the line
above it; the reason is required.

Usage: ui_tokens.py <source dir>
       ui_tokens.py --self-test
"""
import pathlib
import re
import sys

TOKEN_HEADERS = {"theme.h", "theme_tokens.h", "theme_roles.h"}
NUM = r"(?<![\w.])(?:0[xX][0-9A-Fa-f]+|\d+\.\d*|\.\d+|\d+)(?:[eE][-+]?\d+)?[fFuU]?(?![\w.])"
NUM_RX = re.compile(NUM)
# the window's scale: a member named scale, or a local set to one (const float s = app->w->scale)
SCALE_MEMBER = r"(?:(?:\w+->)*(?:w|g_fs|win)->scale|(?<![\w>.])scale)\b"
SCALE_LOCAL = re.compile(
    r"\b(\w+)\s*=\s*(?:\(\s*float\s*\)\s*)?" + SCALE_MEMBER + r"(?!\s*[-+*/])")
MARK = re.compile(r"token-lint: ok: [A-Za-z]")

HEX = re.compile(r"\b0x[0-9A-Fa-f]{6}(?:[0-9A-Fa-f]{2})?\b")
COLOUR_CALL = re.compile(
    r"\b(nk_rgba?(?:_f|_u32|_hex|_bv|_iv|_fv)?|nk_hsva?(?:_f|_bv|_iv|_fv)?|HEM_RGB)\s*\(")
COLOUR_STRUCT = re.compile(r"\(\s*struct\s+nk_color\s*\)\s*\{([^}]*)\}")
HEM_NK = re.compile(r"\bhem_nk\s*\(")
S_CALL = re.compile(r"\bS\s*\(")


def scaled_rx(names):
    """A number times the scale, either way round, for these local names of the scale."""
    sc = r"(?:\(\s*float\s*\)\s*)?(?:" + "|".join(
        [SCALE_MEMBER] + [r"\b%s\b" % re.escape(n) for n in sorted(names)]) + r")"
    sc += r"(?!\s*(?:->|\.|\[|\())"
    return [re.compile(r"(" + NUM + r")\s*\*\s*" + sc), re.compile(sc + r"\s*\*\s*(" + NUM + r")"),
            re.compile(r"\(([^()]*)\)\s*\*\s*" + sc)]


def addends(group):
    """The numbers in an expression that are sizes: all but counts multiplying a token."""
    out = []
    for m in NUM_RX.finditer(group):
        before, after = group[:m.start()].rstrip(), group[m.end():].lstrip()
        if re.search(r"\bHEM_\w+\s*[*/]$", before) or re.match(r"[*/]\s*HEM_\w+", after):
            continue  # a count of a token: 3 * HEM_UI_TOOL_ICON
        out.append(m.group(0))
    return out


def bodies(code):
    """(start, end) of every top-level brace block: function bodies and initialisers."""
    out, depth, start = [], 0, 0
    for i, c in enumerate(code):
        if c == "{":
            if depth == 0:
                start = i
            depth += 1
        elif c == "}" and depth:
            depth -= 1
            if depth == 0:
                out.append((start, i + 1))
    return out
RADIUS_CALL = re.compile(r"\b(nk_fill_rect|nk_stroke_rect|hem_ui_glass)\s*\(")
# the thickness argument's index (0-based) per stroke call
STROKES = {
    "nk_stroke_line": 5, "nk_stroke_curve": 9, "nk_stroke_rect": 3, "nk_stroke_circle": 2,
    "nk_stroke_arc": 6, "nk_stroke_triangle": 7, "nk_stroke_polyline": 3,
    "nk_stroke_polygon": 3, "hem_vec_stroke_line": 5, "hem_vec_stroke_circle": 4,
    "hem_vec_stroke_arc": 6, "hem_vec_stroke_polyline": 3, "hem_vec_stroke_polygon": 3,
    "hem_vec_stroke_triangle": 7, "hem_vec_stroke_curve": 9,
}
STROKE_CALL = re.compile(r"\b(" + "|".join(STROKES) + r")\s*\(")
LOCAL_SIZE = re.compile(r"^[ \t]*#[ \t]*define[ \t]+\w+[ \t]+\(?-?\d+\.\d*[fF]\b", re.M)
FONT = [
    (re.compile(r"(?<![0-9.])14(?:\.0)?f\b"), "the base type size is HEM_TYPE_BASE"),
    (re.compile(r"\bpx\s*\*\s*[0-9]+\.[0-9]+f?\b"), "type roles are HEM_TYPE_* multiples"),
]


def blank(text):
    """Comments and string literals become spaces; line breaks stay, so lines keep numbers."""
    def keep_lines(m):
        return re.sub(r"[^\n]", " ", m.group(0))
    return re.sub(r'/\*.*?\*/|//[^\n]*|"(?:[^"\\\n]|\\.)*"|\'(?:[^\'\\\n]|\\.)*\'', keep_lines,
                  text, flags=re.S)


def args_of(text, start):
    """The arguments of the call whose '(' ends at start, with their offsets."""
    depth, cur, out, i, at = 1, "", [], start, start
    while i < len(text) and depth:
        c = text[i]
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
        if depth == 1 and c == ",":
            out.append((cur, at))
            cur, at = "", i + 1
        elif depth:
            cur += c
        i += 1
    out.append((cur, at))
    return out


def value(n):
    n = n.strip()
    if n[:2] in ("0x", "0X"):
        return float(int(n.rstrip("uU"), 16))
    return float(n.rstrip("fFuU"))


def nonzero_numbers(expr):
    return [n for n in NUM_RX.findall(expr) if value(n) != 0.0]


def is_number(expr, allowed=()):
    e = " ".join(expr.split())
    e = re.sub(r"^\(\s*(?:float|int|unsigned char|unsigned)\s*\)\s*", "", e)
    if not re.fullmatch(NUM, e):
        return False
    return value(e) not in allowed


def check_text(name, raw):
    """The findings for one source file, as (line, message)."""
    code = blank(raw)
    lines = raw.splitlines()
    found = []

    def add(pos, msg):
        no = code.count("\n", 0, pos) + 1
        here = lines[no - 1] if no - 1 < len(lines) else ""
        above = lines[no - 2] if no > 1 else ""
        if MARK.search(here) or MARK.search(above):
            return
        found.append((no, pos, msg))

    for m in HEX.finditer(code):
        add(m.start(), "a hex colour: use a HEM_COL_* token")
    for m in COLOUR_CALL.finditer(code):
        a = args_of(code, m.end())
        nums = [i for i, (e, _) in enumerate(a) if is_number(e)]
        if m.group(1) in ("nk_rgba", "nk_rgba_f") and len(a) == 4 and nums == [3] \
                and is_number(a[3][0], allowed=()) and value(a[3][0]) in (
                    255.0, 1.0):
            nums = []  # a data colour worked out at run time, drawn opaque
        if nums:
            add(a[nums[0]][1], "%s() of a number: use a HEM_COL_* token and hem_nk()" % m.group(1))
    for m in COLOUR_STRUCT.finditer(code):
        if NUM_RX.search(m.group(1)):
            add(m.start(), "a struct nk_color of numbers: use a HEM_COL_* token and hem_nk()")
    for m in HEM_NK.finditer(code):
        a = args_of(code, m.end())
        if len(a) >= 2 and is_number(a[1][0], allowed=(0.0, 255.0)):
            add(a[1][1], "an alpha as a number: use a HEM_A_* token")
    for m in S_CALL.finditer(code):
        a = args_of(code, m.end())
        if len(a) == 1 and any(value(n) != 0.0 for n in addends(a[0][0])):
            add(m.start(), "a size as a number in S(): use a HEM_UI_* token")
    spans = bodies(code)
    head = code
    for a, b in spans:
        head = head[:a] + " " * (b - a) + head[b:]
    for a, b in spans + [(0, len(code))]:
        part = head if (a, b) == (0, len(code)) else code[a:b]
        names = set(SCALE_LOCAL.findall(part)) - {"scale"}
        for i, rx in enumerate(scaled_rx(names)):
            for m in rx.finditer(part):
                nums = addends(m.group(1)) if i == 2 else [m.group(1)]
                if any(value(n) != 0.0 for n in nums):
                    add(a + m.start(), "a size as a number times the scale: use a HEM_UI_* token")
    for m in RADIUS_CALL.finditer(code):
        a = args_of(code, m.end())
        if len(a) >= 3 and is_number(a[2][0], allowed=(0.0,)):
            add(a[2][1], "a radius as a number: use a HEM_UI_R_* token")
    for m in STROKE_CALL.finditer(code):
        a = args_of(code, m.end())
        k = STROKES[m.group(1)]
        if len(a) > k and is_number(a[k][0], allowed=(0.0,)):
            add(a[k][1], "a stroke width as a number: use a HEM_UI_STROKE_* token")
    if name.endswith(".c"):
        for m in LOCAL_SIZE.finditer(code):
            add(m.start(), "a size defined in a source file: make it a token in theme_roles.h")
    for rx, why in FONT:
        for m in rx.finditer(code):
            add(m.start(), "a type size as a number (%s)" % why)
    out, seen = [], set()
    for no, pos, msg in sorted(found):
        if pos not in seen:
            seen.add(pos)
            out.append((no, msg))
    return out


SELF_TESTS = [
    # (code, findings expected)
    ("nk_fill_rect(cv, r, S(HEM_UI_R_SM), hem_nk(HEM_COL_PANEL, 255));", 0),
    ("nk_fill_rect(cv, r, 0.0f, hem_nk(HEM_COL_PANEL, 0));", 0),
    ("nk_fill_rect(cv, r, S(6), hem_nk(HEM_COL_PANEL, 255));", 1),
    ("nk_fill_rect(cv, r, 3.0f, hem_nk(HEM_COL_PANEL, 255));", 1),
    ("nk_fill_rect(cv, r, S(HEM_UI_R_SM), hem_nk(HEM_COL_PANEL, 200));", 1),
    ("nk_fill_rect(cv, r, S(HEM_UI_R_SM), hem_nk(HEM_COL_PANEL, HEM_A_CHIP));", 0),
    ("const struct nk_color c = nk_rgb(12, 34, 56);", 1),
    ("const struct nk_color c = nk_rgba(t.r, t.g, t.b, 128);", 1),
    ("const struct nk_color c = nk_rgba(t.r, t.g, t.b, a);", 0),
    ("const struct nk_color c = nk_rgba(p[0], p[1], p[2], 255);", 0),
    ("const struct nk_color c = nk_rgba(0, 0, 0, 0);", 1),
    ("return nk_rgba((int)((hex >> 16) & 0xFF), (int)(hex & 0xFF), 0xFF, alpha);", 1),
    ("const struct nk_color c = (struct nk_color){1, 2, 3, 255};", 1),
    ("static const unsigned k_cols[] = {0x5BFF8F, 0xFFB000};", 2),
    ("static const unsigned seed = 0x9E3779B9; /* token-lint: ok: a hash constant */", 0),
    ("/* token-lint: ok: a key code */\nint key = 0x01000000;", 0),
    ("int key = 0x01000000; /* token-lint: ok: */", 1),
    ("const float pad = S(HEM_UI_PAD_X), gap = S(HEM_UI_GAP);", 0),
    ("const float pad = S(10);", 1),
    ("const float pad = S(HEM_UI_ROW + 4);", 1),
    ("const float w = S(3 * HEM_UI_START_CARD_MIN_W), h = S(HEM_UI_ROW) * 2;", 0),
    ("const float w = S(80.0f * (float)n);", 1),
    ("void f(void) { const float s = app->w->scale; const float pad = 6.0f * s; }", 1),
    ("void f(float scale) { const float pad = scale * 2; }", 1),
    ("void f(void) { const float s = app->w->scale; float p = HEM_UI_S2 * s, h = 0.5f * w; }", 0),
    ("void icon(float s) { const float p = 0.45f * s; }", 0),
    ("void f(void) { const float k = app->w->scale / z; const float p = 0.5f * k; }", 0),
    ("const float pad = 2.0f * app->w->scale;", 1),
    ("p.min[2] = c[2] - 2.0 * s->cell[2]; y = r.y + 0.5 * s.h; z = 2.0 * sh->scale;", 0),
    ("void f(void) { const float s = app->w->scale; float b = (HEM_UI_INSET_Y + 28.0f) * s; }", 1),
    ("void f(void) { const float s = app->w->scale; float b = (2 * HEM_UI_GAP + x) * s; }", 0),
    ("void f(void) { const float s = app->w->scale; float b = (2 * x + HEM_UI_GAP) * s; }", 1),
    ("nk_stroke_line(cv, x0, y0, x1, y1, S(HEM_UI_HAIRLINE), c);", 0),
    ("nk_stroke_line(cv, x0, y0, x1, y1, 1.0f, c);", 1),
    ("nk_stroke_polyline(cv, pts, n, S(1.5f), c);", 1),
    ("nk_stroke_line(cv, x0, y0, x1, y1, hover ? 2.0f * lw : lw, c);", 0),
    ("void f(void) { const float sc = g_fs->scale > 0.0f ? g_fs->scale : 1.0f; x = 3 * sc; }", 1),
    ("const float px = HEM_TYPE_BASE * scale * HEM_TYPE_SMALL;", 0),
    ("const float px = 14.0f;", 1),
    ("const float px = base * 1.22f;", 0),
    ("snprintf(buf, n, \"0xFFFFFF S(10) %d\", v); // 0x123456 S(4)", 0),
    ("const struct nk_color c = HEM_RGB(0x123456);", 1),
    ("#define LEFT_DEF 300.0f\n#define MAX_ITEMS 40\n#define PI 3.14159265358979", 1),
]


def self_test():
    bad = 0
    for code, want in SELF_TESTS:
        got = check_text("self.c", code)
        if len(got) != want:
            bad += 1
            print("self-test: %d findings, expected %d: %s" % (len(got), want, code))
            for no, msg in got:
                print("  %d: %s" % (no, msg))
    print("ui tokens self-test: %d cases, %d wrong" % (len(SELF_TESTS), bad))
    return 1 if bad else 0


def main():
    if "--self-test" in sys.argv:
        return self_test()
    root = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else ".")
    app = root / "src" / "app"
    files = sorted(app.glob("*.c")) + sorted(p for p in app.glob("*.h")
                                             if p.name not in TOKEN_HEADERS)
    if not files:
        print(f"no sources under {app}", file=sys.stderr)
        return 2
    errors = []
    for path in files:
        for no, msg in check_text(path.name, path.read_text(encoding="utf-8")):
            errors.append(f"src/app/{path.name}:{no}: {msg}")
    for e in errors:
        print(e)
    print(f"ui tokens: {len(files)} files, {len(errors)} literals outside the token headers")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
