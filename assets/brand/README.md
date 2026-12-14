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
by `packaging/make_brand.py` (Inter, the mark, "Powered by" with the HARCORP wordmark); CI
renders them on every change and uploads them as the `brand-images` artifact.

The packaged icons (`.icns`, `.ico`, PNG ([PNG 3rd ed. (W3C 2025)](../../docs/standards.md#png))) are drawn from the same geometry by
`packaging/make_icons.py`, and the app draws it with `hem_ui_draw_mark`. Keep it in one
colour, white or near-black; keep the clear gaps between the pieces.

## Harcorp Industries

HEM is developed by Harcorp Industries (<https://harcorp.ai>). HEM shows the company's logo
as the word **HARCORP** alone: no symbol and no INDUSTRIES line. The full name, Harcorp
Industries, stays in text wherever it is legal or credit text (the credit line, the
copyright, the licence and the package metadata).

| File | What | Use on |
| --- | --- | --- |
| `harcorp_wordmark.svg` | The source: HARCORP in Harc's rounded letterforms, white paths, viewBox 1035 × 147 | any size; everything below is made from it |
| `harcorp_wordmark.png` | The wordmark, white on transparent, 1035 × 147 | dark backgrounds (the app embeds it) |
| `harcorp_wordmark_dark.png` | The wordmark, near-black `#0A0A0A` on transparent, 1035 × 147 | light backgrounds |

`packaging/make_wordmark.py` rasterises both PNG files from the SVG without redrawing it:
each path is filled as drawn and its 1-unit stroke is kept, with each pixel's coverage worked
out in plain Python, so the output is the same on every machine. CI renders them again and
fails if a single pixel differs from the committed files. `packaging/make_brand.py`
rasterises the banner's and the social card's copy at its exact height the same way.

### Size and where it goes

HARCORP's capitals are the full height of the wordmark. Keep it **16 px tall or more** where
it is shown (logical px in the app, the size it is seen at elsewhere), twice the capitals of
HEM's smallest text. Character height is how
[ISO 9241-303:2011](../../docs/standards.md#iso-9241-303) (clause 5.5.4) sets legibility,
and [ISO 9241-125:2017](../../docs/standards.md#iso-9241-125) asks for type that reads at
the viewing distance. The sizes are for a desktop screen seen from 50 to 70 cm: 16 px at
96 px per inch is 4.2 mm tall, about 24 arcminutes at 60 cm.

| Place | Size | Placement |
| --- | --- | --- |
| Welcome screen header (app) | 16 logical px tall in a window 1280 logical px wide or less, 1 px more per 80 px, 20 from 1600 | after HEM, its version and a hairline, centred on the header band |
| About sheet (app) | 24 logical px tall | under a hairline, above "HEM by Harcorp Industries" |
| README banner (`hem_banner.png`, 2560 × 800, shown at 1280 × 400) | 24 px tall as shown (48 px in the file) | after "POWERED BY", on its baseline |
| Social card (`hem_social.png`, 1280 × 640) | 24 px tall | after "POWERED BY", on its baseline |

**In the app** the wordmark is responsive (`src/app/brand_fit.c`): logical px times the
display scale (100 % to 300 %) and the interface size (100 % to 200 %). When room is short
the padding around it shrinks first, then the wordmark, never under 16 logical px; if even
that does not fit it is left out, never clipped, squeezed or drawn over anything. The app
bakes it at the exact pixel size it is drawn (`src/app/brand.c`), again whenever the window,
the display scale or the interface size changes it, so it stays sharp. The embedded image is
147 px tall, enough for the largest size, About at 300 % and 200 % (144 px). The sizes are
the `HEM_UI_BRAND_*` tokens in `src/app/theme.h`; `hem --brand-check` checks them in CI at
desktop window sizes from 1024 × 640 to 3840 × 2160.

**The banner and the card** are fixed images at their own pixel sizes. The banner is drawn at
twice the size it is shown (2560 × 800 for 1280 × 400), so it is sharp on high-density
(Retina) screens, and its wordmark is rasterised from the SVG at its exact height (48 px),
not scaled from a bitmap. The card is GitHub's 1280 × 640 social preview size.

The installers (DMG, Windows setup, AppImage) and the docs show no Harcorp image; they name
the company in text.

### Rules

- Keep the proportions; never recolour other than white or near-black; draw at full opacity
  (no dimming).
- Contrast: white is 19.7:1 on the app background, 18.4:1 on panels and sheets and 13.9:1
  on the lightest surface in `theme.h` (`HEM_COL_PRESSED`); near-black on white is 19.8:1. All are well above the
  4.5:1 that [WCAG 2.2](../../docs/standards.md#wcag) (SC 1.4.3) asks of text.
- Keep clear space around the wordmark of at least half its height, and do not place it on
  busy imagery. HEM's mark (above) stays separate from the company's wordmark.
- Accessible name: the wordmark is one image named **"Harcorp"**, the word it shows
  (WCAG 2.2 SC 2.5.3, Label in Name). Alt text says "Harcorp" too.

The Harcorp name and wordmark are trademarks of Harcorp Industries and are not covered by any
licence to the source code (see LICENSE).
