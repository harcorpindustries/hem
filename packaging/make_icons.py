#!/usr/bin/env python3
"""Generate the HEM application icon in every format the packages need.

HEM's mark, the lotus atom: four pointed orbits crossing at a nucleus, which read as an
eight-petal lotus seen from above and as an atom. White on the dark tile, inside a rounded
square (corner radius 22 % of the tile, the macOS grid). The geometry is the 100-unit design
in assets/brand/hem_icon.svg; small sizes are drawn with heavier lines (and two orbits at
16 px) instead of being shrunk, so they stay crisp. Requires Pillow.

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
MARK = (244, 247, 245)     # the mark: near-white

# the design, in the 100-unit square of assets/brand/hem_icon.svg (tile 2..98, centre 50,50)
ORBIT_HALF_LEN = 34.0      # each orbit runs from the centre 34 units each way
ORBIT_HALF_WIDTH = 11.3    # and bulges 11.3 units at its middle (two circular arcs)


def style(size):
    """Line weight, nucleus radius and orbit angles (degrees) for a target pixel size."""
    if size <= 20:
        return 9.0, 11.0, 12.5, (90, 0)
    if size <= 40:
        return 5.5, 9.0, ORBIT_HALF_WIDTH, (90, 0, 45, 135)
    if size <= 72:
        return 4.0, 7.5, ORBIT_HALF_WIDTH, (90, 0, 45, 135)
    return 3.4, 7.0, ORBIT_HALF_WIDTH, (90, 0, 45, 135)


def lens_points(cx, cy, half_len, half_w, angle_deg, k, n=24):
    """The outline of one pointed orbit (a lens of two circular arcs), in pixels."""
    R = (half_len * half_len + half_w * half_w) / (2.0 * half_w)
    t = math.radians(angle_deg)
    ux, uy = math.cos(t), math.sin(t)
    vx, vy = -uy, ux
    pts = []
    for side in (1.0, -1.0):
        rng = range(n + 1) if side > 0 else range(n, -1, -1)
        for i in rng:
            x = -half_len + 2.0 * half_len * i / n
            h = math.sqrt(max(R * R - x * x, 0.0)) - (R - half_w)
            px = x * ux + side * h * vx
            py = x * uy + side * h * vy
            pts.append((cx + px * k, cy + py * k))
    return pts


def render(size=1024):
    ss = 4 if size >= 64 else 8  # supersampling
    S = size * ss
    pad = int(S * 0.098)           # macOS icon grid: 824 of 1024 is the tile
    tile = (pad, pad, S - pad, S - pad)
    T = S - 2 * pad
    radius = int(T * 0.22)
    k = T / 96.0                   # design units -> pixels

    # tile: a soft radial gradient from the upper left
    g = Image.radial_gradient("L").resize((int(T * 2.2), int(T * 2.2)), Image.BILINEAR)
    chans = [g.point(lambda v, a=a, b=b: int(a + (b - a) * v / 255.0))
             for a, b in zip(TILE_HI, TILE_LO)]
    grad = Image.merge("RGB", chans).convert("RGBA")
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    img.paste(grad, (int(pad + 0.30 * T - grad.width / 2), int(pad + 0.18 * T - grad.height / 2)))
    d = ImageDraw.Draw(img)
    if size >= 64:
        d.rounded_rectangle(tile, radius=radius, outline=EDGE + (255,),
                            width=max(1, int(S * 0.002)))

    line_w, nucleus, half_w, angles = style(size)
    col = MARK + (255,)
    cx = cy = pad + (50.0 - 2.0) * k
    w = max(1, int(round(line_w * k)))
    for ang in angles:
        pts = lens_points(cx, cy, ORBIT_HALF_LEN, half_w, ang, k)
        d.line(pts + [pts[0], pts[1]], fill=col, width=w, joint="curve")
    rn = nucleus * k
    d.ellipse((cx - rn, cy - rn, cx + rn, cy + rn), fill=col)

    # clip everything to the tile
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle(tile, radius=radius, fill=255)
    out = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    out.paste(img, (0, 0), mask)
    return out.resize((size, size), Image.LANCZOS)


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
