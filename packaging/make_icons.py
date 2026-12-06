#!/usr/bin/env python3
"""Generate the HEM application icon in every format the packages need.

A short dipole in accent green radiating wavefronts, on the dark panel tone, inside a
rounded square (corner radius 22 % of the tile, the macOS grid). Colours come from
src/app/theme.h. Requires Pillow.

usage: make_icons.py OUT_DIR
writes: icon_1024.png, icon_256.png, hem.ico, hem.iconset/ (for iconutil)
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFilter

BG = (17, 21, 20)          # HEM_COL_PANEL
EDGE = (31, 38, 35)        # HEM_COL_BORDER
ACCENT = (91, 255, 143)    # HEM_COL_ACCENT
WARN = (255, 176, 0)       # HEM_COL_WARN


def render(size=1024):
    ss = 4  # supersampling
    S = size * ss
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    pad = int(S * 0.098)           # macOS icon grid: 824 of 1024 is the tile
    tile = (pad, pad, S - pad, S - pad)
    radius = int((S - 2 * pad) * 0.22)
    d.rounded_rectangle(tile, radius=radius, fill=BG + (255,), outline=EDGE + (255,),
                        width=int(S * 0.006))

    cx, cy = S / 2, S / 2
    # wavefronts: arcs to both sides, fading outwards
    glow = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    g = ImageDraw.Draw(glow)
    for i, r in enumerate((0.16, 0.25, 0.34)):
        rr = r * S
        alpha = int(255 * (1.0 - 0.27 * i))
        w = int(S * (0.026 - 0.004 * i))
        box = (cx - rr, cy - rr, cx + rr, cy + rr)
        for start in (-48, 180 - 48):
            g.arc(box, start=start, end=start + 96, fill=ACCENT + (alpha,), width=w)
    soft = glow.filter(ImageFilter.GaussianBlur(S * 0.012))
    img = Image.alpha_composite(img, soft)
    img = Image.alpha_composite(img, glow)
    d = ImageDraw.Draw(img)

    # the dipole: two arms with a feed gap, and a warm feed point
    arm_w = S * 0.034
    arm_h = S * 0.17
    gap = S * 0.03
    for sgn in (-1, 1):
        y0 = cy + sgn * gap / 2
        y1 = cy + sgn * (gap / 2 + arm_h)
        top, bot = min(y0, y1), max(y0, y1)
        # rectangle plus round end caps (a rounded_rectangle with radius = w/2 leaves a seam)
        hw = arm_w / 2
        col = (231, 238, 234, 255)
        d.rectangle((cx - hw, top + hw, cx + hw, bot - hw), fill=col)
        for yc in (top + hw, bot - hw):
            d.ellipse((cx - hw, yc - hw, cx + hw, yc + hw), fill=col)
    fr = S * 0.022
    d.ellipse((cx - fr, cy - fr, cx + fr, cy + fr), fill=WARN + (255,))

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
