#!/usr/bin/env python3
"""Generate the HEM application icon in every format the packages need.

HEM's mark, the faceted lotus atom: eight solid diamond petals (the tips of four orbits) around
a solid nucleus, white, with softly rounded corners and clean gaps of negative space, on a
flat near-black tile (corner radius 22 % of the tile, the macOS grid). The geometry is the
100-unit design in assets/brand/hem_icon.svg. Solid shapes stay crisp when small, so every
size uses the same drawing. Requires Pillow.

The document icon of .hem project files (docs/hem-format.md) is the same mark on a sheet of
paper with its top right corner folded, drawn here too, so the file types need no other tool.

usage: make_icons.py OUT_DIR
writes: icon_1024.png, icon_256.png, hem.ico, hem.iconset/ (for iconutil), and for .hem files
doc_256.png (Linux), hem-doc.ico (Windows) and hem-doc.iconset/ (macOS)
"""
import math
import os
import sys

from PIL import Image, ImageDraw

TILE = (10, 10, 10)        # flat near-black
MARK = (255, 255, 255)     # the mark: white

# the design, in the 100-unit square of assets/brand/hem_icon.svg (centre 50,50), drawn at
# 80 % inside the tile
PETAL_INNER = 19.0         # each petal's inner point, from the centre
PETAL_WIDEST = 27.0        # where it is widest
PETAL_OUTER = 42.0         # its outer point
PETAL_HALF_WIDTH = 7.8
ROUNDING = 3.2             # corners are rounded by a stroke this wide
NUCLEUS = 9.0
SCALE = 0.8


def petal(cx, cy, k, angle_deg):
    t = math.radians(angle_deg)
    ux, uy = math.cos(t), math.sin(t)
    vx, vy = -uy, ux

    def p(r, s):
        return (cx + (r * ux + s * vx) * k, cy + (r * uy + s * vy) * k)

    return [p(PETAL_INNER, 0), p(PETAL_WIDEST, PETAL_HALF_WIDTH), p(PETAL_OUTER, 0),
            p(PETAL_WIDEST, -PETAL_HALF_WIDTH)]


def render(size=1024):
    ss = 4 if size >= 64 else 8  # supersampling
    S = size * ss
    pad = int(S * 0.098)           # macOS icon grid: 824 of 1024 is the tile
    tile = (pad, pad, S - pad, S - pad)
    T = S - 2 * pad
    radius = int(T * 0.22)
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle(tile, radius=radius, fill=TILE + (255,))

    k = T / 96.0 * SCALE           # design units -> pixels
    cx = cy = S / 2.0
    col = MARK + (255,)
    w = ROUNDING * k
    for i in range(8):
        pts = petal(cx, cy, k, i * 45 - 90)
        d.polygon(pts, fill=col)
        for j in range(4):  # round the corners: a stroke with round ends along each edge
            a, b = pts[j], pts[(j + 1) % 4]
            d.line([a, b], fill=col, width=max(1, int(round(w))))
            d.ellipse((a[0] - w / 2, a[1] - w / 2, a[0] + w / 2, a[1] + w / 2), fill=col)
    rn = NUCLEUS * k
    d.ellipse((cx - rn, cy - rn, cx + rn, cy + rn), fill=col)
    return img.resize((size, size), Image.LANCZOS)


PAPER = (250, 250, 250)    # the document icon's sheet
PAPER_EDGE = (190, 190, 190)
FOLD = (222, 222, 222)


def render_doc(size=1024):
    """The .hem document icon: the app's tile on a sheet with a folded corner."""
    ss = 4 if size >= 64 else 8
    S = size * ss
    x0, x1 = S * 0.16, S * 0.84    # a sheet of about A4's proportions
    y0, y1 = S * 0.04, S * 0.96
    f = (x1 - x0) * 0.26           # the folded corner
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    edge = max(1, int(round(S / 256)))
    sheet = [(x0, y0), (x1 - f, y0), (x1, y0 + f), (x1, y1), (x0, y1)]
    d.polygon(sheet, fill=PAPER + (255,))
    d.line(sheet + [sheet[0]], fill=PAPER_EDGE + (255,), width=edge, joint="curve")
    fold = [(x1 - f, y0), (x1 - f, y0 + f), (x1, y0 + f)]
    d.polygon(fold, fill=FOLD + (255,))
    d.line(fold + [fold[0]], fill=PAPER_EDGE + (255,), width=edge, joint="curve")
    m = int((x1 - x0) * 0.78)      # the app's tile, centred below the fold
    mark = render(m)
    cx, cy = (x0 + x1) / 2.0, y0 + (y1 - y0) * 0.58
    img.alpha_composite(mark, (int(cx - m / 2), int(cy - m / 2)))
    return img.resize((size, size), Image.LANCZOS)


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else "."
    os.makedirs(out_dir, exist_ok=True)
    cache = {}

    def icon(n):
        if n not in cache:
            cache[n] = render(n)
        return cache[n]

    icon(1024).save(os.path.join(out_dir, "icon_1024.png"))
    icon(256).save(os.path.join(out_dir, "icon_256.png"))
    ico_sizes = [16, 24, 32, 48, 64, 128, 256]
    icon(256).save(os.path.join(out_dir, "hem.ico"), sizes=[(n, n) for n in ico_sizes],
                   append_images=[icon(n) for n in ico_sizes[:-1]])
    iconset = os.path.join(out_dir, "hem.iconset")
    os.makedirs(iconset, exist_ok=True)
    for base in (16, 32, 128, 256, 512):
        icon(base).save(os.path.join(iconset, "icon_%dx%d.png" % (base, base)))
        icon(base * 2).save(os.path.join(iconset, "icon_%dx%d@2x.png" % (base, base)))

    docs = {}

    def doc(n):
        if n not in docs:
            docs[n] = render_doc(n)
        return docs[n]

    doc(256).save(os.path.join(out_dir, "doc_256.png"))
    doc(256).save(os.path.join(out_dir, "hem-doc.ico"), sizes=[(n, n) for n in ico_sizes],
                  append_images=[doc(n) for n in ico_sizes[:-1]])
    doc_iconset = os.path.join(out_dir, "hem-doc.iconset")
    os.makedirs(doc_iconset, exist_ok=True)
    for base in (16, 32, 128, 256, 512):
        doc(base).save(os.path.join(doc_iconset, "icon_%dx%d.png" % (base, base)))
        doc(base * 2).save(os.path.join(doc_iconset, "icon_%dx%d@2x.png" % (base, base)))
    print("icons written to", out_dir)


if __name__ == "__main__":
    main()
