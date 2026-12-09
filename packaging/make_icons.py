#!/usr/bin/env python3
"""Generate the HEM application icon in every format the packages need.

HEM's mark in one colour: an open ring (its gap at the lower right, like the Harcorp mark's)
with a dot at its centre and a dot in the gap, in accent green on the dark tile, inside a
rounded square (corner radius 22 % of the tile, the macOS grid). The geometry is the
100-unit design in assets/brand/hem_icon.svg. Colours come from src/app/theme.h.
Requires Pillow.

usage: make_icons.py OUT_DIR
writes: icon_1024.png, icon_256.png, hem.ico, hem.iconset/ (for iconutil)
"""
import math
import os
import sys

from PIL import Image, ImageDraw

TILE_HI = (28, 36, 32)     # top-left of the tile's soft gradient
TILE_LO = (9, 12, 11)      # its far corner (close to HEM_COL_BG)
EDGE = (42, 51, 47)        # hairline round the tile
ACCENT = (91, 255, 143)    # HEM_COL_ACCENT

# the design, in the 100-unit square of assets/brand/hem_icon.svg (tile 2..98)
RING_R = 32.0
RING_W = 7.0
GAP_FROM, GAP_TO = 20.0, 70.0   # degrees, clockwise from 3 o'clock: the gap at the lower right
DOT_CENTRE = 7.5
DOT_GAP = 6.5


def render(size=1024):
    ss = 4  # supersampling
    S = size * ss
    pad = int(S * 0.098)           # macOS icon grid: 824 of 1024 is the tile
    tile = (pad, pad, S - pad, S - pad)
    T = S - 2 * pad
    radius = int(T * 0.22)

    def P(v):  # design units -> pixels
        return pad + (v - 2.0) / 96.0 * T

    def L(v):  # design length -> pixels
        return v / 96.0 * T

    # tile: a soft radial gradient from the upper left
    g = Image.radial_gradient("L").resize((int(T * 2.2), int(T * 2.2)), Image.BILINEAR)
    chans = [g.point(lambda v, a=a, b=b: int(a + (b - a) * v / 255.0))
             for a, b in zip(TILE_HI, TILE_LO)]
    grad = Image.merge("RGB", chans).convert("RGBA")
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    gx = int(pad + 0.30 * T - grad.width / 2)
    gy = int(pad + 0.18 * T - grad.height / 2)
    img.paste(grad, (gx, gy))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle(tile, radius=radius, outline=EDGE + (255,), width=max(1, int(S * 0.002)))

    col = ACCENT + (255,)
    cx = cy = P(50.0)
    r = L(RING_R)
    w = L(RING_W)
    outer = r + w / 2
    d.arc((cx - outer, cy - outer, cx + outer, cy + outer), start=GAP_TO, end=GAP_FROM + 360.0,
          fill=col, width=int(round(w)))
    for ang in (GAP_TO, GAP_FROM):  # round ends
        a = math.radians(ang)
        ex, ey = cx + r * math.cos(a), cy + r * math.sin(a)
        d.ellipse((ex - w / 2, ey - w / 2, ex + w / 2, ey + w / 2), fill=col)
    rc = L(DOT_CENTRE)
    d.ellipse((cx - rc, cy - rc, cx + rc, cy + rc), fill=col)
    a = math.radians((GAP_FROM + GAP_TO) / 2)
    gx2, gy2 = cx + r * math.cos(a), cy + r * math.sin(a)
    rg = L(DOT_GAP)
    d.ellipse((gx2 - rg, gy2 - rg, gx2 + rg, gy2 + rg), fill=col)

    # clip everything to the tile
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle(tile, radius=radius, fill=255)
    out = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    out.paste(img, (0, 0), mask)
    return out.resize((size, size), Image.LANCZOS)


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else "."
    os.makedirs(out_dir, exist_ok=True)
    big = render(1024)
    big.save(os.path.join(out_dir, "icon_1024.png"))
    big.resize((256, 256), Image.LANCZOS).save(os.path.join(out_dir, "icon_256.png"))
    big.save(os.path.join(out_dir, "hem.ico"),
             sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    iconset = os.path.join(out_dir, "hem.iconset")
    os.makedirs(iconset, exist_ok=True)
    for base in (16, 32, 128, 256, 512):
        big.resize((base, base), Image.LANCZOS).save(
            os.path.join(iconset, "icon_%dx%d.png" % (base, base)))
        big.resize((base * 2, base * 2), Image.LANCZOS).save(
            os.path.join(iconset, "icon_%dx%d@2x.png" % (base, base)))
    print("icons written to", out_dir)


if __name__ == "__main__":
    main()
