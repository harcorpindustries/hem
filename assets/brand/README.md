# Brand assets

## HEM

HEM's mark, the **faceted lotus atom**: eight solid diamond petals, the tips of four orbits,
around a solid nucleus. Seen as a flower it is an eight-petal lotus opening from a single
point; seen as physics it is an atom. It stands for HEM's range, from a point to a
superstructure.

| File | What | Use on |
| --- | --- | --- |
| `hem_icon.svg` | The app icon: the mark in white on a flat near-black tile | anywhere the app is represented |
| `hem_mark.svg` | The mark alone, white | dark backgrounds |
| `hem_mark_dark.svg` | The mark alone, near-black `#111514` | light backgrounds, print |
| `hem_banner.png` | README banner, 2560 × 800 (shown at 1280 × 400) | the top of README |
| `hem_social.png` | GitHub social preview card, 1280 × 640 | repository Settings › Social preview |

The full name is **HEM: Holonomic Estimation Machine**. The banner and the card are rendered
by `packaging/make_brand.py` (Inter, the mark, "Powered by" with the Harcorp one-line lockup); CI
renders them on every change and uploads them as the `brand-images` artifact.

The packaged icons (`.icns`, `.ico`, PNG ([PNG 3rd ed. (W3C 2025)](../../docs/standards.md#png))) are drawn from the same geometry by
`packaging/make_icons.py`, and the app draws it with `hem_ui_draw_mark`. Keep it in one
colour, white or near-black; keep the clear gaps between the pieces.

## Harcorp Industries

HEM is developed by Harcorp Industries (<https://harcorp.ai>). These files are used by the app,
the installers and the documentation.

| File | What | Use on |
| --- | --- | --- |
| `harcorp_mark.svg` | The Harcorp mark (vector, white) | dark backgrounds, any size |
| `harcorp_mark.png`, `harcorp_mark_256.png`, `harcorp_mark_64.png` | The mark as images | dark or light backgrounds |
| `harcorp_wordmark.png` | The stacked wordmark: HARCORP over a tracked INDUSTRIES line, white on transparent, 1078 × 216 | dark backgrounds, 58 px tall or more |
| `harcorp_wordmark_dark.png` | The stacked wordmark, near-black on transparent | light backgrounds, 58 px tall or more |
| `harcorp_wordmark_line.png` | The one-line lockup: HARCORP, then INDUSTRIES on its baseline at half its height, white on transparent, 858 × 60 | dark backgrounds, 16 px tall or more (the app, the banner, the social card) |
| `harcorp_wordmark_line_dark.png` | The one-line lockup, near-black on transparent | light backgrounds, 16 px tall or more |

### Which lockup where

INDUSTRIES must stay readable: its capitals at least 8 px tall where the logo is shown, the
size of the capitals of HEM's smallest text. Character height is how
[ISO 9241-303:2011](../../docs/standards.md#iso-9241-303) (clause 5.5.4) sets legibility,
and [ISO 9241-125:2017](../../docs/standards.md#iso-9241-125) asks for type that reads at
the viewing distance.

- **The stacked wordmark** carries INDUSTRIES at a seventh of its height, so it needs to be
  **58 px tall or more**. Use it large: print, slides, a site header.
- **The one-line lockup** carries INDUSTRIES at half its height, so it reads from **16 px
  tall**. Use it everywhere smaller, and wherever a line of height is all there is.

| Place | Lockup | Size (logical px) | INDUSTRIES |
| --- | --- | --- | --- |
| Welcome screen header (app) | mark + one-line | mark 20, wordmark 16, gap 8 | 8 px |
| About sheet (app) | mark + one-line | mark 40, wordmark 20, gap 12 | 10 px |
| README banner (`hem_banner.png`, shown at 1280 × 400) | one-line after "POWERED BY" | 24 | 12 px |
| Social card (`hem_social.png`, 1280 × 640) | one-line after "POWERED BY" | 24 | 12 px |

The installers (DMG, Windows setup, AppImage) and the docs show no Harcorp image; they name
the company in text.

`packaging/make_wordmark.py` derives both one-line files from the stacked ones. It moves
INDUSTRIES beside HARCORP, keeps the artwork's own letters at their own size, and tracks
them at 0.8 of their height. CI checks that the committed files match it. The app bakes the
mark and the one-line lockup at the exact pixel size of each place for the display scale
(`src/app/brand.c`), so they stay sharp at 100 %, 150 %, 200 % and 300 %. The sizes are the
`HEM_UI_BRAND_*` tokens in `src/app/theme.h`.

Rules: keep the proportions, never recolour other than white or near-black, draw at full
opacity (no dimming), keep clear space around the mark of at least a quarter of its height,
and do not place it on busy imagery. HEM's mark (above) stays separate from the company
mark. Screen readers read the lockup as one image named "Harcorp Industries"; alt text says
"Harcorp Industries" too.

The Harcorp name, mark and wordmark are trademarks of Harcorp Industries and are not covered
by any licence to the source code (see LICENSE).
