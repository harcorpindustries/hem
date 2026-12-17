#!/usr/bin/env python3
"""HEM's design tokens: check docs/design/harc-tokens.json and generate the theme header.

docs/design/harc-tokens.json maps the Harc Design System to HEM's tokens (DESIGN.md, "Harc
Design System"). It is the source of truth: src/app/theme_tokens.h is generated from it, and
every contrast number in it is recomputed here, so a hand edit that breaks a pair or lets the
header drift fails CI.

Contrast is the WCAG 2.2 relative-luminance ratio (success criteria 1.4.3, 1.4.11 and 2.4.13).
Colours with alpha are composited in 8-bit sRGB, as the frame buffer does. A glass surface is
the white fill over the black tint over the backdrop (and over the sheet scrim, where there is
one). Colour-vision distances are CIEDE2000 (CIE 015:2018) after the severity-1.0 simulation
of Machado, Oliveira and Fernandes (2009), as unit.colormap_cvd does.

Usage:
  design_tokens.py check  [json]          recompute every check and compare; exit 1 on drift
  design_tokens.py write  [json]          rewrite the "checks" section from the tokens
  design_tokens.py header [json] [out.h]  write src/app/theme_tokens.h and
                                          tests/unit/theme_pairs.h (or only out.h)
  design_tokens.py check-header [json]    exit 1 when either generated header is out of date
"""
import json
import math
import os
import pathlib
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
DEFAULT_JSON = ROOT / "docs" / "design" / "harc-tokens.json"
DEFAULT_HEADER = ROOT / "src" / "app" / "theme_tokens.h"

# names that would put a rim, border, edge or stroke on a surface: none may be adopted
RIM_WORDS = re.compile(r"(?:^|[_\-\s])(rim|border|edge|stroke|outline|hairline|inner[-_ ]?light)"
                       r"(?=$|[_\-\s])", re.I)


# ------------------------------------------------------------------ colour maths
def parse(h):
    s = h.lstrip("#")
    if len(s) == 3:
        s = "".join(c * 2 for c in s)
    if len(s) not in (6, 8):
        raise ValueError(f"bad colour {h!r}")
    rgb = tuple(int(s[i:i + 2], 16) for i in (0, 2, 4))
    a = int(s[6:8], 16) / 255.0 if len(s) == 8 else 1.0
    return rgb, a


def hexs(rgb):
    return "#%02X%02X%02X" % tuple(rgb)


def over(fg, a, bg):
    """fg (0-255) at alpha a over opaque bg, rounded to 8 bits like a frame buffer."""
    return tuple(int(math.floor(fg[i] * a + bg[i] * (1.0 - a) + 0.5)) for i in range(3))


def channel(c):
    c = c / 255.0
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def luminance(rgb):
    return 0.2126 * channel(rgb[0]) + 0.7152 * channel(rgb[1]) + 0.0722 * channel(rgb[2])


def ratio(a, b):
    la, lb = luminance(a), luminance(b)
    return (max(la, lb) + 0.05) / (min(la, lb) + 0.05)


CVD = {
    "normal": [[1, 0, 0], [0, 1, 0], [0, 0, 1]],
    "protanopia": [[0.152286, 1.052583, -0.204868], [0.114503, 0.786281, 0.099216],
                   [-0.003882, -0.048116, 1.051998]],
    "deuteranopia": [[0.367322, 0.860646, -0.227968], [0.280085, 0.672501, 0.047413],
                     [-0.011820, 0.042940, 0.968881]],
    "tritanopia": [[1.255528, -0.076749, -0.178779], [-0.078411, 0.930809, 0.147602],
                   [0.004733, 0.691367, 0.303900]],
}


def lab(rgb, m):
    lin = [channel(c) for c in rgb]
    s = [max(0.0, min(1.0, sum(m[i][j] * lin[j] for j in range(3)))) for i in range(3)]
    x = 0.4124564 * s[0] + 0.3575761 * s[1] + 0.1804375 * s[2]
    y = 0.2126729 * s[0] + 0.7151522 * s[1] + 0.0721750 * s[2]
    z = 0.0193339 * s[0] + 0.1191920 * s[1] + 0.9503041 * s[2]

    def f(t):
        return t ** (1 / 3) if t > (6 / 29) ** 3 else t / (3 * (6 / 29) ** 2) + 4 / 29

    fx, fy, fz = f(x / 0.95047), f(y), f(z / 1.08883)
    return 116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz)


def de2000(l1, l2):
    L1, a1, b1 = l1
    L2, a2, b2 = l2
    cb = (math.hypot(a1, b1) + math.hypot(a2, b2)) / 2
    g = 0.5 * (1 - math.sqrt(cb ** 7 / (cb ** 7 + 25 ** 7)))
    a1p, a2p = (1 + g) * a1, (1 + g) * a2
    c1p, c2p = math.hypot(a1p, b1), math.hypot(a2p, b2)
    h1p = math.degrees(math.atan2(b1, a1p)) % 360
    h2p = math.degrees(math.atan2(b2, a2p)) % 360
    dl, dc = L2 - L1, c2p - c1p
    if c1p * c2p == 0:
        dh = 0.0
    else:
        dh = h2p - h1p
        if dh > 180:
            dh -= 360
        elif dh < -180:
            dh += 360
    dhh = 2 * math.sqrt(c1p * c2p) * math.sin(math.radians(dh / 2))
    lbp, cbp = (L1 + L2) / 2, (c1p + c2p) / 2
    if c1p * c2p == 0:
        hbp = h1p + h2p
    elif abs(h1p - h2p) <= 180:
        hbp = (h1p + h2p) / 2
    elif h1p + h2p < 360:
        hbp = (h1p + h2p + 360) / 2
    else:
        hbp = (h1p + h2p - 360) / 2
    t = (1 - 0.17 * math.cos(math.radians(hbp - 30)) + 0.24 * math.cos(math.radians(2 * hbp)) +
         0.32 * math.cos(math.radians(3 * hbp + 6)) - 0.20 * math.cos(math.radians(4 * hbp - 63)))
    dth = 30 * math.exp(-(((hbp - 275) / 25) ** 2))
    rc = 2 * math.sqrt(cbp ** 7 / (cbp ** 7 + 25 ** 7))
    sl = 1 + 0.015 * (lbp - 50) ** 2 / math.sqrt(20 + (lbp - 50) ** 2)
    sc, sh = 1 + 0.045 * cbp, 1 + 0.015 * cbp * t
    rt = -math.sin(math.radians(2 * dth)) * rc
    return math.sqrt((dl / sl) ** 2 + (dc / sc) ** 2 + (dhh / sh) ** 2 + rt * (dc / sc) * (dhh / sh))


# ------------------------------------------------------------------ the token model
class Model:
    def __init__(self, doc):
        self.doc = doc
        self.colours = {c["hem"]: c for c in doc["colours"]}
        self.panel = parse(self.colours["HEM_COL_PANEL"]["value"])[0]
        self.surfaces = {}
        for name, spec in doc["surfaces"].items():
            self.surfaces[name] = self.resolve_surface(name, spec)

    def drawn(self, token):
        """The opaque value a token is drawn with: alpha tokens composite on the panel."""
        c = self.colours[token]
        rgb, a = parse(c["value"])
        return over(rgb, a, self.panel) if a < 1.0 else rgb

    def resolve_surface(self, name, spec):
        if "token" in spec:
            return self.drawn(spec["token"])
        if "hex" in spec:
            return parse(spec["hex"])[0]
        if "glass" in spec:
            g = self.doc["glass"]
            back = parse(spec["glass"]["backdrop"])[0]
            if spec["glass"].get("scrim"):
                sc = g["scrim"]
                srgb, sa = parse(sc["colour"])
                back = over(srgb, sa, back)
            setting = g["settings"][spec["glass"]["setting"]]
            tinted = over((0, 0, 0), setting["tint"], back)
            frgb, fa = parse(g["fill"])
            return over(frgb, fa, tinted)
        if "over" in spec:
            base = self.surface_or_colour(spec["over"]["on"])
            rgb, a = parse(spec["over"]["colour"])
            return over(rgb, a, base)
        raise ValueError(f"surface {name}: no token, hex, glass or over")

    def surface_or_colour(self, ref):
        if ref in self.surfaces:
            return self.surfaces[ref]
        if ref in self.colours:
            return self.drawn(ref)
        return parse(ref)[0]

    def fg(self, ref, bg):
        """A foreground reference drawn on bg: a token, a surface, or a colour with alpha."""
        if isinstance(ref, dict):
            rgb, a = parse(ref["colour"])
            return over(rgb, a, self.surface_or_colour(ref.get("on", "")) if ref.get("on") else bg)
        if ref in self.colours:
            c = self.colours[ref]
            rgb, a = parse(c["value"])
            if a < 1.0 and c.get("draw") == "alpha":
                return over(rgb, a, bg)
            return self.drawn(ref)
        return self.surface_or_colour(ref)


def r2(x):
    return float(f"{x:.2f}")


def compute(doc):
    m = Model(doc)
    out = {"surfaces": {k: hexs(v) for k, v in m.surfaces.items()}}
    text_rows = []
    allowed = doc["allowed_text"]
    for t, token in doc["text"].items():
        for s, rgb in m.surfaces.items():
            r = r2(ratio(m.fg(token, rgb), rgb))
            used = s in allowed.get(t, [])
            text_rows.append({"text": t, "surface": s, "ratio": r, "min": 4.5,
                              "result": "pass" if r >= 4.5 else "fail", "used": used})
    out["text"] = text_rows
    nt = []
    for chk in doc["non_text"]:
        bg = m.surface_or_colour(chk["bg"])
        r = r2(ratio(m.fg(chk["fg"], bg), bg))
        row = {"check": chk["check"], "ratio": r, "min": chk.get("min", 3.0),
               "result": "pass" if r >= chk.get("min", 3.0) else "fail", "used": chk["used"]}
        nt.append(row)
    out["non_text"] = nt
    cvd = []
    for setname, toks in doc["cvd"]["sets"].items():
        cols = [(t, m.drawn(t) if t in m.colours else parse(t)[0]) for t in toks]
        for vision, mat in CVD.items():
            for i in range(len(cols)):
                for j in range(i + 1, len(cols)):
                    d = round(de2000(lab(cols[i][1], mat), lab(cols[j][1], mat)), 1)
                    cvd.append({"set": setname, "vision": vision,
                                "pair": f"{cols[i][0]} / {cols[j][0]}", "ciede2000": d,
                                "min": doc["cvd"]["min"],
                                "result": "pass" if d >= doc["cvd"]["min"] else "fail"})
    out["cvd"] = cvd
    tr = {}
    for h in doc["traces_as_text"]["colours"]:
        tr[h] = {s: r2(ratio(parse(h)[0], m.surfaces[s])) for s in doc["traces_as_text"]["on"]}
    out["traces_as_text"] = tr
    # least tint over a white backdrop for 4.5:1, per text colour (glass setting fill on top)
    g = doc["glass"]
    frgb, fa = parse(g["fill"])
    mins = {}
    for t, token in doc["text"].items():
        if t in ("on-primary",):
            continue
        mins[t] = None
        for i in range(1001):
            surf = over(frgb, fa, over((0, 0, 0), i / 1000, (255, 255, 255)))
            if ratio(m.fg(token, surf), surf) >= 4.5:
                mins[t] = i / 1000
                break
    out["min_tint_over_white_for_4_5"] = mins
    return out


def problems(doc, checks):
    """Rules every map must keep, whatever its values."""
    errs = []
    for row in checks["text"]:
        if row["used"] and row["result"] != "pass":
            errs.append(f"text {row['text']} on {row['surface']}: {row['ratio']}:1 is used but "
                        f"below 4.5:1 (WCAG 2.2 1.4.3)")
    for row in checks["non_text"]:
        if row["used"] and row["result"] != "pass":
            errs.append(f"non-text {row['check']}: {row['ratio']}:1 is used but below "
                        f"{row['min']}:1")
    for row in checks["cvd"]:
        if row["result"] != "pass" and row["set"] in doc["cvd"].get("gated", []):
            errs.append(f"colour vision {row['set']} {row['pair']} ({row['vision']}): "
                        f"{row['ciede2000']} < {row['min']}")
    for c in doc["colours"]:
        rgb, a = parse(c["value"])
        if a < 1.0 and c.get("draw") != "alpha":
            want = hexs(over(rgb, a, parse(doc_colour(doc, "HEM_COL_PANEL"))[0]))
            if c.get("opaque") != want:
                errs.append(f"{c['hem']}: opaque value {c.get('opaque')} should be {want} "
                            f"({c['value']} on the panel)")
    for group in ("colours", "sizes"):
        for c in doc[group]:
            harc = (c.get("harc") or {}).get("name", "")
            if c.get("decision") != "retired" and (RIM_WORDS.search(c["hem"]) or
                                                     RIM_WORDS.search(harc)):
                errs.append(f"{c['hem']} ({harc}): a rim, border, edge or stroke token is not "
                            f"adopted (no rims on glass, switches or controls)")
    return errs


def doc_colour(doc, name):
    for c in doc["colours"]:
        if c["hem"] == name:
            return c["value"]
    raise KeyError(name)


# ------------------------------------------------------------------ header
def c_float(v):
    s = repr(float(v))
    return s + "f"


def header(doc):
    src = doc["source"]
    lines = [
        "/*",
        " * GENERATED by tools/design_tokens.py from docs/design/harc-tokens.json: do not edit.",
        " * Change the map and run `python3 tools/design_tokens.py header` (CI checks they match).",
        f" * Harc Design System commit {src['commit']} (DESIGN.md, \"Harc Design System\").",
        " * Colours are 0xRRGGBB as drawn: a Harc colour with alpha is composited on the panel,",
        " * except those marked alpha, which keep a HEM_A_* alpha byte for drawing on glass.",
        " */",
        "#ifndef HEM_APP_THEME_TOKENS_H",
        "#define HEM_APP_THEME_TOKENS_H",
        "",
    ]
    sect = None
    width = max(len(c["hem"]) for c in doc["colours"] + doc["sizes"]) + 1
    for c in doc["colours"]:
        if c.get("decision") == "retired":
            continue
        if c.get("section") != sect:
            sect = c.get("section")
            lines += ["", f"/* {sect} */"] if sect else [""]
        rgb, a = parse(c["value"])
        if a < 1.0 and c.get("draw") != "alpha":
            rgb = parse(c["opaque"])[0]
        val = "0x%02X%02X%02X" % rgb
        lines.append(f"#define {c['hem']:<{width}} {val} /* {c['role']} */")
        if a < 1.0 and c.get("draw") == "alpha":
            aname = c["hem"].replace("HEM_COL_", "HEM_A_")
            lines.append(f"#define {aname:<{width}} 0x{int(round(a * 255)):02X} /* ... its alpha */")
    sect = None
    for s in doc["sizes"]:
        if s.get("decision") == "retired":
            continue
        if s.get("section") != sect:
            sect = s.get("section")
            lines += ["", f"/* {sect} */"]
        v = s["value"]
        if isinstance(v, list):
            val = "{" + ", ".join(c_float(x) for x in v) + "}"
        else:
            val = c_float(v)
        lines.append(f"#define {s['hem']:<{width}} {val} /* {s['role']} */")
    sem = doc["cvd"]["sets"]["semantic"]
    lines += ["", "/* the semantic set: the colour-vision gate keeps it CIEDE2000 >= 10 apart */",
              f"#define HEM_COL_SEMANTIC_N {len(sem)}",
              "#define HEM_COL_SEMANTIC {" + ", ".join(sem) + "}",
              "", "#endif", ""]
    return "\n".join(lines)


def c_ref(m, ref, bg=None):
    """A C expression for a colour reference: the token's macro where the header holds the
    value drawn, else the composited value as a literal."""
    if isinstance(ref, str) and ref in m.colours:
        c = m.colours[ref]
        if parse(c["value"])[1] >= 1.0 or c.get("draw") != "alpha":
            return ref
    if isinstance(ref, str) and ref in m.doc["surfaces"] and "token" in m.doc["surfaces"][ref]:
        return c_ref(m, m.doc["surfaces"][ref]["token"])
    rgb = m.fg(ref, bg) if bg is not None else m.surface_or_colour(ref)
    return "0x%02X%02X%02Xu" % tuple(rgb)


def pairs_header(doc):
    """tests/unit/theme_pairs.h: every pair in the map, for unit.contrast."""
    m = Model(doc)
    checks = compute(doc)
    lines = [
        "/*",
        " * GENERATED by tools/design_tokens.py from docs/design/harc-tokens.json: do not edit.",
        " * Every text / surface pair and every non-text check of the design-token map, with the",
        " * ratio the map records. unit.contrast recomputes each one from the theme's values.",
        " */",
        "#ifndef HEM_TESTS_THEME_PAIRS_H",
        "#define HEM_TESTS_THEME_PAIRS_H",
        "",
        '#include "app/theme.h"',
        "",
        "typedef struct HemThemePair {",
        "    const char *what;",
        "    unsigned fg, bg;",
        "    double min, ratio; /* the least allowed, and the map's ratio (2 decimals) */",
        "    int used;          /* the pair is drawn: it must reach min */",
        "} HemThemePair;",
        "",
        "static const HemThemePair k_theme_text_pairs[] = {",
    ]
    rows = iter(checks["text"])
    for t, token in doc["text"].items():
        for s in m.surfaces:
            row = next(rows)
            fg = c_ref(m, token)
            bg = c_ref(m, s)
            lines.append(f'    {{"{t} on {s}", {fg}, {bg}, {row["min"]}, {row["ratio"]}, '
                         f'{1 if row["used"] else 0}}},')
    lines += ["};", "", "static const HemThemePair k_theme_nontext_pairs[] = {"]
    for chk, row in zip(doc["non_text"], checks["non_text"]):
        bgv = m.surface_or_colour(chk["bg"])
        fg = c_ref(m, chk["fg"], bgv)
        bg = c_ref(m, chk["bg"])
        what = chk["check"].replace('"', "'")
        lines.append(f'    {{"{what}", {fg}, {bg}, {row["min"]}, {row["ratio"]}, '
                     f'{1 if row["used"] else 0}}},')
    lines += ["};", "", "#endif", ""]
    return "\n".join(lines)


DEFAULT_PAIRS = ROOT / "tests" / "unit" / "theme_pairs.h"


def clang_format(text, name):
    """Format generated C as the repository does (.clang-format, clang-format 18), so the
    files pass the format check. HEM_CLANG_FORMAT names the binary."""
    exe = os.environ.get("HEM_CLANG_FORMAT") or shutil.which("clang-format-18") or \
        shutil.which("clang-format")
    if not exe:
        raise SystemExit("clang-format 18 is needed (set HEM_CLANG_FORMAT)")
    ver = subprocess.run([exe, "--version"], capture_output=True, text=True).stdout
    if "version 18." not in ver:
        raise SystemExit(f"{exe} is not clang-format 18: {ver.strip()}")
    return subprocess.run([exe, f"--assume-filename={name}", f"--style=file:{ROOT / '.clang-format'}"],
                          input=text, capture_output=True, text=True, check=True).stdout


def main(argv):
    if len(argv) < 2 or argv[1] not in ("check", "write", "header", "check-header"):
        print(__doc__)
        return 2
    cmd = argv[1]
    path = pathlib.Path(argv[2]) if len(argv) > 2 else DEFAULT_JSON
    doc = json.loads(path.read_text(encoding="utf-8"))
    if cmd in ("header", "check-header"):
        outs = [(DEFAULT_HEADER, header(doc)), (DEFAULT_PAIRS, pairs_header(doc))]
        if len(argv) > 3:
            outs = [(pathlib.Path(argv[3]), header(doc))]
        outs = [(t, clang_format(x, str(t))) for t, x in outs]
        rc = 0
        for target, text in outs:
            if cmd == "header":
                target.write_text(text, encoding="utf-8")
                print(f"wrote {target}")
                continue
            have = target.read_text(encoding="utf-8") if target.exists() else ""
            if have != text:
                print(f"{target} is out of date: run `python3 tools/design_tokens.py header`")
                rc = 1
            else:
                print(f"{target}: in step with {path.name}")
        return rc
    checks = compute(doc)
    errs = problems(doc, checks)
    if cmd == "write":
        doc["checks"] = checks
        path.write_text(json.dumps(doc, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        print(f"wrote {path}")
    elif doc.get("checks") != checks:
        old = doc.get("checks") or {}
        for k in checks:
            if old.get(k) != checks[k]:
                errs.append(f"checks.{k} differs from the tokens: run "
                            f"`python3 tools/design_tokens.py write`")
    for e in errs:
        print(e)
    n_text = sum(1 for r in checks["text"] if r["used"])
    low = min((r["ratio"] for r in checks["text"] if r["used"]), default=0)
    print(f"design tokens: {n_text} text pairs used (lowest {low}:1), "
          f"{len(checks['non_text'])} non-text checks, {len(checks['cvd'])} colour-vision pairs, "
          f"{len(errs)} problems")
    return 1 if errs else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
