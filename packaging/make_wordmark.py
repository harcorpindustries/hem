#!/usr/bin/env python3
"""Derive the one-line Harcorp Industries lockup from the stacked wordmark.

The stacked wordmark (harcorp_wordmark.png, 1078 x 216) sets INDUSTRIES in a line about a
seventh of its height, tracked across the width of HARCORP. Below about 58 px tall that line
is smaller than 8 px, too small to read (ISO 9241-303 and ISO 9241-125 character height; see
docs/standards.md). The one-line lockup keeps both parts of the artwork as they are and only
moves them: HARCORP, then INDUSTRIES beside it on the same baseline at half the cap height of
HARCORP, its letters (the artwork's own, at their native 30 px) tracked at 0.8 of their cap
height. At 16 px tall, the size in the welcome screen's header, INDUSTRIES is 8 px tall.

Nothing is redrawn or resampled except HARCORP, which is reduced once to the lockup's height
with a Lanczos filter. The app reduces the lockup again to the exact pixel height it draws
(src/app/brand.c).

usage: make_wordmark.py [OUT_DIR]   (default: assets/brand)
writes: harcorp_wordmark_line.png (white) and harcorp_wordmark_line_dark.png (near-black),
        HEIGHT px tall, transparent
"""
import os
import sys

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BRAND = os.path.join(ROOT, "assets", "brand")

HEIGHT = 60      # the lockup's height in px: the cap height of HARCORP
SMALL = 0.5      # cap height of INDUSTRIES / cap height of HARCORP
TRACK = 0.8      # space between the INDUSTRIES letters / their cap height
GAP = 0.5        # space between HARCORP and INDUSTRIES / HEIGHT
ALPHA_ON = 100   # alpha above which a pixel counts as ink when finding the lines and letters


def runs(flags):
    """[(first, last)] of the runs of True in `flags`."""
    out, start = [], None
    for i, f in enumerate(flags):
        if f and start is None:
            start = i
        elif not f and start is not None:
            out.append((start, i - 1))
            start = None
    if start is not None:
        out.append((start, len(flags) - 1))
    return out


def ink_rows(alpha, box):
    x0, y0, x1, y1 = box
    px = alpha.load()
    return [any(px[x, y] > ALPHA_ON for x in range(x0, x1)) for y in range(y0, y1)]


def ink_cols(alpha, box):
    x0, y0, x1, y1 = box
    px = alpha.load()
    return [any(px[x, y] > ALPHA_ON for y in range(y0, y1)) for x in range(x0, x1)]


def split(stacked):
    """The stacked wordmark's two lines: HARCORP's box and the box of each INDUSTRIES letter."""
    alpha = stacked.getchannel("A")
    w, h = stacked.size
    lines = runs(ink_rows(alpha, (0, 0, w, h)))
    if len(lines) != 2:
        raise SystemExit("expected two lines of ink in the stacked wordmark, found %d" % len(lines))
    (t0, t1), (b0, b1) = lines
    top = runs(ink_cols(alpha, (0, t0, w, t1 + 1)))
    letters = runs(ink_cols(alpha, (0, b0, w, b1 + 1)))
    if len(letters) != len("INDUSTRIES"):
        raise SystemExit("expected the 10 letters of INDUSTRIES, found %d" % len(letters))
    name = (top[0][0], t0, top[-1][1] + 1, t1 + 1)
    return name, [(a, b0, b + 1, b1 + 1) for a, b in letters]


def lockup(stacked):
    """The one-line lockup, HEIGHT px tall, in the colour of `stacked`."""
    name_box, letter_boxes = split(stacked)
    nw, nh = name_box[2] - name_box[0], name_box[3] - name_box[1]
    name = stacked.crop(name_box).resize((round(nw * HEIGHT / nh), HEIGHT), Image.LANCZOS)
    letters = [stacked.crop(b) for b in letter_boxes]
    cap = letters[0].height
    want = round(HEIGHT * SMALL)
    if want != cap:  # the artwork's letters at their own size; resample only if HEIGHT changes
        letters = [l.resize((max(1, round(l.width * want / cap)), want), Image.LANCZOS)
                   for l in letters]
        cap = want
    track = round(cap * TRACK)
    gap = round(HEIGHT * GAP)
    width = name.width + gap + sum(l.width for l in letters) + track * (len(letters) - 1)
    out = Image.new("RGBA", (width, HEIGHT), (0, 0, 0, 0))
    out.alpha_composite(name, (0, 0))
    x = name.width + gap
    for l in letters:
        out.alpha_composite(l, (x, HEIGHT - cap))  # on HARCORP's baseline
        x += l.width + track
    return out


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else BRAND
    os.makedirs(out, exist_ok=True)
    for src, dst in (("harcorp_wordmark.png", "harcorp_wordmark_line.png"),
                     ("harcorp_wordmark_dark.png", "harcorp_wordmark_line_dark.png")):
        img = lockup(Image.open(os.path.join(BRAND, src)).convert("RGBA"))
        img.save(os.path.join(out, dst), optimize=True)
        print("%s: %d x %d" % (dst, img.width, img.height))


if __name__ == "__main__":
    main()
