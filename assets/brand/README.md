# Brand assets

## HEM

HEM's mark, the **lotus atom**: four pointed orbits crossing at a nucleus. Seen as a flower it
is an eight-petal lotus opening from a single point; seen as physics it is an atom. It stands
for HEM's range, from a point to a superstructure.

| File | What | Use on |
|------|------|--------|
| `hem_icon.svg` | The app icon: the mark in near-white on the dark tile | anywhere the app is represented |
| `hem_mark.svg` | The mark alone, near-white `#F4F7F5` | dark backgrounds |
| `hem_mark_dark.svg` | The mark alone, near-black `#111514` | light backgrounds, print |

The packaged icons (`.icns`, `.ico`, PNG) are drawn from the same geometry by
`packaging/make_icons.py` (heavier lines at 32 px and below, two orbits at 16 px), and the app
draws it with `hem_ui_draw_mark`. Keep it in one colour, white or near-black; keep the four
orbits at 0°, 45°, 90° and 135°.

## Harcorp Industries

HEM is developed by Harcorp Industries (https://harcorp.ai). These files are used by the app,
the installers and the documentation.

| File | What | Use on |
|------|------|--------|
| `harcorp_mark.svg` | The Harcorp mark (vector, white) | dark backgrounds, any size |
| `harcorp_mark.png`, `harcorp_mark_256.png`, `harcorp_mark_64.png` | The mark as images | dark or light backgrounds |
| `harcorp_wordmark.png`, `harcorp_wordmark_48.png` | "HARCORP INDUSTRIES" wordmark, white on transparent | dark backgrounds (the app) |
| `harcorp_wordmark_dark.png` | The wordmark, near-black on transparent | light backgrounds |

Rules: keep the proportions, never recolour other than white or near-black, keep clear space
around the mark of at least a quarter of its height, and do not place it on busy imagery.
HEM's mark (above) stays separate from the company mark.

The Harcorp name, mark and wordmark are trademarks of Harcorp Industries and are not covered
by any licence to the source code (see LICENSE).
