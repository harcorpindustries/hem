#!/usr/bin/env python3
"""Rasterise the Harcorp wordmark (HARCORP) from its vector source.

The source is assets/brand/harcorp_wordmark.svg: HARCORP in Harc's rounded letterforms, a
1035 x 147 viewBox of white paths, each filled and stroked 1 unit wide. HEM shows HARCORP
only; the company's full name, Harcorp Industries, stays in text (the credit line, the
copyright, the licence and the package metadata).

Nothing is redrawn. The paths are read as they are (absolute M, L, H, V, C and Z, the only
commands the artwork uses) and filled with the nonzero rule. The 1-unit stroke is drawn as
everything within half a unit of each path's outline. Each pixel's coverage is exact across
the row and sampled on SUB rows down it, in plain Python floating point, so the output is
the same on every machine and every Pillow version (Pillow only writes the PNG).

The app embeds the full-size image and reduces it by area averaging to the exact pixel size
it draws (src/app/brand.c); make_brand.py renders the banner's and the social card's copy at
its exact height with render() below.

usage: make_wordmark.py [OUT_DIR]   (default: assets/brand)
writes: harcorp_wordmark.png (white) and harcorp_wordmark_dark.png (near-black), 1035 x 147,
        transparent
"""
import math
import os
import re
import sys

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BRAND = os.path.join(ROOT, "assets", "brand")
SOURCE = os.path.join(BRAND, "harcorp_wordmark.svg")

WHITE = (255, 255, 255)
NEAR_BLACK = (10, 10, 10)  # the near-black of the other dark brand files
SUB = 16                   # coverage samples down each pixel
CURVE = 32                 # straight pieces per cubic curve
HALF_STROKE = 0.5          # half the artwork's stroke width, in viewBox units


def load(path=SOURCE):
    """(width, height, [polygon]) of the SVG: each path as one closed list of (x, y) points."""
    with open(path, encoding="utf-8") as f:
        svg = f.read()
    m = re.search(r'viewBox="0 0 ([0-9.]+) ([0-9.]+)"', svg)
    if not m:
        raise SystemExit("harcorp_wordmark.svg: no viewBox starting at 0 0")
    if re.search(r"transform|stroke-width|fill-rule", svg):
        raise SystemExit("harcorp_wordmark.svg: unexpected transform, stroke width or fill rule")
    paths = re.findall(r'<path d="([^"]+)"', svg)
    if not paths:
        raise SystemExit("harcorp_wordmark.svg: no paths")
    return float(m.group(1)), float(m.group(2)), [polygon(d) for d in paths]


def polygon(d):
    """The points of one SVG path made of absolute M, L, H, V, C and Z, curves flattened."""
    tokens = re.findall(r"[MLHVCZ]|-?[0-9]*\.?[0-9]+(?:e-?[0-9]+)?", d)
    if re.search(r"[A-DF-Za-df-z]", re.sub(r"[MLHVCZ]", "", d)):
        raise SystemExit("harcorp_wordmark.svg: a path uses a command other than M L H V C Z")
    pts, i, cmd = [], 0, None
    x = y = 0.0

    def num():
        nonlocal i
        v = float(tokens[i])
        i += 1
        return v

    while i < len(tokens):
        if tokens[i].isalpha():
            cmd = tokens[i]
            i += 1
            if cmd == "Z":
                continue
        if cmd in ("M", "L"):
            x, y = num(), num()
            pts.append((x, y))
        elif cmd == "H":
            x = num()
            pts.append((x, y))
        elif cmd == "V":
            y = num()
            pts.append((x, y))
        elif cmd == "C":
            x1, y1, x2, y2, x3, y3 = (num() for _ in range(6))
            for k in range(1, CURVE + 1):
                t = k / CURVE
                u = 1.0 - t
                a, b, c, e = u * u * u, 3 * u * u * t, 3 * u * t * t, t * t * t
                pts.append((a * x + b * x1 + c * x2 + e * x3, a * y + b * y1 + c * y2 + e * y3))
            x, y = x3, y3
        else:
            raise SystemExit("harcorp_wordmark.svg: cannot read path data")
    return pts


def edges(poly):
    return [(poly[k], poly[(k + 1) % len(poly)]) for k in range(len(poly))]


def fill_spans(poly_edges, y):
    """The x intervals inside one path on the line y (nonzero winding)."""
    hits = []
    for (x0, y0), (x1, y1) in poly_edges:
        if (y0 <= y < y1) or (y1 <= y < y0):
            hits.append((x0 + (y - y0) * (x1 - x0) / (y1 - y0), 1 if y1 > y0 else -1))
    hits.sort()
    out, wind = [], 0
    for x, w in hits:
        if wind == 0:
            start = x
        wind += w
        if wind == 0:
            out.append((start, x))
    return out


def disk_span(cx, cy, y, r):
    dy = y - cy
    if abs(dy) > r:
        return None
    h = math.sqrt(r * r - dy * dy)
    return (cx - h, cx + h)


def stroke_span(p0, p1, y, r):
    """The x interval of the points on line y within r of the segment p0-p1 (a convex set)."""
    (x0, y0), (x1, y1) = p0, p1
    parts = [disk_span(x0, y0, y, r), disk_span(x1, y1, y, r)]
    dx, dy = x1 - x0, y1 - y0
    ll = math.hypot(dx, dy)
    if ll > 0.0:
        if dy == 0.0:
            if abs(y - y0) <= r:
                parts.append((min(x0, x1), max(x0, x1)))
        else:
            # |distance across the segment| <= r, linear in x: (-(x - x0) dy + (y - y0) dx) / ll
            lo, hi = sorted(((y - y0) * dx - s * ll) / dy + x0 for s in (r, -r))
            if dx != 0.0:  # 0 <= along <= 1, along = ((x - x0) dx + (y - y0) dy) / ll^2
                a, b = sorted((t * ll * ll - (y - y0) * dy) / dx + x0 for t in (0.0, 1.0))
                lo, hi = max(lo, a), min(hi, b)
            elif not min(y0, y1) <= y <= max(y0, y1):
                lo, hi = 1.0, 0.0
            if lo <= hi:
                parts.append((lo, hi))
    parts = [p for p in parts if p]
    if not parts:
        return None
    return (min(p[0] for p in parts), max(p[1] for p in parts))


def merge(spans):
    out = []
    for a, b in sorted(spans):
        if out and a <= out[-1][1]:
            out[-1] = (out[-1][0], max(out[-1][1], b))
        else:
            out.append((a, b))
    return out


def render(height, colour=WHITE, source=SOURCE):
    """HARCORP `height` px tall (width in proportion), `colour` on transparent."""
    vw, vh, polys = load(source)
    k = height / vh
    width = round(vw * k)
    shapes = []
    for p in polys:
        es = edges(p)
        ys = [q[1] for q in p]
        shapes.append((es, min(ys) - HALF_STROKE, max(ys) + HALF_STROKE))
    alpha = bytearray(width * height)
    for py in range(height):
        cov = [0.0] * width
        for j in range(SUB):
            y = (py + (j + 0.5) / SUB) / k  # in viewBox units
            spans = []
            for es, top, bottom in shapes:
                if not top <= y <= bottom:
                    continue
                spans += fill_spans(es, y)
                for p0, p1 in es:
                    s = stroke_span(p0, p1, y, HALF_STROKE)
                    if s:
                        spans.append(s)
            for a, b in merge(spans):
                a, b = max(0.0, a * k), min(float(width), b * k)
                if a >= b:
                    continue
                i0, i1 = int(a), min(width - 1, int(b))
                if i0 == i1:
                    cov[i0] += b - a
                    continue
                cov[i0] += i0 + 1 - a
                for i in range(i0 + 1, i1):
                    cov[i] += 1.0
                cov[i1] += b - i1
        row = py * width
        for i in range(width):
            alpha[row + i] = min(255, int(cov[i] / SUB * 255.0 + 0.5))
    a = Image.frombytes("L", (width, height), bytes(alpha))
    img = Image.new("RGBA", (width, height), colour + (0,))
    img.putalpha(a)
    return img


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else BRAND
    os.makedirs(out, exist_ok=True)
    white = render(int(load()[1]))  # 1:1 with the viewBox
    for colour, name in ((WHITE, "harcorp_wordmark.png"), (NEAR_BLACK, "harcorp_wordmark_dark.png")):
        img = Image.new("RGBA", white.size, colour + (0,))
        img.putalpha(white.getchannel("A"))
        img.save(os.path.join(out, name), optimize=True)
        print("%s: %d x %d" % (name, img.width, img.height))


if __name__ == "__main__":
    main()
