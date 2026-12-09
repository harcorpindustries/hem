#!/usr/bin/env python3
"""Generate the HEM application icon in every format the packages need.

HEM's mark, the faceted lotus atom: eight solid diamond petals (the tips of four orbits) around
a solid nucleus, white, with softly rounded corners and clean gaps of negative space, on a
flat near-black tile (corner radius 22 % of the tile, the macOS grid). The geometry is the
100-unit design in assets/brand/hem_icon.svg. Solid shapes stay crisp when small, so every
size uses the same drawing. Requires Pillow.

usage: make_icons.py OUT_DIR
writes: icon_1024.png, icon_256.png, hem.ico, hem.iconset/ (for iconutil)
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
    print("icons written to", out_dir)


if __name__ == "__main__":
    main()
