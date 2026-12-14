#!/usr/bin/env python3
"""Render HEM's README banner and GitHub social card.

HEM: Holonomic Estimation Machine. The banner and the card use the app's own brand: the
faceted lotus atom (geometry shared with make_icons.py), Inter, white on a flat near-black
ground with one accent-green detail, and the Harcorp Industries one-line lockup
(harcorp_wordmark_line.png, from make_wordmark.py) as the "Powered by" credit, 24 px tall at
the size the images are shown so that INDUSTRIES is 12 px. Requires Pillow and the Inter 4.1
static TTFs (the build fetches the same archive, pinned by SHA-256 in cmake/HemDeps.cmake).

usage: make_brand.py INTER_TTF_DIR OUT_DIR
writes: hem_banner.png (2560 x 800, shown at 1280 x 400) and hem_social.png (1280 x 640)
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_icons  # noqa: E402  (shared mark geometry)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORDMARK = os.path.join(ROOT, "assets", "brand", "harcorp_wordmark_line.png")

BG = (10, 10, 10)
WHITE = (255, 255, 255)
TITLE = (231, 238, 234)      # HEM_COL_TITLE
TEXT = (185, 198, 191)       # HEM_COL_TEXT
DIM = (127, 140, 133)        # HEM_COL_TEXT_DIM
ACCENT = (91, 255, 143)      # HEM_COL_ACCENT
GRID = (24, 28, 26)
WORDMARK_H = 24  # the lockup's height where the image is shown 1:1 (INDUSTRIES is half of it)

NAME = "HEM"
FULL_NAME = "Holonomic Estimation Machine"
TAGLINE = "One GPU engine to design, simulate and build, from a point to a superstructure."
SHORT_TAGLINE = "Design, simulate and build on the GPU,\nfrom a point to a superstructure."


def font(dirpath, weight, size):
    for name in ("Inter-%s.ttf" % weight, "Inter%s.ttf" % weight):
        p = os.path.join(dirpath, name)
        if os.path.exists(p):
            return ImageFont.truetype(p, size)
    raise SystemExit("missing Inter-%s.ttf in %s" % (weight, dirpath))


def draw_mark(d, cx, cy, size, col=WHITE):
    """The faceted lotus atom, its 6..94 design box drawn size x size about (cx, cy)."""
    k = size / 88.0
    w = make_icons.ROUNDING * k
    for i in range(8):
        pts = make_icons.petal(cx, cy, k, i * 45 - 90)
        d.polygon(pts, fill=col)
        for j in range(4):
            a, b = pts[j], pts[(j + 1) % 4]
            d.line([a, b], fill=col, width=max(1, int(round(w))))
            d.ellipse((a[0] - w / 2, a[1] - w / 2, a[0] + w / 2, a[1] + w / 2), fill=col)
    rn = make_icons.NUCLEUS * k
    d.ellipse((cx - rn, cy - rn, cx + rn, cy + rn), fill=col)


def dot_grid(img, box, step, r, col, fade_from_x=None):
    """A faint Yee-grid of dots, fading in from the left so the type stays clean."""
    d = ImageDraw.Draw(img)
    x0, y0, x1, y1 = box
    y = y0 + step / 2
    while y < y1:
        x = x0 + step / 2
        while x < x1:
            a = 1.0
            if fade_from_x is not None:
                a = max(0.0, min(1.0, (x - fade_from_x) / (x1 - fade_from_x)))
            if a > 0:
                c = tuple(int(BG[i] + (col[i] - BG[i]) * a) for i in range(3))
                d.ellipse((x - r, y - r, x + r, y + r), fill=c)
            x += step
        y += step


def watermark(img, cx, cy, size, alpha):
    layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
    draw_mark(ImageDraw.Draw(layer), cx, cy, size, WHITE + (alpha,))
    img.alpha_composite(layer)


def wordmark_w(height):
    wm = Image.open(WORDMARK)
    return round(wm.width * height / wm.height)


def paste_wordmark(img, x, y, height):
    wm = Image.open(WORDMARK).convert("RGBA")
    w = wordmark_w(height)
    wm = wm.resize((w, height), Image.LANCZOS)
    img.alpha_composite(wm, (int(x), int(y)))
    return w


def text_w(d, s, f):
    return d.textlength(s, font=f)


def banner(fonts, out):
    s = 2  # rendered at 2x for sharp README display
    W, H = 1280 * s, 400 * s
    img = Image.new("RGBA", (W, H), BG + (255,))
    dot_grid(img, (0, 0, W, H), 32 * s, 1.7 * s, (30, 35, 32), fade_from_x=W * 0.5)
    d = ImageDraw.Draw(img)

    # left column: the mark, then the type
    x = 88 * s
    mark = 132 * s
    draw_mark(d, x + mark / 2, H / 2 - 18 * s, mark)
    tx = x + mark + 48 * s

    f_name = font(fonts, "SemiBold", 112 * s)
    f_full = font(fonts, "Medium", 30 * s)
    f_tag = font(fonts, "Regular", 20 * s)
    f_small = font(fonts, "Medium", 13 * s)

    top = 98 * s
    d.text((tx, top), NAME, font=f_name, fill=WHITE + (255,), anchor="lt")
    name_h = f_name.getbbox(NAME)[3]
    y = top + name_h + 26 * s
    # one accent detail: a short rule before the full name
    d.rounded_rectangle((tx, y + 13 * s, tx + 28 * s, y + 17 * s), radius=2 * s, fill=ACCENT)
    d.text((tx + 42 * s, y), FULL_NAME, font=f_full, fill=TITLE + (255,), anchor="lt")
    y += 52 * s
    d.text((tx, y), TAGLINE, font=f_tag, fill=TEXT + (255,), anchor="lt")

    # footer: Powered by + the Harcorp lockup, bottom right, the label on the lockup's baseline
    wm_h = WORDMARK_H * s
    label = "POWERED BY"
    lw = text_w(d, label, f_small)
    wm_w = wordmark_w(wm_h)
    fx = W - 72 * s - wm_w
    fy = H - 56 * s - wm_h
    lx = fx - 16 * s - lw
    d.text((lx, fy + wm_h), label, font=f_small, fill=DIM + (255,), anchor="ls")
    paste_wordmark(img, fx, fy, wm_h)

    # a hairline frame, so the banner reads as a card on light GitHub themes too
    mask = Image.new("L", (W, H), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, W - 1, H - 1), radius=20 * s, fill=255)
    out_img = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    out_img.paste(img, (0, 0), mask)
    ImageDraw.Draw(out_img).rounded_rectangle((0, 0, W - 1, H - 1), radius=20 * s,
                                              outline=(38, 44, 41, 255), width=2 * s)
    out_img.save(os.path.join(out, "hem_banner.png"), optimize=True)


def social(fonts, out):
    W, H = 1280, 640
    img = Image.new("RGBA", (W, H), BG + (255,))
    dot_grid(img, (0, 0, W, H), 32, 1.6, GRID)
    # soften the grid behind the type with a dark vignette in the middle
    vign = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    vd = ImageDraw.Draw(vign)
    for i in range(24, 0, -1):
        a = int(10 * i)
        vd.ellipse((W / 2 - 22 * i - 200, H / 2 - 11 * i - 80, W / 2 + 22 * i + 200,
                    H / 2 + 11 * i + 80), fill=BG + (min(255, a),))
    img.alpha_composite(vign)
    d = ImageDraw.Draw(img)

    f_name = font(fonts, "SemiBold", 120)
    f_full = font(fonts, "Medium", 34)
    f_tag = font(fonts, "Regular", 22)
    f_small = font(fonts, "Medium", 14)

    # mark and name side by side, centred
    mark = 150
    nw = text_w(d, NAME, f_name)
    gap = 40
    total = mark + gap + nw
    x0 = (W - total) / 2
    cy = 250
    draw_mark(d, x0 + mark / 2, cy, mark)
    d.text((x0 + mark + gap, cy), NAME, font=f_name, fill=WHITE + (255,), anchor="lm")

    # full name with the accent rule, centred
    fw = text_w(d, FULL_NAME, f_full) + 42
    fx = (W - fw) / 2
    fy = 372
    d.rounded_rectangle((fx, fy - 2, fx + 28, fy + 2), radius=2, fill=ACCENT)
    d.text((fx + 42, fy), FULL_NAME, font=f_full, fill=TITLE + (255,), anchor="lm")
    d.multiline_text((W / 2, 432), SHORT_TAGLINE, font=f_tag, fill=TEXT + (255,), anchor="ma",
                     align="center", spacing=8)

    # footer: Powered by + the Harcorp lockup, centred, the label on the lockup's baseline
    wm_h = WORDMARK_H
    label = "POWERED BY"
    lw = text_w(d, label, f_small)
    wm_w = wordmark_w(wm_h)
    total = lw + 14 + wm_w
    lx = (W - total) / 2
    fy = H - 64
    d.text((lx, fy + wm_h), label, font=f_small, fill=DIM + (255,), anchor="ls")
    paste_wordmark(img, lx + lw + 14, fy, wm_h)
    img.convert("RGB").save(os.path.join(out, "hem_social.png"), optimize=True)


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    fonts, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    banner(fonts, out)
    social(fonts, out)
    print("brand images written to", out)


if __name__ == "__main__":
    main()
