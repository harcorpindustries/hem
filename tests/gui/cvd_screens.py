#!/usr/bin/env python3
"""The GUI smoke screenshots as seen with colour-vision deficiency.

For every smoke*.png in <build dir>, this writes protanopia, deuteranopia and tritanopia
versions to <out dir>, simulated with the severity-1.0 matrices of Machado, Oliveira and
Fernandes (2009) on linear sRGB, for review in the CI artifact. It then checks the screen
itself: within each group of the app's meaning-carrying colours in src/app/theme.h and the
generated theme_tokens.h next to it (the semantic primary, warning and alert colours; the trace
colours; the species colours), every
pair that appears in a screenshot (at least 24 pixels each) stays at least 10 apart in
CIEDE2000 (CIE 015:2018) for normal vision and for each deficiency. unit.colormap_cvd checks
the same palettes and the colour maps directly; this makes sure what reaches the screen agrees.

Needs numpy and Pillow. Usage: cvd_screens.py <build dir> <out dir> <theme.h>
"""
import math
import pathlib
import re
import sys

import numpy as np
from PIL import Image

VISIONS = {
    "normal": np.eye(3),
    "protanopia": np.array([[0.152286, 1.052583, -0.204868], [0.114503, 0.786281, 0.099216],
                            [-0.003882, -0.048116, 1.051998]]),
    "deuteranopia": np.array([[0.367322, 0.860646, -0.227968], [0.280085, 0.672501, 0.047413],
                              [-0.011820, 0.042940, 0.968881]]),
    "tritanopia": np.array([[1.255528, -0.076749, -0.178779], [-0.078411, 0.930809, 0.147602],
                            [0.004733, 0.691367, 0.303900]]),
}
MIN_PIXELS = 24
MIN_DE = 10.0


def to_linear(c):
    c = np.asarray(c, dtype=np.float64) / 255.0
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def to_srgb8(lin):
    lin = np.clip(lin, 0.0, 1.0)
    s = np.where(lin <= 0.0031308, lin * 12.92, 1.055 * lin ** (1 / 2.4) - 0.055)
    return np.round(s * 255.0).astype(np.uint8)


def lab(lin):
    r, g, b = lin
    x = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047
    y = 0.2126 * r + 0.7152 * g + 0.0722 * b
    z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883
    d = 6 / 29

    def f(t):
        return t ** (1 / 3) if t > d ** 3 else t / (3 * d * d) + 4 / 29

    fx, fy, fz = f(x), f(y), f(z)
    return 116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz)


def de2000(p, q):
    l1, a1, b1 = p
    l2, a2, b2 = q
    cb7 = ((math.hypot(a1, b1) + math.hypot(a2, b2)) / 2) ** 7
    g = 0.5 * (1 - math.sqrt(cb7 / (cb7 + 25.0 ** 7)))
    a1p, a2p = (1 + g) * a1, (1 + g) * a2
    c1, c2 = math.hypot(a1p, b1), math.hypot(a2p, b2)
    h1 = math.degrees(math.atan2(b1, a1p)) % 360 if c1 else 0.0
    h2 = math.degrees(math.atan2(b2, a2p)) % 360 if c2 else 0.0
    dh = 0.0
    if c1 * c2:
        dh = h2 - h1
        dh = dh - 360 if dh > 180 else (dh + 360 if dh < -180 else dh)
    dhh = 2 * math.sqrt(c1 * c2) * math.sin(math.radians(dh / 2))
    lb, cb = (l1 + l2) / 2, (c1 + c2) / 2
    hb = h1 + h2
    if c1 * c2:
        if abs(h1 - h2) <= 180:
            hb = (h1 + h2) / 2
        else:
            hb = (h1 + h2 + 360) / 2 if h1 + h2 < 360 else (h1 + h2 - 360) / 2
    t = (1 - 0.17 * math.cos(math.radians(hb - 30)) + 0.24 * math.cos(math.radians(2 * hb)) +
         0.32 * math.cos(math.radians(3 * hb + 6)) - 0.20 * math.cos(math.radians(4 * hb - 63)))
    dth = 30 * math.exp(-((hb - 275) / 25) ** 2)
    rc = 2 * math.sqrt(cb ** 7 / (cb ** 7 + 25.0 ** 7))
    sl = 1 + 0.015 * (lb - 50) ** 2 / math.sqrt(20 + (lb - 50) ** 2)
    sc, sh = 1 + 0.045 * cb, 1 + 0.015 * cb * t
    rt = -math.sin(math.radians(2 * dth)) * rc
    x, y, z = (l2 - l1) / sl, (c2 - c1) / sc, dhh / sh
    return math.sqrt(x * x + y * y + z * z + rt * y * z)


def theme_groups(theme_h):
    """{group: {rgb tuple: name}} from theme.h and the generated theme_tokens.h"""
    path = pathlib.Path(theme_h)
    text = path.read_text(encoding="utf-8")
    tokens = path.with_name("theme_tokens.h")
    if tokens.exists():
        text += tokens.read_text(encoding="utf-8")

    def rgb(h):
        v = int(h, 16)
        return (v >> 16) & 255, (v >> 8) & 255, v & 255

    groups = {"semantic": {}}
    for name in ("PRIMARY", "WARN", "ALERT"):
        m = re.search(r"#define HEM_COL_%s\s+0x([0-9A-Fa-f]{6})" % name, text)
        groups["semantic"][rgb(m.group(1))] = name.lower()
    for macro, label in (("HEM_TRACE_COLORS", "trace"), ("HEM_SPECIES_COLORS", "species")):
        m = re.search(r"#define %s\s*\\?\s*\{([^}]*)\}" % macro, text)
        groups[label] = {rgb(h): f"{label} {i + 1}"
                         for i, h in enumerate(re.findall(r"0x([0-9A-Fa-f]{6})", m.group(1)))}
    return groups


def main():
    build, out, theme_h = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]), sys.argv[3]
    out.mkdir(parents=True, exist_ok=True)
    groups = theme_groups(theme_h)
    shots = sorted(build.glob("smoke*.png"))
    if not shots:
        print(f"no smoke screenshots in {build}", file=sys.stderr)
        return 2
    failures = 0
    for shot in shots:
        img = np.asarray(Image.open(shot).convert("RGB"))
        flat = img.reshape(-1, 3)
        packed = (flat[:, 0].astype(np.uint32) << 16) | (flat[:, 1].astype(np.uint32) << 8) | flat[:, 2]
        values, counts = np.unique(packed, return_counts=True)
        seen = {int(v): int(c) for v, c in zip(values, counts)}
        lin = to_linear(img)
        on_screen = []
        for group, cols in groups.items():
            present = [c for c in cols if seen.get((c[0] << 16) | (c[1] << 8) | c[2], 0) >= MIN_PIXELS]
            on_screen += [cols[c] for c in present]
            for vision, m in VISIONS.items():
                labs = {c: lab(np.clip(m @ to_linear(c), 0.0, 1.0)) for c in present}
                for i, a in enumerate(present):
                    for b in present[i + 1:]:
                        d = de2000(labs[a], labs[b])
                        if d < MIN_DE:
                            failures += 1
                            print(f"{shot.name}: {cols[a]} and {cols[b]} are {d:.1f} apart for "
                                  f"{vision} (want >= {MIN_DE})")
        for vision, m in VISIONS.items():
            if vision == "normal":
                continue
            sim = to_srgb8(lin @ m.T)
            Image.fromarray(sim).save(out / f"{shot.stem}_{vision}.png")
        print(f"{shot.name}: meaning colours on screen: {', '.join(on_screen) or 'none'}")
    print(f"colour-vision check: {len(shots)} screenshots, {failures} close pairs")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
