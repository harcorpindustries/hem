# HEM UI Design

This document describes the design of the HEM desktop app: who it is for and how it is
designed and reviewed (human-centred design), and the rules, tokens and components that make
up its look. The code is the source of truth. When the two disagree,
fix whichever one is wrong, and keep this file in step with `src/app/theme.h` and the
design-token map `docs/design/harc-tokens.json` ("Harc Design System" below).

## Principles

1. **Everything earns its place.** Nothing is on screen that the work in hand does not use. A
   project shows only the capabilities it has turned on, the view shows only the content and
   its navigation, and tools appear where they apply ("One tool, not a bundle").
2. **Minimal and flat.** Surfaces are separated by spacing, tone, and on glass by tint and
   blur, never by borders, rims or gradients. Only floating layers (menus, sheets, popovers)
   cast a shadow; the panels over the view, plots and the 3D view stay flat. If a divider seems
   necessary, try more space first.
3. **Dark and quiet.** The field data is the brightest thing on screen. Chrome stays
   near-black so the colormapped slice and plot traces carry the attention.
4. **Monochrome, with colour for state.** The chrome is white, greys and black. Orange and
   red are reserved for warnings and errors, always with an icon and words; OK and ready are
   white. Colour is never used just for decoration.
5. **Soft but tight corners.** No corner is rounder than 8 px at 1x, scaled with the
   interface size (`HEM_UI_RADIUS_MAX`; see "Corner radii").
6. **Numbers are monospace.** Every live value (step, time, speed, memory, readouts, log)
   is set in JetBrains Mono so it doesn't jitter while it updates.
7. **Calm motion.** State changes move on Harc's spring (0.28 s), hover and press fade in a
   few frames, and under Reduce Motion everything is instant. Only the
   status dot of a running simulation pulses, and nothing else moves on its own.
8. **Local first.** Everything works on one machine, offline, with no account. No UI may
   require an account or a network for local work ("Local first" under "One tool, not a
   bundle").

## Human-centred design

HEM's UI is designed and reviewed following the procedure of these standards. Editions were
checked on the publishers' pages on 2026-12-10. HEM claims no certification against any of
them.

| Standard | Edition and status | What HEM takes from it |
| --- | --- | --- |
| ISO 9241-210 ([ISO 9241-210:2019](docs/standards.md#iso-9241-210)) | 2019, second edition; confirmed 2025 | The human-centred design process: context of use, requirements, design, evaluation |
| ISO 9241-11 ([ISO 9241-11:2018](docs/standards.md#iso-9241-11)) | 2018; confirmed 2023 | Usability as effectiveness, efficiency and satisfaction in a context of use, and how to measure it |
| ISO 9241-110 ([ISO 9241-110:2020](docs/standards.md#iso-9241-110)) | 2020, "Interaction principles"; confirmed 2025 | The seven interaction principles: the review checklist and the audit below |
| ISO 9241-112 ([ISO 9241-112:2025](docs/standards.md#iso-9241-112)) | 2025, second edition (replaced 2017) | Principles for the presentation of information ("Design tokens and the visual presentation standards") |
| ISO 9241-125 ([ISO 9241-125:2017](docs/standards.md#iso-9241-125)) | 2017; confirmed 2022 | Visual presentation of information: type, spacing, alignment, colour |
| ISO 9241-303 ([ISO 9241-303:2011](docs/standards.md#iso-9241-303)) | 2011, second edition; confirmed 2022 | Character height (clause 5.5.4): the least size of the HARCORP wordmark ("Brand") |
| ISO 80000-1 and the SI Brochure | ISO 80000-1:2022; SI Brochure 9th edition, text version 4.01 (2026) | Numbers and units on screen ("Typography", writing rules) |
| CIE 015 | 2018, Colorimetry, 4th edition | CIELAB and CIEDE2000 colour differences ("Field colormaps", "Plot traces") |
| Apple HIG, Microsoft Fluent 2 ([Apple HIG, Fluent 2, GNOME HIG](docs/standards.md#platform-hig)), GNOME HIG | Living documents, checked 2026-12-10 | Shortcuts, menus and dialogs per platform ("Platform conventions") |
| Viridis ([viridis (2015), cividis (Nuñez et al. 2018)](docs/standards.md#colormaps)), cividis, Okabe–Ito | Published work; no formal standard | Colour maps and categorical colours |

Where the latest edition was not the one first planned: ISO 9241-112 has a 2025 second
edition, which replaced the 2017 edition, and HEM follows the 2025 one. The SI Brochure's
9th edition has had text revisions since 2019; HEM follows version 4.01 (June 2026).
Accessibility (WCAG 2.2, EN 301 549 ([EN 301 549 V4.1.1](docs/standards.md#en-301-549)), ISO 9241-171 ([ISO 9241-171:2025](docs/standards.md#iso-9241-171))) has its own section and checks.

### Context of use (ISO 9241-11)

- **Users:**
  - engineers and scientists who model a physical system and read results;
  - students learning the physics;
  - AI agents working through MCP ([MCP 2026-07-28](docs/standards.md#mcp)), often for a person who watches the app.
- **Goals:** set up a scene, run it, see and measure the result, export it, and repeat with
  changes.
- **Equipment:** a laptop or desktop with a GPU (integrated or discrete), at 1024 × 640 or
  larger and at display scales from 1 to 2. Input is a trackpad or a mouse, plus the
  keyboard.
- **Environment:** office, lab or classroom; often the app is beside an editor, a terminal
  or an agent's chat.

### Personas

| Persona | Who | What they need from HEM |
| --- | --- | --- |
| **Maya, RF engineer** | Designs antennas and filters. Knows FDTD, S-parameters ([Kurokawa 1965](docs/standards.md#s-parameters)) and Touchstone ([Touchstone 2.1](docs/standards.md#touchstone)). Uses a mouse and many keyboard shortcuts. | Quick set-up from an example, trustworthy numbers in SI units ([SI Brochure 9th ed.](docs/standards.md#si-units)), S-parameters and far field ([IEEE Std 145-2025](docs/standards.md#far-field)) that export cleanly, runs she can repeat. |
| **Tomás, acoustics consultant** | Room acoustics and noise. Knows ISO 3382 but not GPU solvers. On a laptop trackpad. | Rooms from a template, a probe he can listen to, reverberation per octave band ([IEC 61260-1:2014](docs/standards.md#octave-bands)), a report he can hand on. |
| **Aiko, physics student** | Learning wave physics. New to simulation. Has a colour-vision deficiency ([Machado et al. 2009](docs/standards.md#cvd-simulation)) (deuteranomaly). | A tour that teaches, examples that run at once, colour maps she can read, and errors that say what to do. |
| **An agent driving HEM over MCP** | An AI agent working for one of the people above, often while they watch the app. | Every option reachable as a tool, structured results, the same names as the UI, and changes the person can see and undo. |

### Key tasks

| Task | Who | Path today |
| --- | --- | --- |
| T1. Run a first simulation | All | Start screen ▸ an example ▸ Run (Space) |
| T2. Change a parameter and run again | Maya, Tomás | Scene tree ▸ Properties ▸ edit ▸ Apply (Cmd/Ctrl+Enter) ▸ Run |
| T3. Read a value at a point | Maya, Aiko | Hover the slice: the cursor readout; or Copy value at the pointer |
| T4. Fix a scene the checks flag | Aiko | Simulation panel ▸ the note's fix button, or Edit ▸ Fixes ▸ Apply all |
| T5. Export a result | Maya, Tomás | File ▸ Export ▸ the format |
| T6. Find a command without knowing the menu | All | Cmd/Ctrl+K, then type |
| T7. Let an agent set up and run a scene the person watches | Agent | Agent ▸ Start link, then the client's MCP tools |

### Usability goals (ISO 9241-11)

Each goal is measurable. They are checked by moderated sessions with at least five people per
persona before a minor release, timed from the recording. The CI proxies below run on every
pull request.

| Measure | Goal | CI proxy |
| --- | --- | --- |
| Effectiveness: T1–T6 completed without help | ≥ 90 % of attempts | The screens of T1, T2, T4, T5 and T6 are rendered and checked in gui-smoke (`smoke_start`, `smoke_edit_*`, `smoke_checks`, `smoke_menu`, `smoke_palette_search`) |
| Efficiency: time to first simulation (T1), from launch to a running example | ≤ 30 s for a new user, ≤ 5 s for an expert | T1 is two user actions (pick an example, Run); `smoke_start` renders the start screen with its examples |
| Efficiency: user actions for T2 | ≤ 5 | Apply and Run each have one shortcut |
| Efficiency: T6 finds any menu command | ≤ 3 typed characters for the 20 most used commands | None yet |
| Use errors: runs started on a scene with errors | 0 (the checks block it and offer a fix) | `unit.checks` |
| Satisfaction: System Usability Scale (Brooke 1996) | ≥ 75 | None; from the sessions |

### The design process (ISO 9241-210)

ISO 9241-210 has four activities. In HEM they map to:

1. **Understand and specify the context of use.** The personas, tasks and context above;
   PLAN.md for the domains to come.
2. **Specify the user requirements.** The usability goals above, the UI/MCP parity rule
   (every option in the app and via MCP), and the accessibility requirements.
3. **Produce design solutions.** The tokens and components in this file, built as small
   pull requests with screenshots from the gui-smoke artifact.
4. **Evaluate against the requirements.** The review checklist below on every UI pull
   request, the CI checks (contrast, colour vision, units on screen, design tokens,
   accessibility, option parity), and the sessions before a minor release. Findings go back
   into step 1.

### Interaction review checklist (ISO 9241-110:2020)

Every pull request that changes the UI answers these seven questions in its description,
with the gui-smoke screenshots. Answer "n/a" where a principle doesn't apply.

1. **Suitability for the user's tasks.** Does the change shorten one of the key tasks, or at
   least not lengthen it? Are the defaults the ones most people want, so most users never
   change them?
2. **Self-descriptiveness.** Can users tell where they are, what they can do and what will
   happen, without the docs? Does every icon button have a tooltip with its shortcut, and
   does every greyed-out control say why? Does every value carry its unit, with SI
   prefixes?
3. **Conformity with user expectations.** Does it use the platform's shortcuts and wording
   ("Platform conventions") and one name per thing (the writing rules)? Does it work the
   same as the nearest existing control?
4. **Learnability.** Is it in the command palette, the keyboard shortcuts list and, if it is
   central, the tour? Does it behave the same in every window?
5. **Controllability.** Can users pause, cancel or leave (Esc) at any point? Is each change
   one undo step? Can it be used from the keyboard alone (Tab, Space, Enter)?
6. **Use error robustness.** Are mistakes prevented: limits, pre-run checks, a confirmation
   only before losing work? When one happens, does the message say what went wrong and how
   to fix it, with a fix button where possible? Are typed values validated, never silently
   changed?
7. **User engagement.** Does it keep the calm, flat look of the tokens? Does motion stay
   under the "Motion" rules? Do colours read for every kind of colour vision (CI simulates
   them)?

### Audit of the current UI (2026-12-10)

The whole app was reviewed against the seven principles. Each finding is fixed in the pull
request named, or left open with a reason.

| # | Principle | Finding | Status |
| --- | --- | --- | --- |
| 1 | Self-descriptiveness | Greyed-out menu items gave no reason. | Fixed: the reason replaces the shortcut while the item is highlighted (#151) |
| 2 | Self-descriptiveness | Field values used computer notation (`±1.200e-03 V/m`, a hyphen for minus). The photons view put the unit in the label ("Energy, J/Hz") instead of on the value. | Fixed in #143: SI prefixes, the minus sign, `× 10ⁿ`, units on values |
| 3 | Conformity with user expectations | Percentages had no space before `%`, unlike the SI Brochure. | Fixed in #143 |
| 4 | Conformity with user expectations | Menus showed `...` instead of `…`. Windows showed Quit and Ctrl+Shift+Z where Windows apps show Exit (Alt+F4) and Ctrl+Y. macOS showed F11 for full screen instead of Ctrl+Cmd+F. | Fixed in #151 |
| 5 | Learnability | The keyboard shortcuts list showed the same keys on every platform. | Fixed in #151 |
| 6 | User engagement | The default colour map for magnitudes (night vision) was not perceptually uniform: its CIEDE2000 steps vary 8.4-fold. | Fixed in #147: viridis by default, plus cividis |
| 7 | User engagement, accessibility | The third trace colour merged with the first for tritanopes (7.9 apart). The species colours merged for deuteranopes (0.8 apart). | Fixed in #147: a new third trace colour and the Okabe–Ito set for species |
| 8 | Conformity (consistency) | Panel code held hex colours and font sizes as numbers, against the token rule. Two unused helpers from the first, tactical style were still there. | Fixed in #149: tokens and a CI check |
| 9 | Use error robustness | A typed value outside a field's limits is clamped without telling the user. A value that can't be read is dropped the same way. | Open. The quantity field (`hem_ui_quantity`) has no way to report to the app's notices. The plan is for it to flash the field and log "Kept within 1 mm to 2 m". |
| 10 | Suitability for the tasks | Time to first simulation is two actions from the start screen, but nothing measures it in seconds. | Open: the moderated sessions above will time it. |
| 11 | Controllability | Every edit is one undo step, runs pause with Space, and Esc leaves every menu, sheet and replay. | No finding |
| 12 | Learnability | The command palette, the shortcut list (F1), the tour and the welcome screen cover every command. | No finding |

Accessibility findings (keyboard, focus, target size, zoom, screen readers) are kept with the
accessibility checks.

## Colour

HEM's colours follow the house design system, the Harc Design System
([Harc Design System](docs/standards.md#harc-design)). "Harc Design System" below has every
decision and its contrast checks.

All colours are defined once, in the design-token map `docs/design/harc-tokens.json`, from
which `tools/design_tokens.py` generates `src/app/theme_tokens.h` (included by
`src/app/theme.h`); CI fails if the header drifts from the map. Don't put raw hex values in
panel code. Use the `HEM_COL_*` tokens. A Harc colour with alpha is drawn as its opaque value
on the panel, given in brackets.

### Surfaces

| Token | Hex | Use |
| --- | --- | --- |
| `HEM_COL_BG` | `#0B0B0D` | App background, the gaps between panels |
| `HEM_COL_PANEL` | `#15151A` | Panels drawn solid (Glass Off, Increase Contrast, Reduce Transparency), view windows |
| `HEM_COL_RAISED` | `#1C1C1F` | Solid patches on glass; menus, sheets and dialogs when glass is drawn solid |
| `HEM_COL_HEADER` | `#FFFFFF1A` (`#2D2D31`) | Idle control fill: buttons, combos, segmented track |
| `HEM_COL_HOVER` | `#FFFFFF24` (`#36363A`) | Control hover |
| `HEM_COL_PRESSED` | `#FFFFFF33` (`#444448`) | Pressed control, the highlighted menu item |
| `HEM_COL_FIELD` | `#FFFFFF65` (`#727275`) | Text and value fields: a 3:1 fill, no rim |
| `HEM_COL_SCRIM` | `#0B0B0D` at 67 % | Behind sheets and dialogs |

Nothing has a border: `HEM_COL_BORDER` is retired ("No rims, no borders" below).

### Text

| Token | Hex | Use |
| --- | --- | --- |
| `HEM_COL_TITLE` | `#FFFFFF` (label) | Section titles, values, hovered text, all text on fields and on glass fills |
| `HEM_COL_TEXT` | `#FFFFFFAD` (`#B4B4B5`, label-2) | Body text, idle control labels |
| `HEM_COL_TEXT_DIM` | `#FFFFFF7A` (`#858588`, label-3) | Secondary labels, units, hints: on solid surfaces only |
| `HEM_COL_ON_PRIMARY` | `#000000` | Text and icons on the white primary fill and on selected items |

Text contrast follows WCAG ([WCAG 2.2](docs/standards.md#wcag)) AA. Every text colour is at
least 4.5:1 on every surface it is drawn on, and the map lists which pairs those are
(`allowed_text`): label-3 only on solid surfaces (4.62:1 at the lowest, on the raised
surface), never on a fill or glass, where it would fall to 3.73:1 or less; on a field only
label (4.80:1). CI checks every pair of the map, drawn or not (`unit.contrast`), so a palette
change that breaks one fails the build.

### Semantic

| Token | Hex | Meaning |
| --- | --- | --- |
| `HEM_COL_PRIMARY` | `#FFFFFF` | The primary action, an active toggle, selected items and tabs, ready / complete, INFO log tag |
| `HEM_COL_ACCENT` | `#FFFFFF` | The old accent, now the same as `HEM_COL_PRIMARY` |
| `HEM_COL_WARN` | `#FF9F0A` | Running, warnings, sources, TF/SF box, WARN log tag |
| `HEM_COL_ALERT` | `#FF453A` | Error, numerical instability, FAIL log tag |
| `HEM_COL_DANGER` | `#D70015` | The fill of destructive buttons, with white text |
| `HEM_COL_FOCUS` | `#FFFFFF` at 70 % | The focus ring |

Colour never carries meaning alone: notes say "Error:" or "Warning:", and states have a
word next to their dot. There is no green in the chrome.

Simulation state maps to colour in `state_color()` (`src/app/panels.c`):

| State | Colour |
| --- | --- |
| No scene | text dim |
| Ready / Paused / Complete | primary (white) |
| Running | warn (pulsing dot) |
| Unstable / Error | alert |

### Derived tones

These tones are used inside widgets and plots, never as a surface or for text. They are
tokens too:

| Token | Hex | Where |
| --- | --- | --- |
| `HEM_COL_WELL` | `#0B0B0D` | Recessed wells: viewport card, segmented-control track, plots |
| `HEM_COL_GRID` / `HEM_COL_GRID_2` | `#222222` / `#2F2F2F` | Plot grid lines / axis and zero lines |
| `HEM_COL_TOGGLE_OFF` → `HEM_COL_TOGGLE_OFF_H` | `#727275` → `#8A8A8D` | Switch track when off (idle → hover), slider and progress track: 3.79:1 on the panel |
| `HEM_COL_KNOB_OFF` | `#FFFFFF` | Switch knob when off |
| `HEM_COL_SCROLL` / `_HOVER` / `_DRAG` | `#8E8E91` / `#B4B4B5` / `#B4B4B5` | Scrollbar thumb (idle / hover / drag), menu scroll thumb |
| `HEM_COL_PRIMARY_HOVER` / `_PRESS` | `#EBEBEB` / `#F0F0F0` | The primary fill hovered / pressed |
| `HEM_COL_DANGER_HOVER` / `_PRESS` / `_TEXT` | `#C60013` / `#CA0014` / `#FFFFFF` | Destructive fill hovered / pressed / its label |
| `HEM_COL_PHOTON` | `#EBFFF0` | The newest photons on a detector |
| `HEM_COL_WHITE` / `HEM_COL_BLACK` | `#FFFFFF` / `#000000` | Tint and shade targets |

### Plot traces

Probe and S-parameter ([Kurokawa 1965](docs/standards.md#s-parameters)) traces cycle through these colours, in order (`HEM_TRACE_COLORS` in
`theme.h`): `#5BFF8F` green, `#FFB000` amber, `#7FC8FF` sky blue, `#FF5E9C` pink, `#C9D9CE`
grey, `#9C7BFF` violet. Particle species use the Okabe–Ito palette (Okabe and Ito 2008, "Color
Universal Design"; `HEM_SPECIES_COLORS`): `#56B4E9`, `#E69F00`, `#009E73`, `#F0E442`, `#CC79A7`,
`#D55E00`.

Within each set, every pair stays at least 10 apart in CIEDE2000 (CIE 015:2018) for normal
vision and for protanopia, deuteranopia and tritanopia, simulated with the severity-1.0
matrices of Machado, Oliveira and Fernandes (2009). Traces are also drawn as text in the probe
legend, so each keeps 4.5:1 on the panel. The third trace was cyan `#00D8FF`, which a
tritanope could not tell from the first trace (7.9 apart). The species set was a custom
one whose blue and violet merged for deuteranopes (0.8 apart). `unit.colormap_cvd` checks
the palettes. Each trace and species also has a name in its legend, so colour is never the
only cue.

### Field colormaps

Defined in `shaders/slice.wgsl` and `shaders/volume.wgsl`, with the same ramps on the CPU in
`src/io/slice_image.c` (MCP ([MCP 2026-07-28](docs/standards.md#mcp)) pictures, the colour bar). **Auto** picks Viridis ([viridis (2015), cividis (Nuñez et al. 2018)](docs/standards.md#colormaps)) for magnitudes
(|E|, |H|, densities) and Diverging for signed components.

No formal standard covers colour maps for scientific data. HEM follows the published design
criteria. A sequential map must be perceptually uniform, with even steps in a uniform colour
space and lightness that rises at every step. It must also keep its order for the three
colour-vision deficiencies. Viridis (van der Walt and Smith 2015) and cividis (Nuñez,
Anderton and Renslow 2018, PLOS ONE 13(7): e0199239) were designed to meet these criteria.
Colour differences are judged with CIELAB and CIEDE2000 (CIE 015:2018, Colorimetry, 4th
edition).

| Name | Ramp | Default for |
| --- | --- | --- |
| Viridis ([viridis (2015), cividis (Nuñez et al. 2018)](docs/standards.md#colormaps)) | standard perceptual viridis (dark violet → teal → yellow) | magnitudes |
| Diverging | cyan ← background → amber, symmetric about zero | signed components |
| Cividis | blue → grey → yellow, even for every kind of colour vision | user choice |
| Night vision | background → deep green `#09381C` → accent green → near-white `#EBFFF0` | user choice |

CI checks the maps (`unit.colormap_cvd`) for normal vision, protanopia, deuteranopia and
tritanopia. It checks:

- Viridis and cividis get lighter at every one of 64 steps, over at least 60 units of L*.
- Their largest CIEDE2000 step is at most 2.6 times their smallest for normal vision
  (viridis 1.95, cividis 2.14). Cividis also stays within that bound for all three
  deficiencies.
- The diverging map gets lighter away from zero on both sides, and its two sides stay at
  least 20 apart from a quarter of full scale on.

Night vision, the brand's green ramp, was the default for magnitudes until 2026-12. It is
kept as a choice but is not perceptually uniform: its steps vary 8.4-fold. CI also simulates
the three deficiencies on the gui-smoke screenshots (`tests/gui/cvd_screens.py`), puts the
results in the screenshot artifact (`cvd/`), and fails if two colours of the same meaning set
(semantic, traces, species) come within 10 on screen.

**Smooth field** (Display menu, on by default): the slice texture keeps one texel per cell,
and `shaders/slice_quad.wgsl` interpolates the colours bilinearly between cell centres at
the screen's full resolution (HiDPI included), while material boundaries are drawn as
lines one screen pixel wide exactly on the cell edges, so they stay crisp at any zoom (the
material index travels in the texture's alpha). Off, every cell is a flat block with its
outline drawn into it. The 3D view's slice is always interpolated.
The slice and the timeline recording read the solver's material indices in its packed
layout (docs/numerics.md "Material indices on the GPU"); a recording keeps the plane's
indices unpacked, so recorded and live slices show the same materials.

Linear magnitudes get a 0.6 gamma. The optional log scale maps a fixed dB dynamic range
onto the ramp instead. The colour bar in the corner of the field view is drawn with the same
map (`hem_slice_to_rgba()` in `src/io/slice_image.c`, which matches the shader), so it is
right for all three.

## Shape

| Token | Radius | Use |
| --- | --- | --- |
| `HEM_UI_R0` | 0 px | Full-bleed areas |
| `HEM_UI_R_XS` | 2 px | Legend swatches, small marks, progress bars |
| `HEM_UI_R_THUMB` | 4 px | Thumbnails, small inner shapes |
| `HEM_UI_R_ICON` | 6 px | Icon tiles |
| `HEM_UI_R_SM` | 8 px | Buttons, inputs, combos, segmented controls, selectable rows, tabs |
| `HEM_UI_R_MD` | 8 px | Panels, the viewport card, menus, popups |
| `HEM_UI_R_LG` | 8 px | Sheets and dialogs |
| `HEM_UI_RADIUS_MAX` | 8 px | Hard cap; never exceeded (a user exception to Harc's 12 px) |

The component roles in `theme_roles.h` name the radii that have a job of their own:
`HEM_UI_R_CHIP` (`HEM_UI_R_ICON`, 6 px: cards and chips over the view and plots, tooltips),
`HEM_UI_R_TRACK` (3 px: slider and scroll tracks and thumbs), `HEM_UI_R_INSET` (3 px: the
small chip in a plot's corner), `HEM_UI_R_SCROLL` (1.5 px: a menu's scroll indicator),
`HEM_UI_R_SWATCH` (1 device px: plot legend swatches) and `HEM_UI_R_BACKDROP` (`HEM_UI_R_MD`).

### Corner radii

No component's corner radius is above 8 px at 1x; it scales with the interface size (16 px at
200 %). That covers panels and glass containers, cards, sheets, menus, buttons, fields,
segmented controls, the timeline row, chart backgrounds, tooltips and the slider knob. Only
true circles stay round: status dots and round marks no larger than that. This is a user
exception to Harc's larger radii (`--r-lg` and `--r-xl`, 12 px), of the same kind as Inter
and no rims, recorded in the token map as `hem-kept` (b). It holds at three levels:

- the tokens: every radius token is 8 px or less (`HEM_UI_RADIUS_MAX`, `HEM_UI_R_*`), and
  `hem_theme_radius()` clamps to it;
- the renderer: `hem_ui_convert()` holds every rounded rectangle to 8 px times the window's
  scale and draws a circle larger than that as a square with that radius, and the glass
  layers are held to the same cap, so glass masks and the shapes on them keep matching
  corners (`hem_ui_set_radius_cap`, set per window);
- the lint: `tests/lint/radius_cap.py` (`unit.radius_cap`, and the format job) fails a
  radius token above 8, or a radius written as a number above 8 in `src/app`, and checks the
  renderer and the glass still apply the cap.

The 3D view's navigation gizmo is not a component: its circles are marks the 3D view draws
in its own picture (like its markers), exact at any size, outside the UI renderer and its
cap (see "3D view navigation").

The steps are Harc's. Sliders and scrollbars use 3 px. Toggle tracks, toggle knobs and status
dots are fully round (pills and circles), which is allowed because they are smaller than the
cap. Every value is multiplied by the display scale, and nothing has a border
(`border = 0` throughout `hem_theme_apply()`, checked by `tests/lint/no_rims.py`).

## Typography

Fonts are embedded and baked into one atlas (`src/app/ui_render.c`). The base size is 14 px
times the display scale. The atlas covers Latin-1, Greek, general punctuation and the maths
signs in use (−, ∞, ≤, ≥), so units and symbols are written properly: `Ω`, `±`, `εr`, `μr`,
`σ`.

| Role | Token | Face | Size | Use |
| --- | --- | --- | --- | --- |
| Body | `HEM_TYPE_BASE` | Inter Regular | 14 px | Labels, buttons, tree rows, properties |
| Title | `HEM_TYPE_TITLE` | Inter Medium | 14.7 px (×1.05) | Section titles via `hem_ui_section()` |
| Small | `HEM_TYPE_SMALL` | Inter Regular | 12 px (×0.86) | Dense captions, plot ticks |
| Mono | `HEM_TYPE_MONO` | JetBrains Mono Regular | 12.9 px (×0.92) | Live values, readouts, the log |
| Display | `HEM_TYPE_DISPLAY` | Inter Medium | 24.5 px (×1.75) | Tour captions |
| Lead | `HEM_TYPE_LEAD` | Inter Regular | 17.1 px (×1.22) | Tour caption subtitles |

The sizes are tokens in `theme.h`: the base size in logical pixels, and each role as a
multiple of it. Every size is multiplied by the display scale.

Writing rules:

- **Title case** for section titles and labels ("Display", "Auto range"). Don't use
  all-caps or decorative prefixes.
- **One name per thing**, the same in menus, panels, tooltips, the palette and the docs:

  | Use | Not |
  | --- | --- |
  | Scene panel, Simulation panel | Scene column, Simulation column |
  | Display (how the field is drawn) | Field view |
  | Colour map | Colours |
  | Insert (add something to the scene) | Add, Add item |
  | Point source | Source (when other sources are near) |
  | No issues (the pre-run checks) | Ready (that is the run state) |
  | Edited (unsaved or unapplied changes) | Dirty, modified |
  | Find a command (the palette) | Search, command bar |

- **SI units ([SI Brochure 9th ed.](docs/standards.md#si-units)) with a space and an SI prefix chosen for the value** (`src/io/si_units.c`):
  `1.907 ps`, `30.00 mm`, `10.00 nm`, `500.0 THz`. Live values keep four significant
  digits so their width doesn't jump; labels and rulers drop trailing zeros (`140 mm`,
  ticks `100 nm`). Lengths, times and frequencies are never shown in a fixed unit, so a
  2 µm scene with 10 nm cells reads like a 200 mm one with 1 mm cells. Fields are `V/m`,
  `A/m`; impedances `50 Ω`.
- **Numbers and units follow ISO 80000-1:2022 and the SI Brochure** (9th edition, text
  version 4.01 of 2026). Every value on screen goes through `src/io/si_units.h`:
  - a space between the number and the unit, also before `%` and `°C` (`42 %`, `20 °C`),
    but none before the plane-angle signs (`45°`, `5′`): `hem_unit_space()`;
  - the minus sign U+2212, never a hyphen (`−3.2 dB`); a signed readout shows `+` too
    (`+1.234 mV/m`, `hem_format_si_signed()`);
  - powers of ten as `× 10⁻³`, never `e-3`: a unit that takes a prefix gets one
    (`1.234 mV/m`), and a value whose unit takes none (a count, a density per hertz, a
    relative permittivity ([IEC 80000-6:2022](docs/standards.md#em-quantities))) is written `1.234 × 10¹²` (`hem_format_sci()`, `hem_format_number()`);
  - columns of numbers line up in the mono font with `hem_text_pad_left()`, which counts the
    minus sign as one character.

  CI checks the app's sources for format strings that would bypass these helpers
  (`unit.units_on_screen`: no `%e` or `%g`, no `%d%%`, no hyphen in front of a number, no
  `%+`). Clipboard text, CSV ([RFC 4180](docs/standards.md#csv)) files and the log keep machine-readable numbers and are marked
  `units-lint: ok`.
- **Symbols, not spelled-out names**: `εr`, `μr`, `σ (S/m)`, `±1.200 mV/m`.
- **Plain names in lists**: scene tree rows read `name · Box, copper`, not abbreviations.
- **Short, plain state words**: No scene, Ready, Running, Paused, Complete, Unstable, Error.
- **Status pairs**: a dim label followed by a bright mono value (`Step  1250 / 1500`).

## Spacing and layout

All sizes are in logical pixels and get multiplied by the display scale.

### Design tokens and the visual presentation standards

Visual presentation follows the procedure of ISO 9241-112:2025 (principles for the
presentation of information; the 2025 second edition replaced the 2017 one) and the guidance
of ISO 9241-125:2017 (visual presentation of information). In HEM that means:

- Information is easy to detect, distinguishable, interpretable and concise.
- There are few type sizes, and each role has one face.
- Related items are grouped by space and alignment, not by lines.
- Colour, size and position are consistent, so the same thing always looks the same.

Every colour, radius, size, stroke width, opacity and type size the app draws is a **token
named for its role** (PLAN.md Phase 12c item 3), never a number in the drawing code. The
tokens live in three headers under `src/app/`:

| Header | Holds |
| --- | --- |
| `theme_tokens.h` | generated from the Harc map: the palette and text levels, the radii (`HEM_UI_R_*`), the 4 px spacing scale (`HEM_UI_S1` to `HEM_UI_S10`), glass, shadow, motion and the focus ring |
| `theme.h` | the type sizes (`HEM_TYPE_*`), the layout grid (`HEM_UI_ROW`, `HEM_UI_GAP` and the rest below), the brand sizes and the trace and species colours |
| `theme_roles.h` | the component roles: each sheet's, card's, plot's and bar's sizes, stroke widths (`HEM_UI_STROKE_*`), opacities over data and glass (`HEM_A_*`), the column and log limits, and the data colours of the plots and the 3D view |

A role whose value is a step of a Harc scale is written as that step
(`#define HEM_UI_SHEET_PAD HEM_UI_S6`), so the scale stays the one source and a later density
or touch mode changes the scale, not the code. Gaps, padding and offsets on the 4 px grid use
the spacing scale directly (`S(HEM_UI_S3)`); a size with its own job (a column width, a card
height, a sheet's size, a breakpoint) has a role token. Two small roles cover the fine
geometry the grid can't: `HEM_UI_NUDGE` (2 px) and `HEM_UI_NUDGE_SM` (1 px), the optical
nudges of text and marks and the slack beside measured text, and `HEM_UI_HAIRLINE_PX`, one
device pixel at any scale for grid lines and guides. Icon shapes are drawn in their own unit
box (`draw_icon()`: a point at `0.45f * s` where `s` is the icon's size) and HEM's mark in the
100-unit square of its SVG; those proportions are the shapes themselves, not sizes.

The data colours (the result plots' wells and grids, the flow view's bodies and arrows, the
3D view's objects and axes, viridis, the particles' energy ramp) are tokens too, with the
values they had, so moving them changed no pixel. The result, sound and flow plots still
draw their wells and grids in the HEM 1.7 greens (`HEM_COL_PLOT_WELL`, `HEM_COL_PLOT_GRID`,
`HEM_COL_PLOT_GRID_2`), a shade off the chrome's `HEM_COL_WELL` and `HEM_COL_GRID`; bringing
them together is a visible change, left for its own review.

**The check** (`tests/lint/ui_tokens.py`, `unit.ui_tokens`, and the format job) is a gate with
no baseline. In `src/app/*.c` and the app's headers other than the three token headers, with
comments and strings left out, it fails:

1. a colour as a number: a hex colour, a Nuklear colour made from numbers (`nk_rgb()`,
   `nk_rgba()`, `nk_rgb_f()` and the rest, `(struct nk_color){...}`), `HEM_RGB()` of a number,
   or an opacity as a number in `hem_nk(colour, alpha)` other than 255 (the token as it is) or
   0 (nothing drawn);
2. a size as a number: a number in `S(...)`, or a number times the window's scale
   (`8.0f * s`, `scale * 2`, `(HEM_UI_INSET_Y + 28.0f) * s`), where the scale is
   `app->w->scale`, `g_fs->scale`, a parameter named `scale` or a local set to one of them in
   the same function; a count of a token (`3 * HEM_UI_TOOL_ICON`) is not a size;
3. a radius as a number other than 0 in `nk_fill_rect`, `nk_stroke_rect` and `hem_ui_glass`;
4. a stroke width as a number in a Nuklear or `hem_vec_*` stroke;
5. a type size as a number (the base is `HEM_TYPE_BASE`, each role a `HEM_TYPE_*` multiple);
6. a `#define` in a source file whose value is a float (`300.0f`): a size or a layout fraction
   belongs in `theme_roles.h`.

A line that must keep a number for a reason that is not a design value says why with
`token-lint: ok: <reason>` on it or on the line above (the reason is required): the
comfortable scale's sixteenths, the reach of the glass's shadow and a test's crop are the
only three. `unit.ui_tokens_self_test` feeds the check snippets that must fail and pass, so a
change that blinds it fails too.

### The grid

Everything sits on a **4 px base unit**. The tokens live in `src/app/theme.h`
(`HEM_UI_*`); use them instead of numbers in panel code.

| Token | Size | Use |
| --- | --- | --- |
| `HEM_UI_PAD_X` × `HEM_UI_PAD_Y` | 16 × 12 | Panel padding |
| `HEM_UI_GAP` | 8 | Between widgets, across and down; between panels |
| `HEM_UI_ROW` | 24 | Control rows: buttons, fields, combos, segmented controls, toggles, tree and list rows |
| `HEM_UI_ROW_KV` | 20 | Key–value rows, captions, legend rows |
| `HEM_UI_ROW_TITLE` | 28 | Section titles; the text sits 4 px above the row's bottom |
| `HEM_UI_LABEL_W` | 72 | Label column of label + control rows in the Simulation panel |
| `HEM_UI_INSET` × `HEM_UI_INSET_Y` | 16 × 12 | Viewport overlays from the viewport's edges |
| `HEM_UI_BAR_H` | 44 | Top bar |
| `HEM_UI_MENU_ROW` | 28 | Menu items |
| `HEM_UI_ICON_GAP` | 8 | Icon to text, dot to text |

Alignment rules:

- **One left edge per panel.** Titles, labels, tree text and controls start at the panel
  padding. Rows that have a label column (Field view, property editors) start all their
  controls at the same x: 72 px in the Simulation panel, 40 % of the width in the Scene
  panel's property editors.
- **Numbers align right**, in the mono font, on the panel's right padding.
- **One baseline per row.** A label and a value in different fonts (Inter and JetBrains
  Mono) are drawn with their bottoms on the same line (`hem_ui_kv()`,
  `hem_ui_text_bottom()`), not each centred on its own height.
- **One height per row.** Everything in a row has the row's height: no 20 px toggle next
  to a 24 px combo.
- **Text never overflows.** A label that doesn't fit ends in an ellipsis and shows the
  whole text in a tooltip (`hem_ui_label_fit()`); scene names, tree rows, file names and
  key–value values all do this.
- **Overlays share edges.** The view tabs and the top of the 3D view's
  navigation gizmo share the top row (12 px down, 28 px high); the colour bar and the timeline share the bottom inset. The slice is laid out between these two bands (`compute_layout()`), so at
  zoom 1 nothing covers it.

```text
┌─ top bar (44): mark · HEM · File … Help · state · Edited · step … clock ─┐
└──────────────────────────────────────────────────────────────────┘
┌─ Scene (300) ─┐ ┌──────────── viewport ───────────┐ ┌─ Simulation (360) ─┐
│ Scene tree    │ │  rounded dot-grid card           │ │ Run · Step · Reset │
│ Properties    │ │  field slice + overlays          │ │ Grid ▾ · Display ▾ │
│               │ │                                  │ │ Probes (plot)      │
└───────────────┘ └──────────────────────────────────┘ └────────────────────┘
┌───────────────────────────── Log (132) ──────────────────────────┐
└──────────────────────────────────────────────────────────────────┘
```

This is today's layout. The approved direction keeps the floating panels but changes what is
in them: the left panel becomes tabs (Project, Tools, Library, and Tasks with project
management), the right panel the one inspector, the bottom one timeline, and nothing but the
navigation, the selection pill and the corner label over the view ("One tool, not a bundle").

- **Floating panels:** each panel floats on `HEM_COL_BG` with an **8 px gap** on every side
  (`compute_layout()` in `src/app/main_app.c`). The left column stacks **Scene** (the tree)
  over **Properties**, the right column **Simulation** (run, checks, then the foldable
  **Grid** and **Display** sections) over **Probes**; each is its own window and scrolls on
  its own. The left side is the scene (what is simulated), the right side the run (how it
  goes and how it is shown).
- **Foldable sections:** a section title with a chevron at the right (up: open, down:
  folded) folds what is under it; the title folds it too. Folded sections are kept in
  `prefs.txt`. Used for the Simulation panel's Grid and Display.
- **Resizing:** every gap between panels is a splitter: drag it to resize the panels on
  either side (the pointer shows a resize cursor over it), double-click it to put them back
  to the default size. Limits keep everything usable: the left column 220 to 640 px
  (default 300), the right 260 to 720 (default 360), the log from 64 px to what leaves the
  body 240 (default 132), stacked panels at least 96 px each, and the viewport at least
  480 px: when the window shrinks, open columns give way in proportion down to their
  smallest width, and grow back to the saved widths when it grows. Sizes are in logical
  pixels, so they mean the same at any display scale, and are saved in `prefs.txt` with
  the panel states.
- **Collapsing and hiding:** the Scene and Simulation titles and the log's title have a
  quiet chevron button (24 px) at the right that collapses the column to a 36 px strip (or
  the log to a 36 px row with its latest line); the strip's chevron opens it again. View >
  Scene panel, Simulation panel and Log (Cmd/Ctrl+1, 2, 3) hide or show them; the
  viewport takes the room.
- **Focus on the working area** (View menu, Cmd/Ctrl+Shift+F, or the maximise button at the
  right end of the timeline bar, after **Live**) hides every panel but the top bar; the same again brings back the
  layout as it was (and opens the panels when every one was hidden before, so leaving the
  mode always shows them). It lasts for the session: `prefs.txt`, whenever it is saved in
  the mode, keeps the panels' states from before it, never the hidden ones. Showing or
  hiding a panel by hand, Reset layout or opening a project ends the mode where it is. **Full screen** (View menu, F11, Ctrl+Cmd+F
  on macOS, MCP `layout` `fullscreen`) puts the window on the whole monitor and back. On
  macOS it is the system's own full screen, the same as the window's green button: the
  window moves to a Space of its own with the system's animation and the display keeps its
  mode ([platform HIG](docs/standards.md#platform-hig), going full screen); the View menu's
  tick follows the window's state, also when the green button changed it. Elsewhere the
  window takes the monitor it is on at that monitor's current video mode, so no mode change
  happens. (Until 1.13.0 macOS used the monitor mode too: it switched the display's video
  mode, a reconfiguration of the displays that stalled the app for seconds, long enough to
  look hung, and left a Retina display at a 1x mode.) `gui.fullscreen_slice`, `_3d` enter
  and leave it three times, the last time in focus mode, and fail if a change does not come
  within 10 s or frames stop. View > Reset layout restores
  every size and state.
- **Display scale:** every size is multiplied by the display scale: the framebuffer to
  window ratio on macOS (Retina), the monitor content scale on Windows and X11 (where the
  window grows with it, `GLFW_SCALE_TO_MONITOR`), rounded to quarter steps. Moving the window
  to a display with another scale re-bakes the fonts and restyles on the next frame.
  `hem --scale F` forces a scale (the CI smoke tests check 1.5).
- **Smallest window:** 1024 × 640 logical pixels.
- **Narrow windows:** see Resizing above: the viewport keeps at least 480 px.
- **Top bar:** the mark (20 px), **HEM** and the menu titles (not on macOS, where the menus
  are in the system menu bar and the columns after **HEM** move left), then the state, an
  **Edited** tag (warning colour) while the scene has unsaved or unapplied changes (its
  tooltip says which and the key that deals with it; its 64 px column is always kept so
  nothing moves when it appears) and the step, always; time, speed and memory while they fit (memory drops out first); an **Agent on**
  tag while the link runs (click it for the link card); the GPU name in what is left (or
  nothing under 80 px); the UTC clock on the right. Every column is as wide as the widest
  value it can show and is followed by the same 24 px gap, so nothing shifts as numbers
  change.
- **Tooltips** have 8 × 4 px padding.
- **Scrollbars** are 6 px wide, have no arrow buttons and a transparent track.
- **Everything that can outgrow its area scrolls** instead of being cut off: the Scene tree,
  Properties, Simulation and Probes panels, the log, the welcome screen's body, the agent
  card (no taller than the viewport below the tabs), the keyboard shortcuts list, and menus
  and submenus taller than the window (the wheel scrolls them, a thin thumb shows where you
  are, and keyboard use keeps the highlighted item in view). The wheel or two fingers scroll
  what is under the pointer, and a trackpad scrolls lists and menus by the distance the
  fingers moved. Over the viewport scrolling navigates (see **Trackpad and mouse** under
  Keyboard), and panels drawn over the viewport (the agent card) take it first.
- **Plots** shrink before anything else is clipped (minimum height 64 px). The probe legend
  reserves 30 px per row plus 72 px. At most six probes are plotted; a dim line under the
  legend says how many more there are.
- **Viewport overlays** keep clear of the view tabs at the top left, in every view: the
  slice's plane, field, range and zoom are its corner label at the bottom left, above the
  timeline, as the 3D view's view and projection are ("One tool, not a bundle", rule B); the
  top-right corner stays free, and in 3D holds the navigation gizmo and its column (see
  "3D view navigation"); the agent card opens under the tabs' row at the right. The
  accessibility walk fails if a control's rectangle runs out of its own area (header,
  columns, log, the 3D view's column, timeline, view) or into another
  (`a11y_check_regions`; `gui.a11y_3d_*` at narrow windows and 75 % to 200 %).
  The slice's vertical length ("Y ^ 140 mm", at its top left) moves below the header's two
  lines when the slice reaches up beside them. The pointer readout goes below right of the
  pointer, else below left, above right or above left: the first place wholly inside the
  view that covers none of the view's labels (the axis lengths, the header, the colour
  bar and the marker names).

## Harc Design System

**Status: adopted.** The colours, text levels, radii, spacing tokens, focus ring, glass, drop
shadow, components and motion below are what the app draws with: `src/app/theme_tokens.h` is
generated from the map, and `src/app/glass.c` with `shaders/glass.wgsl` draws the glass. HEM adopts its company's house design system, the Harc Design System
([Harc Design System](docs/standards.md#harc-design)), read at commit
`1474c8fc7565ef9cb58cc512c746a5d469a8572a` and rechecked at `ff7cc872675a81abb176c90931fd721e74261a02`
on 2026-12-14 (the tokens did not change). The machine-readable map is
`docs/design/harc-tokens.json` ([JSON](docs/standards.md#json)). It holds every Harc token HEM
uses, the HEM token it becomes, the current and new values, the decision and its reason, the
standard behind it, and every contrast check with its result. `tools/design_tokens.py` generates the
theme header (`src/app/theme_tokens.h`) and the pairs `unit.contrast` checks
(`tests/unit/theme_pairs.h`) from the map and recomputes every number in it; CI fails if
either drifts.

Contrast is the [WCAG 2.2](docs/standards.md#wcag) relative-luminance ratio. HEM draws a Harc
colour with alpha as its opaque value on the panel (`#FFFFFFAD` is drawn `#B4B4B5`), in 8-bit
sRGB as the frame buffer holds it, and every ratio below is for the value actually drawn. Only
the focus ring, the scrim and the fills on glass keep their alpha. A glass surface is the
white fill over the black tint over the backdrop.

### The rule: Harc first, standards above Harc

Harc is the primary choice. Wherever Harc's value or pattern passes every standard HEM
follows, HEM takes it, even where HEM's current value also passes. Where Harc and a standard
conflict, the standard wins; no compromise with a standard is accepted. A HEM value stays only
where:

- **(a)** Harc's value breaks a standard. The map names the criterion and the measured
  number.
- **(b)** The user made an exception: HEM's embedded Inter and JetBrains Mono at the 14 px
  base, HEM's control sizes and row heights (24 / 20 / 28 px), and no rim or border anywhere.
- **(c)** Harc has nothing to take: plot internals and data colours.

Each token in the map carries a `decision`:

| Decision | Meaning |
| --- | --- |
| `harc` | Harc's value or pattern as it is |
| `harc-adjusted` | Harc's look, with a value or its use changed to pass a standard or an approved point; the reason gives the criterion and the numbers |
| `hem-kept` | HEM's value stays, for reason (a), (b) or (c) |
| `retired` | The token goes |

A new token or component starts from Harc, and leaving Harc needs reason (a), (b) or (c)
written in the map.

### The approved design

| # | Rule | Standard behind it |
| --- | --- | --- |
| 1 | Monochrome chrome. The primary button, active tabs, on switches and selected items are white `#FFFFFF` with black text. One primary per view. | [ISO 9241-112:2025](docs/standards.md#iso-9241-112) (discriminability) |
| 2 | Harc's neutrals: canvas `#0B0B0D`, surface `#15151A`, surface-2 `#1C1C1F`. Hover and pressed are Harc's lens fills (10, 14 and 20 % white). | Harc first |
| 3 | Harc's text levels: label `#FFFFFF`, label-2 `#FFFFFFAD`, label-3 `#FFFFFF7A`. label-3 sits only on solid surfaces, never on glass or a fill. | WCAG 2.2 1.4.3 |
| 4 | Selection is never shown by colour alone: a fill, a weight or indicator change, or a check mark. Selected-state indicators keep 3:1 or more. | WCAG 2.2 1.4.1, 1.4.11 |
| 5 | Focus ring: 3 px, 70 % white, 2 px outside the control. | WCAG 2.2 2.4.7, 2.4.13 |
| 6 | Red-filled buttons (`#D70015`, white text, 5.38:1) for destructive actions only. | WCAG 2.2 1.4.3; [ISO 9241-110:2020](docs/standards.md#iso-9241-110) (error tolerance) |
| 7 | Status colours are red `#FF453A` (error) and orange `#FF9F0A` (warning) only, always with an icon and words. No green in the chrome: OK is a white check mark. The colour-vision gate stays. | WCAG 2.2 1.4.1; CIEDE2000 10 or more (CIE 015:2018) |
| 8 | Glass on containers only (menus, sheets, popovers, panels over the viewport) under rules (a) to (e) below. | WCAG 2.2 1.4.3; [EN 301 549 V4.1.1](docs/standards.md#en-301-549) clause 11.7; [ISO 9241-171:2025](docs/standards.md#iso-9241-171) |
| 9 | No rim, border, edge, outline, inner highlight or stroke on glass, switches or any control. The off switch track is a solid fill. | WCAG 2.2 1.4.11, met by fill contrast |
| 10 | Radii: controls 6 → 8 px; panels, menus and dialogs stay 8 px (the user's 8 px cap replaces Harc's 12 px). | User exception |
| 11 | Drop shadows on floating layers only (menus, sheets, popovers, tooltips, notices). The panels over the view, plots and the 3D view stay flat. | ISO 9241-112:2025 |
| 12 | Motion: 0.28 s on the spring cubic-bezier(.32,.72,0,1); none under Reduce Motion. | WCAG 2.2 2.3.3; ISO 9241-171:2025 |
| 13 | Harc's 4 px spacing grid (`--s-1` to `--s-10`, 4 to 40 px) with no visible size change. | ISO 9241-112:2025 |
| 14 | Inter at the current 14 px base; Harc's 17 px type scale is not adopted. | User exception (b) |
| 15 | HEM's control sizes and row heights stay; Harc's switch shape is drawn at HEM's row height. | WCAG 2.2 2.5.8 (met at 24 px) |
| 16 | Data colours (colour maps, plot series, colour bars) are untouched. | CIE 015:2018; [Machado et al. 2009](docs/standards.md#cvd-simulation) |
| 17 | No refraction over moving or live data. | ISO 9241-112:2025 (freedom from distraction) |
| 18 | Links are white and underlined, not blue. | WCAG 2.2 1.4.1 |

### No rims, no borders

Nothing in HEM has a rim, border, edge, outline, inner highlight or stroke: not glass (menus,
sheets, popovers, panels over the viewport), not switches, not any control. Harc's
`--rim-edge` and `--rim-edge-active` are not adopted. A surface separates from what is behind
it by tint, blur, fill and, on floating layers, the drop shadow only. Where WCAG 2.2 1.4.11
needs a 3:1 boundary (a text field, a switch track, a slider track), the boundary is a solid
fill with 3:1 contrast against its surface, never a line. Harc's own UX audit (finding F1)
measures its control edges at 1.2 to 1.4:1; HEM answers it with the fill, not an edge.
`HEM_COL_BORDER` is retired, with its three uses (the menu outline, the colour-bar frame and
the particle legend frame); the menu separators and the About sheet's rule became space.
`tests/lint/no_rims.py` (`unit.no_rims`, and the format job) fails a change that adopts a
rim, border, edge or stroke token, gives a Nuklear style a border, or draws an outline or a
rule in a function that draws glass, a floating layer or a switch. The map's own check
(`unit.design_tokens`) also refuses a map that adopts such a token.

### Tokens, old and new

The map gives each Harc colour with alpha its drawn value (in brackets): the colour on the
panel. Sizes are logical px.

| HEM token | Now | New (drawn) | Harc token | Decision |
| --- | --- | --- | --- | --- |
| `HEM_COL_BG` | `#090B0A` | `#0B0B0D` | `--bg` | harc |
| `HEM_COL_PANEL` | `#111514` | `#15151A` | `--surface` | harc |
| `HEM_COL_RAISED` | new | `#1C1C1F` | `--surface-2` | harc |
| `HEM_COL_WELL` | `#0C0F0E` | `#0B0B0D` | `--bg` | harc |
| `HEM_COL_SCRIM` | `#0B0B0DAA` | `#0B0B0DAA` (alpha) | none | hem-kept |
| `HEM_COL_BORDER` | `#1F2623` | retired | none | retired |
| `HEM_COL_HEADER` | `#161B19` | `#FFFFFF1A` (`#2D2D31`) | `--lens-fill` | harc |
| `HEM_COL_HOVER` | `#1D2421` | `#FFFFFF24` (`#36363A`) | `--lens-fill-strong` | harc |
| `HEM_COL_PRESSED` | `#262E2A` | `#FFFFFF33` (`#444448`) | `--lens-fill-press` | harc |
| `HEM_COL_GLASS_HOVER` | new | `#FFFFFF24` (alpha) | `--lens-fill-strong` | harc |
| `HEM_COL_GLASS_PRESSED` | new | `#FFFFFF33` (alpha) | `--lens-fill-press` | harc |
| `HEM_COL_FIELD` | `#161B19` | `#FFFFFF65` (`#727275`) | `--lens-fill` | harc-adjusted |
| `HEM_COL_TOGGLE_OFF` | `#5C6862` | `#FFFFFF65` (`#727275`) | `--lens-fill-strong` | harc-adjusted |
| `HEM_COL_TOGGLE_OFF_H` | `#6A7770` | `#FFFFFF80` (`#8A8A8D`) | none | harc-adjusted |
| `HEM_COL_KNOB_OFF` | `#C9D2CD` | `#FFFFFF` | switch knob | harc |
| `HEM_COL_SCROLL` | `#2A322E` | `#FFFFFF84` (`#8E8E91`) | scroll thumb | harc-adjusted |
| `HEM_COL_SCROLL_HOVER` | `#37413C` | `#FFFFFFAD` (`#B4B4B5`) | none | harc-adjusted |
| `HEM_COL_SCROLL_DRAG` | `#45514B` | `#FFFFFFAD` (`#B4B4B5`) | none | harc-adjusted |
| `HEM_COL_TITLE` | `#E7EEEA` | `#FFFFFF` | `--label` | harc |
| `HEM_COL_TEXT` | `#B9C6BF` | `#FFFFFFAD` (`#B4B4B5`) | `--label-2` | harc |
| `HEM_COL_TEXT_DIM` | `#8B9791` | `#FFFFFF7A` (`#858588`) | `--label-3` | harc |
| `HEM_COL_LINK` | new | `#FFFFFF` | `--label` | harc-adjusted |
| `HEM_COL_PRIMARY` | new | `#FFFFFF` | `--tint` | harc |
| `HEM_COL_PRIMARY_HOVER` | new | `#EBEBEB` | `--tint at brightness(.92)` | harc |
| `HEM_COL_PRIMARY_PRESS` | new | `#F0F0F0` | `--tint at brightness(.94)` | harc |
| `HEM_COL_ON_PRIMARY` | new | `#000000` | `--on-tint` | harc |
| `HEM_COL_ACCENT` | `#5BFF8F` | `#FFFFFF` | `--tint` | harc-adjusted |
| `HEM_COL_WARN` | `#FFB000` | `#FF9F0A` | `--orange` | harc-adjusted |
| `HEM_COL_ALERT` | `#FF5D54` | `#FF453A` | `--red` | harc |
| `HEM_COL_DANGER` | new | `#D70015` | `--red-fill` | harc |
| `HEM_COL_DANGER_HOVER` | `#3A1A18` | `#C60013` | `--red-fill at brightness(.92)` | harc |
| `HEM_COL_DANGER_PRESS` | `#4A1F1C` | `#CA0014` | `--red-fill at brightness(.94)` | harc |
| `HEM_COL_DANGER_TEXT` | `#FF7A70` | `#FFFFFF` | `--label` | harc |
| `HEM_COL_FOCUS` | `#5BFF8F` | `#FFFFFFB3` (alpha) | focus ring | harc |
| `HEM_COL_SHADOW` | new | `#000000` | `--lens-shadow` | harc |
| `HEM_COL_GRID` | `#1C2420` | `#222222` | none | hem-kept |
| `HEM_COL_GRID_2` | `#27312C` | `#2F2F2F` | none | hem-kept |
| `HEM_COL_PHOTON` | `#EBFFF0` | `#EBFFF0` | none | hem-kept |
| `HEM_COL_WHITE` | `#FFFFFF` | `#FFFFFF` | none | hem-kept |
| `HEM_COL_BLACK` | `#000000` | `#000000` | none | hem-kept |
| `HEM_UI_RADIUS_MAX` | 12 | 8 px | `--r-lg` | hem-kept (b): the user's 8 px cap |
| `HEM_UI_R0` | 0 | 0 px | none | hem-kept |
| `HEM_UI_R_XS` | new | 2 px | `--r-xs` | harc |
| `HEM_UI_R_THUMB` | new | 4 px | `--r-sm` | harc |
| `HEM_UI_R_ICON` | new | 6 px | `--r-md` | harc |
| `HEM_UI_R_SM` | 6 | 8 px | `--r-btn-sm` | harc |
| `HEM_UI_R_MD` | 8 | 8 px | `--r-lg` | hem-kept (b): the user's 8 px cap |
| `HEM_UI_R_LG` | 8 | 8 px | `--r-xl` | hem-kept (b): the user's 8 px cap |
| `HEM_UI_R_FLOOR` | new | 2 px | `--r-floor` | harc |
| `HEM_UI_S1` | 4 | 4 px | `--s-1` | harc |
| `HEM_UI_S2` | 8 | 8 px | `--s-2` | harc |
| `HEM_UI_S3` | 12 | 12 px | `--s-3` | harc |
| `HEM_UI_S4` | 16 | 16 px | `--s-4` | harc |
| `HEM_UI_S5` | new | 20 px | `--s-5` | harc |
| `HEM_UI_S6` | new | 24 px | `--s-6` | harc |
| `HEM_UI_S8` | new | 32 px | `--s-8` | harc |
| `HEM_UI_S10` | new | 40 px | `--s-10` | harc |
| `HEM_UI_GLASS_TINT` | new | 0.82 alpha | `--page-tint` | harc-adjusted |
| `HEM_UI_GLASS_FILL` | new | 0.1 alpha | `--lens-fill` | harc |
| `HEM_UI_GLASS_BLUR_LIVE` | new | 28 px | `--page-blur` | harc |
| `HEM_UI_GLASS_BLUR_STATIC` | new | 12 px | `--overlay-blur` | harc |
| `HEM_UI_GLASS_BEND_W` | new | 12 px | the lens bend | harc |
| `HEM_UI_GLASS_BEND_PX` | new | 6 px | the lens bend | harc |
| `HEM_UI_SHADOW_1` | new | 0, 14, 34, -10, 0.7 shadow | `--lens-shadow` | harc |
| `HEM_UI_SHADOW_2` | new | 0, 2, 6, 0, 0.3 shadow | `--lens-shadow` | harc |
| `HEM_UI_DUR` | new | 0.28 s | `--dur` | harc |
| `HEM_UI_DUR_FAST` | new | 0.12 s | slider | harc |
| `HEM_UI_EASE_SPRING` | new | 0.32, 0.72, 0.0, 1.0 bezier | `--ease-spring` | harc |
| `HEM_UI_FOCUS_W` | 2 | 3 px | focus ring | harc |
| `HEM_UI_FOCUS_OFFSET` | 2 | 2 px | focus ring | harc |
| `HEM_UI_SWITCH_W` | 28 | 28 px | none | hem-kept |
| `HEM_UI_SWITCH_H` | 16 | 16 px | none | hem-kept |

### What stays HEM's

- **Type.** Inter Regular and Medium for text and JetBrains Mono for numbers stay embedded
  (b): Harc's `system-ui` resolves to San Francisco, which can't be bundled. Harc's weight
  600 maps to Inter Medium. The type sizes (`HEM_TYPE_*`, 14 px base) stay (b); Harc's 17 px
  body and its type scale are not adopted.
- **Form factor.** Rows of 24, 20 and 28 px, the 72 px label column, the 44 px top bar, the
  28 px menu rows and the panel layout stay (b). Harc's 44, 52 and 34 px tap sizes are not
  adopted; HEM already meets 2.5.8 Target size (minimum) at 24 px. The switch stays 28 × 16 px
  and the slider thumb fits the 24 px row. Harc's 0.96 press scale is left out with them:
  controls keep their size, and a press shows through the fill or brightness step.
- **Data colours.** The trace colours, the Okabe–Ito species colours and every colour map
  stay (c). Harc has no data palette, and these are tested for colour-vision deficiency
  ([Machado et al. 2009](docs/standards.md#cvd-simulation)). The traces keep 4.5:1 or more
  as legend text on the new panel (lowest 5.80:1, violet).

`not_adopted` in the map lists every Harc token HEM leaves out, each with its reason.

### Glass

Glass goes on containers only: menus and submenus, context menus, sheets and dialogs,
popovers (combo lists, tooltips, notices) and the panels over the viewport (the view tabs,
the 3D view's navigation column and its Volume popover, tour captions; not the navigation
gizmo, which is drawn bare on the view) and the panels that float over the view (below). A glass
surface has four layers, from the back:

1. the backdrop, blurred (and bent just inside the edge, where the bend is allowed);
2. the tint: black, from 60 % (`HEM_UI_GLASS_TINT_MIN`, Harc's floating-layer tint) to 82 %
   (`HEM_UI_GLASS_TINT`, Harc's page tint), following the backdrop (below);
3. the fill: white at 10 % (`HEM_UI_GLASS_FILL`);
4. the content.

| Setting | Tint | Blur | Bend | Where |
| --- | --- | --- | --- | --- |
| Live | 60 to 82 % | 28 px (Harc's page setting) | no | any container that overlaps the live field view or 3D view |
| Static | 60 to 82 % | 12 px (Harc's floating-layer blur) | yes | containers wholly over static chrome |

**The adaptive tint.** Each frame, after a container's backdrop is blurred, one more pass
reads the blurred backdrop under it at 32 × 32 points and keeps the brightest channel (sRGB),
never a mean, so one bright spot can't break contrast. From it, `tint_for()` in
`shaders/glass.wgsl` (the same sums as `hem_glass_tint_for()` in `src/app/glass_tint.c`) takes
the lightest tint that keeps the glass grey dark enough for label-2 at 4.6:1 (4.5:1 and a
margin for the 8-bit frame buffer), between 60 % and 82 %. Over a dark backdrop that is 60 %,
Harc's floating tint; over a white one it is 80.7 %. A container that needs more tint gets it
at once; one that can do with less eases toward it over about 150 ms (at once under Reduce
Motion), so the text never drops under 4.5:1. `unit.contrast` proves the tint over every grey
backdrop from black to white (a coloured backdrop whose brightest channel is the same is
darker). Harc's lens setting (60 %, 6 px) isn't used. CI
takes screenshots of glass over the bright running field (`smoke_glass_field`), over the 3D
view (`smoke_glass_3d`), over dark chrome (`smoke_glass_dark`), and of the 3D view's
navigation column over a PEC plate close up (`smoke_3d_toolbar_zoomed`): the column is one
glass panel.

**Panels over the view.** The view (the slice, the 3D view, the other tabs' backdrop) is drawn
over the whole window (`r_canvas`), and the header (logo, status, clock; on macOS the system
menu bar stays as it is), the left column (Scene, Properties, or its strip), the right column
(Simulation with Grid and Display, Probes, or its strip) and the log (or its bar) float over
it as live glass, like the timeline row: no solid background
for the panel or the groups in it, the adaptive tint under the whole panel, text on glass.
The view keeps a **safe area** (`r_view`), the part the header and the panels leave clear: Fit, the axis
views, the first view and the 3D camera's centre frame on it (a lens shift in
`view_proj`, so the picture still fills the window), the slice is fitted in it, and every
overlay (tabs, toolbar, timeline, colour bar, hint, notices) sits in it. Input over a panel
goes to the panel; anywhere else on the view, the gaps between panels included, it goes to
the view (orbit, pan, zoom, pick). The probe plot keeps its opaque well (`HEM_COL_WELL`)
inside the glass, so its thin traces keep at least 6.27:1 whatever is behind the panel
(`unit.contrast`, `test_glass_panels`, which also proves label-2 on panel glass over grey
backdrops from black to white). Glass Off, Increase Contrast and Reduce Transparency draw every
panel and the header solid again. `smoke_3d_toolbar_zoomed` shows the zoomed 3D view under
the header, the navigation column and the panels. Collapsed columns float as glass strips; in a compact window the columns
close to them as before.

**Cost.** Blurring the panels every frame is the largest glass area HEM draws. Measured the way
`gui.slice_drag` measures a drag (`--drag-slice`: 1600 × 900, the solver on auto speed, so
the frame stays near its budget and the cost shows as solver throughput), glass on against
drawn solid, before and after the panels became glass. CI runs the same four cases
(`gui.glass_cost_*`) and prints them; the numbers are in the pull request.

The five rules:

- **(a) Over the live viewport: the page blur, and bright text only.** Surfaces over the
  live simulation viewport use the page setting's 28 px blur and the adaptive tint. Only label and
  label-2 text sit on glass. Anything dimmer or coloured (label-3, orange, red, a status)
  sits on a small solid `HEM_COL_RAISED` patch, and text on a fill on glass is label. Over a
  pure white backdrop, label is 9.89:1 and label-2 4.78:1; label-3 (2.69:1) and red
  (2.90:1) would fail without the patch. `unit.contrast` checks this worst case.
- **(b) Data is never on glass.** Plots, colour bars, legend swatches and the field stay on
  solid wells (`HEM_COL_WELL`).
- **(c) The OS settings win.** Reduce Transparency or Increase Contrast makes every glass
  surface solid `HEM_COL_RAISED`. Reduce Motion removes the bend and every spring
  ([EN 301 549 V4.1.1](docs/standards.md#en-301-549) clause 11.7, user preferences;
  [ISO 9241-171:2025](docs/standards.md#iso-9241-171)).
- **(d) Glass on containers only.** Controls inside stay flat: fills, no blur, no rim.
  Controls that need a 3:1 boundary (fields, switches, sliders) sit only on solid surfaces
  or in sheets and dialogs, whose scrim bounds the backdrop (see the contrast table).
- **(e) The bend only over a still backdrop.** The refraction bend runs only where
  everything behind the container is static. Over moving data the stronger 28 px blur is
  used and nothing bends, so nothing at the edge of view moves on its own
  ([ISO 9241-112:2025](docs/standards.md#iso-9241-112), freedom from distraction). The bend
  moves backdrop pixels; it draws no line.

The least tint that keeps 4.5:1 over a pure white backdrop (10 % fill on top) is 59.5 % for
label, 80.6 % for label-2 as drawn, 80.2 % for orange, 95.5 % for red and 97.9 % for label-3.
The adaptive tint covers label and label-2 (at most 80.7 %), which is why rule (a) limits the
text.

### How HEM draws glass

A container asks for glass with `hem_ui_glass()` where it would have filled its background.
The UI renderer records where in the frame's draw list each request falls, and the frame is
drawn in segments: everything up to a container, then the frame so far is halved (one to
four times, until the blur's sigma is at most 6 texels), blurred with a separable Gaussian
(`shaders/glass.wgsl`), and drawn inside the container's rounded rectangle with the tint and
fill composed in sRGB, as the contrast checks compose them; then the container's contents.
With glass on screen the frame is drawn into a copy and copied to the window at the end. The
bend moves the backdrop sample inward within 12 px of the edge, more near the edge; it draws
no line.

Each container's passes are drawn only over the texels it reaches (`src/app/glass_region.c`):
the Gaussian's second pass over the texels its rectangle samples (and one more on each side
for the antialiased edge and the sampler), the first pass over those grown by the taps, and
each halving over what the level below it reads. A pass costs its texels on a software
rasterizer (lavapipe on Linux and WARP on Windows, which CI's GUI tests use), and blurring
the whole frame at every level for every container was most of a frame there: a menu or a
sheet over static chrome is blurred at half size with 37 taps a pass. Inside the container
the texels are the same numbers the whole-frame passes gave. `unit.glass_region` blurs random
frames both ways in a model of the shader, with every texel outside the regions not a number,
and fails if a single sample the glass takes differs; on the GPU, `--glass-check` draws the
screenshot's frame again with every pass over the whole frame and fails if one pixel differs
(`gui.smoke`, `gui.smoke_start`, `gui.smoke_settings` and `gui.smoke_glass_*`, on lavapipe in
CI). The check draws the reference with the same groups (below), one container at a time, so
it also covers the shared passes. `--glass-whole` draws the old way for timing: the Linux and Windows build jobs print the
frame rate on their software rasterizer with the regions, with `--glass-whole` and with glass
drawn solid (step "Glass cost on the software rasterizer"). The `gui.glass_cost_*` cases over
the running slice, glass against solid on lavapipe: the glass's share of a frame went from
60.5 ms (137.9 against 77.4 ms) to 21.5 ms (73.8 against 52.3 ms), and over the 3D view from
68.0 ms to 21.8 ms.

**Glass does not sample glass.** The panels of the window's own layer (the scene tree, the
properties, the log, the toolbar and the view's controls) sit side by side, 16 px apart, and
each one's backdrop is what is under the layer: the field, the 3D view or the window's
background, not the glass panel beside it. A floating layer (a menu, a context menu, a sheet,
a dialog, a combo list: the containers with a shadow) still blurs everything under it, panels
and their contents included, so a menu over a panel shows the panel through it. This is how
Apple's materials treat glass beside glass (glass cannot sample other glass, which is why
SwiftUI groups neighbouring glass in one `GlassEffectContainer` with a shared sampling region,
[Apple HIG](docs/standards.md#platform-hig) Materials); before it, the edge of a panel within
the blur's reach of its neighbour (about 100 points over the live view) took a darker,
lifted copy of the neighbour's glass into its backdrop, a band that moved with nothing under
it. Each panel's tint is still measured on its own backdrop, so the contrast rules above hold
as before. It also lets the whole layer share one copy of the frame (below): on an Apple M3
Pro at Retina resolution, the demo scene's frame went from 33 to 37 ms to 17 to 21 ms under
the same load, and with auto speed the run from about 50 to about 100 steps a second
(`hem --perf-run 6`, runs alternating, other GPU load on the machine).

Containers whose blurs can share one copy of the frame are blurred together. A floating
container j joins the one before it when nothing drawn since that one's blur (the containers
and what is drawn on them) falls on the frame pixels j's first halving reads; a panel of the
window's layer joins when nothing drawn since falls under it (`HemGlassRegions.frame`,
checked by `unit.glass_region` with every other pixel not a number), and where two
containers' passes write the same texel they write the same number (the same level, sigma and
taps, or different levels). Then the frame is copied once for the group, and each halving,
each Gaussian pass and the tint measurement is one pass with a draw per container over its
own texels, instead of one pass per container. For the floating layers the picture is the
same to the bit as blurring one container at a time. On a tile-based GPU
every pass loads and stores its whole target, so the split of the frame's pass, not the
blur's texels, was the cost: on an Apple M3 Pro at Retina resolution (3200 × 1800 px), each
split of the frame's pass took about 0.7 ms of GPU time (Metal System Trace), and the demo
scene's eight panels made 65 passes a frame. Grouped by the floating rule alone, the demo
drew six splits, and measured
under the same load (`hem --perf-run 6 --frame-profile-sync`, three runs alternating) the
frame's own GPU work fell from 34.3, 30.7 and 27.2 ms to 21.0, 21.9 and 19.9 ms and the CPU
time to finish its command buffer from 4.5 ms to 3.3 ms; with the panels sharing one copy it
draws one split, about 13 ms of GPU work and 0.85 ms to finish.

The containers that are glass today: menus and submenus, context menus, every sheet (About,
Settings, Shortcuts, the command palette, Open and Save paths, Validation), the "Save
changes?" dialog, combo lists, and the view tabs over the viewport. Tooltips and notices stay
solid for now. While a container is glass, `hem_ui_glass_text()` makes the text helpers keep
rule (a): label-3 steps up to label-2, and a status colour or a coloured mark gets a small
solid `HEM_COL_RAISED` patch. The 3D view's X-ray switch sits on a patch too.

### Desktop sizes

HEM keeps its desktop sizes (Inter at the 14 px base, 24 / 20 / 28 px rows). Every token is in
logical px and is multiplied by the window's scale, which is the display's scale (100 to 300 %)
times the interface size (Settings > Appearance, up to 200 %): radii, spacing, the focus ring,
the solid patches on glass, the blur radius, the bend and the shadow's offsets, blur and
spread. Glass and shadows therefore look the same on a 1x and a Retina display, and the
proportions hold at every size. Menus and submenus open on the side that fits and are cut to
the window, sheets shrink to the window less 16 px a side, and combo lists get shorter (and
scroll) near the bottom edge, so no popover leaves the window. CI takes screenshots of a menu,
Settings > Appearance and About at the smallest window (1024 × 640), at 1920 × 1080 at 1x and at
2x (`gui.smoke_menu_*`, `gui.smoke_settings_*`, `gui.smoke_about_*`) and of Settings at 200 %
text (`gui.smoke_settings_200`), and walks every sheet with the keyboard checking for clipped,
hidden or overlapping controls at each of those sizes and at 200 % text in the smallest
window the layout supports, 1024 × 640 logical px (`gui.a11y_small`, `gui.a11y_fhd`, `gui.a11y_fhd2x`, `gui.a11y_small_200`; WCAG 2.2
1.4.4 and 1.4.10).

### Interface size

**100 % is the platform's size.** HEM's default is the system's own content scale, as each
platform sizes its apps ([Apple HIG, Fluent 2, GNOME HIG](docs/standards.md#platform-hig)): on a Mac the
backing scale, on Windows and Linux the display scale. It is exactly the size of HEM 1.8. That
size may be under the 16 minutes of arc ISO 9241-303
([ISO 9241-303:2011](docs/standards.md#iso-9241-303) character height, clause 5.5.4) gives for
a 600 mm viewing distance (see the table and the note below); the interface size makes it
larger.

**The interface size** (Settings > Appearance, View > Interface size) is a slider from 75 %
to 200 % of the system's scale in 5 % steps, with its value shown; 200 % is what WCAG 2.2
1.4.4 asks text to reach. Cmd/Ctrl+= and Cmd/Ctrl+- move it 5 %, Cmd/Ctrl+0 goes back to
100 %. While the slider is dragged the layout follows at once; the fonts and the brand images
are baked again when the pointer is released, or after 0.25 s without a change, never every
frame. A sheet is modal and always takes the input: Nuklear marks a window read-only
when another window was above it as it began (the size's notice comes up after the sheet), so
the sheet clears that mark every frame, and `gui.size_slider` drags the slider, lets go, uses
the Glass menu, drags it back and presses Cmd/Ctrl + and - with the sheet open (they work
there too), failing if any of it does nothing. The test is self-contained: it opens the sheet
itself, runs on the default settings without reading or writing the saved ones, and exits
non-zero on a problem; `gui.size_slider_welcome` runs it over the welcome screen from 85 %. Nuklear's command buffer holds rectangles, lines, text and glass in whole device
pixels, so edges stay crisp at any fractional scale. The size is saved in the prefs, is a
named slider in the accessibility tree, and the MCP `app_control` view action reads and sets
it (`interface_size`, a number from 75 to 200, rounded to its 5 % step).

**Comfortable for this screen** (a switch under the slider, off by default) first fine-tunes
the system's scale from the monitor's physical size (`src/app/ui_scale.c`:
`glfwGetMonitorPhysicalSize`, its video mode and the content scale give the density) so the
body text's capital height subtends about 21 minutes of arc at 600 mm, within -20 % and
+25 %, never under 16 minutes; the slider then applies on top. Where the monitor reports no
size, or one that can't be right (0 mm, under 50 or over 600 ppi, pixels that aren't square:
a projector or EDID junk), it keeps the system's scale and the log says so. In this mode only,
a 24 px row is also held at the physical size of 24 CSS reference pixels (0.0213° each) at
600 mm or more. Without it, a chosen size is the system's scale times the percentage and
nothing else: WCAG 2.2 2.5.8's 24 CSS px target is met at the system's scale, because a CSS
pixel is the system's logical pixel, and HEM's controls are 24 logical px at 100 %.
The density is of the pixels HEM draws: on macOS the mode in points times the scale, which
under a "More Space" setting is a backing store larger than the panel that the system scales
down (a 14 in MacBook Pro: 254 px per inch at its default, 304 at "More Space").
The scale is worked out again every frame from the monitor under the window's centre, so a
window moved to another display follows it.

The capital height is measured on the font as HEM draws it. Nuklear sizes a font with
stb_truetype's `ScaleForPixelHeight`, so the 14 px base is ascender to descender (Inter 4.1:
hhea 1984 + 494 = 2478 units), and the capital (OS/2 `sCapHeight` 1490) is 0.6013 of it:
8.42 px at the 14 px base:

| Monitor | Density | At 100 % | Comfortable | Capital when comfortable |
| --- | --- | --- | --- | --- |
| 24 in, 1920 × 1080 at 1x | 91.8 ppi | 13.3 minutes of arc | ×1.25 (the bound) | 16.7 minutes of arc |
| 27 in, 2560 × 1440 at 1x | 108.9 ppi | 11.2 minutes of arc | ×1.44 (the 16-minute floor) | 16.2 minutes of arc |
| 13 in laptop, 2560 × 1600 at 2x | 227.4 ppi | 10.8 minutes of arc | ×1.31 (the work area) | 14.1 minutes of arc |
| 32 in, 3840 × 2160 at 1.5x | 137.8 ppi | 13.3 minutes of arc | ×1.25 (the bound) | 16.7 minutes of arc |
| 32 in, 3840 × 2160 at 2x | 137.8 ppi | 17.8 minutes of arc | ×1.19 | 21.1 minutes of arc |

`unit.ui_scale` prints these for each run.

One limit sits above the floors: the layout is proven down to 960 × 540 logical px
(`gui.a11y_size`), so a scale that would leave the monitor's work area smaller than that is
held at the largest that doesn't, and the slider ends at the largest 5 % step that fits, shows
the size in effect and says why ("155 %, the largest that fits this screen"), as do the
notice and the log; the state's `view.display_size.capped` says so too. On a 13 in laptop at 2x that is ×1.31 whether comfortable or 200 %
is asked for. Its capital is then 14.1
minutes of arc at 600 mm, under the 16-minute floor; at the 500 mm a laptop is usually seen
from it is 17.0. The screen is too small for both the floor at 600 mm and the layout, and the
layout wins, so nothing is cut off.

Note: the arcminute values are the ones HEM was asked to meet; the text of ISO 9241-303 is
not freely available, and the clause number and the 16 / 20-22 minute values have not been
checked against it here. They drive only the comfortable mode.

The layout follows the window's width in logical px, with 40 px of hysteresis at each
breakpoint (`hem_layout_class`): **compact** under 1200 closes the open left column (the right one too when the view would fall under 480 px beside it, and, under 720 px tall, the log) to their
strips (drawers), so the view keeps its room, and opens them again when the window widens;
**regular** is the layout described above; **wide** from 2200 puts Simulation beside Probes
at full height, so plots get the room rather than everything growing. Settings > Appearance and
View > Interface size choose the size; the MCP `app_control` view action reads and sets it
(`interface_size`, `interface_size_comfortable`; the state's `view.display_size` explains it).

CI simulates monitors with `HEM_SCREEN=WxH:MMWxMMH:SCALE`: a 13 in laptop (2560 × 1600 at
2x), 24 in (1920 × 1080 at 1x), 27 in (2560 × 1440 at 1x) and 32 in (3840 × 2160 at 1.5x and
2x) displays, each with a screenshot at 100 % (`gui.smoke_screen_*`), one comfortable
(`gui.smoke_screen_*_comfortable`) and the keyboard walk at 200 % (`gui.a11y_size_*`);
`unit.ui_scale` tests 100 % against the system's scale, the 5 % steps, the density, the
comfortable mode's bounds, the fallbacks, the floors, the cap and the hysteresis.

### Drop shadow

Floating layers (menus, context menus, sheets, dialogs, popovers, tooltips, notices) take
Harc's `--lens-shadow`: two layers, y 14 px, blur 34 px, spread −10 px at 70 % black, and
y 2 px, blur 6 px at 30 % black. The side panels and the log, the panels over the viewport, plots and the
3D view stay flat. The shadow is never a line: it fades out from the layer's edge.

### Switch

Harc's switch shape at HEM's size: a 28 × 16 px pill, no rim and no border.

| Part | Off | On |
| --- | --- | --- |
| Track | `HEM_COL_TOGGLE_OFF` (`#FFFFFF65`, drawn `#727275`), `#8A8A8D` on hover | `HEM_COL_PRIMARY` (white) |
| Knob | white | `HEM_COL_ON_PRIMARY` (black) |

Harc's off track (14 % white with a rim) is 1.51:1 on the panel. WCAG 2.2 1.4.11 needs 3:1
for the track, so the off track is a solid fill (harc-adjusted, (a)). Harc's 33 % drawn in 8
bits is 2.99:1, just short. 40 % is the least fill that is 3:1 on the panel (3.79:1), on the
raised surface (3.55:1) and on sheet glass over a white backdrop (3.03:1). The knob is 4.80:1
on the off track and black on white (21:1) when on. The knob slides on the spring. A whole
row with a switch is one target.

### Other components

- **Buttons.** Primary: white fill with black text (21:1), `#EBEBEB` on hover and `#F0F0F0`
  when pressed (Harc's brightness 0.92 and 0.94). One primary per view. Secondary: the 10 %
  fill, 14 % on hover, 20 % when pressed, label-2 text that steps up to label. Destructive:
  `HEM_COL_DANGER` fill with white text from the start (5.38:1; 6.16:1 hovered), for
  destructive actions only. Radius 8 px.
- **Selected items, active tabs and segments.** A white fill with black text and black icons,
  so selection shows as a fill change of 18.20:1 against the panel (13.71:1 against the
  segmented track), not as a colour alone. The selected segment and tab also take Inter
  Medium.
- **Check marks.** A selected menu item or option shows a white check mark.
- **Text and value fields.** `HEM_COL_FIELD`, a 40 % white fill (3.79:1 on the panel), label
  text (4.80:1), no rim. Harc's 10 % field is 1.33:1 on the panel, and WCAG 2.2 1.4.11 asks
  that a field be told from its surface at 3:1. The focus ring shows focus.
- **Combos.** As secondary buttons, with a small chevron (10 px wide at 1x, scaled with the
  interface, 1.6 px strokes, the size of the panel headers' chevrons) in label-2: 6.62:1 on the
  control fill and 5.81:1 on the hover fill, where it brightens to label. Their lists, the
  Insert list included, are glass.
- **Rows and lists.** Hover is the 14 % fill, and dim text on it steps up to label-2. A
  status on a row is an icon and a word: on the hover fill the red icon is 3.53:1.
- **Slider and progress.** A pill track of `HEM_COL_TOGGLE_OFF` (3.79:1), a white fill
  (4.80:1 on the track) and a white round thumb sized to the row.
- **Scroll thumbs.** `HEM_COL_SCROLL` (52 % white), `HEM_COL_SCROLL_HOVER` when hovered or
  dragged: 3:1 or more on every surface a thumb sits on, glass over white included (Harc's
  28 % is 2.49:1).
- **Status.** Red `#FF453A` for errors and orange `#FF9F0A` for warnings, each always with
  its icon (a cross in a circle, a warning triangle) and words. OK, ready and complete are a
  white check mark and a word. Running is the orange dot, pulsing, with its word. Green is
  gone from the chrome. On a selected (white) row, icons are black.
- **Links.** White (`HEM_COL_LINK`) and underlined; the underline means colour isn't the only
  cue (WCAG 2.2 1.4.1).
- **Menus, context menus, sheets, dialogs, popovers.** Glass, radius 8 px, the drop shadow,
  no outline. Rows keep HEM's 28 px height.

### Focus ring

Harc's ring: 3 px wide, 2 px outside the control, white at 70 % (`HEM_COL_FOCUS`), following
the control's radius plus the offset. It replaces HEM's 2 px green ring.

- **2.4.7 Focus visible and 2.4.13 Focus appearance.** The ring is thicker than the 2 px
  2.4.13 asks for, and it is 3.27:1 or more against the pixels it replaces on every surface it
  can sit on (9.29:1 on the panel; the least is a ring next to a text field).
- **2.4.11 Focus not obscured (minimum).** Unchanged: the focused control scrolls into view,
  and the ring, which reaches 5 px outside the control, stays inside the panel's 16 px and
  12 px padding.
- Next to a white primary button the ring is 1.96:1 against the button. 2.4.13 compares the
  ring with the pixels it replaces, and the 2 px offset leaves panel colour between them, so
  no pair fails.

### Motion

Harc's motion replaces the exponential easing. State changes take 0.28 s on the spring
cubic-bezier(.32,.72,0,1), and a slider fill follows the pointer in 0.12 s. Nothing blocks
input while it animates, and first appearance doesn't animate. The status dot of a running
simulation still pulses. Under Reduce Motion every change is instant, the pulse stops, and the
glass doesn't bend.

### OS preferences

| Setting | macOS | Windows | Linux (GNOME) | Effect in HEM |
| --- | --- | --- | --- | --- |
| Reduce Transparency | Reduce transparency | Transparency effects off | none (HEM's own setting only) | All glass solid |
| Increase Contrast | Increase contrast | A contrast theme on | High Contrast | All glass solid |
| Reduce Motion | Reduce motion | Animation effects off | Animations off | No bend, no spring; changes are instant; the welcome background holds still |

HEM reads them (`src/platform/os_prefs.c`) every two seconds on macOS (`NSWorkspace`) and
Windows (the `EnableTransparency` registry value and `SystemParametersInfo`), and once at start
on Linux (`gsettings`, and a `HighContrast` GTK theme). Each also has a setting of HEM's own
(Settings > Appearance: follow the system, on, or off), so every platform has all three
(EN 301 549 V4.1.1 clause 11.7). `--reduce-transparency`, `--increase-contrast` and
`--reduce-motion` turn one on for a run; `gui.smoke_menu_solid` and `gui.smoke_about_solid`
take their screenshots that way. They are settings like any other, so the
[MCP 2026-07-28](docs/standards.md#mcp) server can read and set them too.

### Settings > Appearance

One tab holds how HEM looks, each saved in the prefs, each a named control in the
accessibility tree and each readable and settable over MCP (`app_control` view action):

| Setting | Values | MCP |
| --- | --- | --- |
| Interface size | a slider, 75 % to 200 % in 5 % steps (100 % the system's size, default); Cmd/Ctrl + − 0 | `interface_size` |
| Comfortable for this screen | Off (default), On | `interface_size_comfortable` |
| Glass | Auto (follows the system's Reduce Transparency), On, Off | `reduce_transparency` (`system`, `off`, `on`) |
| Glass transparency | a slider from More solid to Most transparent (default) | `glass_transparency` (0 to 1) |
| Increase contrast | Follow the system, On, Off | `increase_contrast` |
| Reduce motion | Follow the system, On, Off | `reduce_motion` |
| Refraction bend | On (default), Off; only ever over a still backdrop | `refraction_bend` |
| Moving welcome background | On (default), Off; the welcome screen's Pause background does the same | `welcome_motion` |

Glass transparency only biases the adaptive tint between the lightest contrast-safe tint
(Most transparent) and 82 % (More solid): it can't take the glass under 4.5:1 for label-2. A
preview at the foot of the tab shows a glass card over a sample gradient, an illustration, so
the rule that data is never on glass is untouched.

### Contrast

Text against every surface, as a ratio to 1. A plain number passes 4.5:1 and the pair is
drawn. A number in brackets passes but the pair is never drawn. `✗` marks a pair below 4.5:1,
and none of them is ever drawn; the rule that keeps each one out follows the table. `fill`,
`fill-strong` and `fill-press` are the 10, 14 and 20 % fills on the panel, and `field` the
40 % field. `glass/white` is glass over a pure white backdrop, the worst case for menus,
popovers and panels over the field view. `glass-hover/white` and `glass-press/white` are
rows on it. `sheet-glass/white` is the worst case for sheets and dialogs: glass over the
scrim over white.

| Surface | Hex | label | label-2 | label-3 | orange | red | on-primary |
| --- | --- | --- | --- | --- | --- | --- | --- |
| bg | `#0B0B0D` | 19.66 | 9.49 | 5.34 | 9.57 | 5.77 | 1.07 ✗ |
| surface | `#15151A` | 18.20 | 8.78 | 4.95 | 8.85 | 5.34 | 1.15 ✗ |
| surface-2 | `#1C1C1F` | 17.00 | 8.21 | 4.62 | 8.27 | 4.99 | 1.24 ✗ |
| well | `#0B0B0D` | 19.66 | 9.49 | 5.34 | 9.57 | 5.77 | 1.07 ✗ |
| fill | `#2D2D31` | 13.71 | 6.62 | 3.73 ✗ | 6.67 | 4.03 ✗ | 1.53 ✗ |
| fill-strong | `#36363A` | 12.03 | 5.81 | 3.27 ✗ | 5.85 | 3.53 ✗ | 1.75 ✗ |
| fill-press | `#444448` | 9.69 | 4.68 | 2.63 ✗ | 4.72 | 2.85 ✗ | 2.17 ✗ |
| field | `#727275` | 4.80 | 2.31 ✗ | 1.30 ✗ | 2.33 ✗ | 1.41 ✗ | 4.38 ✗ |
| glass/black | `#1A1A1A` | 17.40 | 8.40 | (4.73) | (8.47) | (5.11) | 1.21 ✗ |
| glass/canvas | `#1C1C1C` | 17.04 | 8.23 | (4.63) | (8.29) | (5.00) | 1.23 ✗ |
| glass/white | `#434343` | 9.89 | 4.78 | 2.69 ✗ | (4.81) | 2.90 ✗ | 2.12 ✗ |
| glass-hover/white | `#5E5E5E` | 6.48 | 3.13 ✗ | 1.76 ✗ | 3.15 ✗ | 1.90 ✗ | 3.24 ✗ |
| glass-press/white | `#696969` | 5.49 | 2.65 ✗ | 1.49 ✗ | 2.67 ✗ | 1.61 ✗ | 3.83 ✗ |
| sheet-glass/white | `#292929` | 14.55 | 7.02 | 3.95 ✗ | (7.08) | 4.27 ✗ | 1.44 ✗ |
| primary | `#FFFFFF` | 1.00 ✗ | 2.07 ✗ | 3.68 ✗ | 2.06 ✗ | 3.41 ✗ | 21.00 |
| primary-hover | `#EBEBEB` | 1.19 ✗ | 1.74 ✗ | 3.09 ✗ | 1.72 ✗ | 2.86 ✗ | 17.62 |
| red-fill | `#D70015` | 5.38 | 2.60 ✗ | 1.46 ✗ | 2.62 ✗ | 1.58 ✗ | 3.90 ✗ |
| red-fill-hover | `#C60013` | 6.16 | 2.97 ✗ | 1.67 ✗ | 3.00 ✗ | 1.81 ✗ | 3.41 ✗ |

What keeps the failing pairs out:

- **Control fills.** Text on a fill is label, label-2 or orange; dim text steps up to label-2
  on hover. A status on a row is an icon and a word, never red text.
- **Fields.** Only label sits on a field.
- **Glass.** Only label and label-2 sit on glass (rule (a)), and text on a fill on glass is
  label. label-3, orange and red sit on a solid `HEM_COL_RAISED` patch: orange and red pass
  on dark glass but take the patch too, so the rule stays one line.
- **Primary and destructive fills.** Only black sits on the primary fill and only white on
  the destructive fill.

Non-text contrast (WCAG 2.2 1.4.11, and 2.4.13 for the ring):

| Check | Ratio | Needs | Result |
| --- | --- | --- | --- |
| Harc switch off track (14 %) on the panel | 1.51 | 3:1 | fails: not used |
| Harc 33 % off track, drawn in 8 bits, on the panel | 2.99 | 3:1 | fails: not used |
| switch off track on surface | 3.79 | 3:1 | pass |
| switch off track on surface-2 | 3.55 | 3:1 | pass |
| switch off track on sheet-glass/white | 3.03 | 3:1 | pass |
| switch off track on glass over white (switches never sit there) | 2.06 | 3:1 | fails: not used |
| switch knob (white) on the off track | 4.80 | 3:1 | pass |
| switch on track (white) on surface | 18.20 | 3:1 | pass |
| switch on track (white) on surface-2 | 17.00 | 3:1 | pass |
| switch on track (white) on sheet-glass/white | 14.55 | 3:1 | pass |
| switch knob (black) on the on track | 21.00 | 3:1 | pass |
| text field fill on surface | 3.79 | 3:1 | pass |
| text field fill on surface-2 | 3.55 | 3:1 | pass |
| text field fill on sheet-glass/white | 3.03 | 3:1 | pass |
| Harc field fill (10 %) on the panel | 1.33 | 3:1 | fails: not used |
| slider and progress track on the panel | 3.79 | 3:1 | pass |
| slider and progress fill (white) on the track | 4.80 | 3:1 | pass |
| scroll thumb on surface | 5.57 | 3:1 | pass |
| scroll thumb on surface-2 | 5.20 | 3:1 | pass |
| scroll thumb on glass/white | 3.03 | 3:1 | pass |
| scroll thumb on sheet-glass/white | 4.45 | 3:1 | pass |
| Harc scroll thumb (28 %) on the panel | 2.49 | 3:1 | fails: not used |
| selected item (white fill) on surface | 18.20 | 3:1 | pass |
| selected item (white fill) on surface-2 | 17.00 | 3:1 | pass |
| selected item (white fill) on glass/white | 9.89 | 3:1 | pass |
| selected item (white fill) on glass/black | 17.40 | 3:1 | pass |
| selected item (white fill) on sheet-glass/white | 14.55 | 3:1 | pass |
| focus ring on bg | 9.70 | 3:1 | pass |
| focus ring on surface | 9.29 | 3:1 | pass |
| focus ring on surface-2 | 8.86 | 3:1 | pass |
| focus ring on fill | 7.55 | 3:1 | pass |
| focus ring on fill-press | 5.74 | 3:1 | pass |
| focus ring on field | 3.27 | 3:1 | pass |
| focus ring on glass/white | 5.85 | 3:1 | pass |
| focus ring on glass/black | 9.07 | 3:1 | pass |
| focus ring on sheet-glass/white | 7.91 | 3:1 | pass |
| focus ring on well | 9.70 | 3:1 | pass |
| focus ring next to a white primary button (2 px of surface between them) | 1.96 | 3:1 | fails: not used |
| error icon (red) on surface | 5.34 | 3:1 | pass |
| warning icon (orange) on surface | 8.85 | 3:1 | pass |
| error icon (red) on surface-2 | 4.99 | 3:1 | pass |
| warning icon (orange) on surface-2 | 8.27 | 3:1 | pass |
| error icon (red) on fill-strong | 3.53 | 3:1 | pass |
| warning icon (orange) on fill-strong | 5.85 | 3:1 | pass |
| warning icon (orange) on a selected row (white): icons there are black | 2.06 | 3:1 | fails: not used |
| icon (black) on a selected row (white) | 21.00 | 3:1 | pass |
| OK check mark (white) on the panel | 18.20 | 3:1 | pass |
| destructive fill on the panel | 3.38 | 3:1 | pass |
| primary fill on the panel | 18.20 | 3:1 | pass |
| active tab (white fill) on the segmented track | 13.71 | 3:1 | pass |
| link underline (white) on the panel | 18.20 | 3:1 | pass |
| combo chevron (label-2) on the control fill | 6.62 | 3:1 | pass |
| combo chevron (label-2) on the hover fill | 5.81 | 3:1 | pass |

| Set | Pair | Normal | Protanopia | Deuteranopia | Tritanopia |
| --- | --- | --- | --- | --- | --- |
| semantic | white / orange | 33.5 | 34.4 | 31.8 | 31.7 |
| semantic | white / red | 41.4 | 43.3 | 35.0 | 44.5 |
| semantic | orange / red | 30.8 | 22.0 | 11.7 | 16.9 |
| with green (not adopted) | #30D158 / orange | 47.9 | 7.0 ✗ | 9.7 ✗ | 61.1 |
| with green (not adopted) | #30D158 / red | 77.1 | 26.2 | 7.9 ✗ | 73.8 |
| with green (not adopted) | orange / red | 30.8 | 22.0 | 11.7 | 16.9 |
| before (HEM 1.7) | #5BFF8F / #FFB000 | 44.3 | 14.5 | 13.0 | 60.0 |
| before (HEM 1.7) | #5BFF8F / #FF5D54 | 77.6 | 31.2 | 15.6 | 78.1 |
| before (HEM 1.7) | #FFB000 / #FF5D54 | 36.4 | 23.0 | 13.8 | 17.8 |

**Colour vision.** HEM's gate (`unit.colormap_cvd` and `tests/gui/cvd_screens.py`) keeps
every pair of the semantic set at least 10 apart in CIEDE2000 for normal vision and the three
simulated deficiencies. The semantic set is now white (OK, ready, primary), orange and red;
its lowest pair is orange and red for deuteranopia, at 11.7. Harc's green next to orange would
fail (7.0 for protanopia, 9.7 for deuteranopia), which is a second reason it stays out of the
chrome.

### Rollout

1. This map and section (documentation only).
2. Tokens: the theme header generated from `docs/design/harc-tokens.json` by
   `tools/design_tokens.py`, with a CI check that it is in step; the new colours, text
   levels, radii and focus ring; `unit.contrast` and the colour-vision checks over every pair
   in the map, the white-backdrop glass case included; `tests/lint/no_rims.py`.
3. The glass renderer: blur, tint and fill for containers in WGSL, the bend only over a
   still backdrop, and the Reduce Transparency, Increase Contrast and Reduce Motion
   fallbacks (system and HEM's own settings, in the UI and over MCP).
4. Components: buttons, switches, selection, status icons with words, links, the shadow on
   floating layers, spring motion.

Each of steps 2 to 4 carries before-and-after screenshots in its CI artifacts for approval.
Step 2 replaced the colour and shape values above and principles 3 and 4; step 4 rewrote
principles 1 and 6 and the component sections.

## One tool, not a bundle

**Status: approved direction (owner decision, 2026-12-19); being built (PLAN.md Phase 12g).**
Built so far: rules A.1 to A.3 and A.5 for what exists today (the capabilities are in the
document; a capability that is off leaves no view tab, scene-tree group, menu item, Insert row
or shortcut hint, and the command search lists its commands dimmed with "Turn on X to use
this"; with Electromagnetics off the Probes panel and the electromagnetic pre-run checks go
too, and the Simulation panel takes the right column; **File > Capabilities** and MCP set them
with one operator), rule A.4's
**Capabilities page** (File > Project capabilities…: a page over the working area like the
welcome page, titled with the project's name and "· Capabilities", with Back to design (Esc); a line on what
off means; Apply a template; the suggestions, each one sentence with **Turn on X** (primary)
and **Not now**; then Design, Simulation and Further, each capability a switch named by it
with its one line and "Used by this project." where the contents use it), rule A.6's
**File > New project…** (a sheet titled "What are you making?" with one choice per kind of
project: Empty scene, then each template, its capabilities named under its title; Create
(primary) and Cancel; Create asks to save the open scene first, as New scene does, and opens an
empty project with exactly the template's capabilities), rule B's corner label for the slice
(its header and hint line no longer sit at the view's top; `gui.view_clear`), and rule B's
side panel tabs and Tools tab (B.1 to B.6 for today's operators: **Project** and **Tools**
tabs, the tools for the selection with their one line and shortcut, Your recent for this
session, Favourites kept in `prefs.txt`, All tools by category, folded; a tool's settings in the
panel with OK and Cancel, Enter and Esc; the keymap check in CI; the command search finds every
tool). The Library and Tasks tabs come when they have content; describing the project in words
to a linked agent, and Ask the agent, come next. Rule C.1 is built: **Layout** in the top bar applies a preset (Simulate: the
slice with every panel; Model: the 3D view with the Tools tab, the run controls folded, no
log; Results: the first results view of the capabilities that are on, the scene tree folded,
no log) or a layout of the person's own, saved by name in `prefs.txt`; a layout never changes
the document. These rules set
where HEM's interface is going as it grows from a simulator into the one tool of PLAN.md
("One universal tool"). They are the design for PLAN.md Phase 12g, which breaks them into
pull requests. Until an item lands, the sections above describe the app as it is; when it
lands, the section it changes is rewritten and the rule here is marked as built. The approved
mock-ups are the artboards **Unified**, **ProjectHome**, **ModelTools** and **Capabilities** of
the owner's design canvas. Where they differ, the later **ModelTools** wins: the row of tool
buttons over the view in **Unified** is replaced by the Tools tab (rule B below).

Each rule names the standard behind it: the interaction principles of
ISO 9241-110 ([ISO 9241-110:2020](docs/standards.md#iso-9241-110)), the presentation of
information of ISO 9241-112 ([ISO 9241-112:2025](docs/standards.md#iso-9241-112)), the
human-centred process of ISO 9241-210 ([ISO 9241-210:2019](docs/standards.md#iso-9241-210)),
[WCAG 2.2](docs/standards.md#wcag) for accessibility, the product qualities of
ISO/IEC 25010 ([ISO/IEC 25010:2023](docs/standards.md#iso-25010)), and for project terms the
practices of ISO 21502 ([ISO 21502:2020](docs/standards.md#iso-21502)).

### A. Capabilities: everything earns its place

A **capability** is one area of work a project can use. The list, as the **Capabilities**
mock-up shows it on the project home:

| Group | Capabilities |
| --- | --- |
| Design | Modelling (parts, sketches, features, assemblies), Electronics (schematics, boards, components, outputs), Drawings (engineering drawings from the model) |
| Simulation, one physics module at a time | Heat, Airflow and fluids, Fields (EM), Structures, Acoustics, Particles, Chemistry, and each further module as it ships |
| Further | World (terrain, weather, coverage), Generate (algorithmic design: optimisation, lattices, design graphs, scripts), Content (materials, render, animation, video), Project management |

Rules:

1. **Only what is on is shown.** A capability that is off leaves no trace anywhere in the
   interface: no panel, side-panel tab, tool, menu item, context-menu item, library section,
   inspector section, view type, health check or shortcut hint. A project that only simulates
   heat shows nothing of boards or drawings. This is principle 1 ("Everything earns its
   place") applied per project: suitability for the user's tasks and freedom from distraction
   (ISO 9241-110:2020; ISO 9241-112:2025, conciseness and freedom from distraction).
2. **Off hides, never deletes.** Turning a capability off hides its interface; the document
   keeps every object, aspect and result it made, saved in the file as before. Turning it on
   again shows them at once, with no import, rebuild or restart (controllability,
   ISO 9241-110:2020). Turning a capability off never needs a confirmation, because
   nothing is lost; it is one undo step like any other document change.
3. **One setting, three ways to set it.** The set of capabilities is a document option,
   changed by one operator: by the person (the **Capabilities** page of the project home, or
   the command search), by a template when a project is made, or by the AI agent through MCP
   ([MCP 2026-07-28](docs/standards.md#mcp)) with the same operator and the same undo step
   (UI and MCP parity, REQ-MCP-001 and REQ-OPT-001).
4. **Suggested, never automatic.** When the design holds something a capability would help
   with (a bracket under a load and Generate off; a board and Heat off), HEM may show one
   suggestion on the Capabilities page and in the health list: what it saw, in one sentence,
   with **Turn on** and the capability's name ("Turn on Generate") and **Not now**. A dismissed suggestion does not come back
   for that project unless the design changes in a way that gives a new reason. HEM never
   turns a capability on by itself (controllability, ISO 9241-110:2020; and user engagement).
5. **Search still finds everything.** The command search (⌘K, Ctrl+K) finds tools and
   commands of capabilities that are off and lists them dimmed, with "Turn on Electronics to
   use this" (the capability's name) as the action, so a feature is never undiscoverable (learnability,
   ISO 9241-110:2020). Choosing it turns the capability on, then runs the tool.
6. **New project: "What are you making?"** File > New project asks one question: pick a
   template (each with its capabilities listed) or describe the project in words; the
   description is offered only while an agent is linked (PLAN.md Phase 12b item 6). The
   answer sets the capabilities, which the project home shows and the person can change before
   the first edit or at any time later.
7. **Accessible and testable.** Capability switches are ordinary toggles with their name and
   state for screen readers (WCAG 2.2 4.1.2), each with a one-line description of what it
   adds; a hidden capability's controls are absent from the accessibility tree too, not only
   from the screen.

### B. The view holds only the content

The working area shows the design, the simulation or the result, and only four things over
it (**ModelTools** mock-up):

- the **navigation gizmo** with its **view column** (the 3D view's navigation, PLAN.md
  Phase 12.1; in 2D views, the column alone with frame and zoom);
- a small **selection pill** at the bottom centre that names what is selected ("1 face
  selected", "U3 · Processor"), and nothing else: no buttons on it;
- the **corner label** at the bottom left (view, projection, grid spacing: "Iso ·
  Perspective · Grid 10 mm");
- the colour bar of a lens while one is on (rule C.4), since it is the key to the colours.

**No rows of tool buttons over the view**, in any capability. The 3D view's toolbar row and
its Fit and X, Y, Z buttons ("Viewport overlays", "3D view" above) are replaced by the gizmo
and its column as Phase 12.1 sets out; their actions stay in the column, the menus, the keys
and MCP. Data is never under a control the person did not ask for (ISO 9241-112:2025,
detectability and freedom from distraction), and the content keeps the largest area
(suitability for the task, ISO 9241-110:2020).

**Tools live in the side panel.** The left side panel has tabs: **Project** (the outliner of
everything in the project), **Tools**, **Library**, and **Tasks** while Project management is
on. Each tab is shown only when it has content (rule A.1).

The **Tools** tab:

1. **Follows the selection.** Its first section is titled for what is selected and lists the
   tools that apply to it: nothing selected, the ways to create (sketch, part, board, region,
   probe); a sketch, the sketch tools and constraints; a face, extrude, fillet, hole, shell,
   draft and sketch on this face; a net, the routing tools; a mesh, the edit and sculpt tools;
   a simulation region, its physics, boundaries and probes. The same holds for every
   capability: electronics, drawings, content, world and simulation each add their context
   sections (suitability for the task, ISO 9241-110:2020).
2. **Says what each tool does.** Each tool is one row: icon, name, a one-line description
   ("Push or pull the face into a solid") and its shortcut, right-aligned in dim mono text
   (self-descriptiveness, ISO 9241-110:2020). A greyed-out tool says why on its row.
3. **Your recent** lists the tools this person used most recently and most often in this
   kind of selection, learned on this machine from use (PLAN.md Phase 12e, opt-in records
   only, never sent anywhere); **Favourites** holds the tools the person pinned; **All tools**
   lists every tool of the capabilities that are on, grouped (Sketch · Features · Surfaces;
   Sheet metal · Frames · Assembly; Measure · Inspect · Mass), folded by default
   (progressive disclosure, rule C.11).
4. **Settings open in the panel, never over the model.** Picking a tool shows its settings
   in the panel (the same option-schema editors as the inspector), with its preview in the
   view, **OK** (primary) and **Cancel**; Enter and Esc do the same. No tool opens a dialog
   over the model (ISO 9241-112:2025, freedom from distraction; controllability,
   ISO 9241-110:2020).
5. **One keymap.** Shortcuts shown on tool rows come from the one command list and must not
   clash with each other or with the shortcuts in "Keyboard" within any one context; a CI
   check lists clashes. The mock-up's letters (E, F, H, S) are examples, not assignments: F
   and H already mean Fit view and Hide.
6. **Keyboard and screen readers.** Every row is a focusable button named by its tool and
   described by its one line (WCAG 2.2 2.1.1, 4.1.2), at least 24 px high (2.5.8); Tab
   reaches the tabs, then the sections in reading order (2.4.3).

   As built (`src/app/tools_tab.c`, `hem_tools_tab` in `src/app/panels.c`): the panel's title
   names the tab shown, with the collapse button at its end, and the tab row (Project · Tools,
   a segmented control named "Side panel") sits under it, so Tab reaches the title's button,
   the tabs, then the tab's content; the chosen tab is kept in `prefs.txt` (`side_tab`).
   Each tool row is 24 px plus a small line (name in text colour, one line in dim small text,
   the shortcut right-aligned in dim mono); hover fills `HOVER`. The open tool shows its
   title, its one line, the option-set editors of the inspector on its parameters (filled from
   the selection: the object, region, material or path), with Cancel and OK (primary) side by
   side under the tool's line so they stay in view, then an "In Favourites" switch; a refusal shows in the panel as "Error: ..." in the
   alert tone. An interactive tool (`HEM_OPF_MODAL`, registered with a `HemAppTool` hook)
   shows "Working in the view; Esc stops." instead of the editors.

### C. Merged, not bundled

1. **Workspaces are layout presets, not modes.** A workspace (Model, Electronics, Simulate,
   Results, and the person's own) only arranges editors and panels over the one document; it
   never changes what can be selected, edited or undone. It is picked from **Layout** in the
   top bar, not from a row of tabs, and the presets offered follow the capabilities that are
   on (conformity with user expectations, ISO 9241-110:2020).
2. **One selection, shown in every view.** Selecting an object, net, pin, face or result in
   any view selects it in every other one (cross-probing): the processor picked on the
   schematic is highlighted on the board, in 3D, in the bill of materials and on the drawing.
   The inspector says where it is shown ("Shown in schematic, 3D, board, BOM and drawing").
3. **Split views of any editors.** The working area splits into views side by side, each
   any editor (schematic, 3D, board, drawing, chart, node graph); each view's header names
   its editor and what it shows ("Schematic · sheet Processor", "3D · lens: Temperature")
   and its editor menu changes it.
4. **Simulation is a lens.** A simulation result is shown over the design views as a lens
   (temperature on the 3D model and the board, current density on a trace), with its colour
   bar and the value at the pointer, not only in separate result tabs. A lens is chosen in the
   view's header. A requirement checked by a result shows its verdict where the value is
   ("81 °C · limit 75 °C"), in words as well as colour (WCAG 2.2 1.4.1).
5. **One inspector.** The right panel shows everything about the selection in sections
   (shape, electrical, material, physics, results, requirement, task, comments), from the
   option schema, whatever view it was picked in.
6. **One timeline.** The bottom bar is one timeline with lanes for design history,
   simulation time and animation (PLAN.md Phase 12c item 1); its lanes follow the
   capabilities that are on.
7. **One search** (⌘K, Ctrl+K) finds commands, tools, objects, nets, variables, results,
   people, settings and help in one list, grouped by kind, every row with what it is and
   where (learnability, ISO 9241-110:2020). It is the search field in the top bar and the
   command palette of today, grown.
8. **One library** holds parts, components, materials, textures, templates and scripts, in
   the side panel's Library tab, its sections following the capabilities that are on.
9. **One health list.** The top bar's **Health** names the count ("Health · 1 failing ·
   2 warnings"; "Health · all good") and opens one list of every check: sketches, design and
   electrical rules, requirements, out-of-date simulations, drawing checks, pre-run checks.
   Each row says what is wrong, where, and has **Go to** (selects it and shows it in a view)
   and a fix where one exists (use error robustness, ISO 9241-110:2020). It grows from
   today's pre-run checks (PLAN.md Phase 12b item 5).
10. **One visual language.** An object, net or material keeps the same name and the same
    colour in every view, list and chart (consistency, ISO 9241-112:2025). Colour is never
    the only cue: the name is always beside it (WCAG 2.2 1.4.1).
11. **Progressive disclosure.** Common choices show first; rarer ones are one fold away, in
    a section or under **More**, never removed (learnability and suitability for the task, ISO 9241-110:2020; PLAN.md Phase
    12b item 9, Simple and Advanced).
12. **The AI agent is a teammate.** The agent appears where a teammate would: its comments
    on objects, tasks assigned to it, its changes in the history and the activity list, each
    labelled "Agent" and undoable (PLAN.md Phase 12c item 7). **Ask the agent** and **Try in a
    branch** sit beside a failing requirement or a task. It changes the document only through
    the same operators as a person, so every change is visible and undoable (controllability,
    ISO 9241-110:2020).

### D. Project home and project management

**Project management** is a capability (rule A): while it is off, none of this is shown.
While it is on, **Project home** (top bar, and the Project tab's first row) opens a page over
the working area, laid out as the **ProjectHome** mock-up:

- **Status cards** in one row: requirements met ("11 / 12", the failing one named), open
  tasks ("7, 2 due this week"), reviews, unit cost, simulations up to date ("4 / 5, 1 out of
  date"); each card opens its list.
- **Milestones** as a line of named points, done ones checked.
- **Task board** with To do, Doing, In review and Done; each task names what it is on (a part,
  a net, a requirement, a branch), its owner and its date. A task is linked to design
  objects, and selecting it selects them. A task can be assigned to the agent, which then
  works on it through MCP and reports on it.
- **Activity**: who changed what, when, in plain words ("MR changed wall 1.6 → 2.0 mm").
- **Branches** with what each changes ("R-07 passes here"); **compare** shows the difference
  and **merge** brings it in.
- **Watching**: the objects, nets and releases the person follows.

Further rules:

- **Requirements are live checks.** A requirement names a result and a limit; HEM re-checks
  it whenever the design or its simulation changes and shows pass or fail with the value,
  following ISO/IEC/IEEE 29148 ([ISO/IEC/IEEE 29148:2018](docs/standards.md#iso-29148)).
- **Reviews and releases** (PLAN.md Phase C14 and the release, change and requirements
  management phase that follows it): a review is a set of versions, checklists and comments
  with a sign-off; a release is a checked, versioned package. **Change requests and change
  orders** list what they affect with **where-used**.
- **Templates** set capabilities, milestones, task columns and requirement lists for a kind
  of project.
- **Notifications** on this machine tell the person what changed in what they watch.
- Project words (task, milestone, deliverable, review) are used as ISO 21502:2020 uses them.

### Local first

Every capability above works on one machine, offline, with no account: projects, tasks,
milestones, requirements, branches, compare and merge, reviews and releases as local records,
for one person and the local agent over MCP. No screen, button or flow may require an account
or a network for local work, and nothing networked is shown until the person sets it up
(rule A.1). Sharing, other people's presence, follow mode, sign-in and cloud sync come last
(PLAN.md Phase 15, "Networked and account features (last)"); the mock-ups' **Share** button
and people's initials appear only once those exist and are set up. The data model is built so
they can be added without breaking files: stable ids and an operation-based history
(PLAN.md Phase C0).

### E. Pie menus

Pie menus are an **optional** mode, off by default (owner decision, 2026-12-19). Every pie
item is also in the menus, the command search and on the keyboard, and the pie menus
themselves are keyboard-navigable and named for screen readers (WCAG 2.2 2.1.1, 4.1.2).

### How these rules are checked

Each Phase 12g item in PLAN.md names its tests. Together they check that a capability that is
off leaves nothing in the window or the accessibility tree, that the capability operator gives
the same document from the app and from MCP, that the command search finds the tools of a
capability that is off, that nothing but the four items of rule B is drawn over the view, and
the accessibility walk over every new panel. UI pull requests answer the seven-question review
checklist above as before.

## Windows, editors and workspaces

### View windows (`src/app/windows.c`)

The app can open more OS windows on the same simulation, in the same theme, from **View >
Windows**:

- **New view window ▸** Slice, 3D, Far field ([IEEE Std 145-2025](docs/standards.md#far-field)), S-parameters ([Kurokawa 1965](docs/standards.md#s-parameters)), Photons: a second working area
  with its own view, plane, display settings and camera, so a slice and the 3D view (or a
  field and the far field) can be side by side. Its view tabs switch what it shows; its
  title says which ("3D—HEM—Harcorp Industries", like every window's title).
- **Scene panel / Simulation panel / Log in a window**: the panel moves out of the main
  window (which closes the gap) into its own window. The panel's title has a quiet
  **restore** icon (four corners pointing in) instead of the collapse chevron: it, the
  menu item again, or closing the window puts the panel back.
- **Open windows ▸** brings one to the front (**Main window** first); **Put everything back**
  closes them all. On macOS the system **Window** menu lists every open window too.

Every window has the same 8 px margin and floating panels as the main one, its own fonts
baked at its display's scale (a window on a Retina display and one on a 1x display each
look right), and takes the mouse, the trackpad (pinch, rotate, two fingers) and the keys
the same way. There is no menu bar in a view window: menus, the command palette and the
sheets stay with the main window. Every window edits the one scene: a change, a selection, an
undo or a redo made in any window shows in all of them in the same frame, since each window
keeps only how it looks (its own view, camera, layout and input in its `HemWindow`) and shares
the document, selection, history and run. Open windows and where they are come back at the next
start; closing the main window closes them all.

### Resizing a window (`src/app/live_resize.c`, `src/platform/surface_glfw.c`)

While the user drags a window's edge, the picture follows the edge: every frame is the whole
window, laid out for the size it has at that moment, never the last frame stretched or
squeezed. This holds for the main window and every view window, on every platform.

- **Why it needs care.** On macOS and Windows a drag on the edge runs the system's own event
  loop inside `glfwPollEvents`, so the frame loop does not run until the mouse is let go.
  Without frames, macOS scales the old picture to the new size and Windows leaves it stale.
- **Frames from the callbacks.** Each window has GLFW's framebuffer-size and window-refresh
  callbacks. Inside them the app configures the surface at the framebuffer's size and draws a
  whole frame at once: the input so far, the layout (`compute_layout`), the UI and the view.
  The main window and the view windows draw the way the frame loop draws them
  (`build_main_ui`, `window_frame`).
- **The rules** (`live_resize.h`, `unit.live_resize`):
  - a callback that arrives while a frame is being drawn is refused, so frames never nest;
  - callbacks draw only inside the frame loop's wait for events, and never inside the app's
    own key, mouse or drop handlers (a key that switches to full screen resizes the window
    halfway through its handler). Elsewhere they leave the new size to the loop's next
    frame, which comes at once, without an idle wait;
  - a minimised window (a 0 x 0 framebuffer) is neither configured nor drawn;
  - a size change and the refresh that follows it draw one frame, not two.
- **Light frames, still correct.** A frame drawn from a callback never steps the solver or
  the world, never advances the timeline, and keeps the field pictures it has (the slice and
  the volume) instead of reading the field again. The solver goes on in the frame loop when
  the drag ends. The 3D view draws as it does while it is turned. Everything that depends on
  the size is current: the layout, the panels, the fonts (moving to a display with another
  scale re-bakes them) and the view's targets.
- **HiDPI.** The surface takes the framebuffer's size, and the layout takes the content scale
  as everywhere else (`display_scale`). `--layout-out` writes what a check on a high-density
  display needs besides the layout: the GLFW platform, the window's size in screen
  coordinates, the content scale, the primary display's work area and, on macOS, the
  window's `backingScaleFactor` and the layer's `contentsScale` (`null` elsewhere).
  `tests/gui/hidpi_layout.py` reads it for the main window, the welcome screen and the
  Settings sheet: the framebuffer is the window size times its pixels per screen coordinate
  (the scale on macOS and Wayland, 1 on Windows and X11, where the window grows instead),
  the UI scale is the display's, and every area and UI window lies inside the framebuffer.
  CI runs it at 1x, on Wayland at scale 2, on X11 at 200 % and 150 % and on Windows at
  150 % and 175 %; `tests/gui/hidpi_mac.py` adds `contentsScale == backingScaleFactor` and
  is run by hand on a Retina Mac before each release (docs/testing.md "HiDPI displays").
- **macOS.** The window's `CAMetalLayer` keeps its last frame at the top left
  (`contentsGravity` top left) instead of scaling it, so its `contentsScale` follows the
  window's `backingScaleFactor` every frame (2 on Retina; a mismatch shows the interface
  magnified and cropped). Its view asks to be redrawn during
  a live resize, which reaches the app as the refresh callback. While the edge is dragged
  (`NSWindow inLiveResize`), the layer presents inside Core Animation's transaction

  (`presentsWithTransaction`), so each frame lands together with the window's new edge.
  Any area no frame has reached yet shows the app's background colour. Outside a live resize
  frames present as usual. The Objective-C stays in `src/platform/surface_glfw.c`.
- **Windows.** The same callbacks run inside the system's size loop (`WM_SIZE`, `WM_PAINT`).
- **Linux.** X11 and Wayland have no such loop: the callbacks draw during the frame loop's
  own wait, and the result is the same.

`gui.live_resize` resizes the main window through four sizes inside one wait, as a drag
does. It checks that every frame presented has the framebuffer's size, that no frame is
drawn inside another, that a callback inside a frame is refused, and that the solver did not
step. It also checks that the last frame's layout equals a fresh launch's at that size
(`hem --resize-test`, `--layout-out`). The test's window floats above other windows, as `--frame-profile`'s
does: macOS refuses the drawables of a window it cannot see (reported as occluded), so a
window covered by others presents nothing and there would be nothing to check. If no frame
reaches the screen even so (the window on another Space, the screen locked, the display
asleep), the test fails and says how many drawables were refused.

### Frames during system loops (`src/platform/modal_tick.c`)

A run never waits for the user to close a menu. While a menu of the system menu bar is open,
or a window is moved or resized, or an open or save panel is up, macOS and Windows run their
own event loop inside `glfwPollEvents`, and the frame loop, which steps the solver, would stop
until it returns. A tick the system's loop runs as well keeps it going: on macOS a CFRunLoop
timer in the common modes (menu tracking and live resize included), on Windows a window timer
whose `WM_TIMER` the menu and size loops dispatch, acted on only while one of those loops or a
dialog the window owns is running (`GetGUIThreadInfo`), since the frame loop dispatches it too
and on a slow GPU a tick there would keep `glfwPollEvents` from returning; Linux has no such
loops. Every 1/60 s, when
a run is going on and the frame loop has been inside one wait for events for 50 ms (not
counting the frame before it: a frame over 50 ms must not get a second one from the tick, which
on macOS fires in every wait), the tick steps the solver as the loop does (the world, particles, timeline and slice with it)
and draws the frame the way a resize callback does (`live_frame_main`), never inside another
frame. While a window's edge is being dragged the resize callbacks draw instead and the solver
waits, as "Resizing a window" describes; moving a window, an open menu and the panels keep it
running. `gui.modal_run` (`hem --modal-run-test`) holds the loop for a second during a run, on
macOS with the Simulation menu really open, and fails if the solver did not go on or nothing
was drawn; `gui.frame_profile_modal` (`hem --perf-run 2 --frame-profile --modal-tick-probe`)
makes every frame take over 50 ms and fires the tick in every wait, and fails if the tick drew
a frame. The frame profile lists the tick's frames ("modal tick frame").

### Runs in the background (`src/platform/activity.c`)

A run keeps its speed when the window is hidden, covered or minimised, or the user walks away.
While a run, an S-parameter sweep, a world or the quick checks go, the app holds a
user-initiated activity: on macOS an `NSProcessInfo` activity
(`NSActivityUserInitiated | NSActivityIdleSystemSleepDisabled`), so the app is not put into App
Nap and the Mac does not fall asleep while idle (the display still may); on Windows a power
request that keeps the system awake. It ends on the frame the run is paused or stops, so an
idle app never keeps the machine awake. Nothing is shown for it: it is how a run should
behave, not a choice. `gui.run_activity` (`hem --activity-test`) checks that the activity
follows the run: held while it goes, released when it is paused, held again when it goes on.

### Editors and workspaces (structure for later)

HEM's scope grows towards one document that is modelled, wired, shaded, animated, rendered
and simulated (PLAN.md). The UI is organised so that grows without a redesign:

- **Editors** are the units of UI: a working area (slice, 3D, far field, S-parameters,
  photons), the Scene tree with Properties, the Simulation panel, the log. Each is drawn by
  one build function from App state and can live in the main window or in a view window
  (`HemWinKind` in `src/app/windows.h`: a new editor is a new kind and a build case).
- **Workspaces** will be saved arrangements of editors for one kind of work: Model, Mesh &
  Sculpt, Texture & Shade, Schematic, Board, Rig & Animate, Render, Compose & Edit,
  Simulate, World, Results. A workspace is a layout (the `HemLayout` of the main window plus
  the view windows and what each shows), saved by name, picked from **Layout** in the top
  bar (a layout preset, never a mode; rule C.1 of "One tool, not a bundle"), and the presets
  offered follow the project's capabilities. Only **Simulate** (today's layout) and
  **Results** (the result views) have content now, so no workspace switcher is drawn yet:
  empty workspaces are not shown.
- **Commands**: the menus and the command palette are built from one list of commands
  (`HemCommand`: name and menu path as category, shortcut, enabled state, and the function
  that runs it, `hem_menu_run`). An operator registry (each operator with a name, category,
  shortcut, enabled test and run function) plugs into the same list, so every operator is
  in the palette, and menus can be generated from categories. Each operator will also name
  its capability and the selections it applies to, so the Tools tab, the menus and the
  command search show it only where it applies ("One tool, not a bundle", rules A and B).
- **One tool, one document.** Workspaces are only arrangements of editors over the same
  document; none locks data away in a mode. Every window and editor shares one
  **selection** (pick an object in any 3D view and it is selected in the Scene tree, in
  Properties and in every other view window), one **time cursor** (the timeline drives
  the recorded frames in every view window; later also animation) and one **command list**
  (the palette lists every command of every domain). View windows keep only what is about
  looking: their view, plane, display settings and camera. The inspector (Properties)
  grows sections per aspect of a thing (shape, material, physics, results) rather than one
  panel per domain.
- **Options**: editors for anything with options are generated from the one option schema
  (`src/schema/`), the same description agents get through MCP ([MCP 2026-07-28](docs/standards.md#mcp)); CI checks that every option
  is reachable from the app and from MCP (`unit.option_parity`).

## Components

All custom widgets live in `src/app/ui_widgets.c`. Nuklear's built-in widgets are styled
to match in `src/app/ui_theme.c`.

### Rendering the interface

Shapes are drawn as exact vector shapes, not tessellated polygons. `hem_ui_convert()`
(`src/app/ui_drawdata.c`) walks Nuklear's command list itself (`nk_foreach`) in place of
`nk_convert`, which cut a circle into 22 segments (more than 1/4 px off past a 24 px radius,
the facets seen on switches, handles and round buttons at large sizes on Retina) and added a
1 px fringe for antialiasing. Each primitive becomes one quad whose fragment shader
(`shaders/ui.wgsl`) evaluates its exact signed distance and covers the pixel from the distance
over its screen-space derivative (`fwidth`):

| Nuklear command | Drawn as |
| --- | --- |
| rectangle, rounded rectangle (filled or stroked) | a rounded box, its radius per shape |
| circle (filled or stroked) | a circle |
| line | a segment of its thickness, square ends |
| polyline, polygon outline, triangle outline | segments with round joins and ends |
| triangle, polygon (filled) | triangles, soft on the outline and hard where they meet |
| curve, arc | straight pieces within 0.2 px (`HEM_UI_TESS_TOL`) at the device's size, then as above |
| text, image | the glyph atlas or the image, as before |

Nuklear keeps positions, thicknesses and radii in whole px. That suits rectangles, whose
edges stay on device pixels at any fractional scale; for round things it would make a small
circle, a switch's moving knob or an icon's arc wobble, so `ui_widgets.c` draws circles,
lines, triangles and paths through `hem_vec_*` (same arguments as Nuklear's), which carry
floats through the command buffer. The icons (play, pause, step, reset, undo, the chevrons,
the check mark and the rest) are vector paths: lines, triangles and circles as shapes, and
their arcs cut at the device's size within 0.2 px. None is a picture. The rounded box is the
same function as the glass's mask (`sd_box` in `shaders/glass.wgsl`), and the glass keeps
whole-px radii like Nuklear, so glass and the shapes on it have the same corners.

Paths of any length are drawn whole. A `hem_vec_*` path is kept as records of up to 1024
points, and a longer one goes in several records, each starting on the point the one before
ended on. Its segments have round caps, so records join just as the segments inside one
record do, and a dashed curve keeps its phase because its dashes are cut before they get
here. A closed path still comes back to its first point. A long filled polygon becomes fans
from its first point that share their spokes, and only the polygon's own first and last
spokes are drawn as outline. Nuklear's own polylines and polygons are read from their points
with no copy and no cap. The records go in a 2 MiB ring that the next conversion reads. A
frame never pushes more than the ring holds before it is converted: a shape that would
overwrite one not drawn yet is left out and counted (`hem_vec_dropped()`), and a record that
would pass the ring's end starts it again at the beginning.

A software rasterizer runs every branch of the fragment shader for every pixel, so each
kind's code is kept short: text and images return before the distance is taken, and the
triangle's three edges are worked out without an array or a loop.

Primitives share one pipeline, so a frame stays a few draw calls: a new call only where the
clip rectangle or the texture changes, or where a glass layer splits the frame. On the demo
the last frame of a run is 6 604 vertices (1 651 quads) in 18 draw calls, where `nk_convert`
made 9 498 vertices in 17; with the Rodin coil's 2 638 sources it is 11 160 in 18, against
17 036 in 17 (`hem --draw-check`, which logs both). Scissor rectangles are kept per call.

The output is drawn with 32-bit vertex indices (`NK_UINT_DRAW_INDEX` in `src/app/nk.h`,
`WGPUIndexFormat_Uint32` in `src/app/ui_render.c`), so a frame can pass 65 535 vertices
without wrapping, and the vertex and index buffers are capped at the device's largest
buffer. A frame that runs out of memory is not drawn. A frame over the cap draws its whole
draw commands from the start that fit, and the rest is left out. Either way the log warns
once. `unit.ui_drawdata` tests these without a GPU, and that the edges are exact: along
circles, rounded corners and round caps the edge the coverage draws is within 1/4 px of the
true curve at every size, and curves and arcs stay within their tolerance.
`gui.smoke_controls_*` takes close-ups of the run buttons, the switches, the scrubber and the
Probes panel at 75 %, 100 %, 150 % and 200 %, and fails if a probe's coloured value runs out
of its solid box or the box ends past the plot's edge.

### Menu bar (`src/app/menu.c`)

On Windows and Linux the menus are drawn in the top bar by the app itself; on macOS they are
in the system menu bar (see **System menu bar** below), built from the same model, so both
hold the same items with the same names, shortcuts, captions and state. Panels
keep what is used all the time (run controls, the scene tree and its editors, the display
settings); everything else lives in the menus, with a shortcut where one helps. Each menu
holds one kind of thing: **File** (scene files), **Edit** (changing the selection and the
edits), **Insert** (adding to the scene), **Simulation** (running), **View** (what the
working area shows and the panels around it), **Layout** (workspaces as layout presets:
"One tool, not a bundle", rule C.1), **Display** (how the field is drawn),
**Agent**, **Help**. Long menus are grouped under dim captions.

| Menu | Items |
| --- | --- |
| File | New scene, New project… ("What are you making?"), Open… (projects and scenes; a project's run and recording come back), Open recent ▸, Examples ▸, Reload from disk · Save, Save as… (a project, `.hem`), Export ▸ (Scene .json…, Fields .vti ([Kitware VTK file formats](docs/standards.md#vtk)), Probe signals .csv, S-parameters Touchstone ([Touchstone 2.1](docs/standards.md#touchstone)) / .csv, Far field .csv, Photons .csv, Sound at a probe .csv, What a probe hears .wav, Room acoustics .csv, Screenshot .png) · Capabilities ▸ (*Design:* Modelling, Electronics, Drawings *Simulation:* Electromagnetics, Particles, Heat, Acoustics, Fluids, Structures *Further:* Project management, World, Generate, Content; a check mark for each that is on), Settings… · Quit (Exit on Windows) |
| Edit | Undo, Redo · Duplicate, Delete, Rename (F2) · Copy value at the pointer, Copy probe values · Apply edits, Revert edits, Fixes ▸ (each check's fix, Apply all fixes) |
| Insert | *Geometry:* Box, Sphere, Cylinder, Thin wire, Sheet, Mesh (STL)… *Sources:* Point source, Plane wave, Port *Measurement:* Probe, Probe at the pointer, Field monitor, Photon detector, Far-field box *Materials:* Material *Charged particles:* Particle species, Particle beam, Plasma, Cathode (emission) *Design:* New sketch (Modelling: on XY, opened in the Sketch view) |
| Simulation | Run / Pause, Step once, Reset fields, Replay from the start, Back to live (Esc) · Run / Cancel S-parameter sweep, Run / Pause world (acoustics, heat), Rebuild world · Auto speed, Steps per frame ▸ |
| View | *Working area:* Slice, 3D, Far field, S-parameters, Photons, Sound, Fit view *Objects:* Hide (H), Isolate (I), Show all *Panels:* Scene panel, Simulation panel, Log, Focus on the working area, Reset layout, Full screen, Collapse ▸ (Scene panel, Simulation panel, Log), Log lines ▸ (Copy line, Copy all, Clear) *Windows:* New view window ▸ (Slice, 3D, Far field, S-parameters, Photons, Sound), Scene panel in a window, Simulation panel in a window, Log in a window, Open windows ▸, Put everything back *Navigation:* Trackpad scroll zooms |
| Layout | *Presets:* Simulate, Model, Results (only those the capabilities offer: Results needs a physics with a results view) *Yours:* the layouts saved by name · Save current layout, Remove ▸ |
| Display | *Slice:* Plane ▸, Previous / Next slice, Slice through the selection, Cut across here *Field:* Component ▸, Colour map ▸, Auto range, Log scale, Smooth field *Overlays:* Materials, Absorbing boundary (PML, [Roden and Gedney 2000](docs/standards.md#cpml)), Scanlines and vignette, Particles ▸ (Show particles · Colour by energy / species / particle / plastic strain / stress / pressure / rotation (grains) / contacts (grains) · with particle modules: Follow the latest frame, Earlier frame, Later frame · On the slice: within 1, 2, 4, 8 cells or all), Volume (3D) ▸ (Off / Cloud / Isosurface / Cloud and isosurface · Cloud threshold 20, 35, 50, 65 % · Cloud opacity 5, 12, 25, 50 % · Isosurface at −6, −12, −20, −30, −40 dB · Second isosurface · Quality: Fast / Balanced / Fine) |
| Agent | Start / Stop link, Show link details, Copy client config |
| Help | Find a command… (Cmd/Ctrl+K), Keyboard shortcuts, Documentation, Validation report, Welcome screen · About HEM |

(· marks a separator, *italics* a group caption.) Every item raises the same request a button or a shortcut raises,
so the work is done in one place in the main loop.
Each item has a number in `src/app/menu.c`: the actions count up from 1, and the lists made
at run time (Open recent, Examples, Insert, ...) start at fixed ranges above them; a check at
build time stops the actions from reaching the first range, where a picked item would run as
something else.

**Capabilities in the menus** ("One tool, not a bundle", rule A.1): each item that belongs to a
capability (the views and exports of a physics, the Insert rows of sources, measurements and
charged particles, the Display menu's field component, PML and particles) is left out while
that capability is off, and so is a caption left with nothing under it. The command search
(Find a command…) still lists those items, after the ones that can run, dimmed, with "Turn on
Fluids to use this" in place of the shortcut; choosing one turns the capability on (one undo
step) and runs the item. Screen readers get each search row as a button named by its path,
described by that hint.

- **Titles:** text colour on the bar, 10 px each side, 28 px high; hover fills `HOVER`,
  the open menu `PRESSED`, both with title-colour text.
- **Menus:** a glass card ("Glass" below) 4 px below the bar with an 8 px radius, the drop
  shadow and no outline. 4 px padding, 28 px items, at least 208 px wide. A white check mark
  or radio dot (6 px) sits in the 32 px left column; the label starts at 32 px; the shortcut
  is right-aligned in dim text (label-2 on glass and on the highlighted item); a submenu shows a small
  triangle. The highlighted item fills `PRESSED` (`HOVER` for the item whose submenu is
  open), inset 4 px with an 8 px radius. Separators are 9 px of space, no line. **Group
  captions** are 28 px rows with the group's name in dim text at 12 px (not selectable; the
  keys skip them). Disabled items are dim and do nothing.
- **Submenus** open beside their item, or to the left when there is no room.
- **Mouse:** a press on a title opens its menu and moving along the bar switches; releasing
  over an item picks it (press, drag, release works too). A press anywhere else closes the
  menu and goes no further.
- **Keys:** Alt (pressed and released on its own) or F10 opens File; Alt+F, E, I, S, V, D,
  A, H open a menu directly (every title starts with its own letter). Up / Down move, Right opens a submenu or goes to the next menu,
  Left closes it or goes back, Enter or Space picks, Esc closes.
- While a menu is open the panels see no input.

#### Context menus

A right click (two-finger click, or Control + click on macOS; Shift+F10 or the Menu key from
the keyboard) opens a short menu of the place under the pointer. It is the same popup as the
menus (the card, rows, captions, check marks, shortcuts, submenus, scrolling and keys above),
opened at the pointer (above it when there is no room below, kept inside the window), and its
rows are commands of the menus with the same ids, names and shortcuts, built by the same code
(`context_items` in `menu.c`), so they never drift from the menus, the palette or the agent
tools. A click must end where it started (within 4 px): a right drag still pans the view.
Taps go through the click queue like every other click.

| Place | Items |
| --- | --- |
| Working area | *(the selection)* Duplicate, Delete, Rename, Hide, Isolate, Show all · *(on the slice)* Probe at the pointer, Cut across here, Copy value at the pointer · *(3D)* Slice through the selection · Insert ▸, Fit view *Working area:* Slice, 3D, then *Field:* Plane ▸, Component ▸, Colour map ▸, Auto range, Log scale (slice) or *Display:* Volume (3D) ▸, Particles ▸ (3D) |
| Scene tree row | Duplicate, Delete, Rename, Hide, Isolate, Show all · Slice through the selection, Insert ▸, Fit view |
| Probe plot | Copy probe values *Export:* Probe signals (.csv), S-parameters (.csv), Far field (.csv) |
| Far field, S-parameters, Photons, Sound (the working area showing results) | *Export:* what it shows (Far field (.csv); S-parameters (.csv), S-parameters (Touchstone); Photons (.csv); Sound at the probe (.csv), What the probe hears (.wav), Room acoustics (.csv)) · Sound only: *Probe:* each probe of the acoustics module *Show:* Pressure and spectrum, Pressure over time, Spectrum, Pressure in dB *World:* Run / Pause world, Rebuild world · *Working area:* Slice, 3D, Far field, S-parameters, Photons, Sound |
| Timeline | Run / Pause, Step once, Reset fields · Replay from the start, Back to live |
| The log | Copy line (the line clicked), Copy all, Clear *Collapse:* Log *Panels:* the layout |
| Side panels | *Collapse:* the panel clicked *Panels:* Scene panel, Simulation panel, Log, Focus on the working area, Reset layout, Full screen |

In 3D a right click first selects the object under the pointer (or nothing); on a scene tree
row it selects the row.

Context menus work the same in **every window**: a view window's slice, 3D view and result
plots, and a panel's own window (its tree, plot or log), with the same rows; the menu opens in
the window clicked. A panel in its own window has **Put back in the main window** where the
main window has the Collapse and Panels rows. The point "at the pointer" is each window's own,
so Probe at the pointer in a view window acts where that window was clicked; dialogs and
sheets a command opens are shown by the main window. Every row is a command of the menus (and so of the palette), and the
agent link has the same commands as tools (docs/mcp.md).

- **At the pointer:** the slice position last under the pointer is kept while a menu is open,
  so Probe at the pointer, Cut across here (the slice turns to the plane across the current
  one through that point) and Copy value at the pointer act where the menu was opened; from
  the menu bar they use the last position the pointer had on the slice.
- **Rename** (F2) opens Properties if needed and puts the cursor in the selection's Name
  field (names are edited there).
- **Hide / Isolate / Show all** change what the 3D view draws and picks, not the scene: the
  hidden objects are kept by name with the user's preferences. The selection outline still
  shows a hidden object that is selected.
- **Copy** puts plain text on the clipboard (a field value with its position; the probes'
  latest values as tab-separated rows; log lines as shown) and confirms with a notice.

#### System menu bar (macOS, `src/platform/menubar_macos.c`)

On macOS the menus are native menus in the bar at the top of the screen, built from the
model in `menu.c` (`hem_menu_native_install`) with the Objective-C runtime, and the titles
are left out of the top bar (the mark, **HEM**, the state and the readouts stay). The look
is the system's; the theme above applies to everything in the window.

- **Order:** **HEM** (About HEM · Settings… Cmd+, · Services ▸ · Hide HEM Cmd+H, Hide Others
  Option+Cmd+H, Show All · Quit HEM Cmd+Q), then File, Edit, Insert, Simulation, View,
  Display, Agent as in the table above, then the system's **Window** menu (Minimize Cmd+M,
  Zoom · Bring All to Front, then the window list) and **Help** (with the system's search
  field over every item). About HEM, Settings and Quit move to the HEM menu, so they are not
  repeated under Help and File. Settings, like Quit, is handled by the HEM menu itself:
  Cmd+, opens it even while a text field has focus, as in other Mac apps.
- **Rows:** captions become section headers (a disabled item before macOS 14) with a
  separator above all but the first; "..." reads "…"; check boxes and the chosen radio item
  get the system check mark; disabled items are dimmed. Each menu is rebuilt from the model
  just before it opens (`menuNeedsUpdate:`), so Run / Pause, Start / Stop link, Open recent,
  Examples, Fixes and every check mark are current. Picking an item runs it as the in-window
  menu would (closing any sheet first, as the palette does); while the "Save changes?"
  dialog is up the items are disabled.
- **Shortcuts:** shown next to the items (⌘ for Cmd, and the bare keys such as Space, F, V,
  [ and F1), but the app's menus do not take key presses (`menuHasKeyEquivalent:` answers
  no): every press still reaches the window and the app's one keyboard handler, so a
  shortcut acts once, waits while a text field has focus, and sheets and dialogs keep their
  own keys. Only the HEM and Window menus handle their own keys (Cmd+Q, Cmd+H,
  Option+Cmd+H, Cmd+M). Quit goes through the app's quit request, so unsaved changes are
  still asked about.
- Alt / F10 do not open the in-window menus while the system menu bar is in use (Ctrl+F2,
  the system's key, moves to the menu bar).
- `HEM_INWINDOW_MENU=1` keeps the menus in the window on macOS (debugging, and screenshots
  that match the other systems); so does `--menu`.
- The accessibility tree (screen readers through it, and agents through `app_ui_tree`) has
  the same **Menus** menu bar as on the other systems: a menu item per title, File to Help,
  at no width at the top bar's place, since nothing is drawn there. Used from the tree, a
  title opens its menu in the window, below the top bar, as Alt or F10 would elsewhere, with
  the same rows (Settings and Quit in File, About in Help, as the model has them); its rows
  run as from the system menu bar. So the tree, and every agent and test that reads it, sees
  the same menus on every platform.

### Sheets (`src/app/sheets.c`)

Modal cards over the window dimmed with `HEM_COL_SCRIM` (the canvas at 67 %), like the "Save
changes?" dialog: a glass card with the drop shadow, 12 px radius, no outline, 24 px padding, title in the title font, buttons 32 px
high and 104 px wide along the bottom right. Every sheet draws its card with
`hem_sheet_card()` and its title with `hem_sheet_title()`, so each is a named modal dialog
for screen readers and keeps the keyboard focus inside it.

Every way to close a sheet is visible: each one except the command palette has a **Close**
or **Cancel** button that Tab reaches, and Esc closes any sheet, with the focus going back
to where it was. A sheet draws all its controls in **one** Nuklear layout space as tall as
the window: a second layout space starts below the first, so whatever it holds is off the
screen (the About sheet's Close button was lost that way).

A click on the dimmed backdrop, pressed and released outside the card, closes the sheets
that only show things: About HEM, Keyboard shortcuts and Find a command. Platform interface
guidelines ([Apple HIG, Fluent 2, GNOME HIG](docs/standards.md#platform-hig)) close
popovers, flyouts and similar informational surfaces this way ("light dismiss"), while a
surface that holds input waits for an explicit choice. So Settings (a working card, even
though its edits apply at once), the validation report (a run may be going) and the path
prompt (a typed path) ignore a click outside; a press that starts inside the card and ends
outside, or the click that opened the sheet, never closes one.
`hem_sheet_light_dismiss()` names the sheets that close this way.

- **Keyboard shortcuts** (F1, Help menu): two columns of rows 28 px high, each a key chip
  (`HEADER`, 6 px radius, mono title-colour text) on a 112 px column and the action in text
  colour.
- **About HEM:** the 40 px mark, HEM in the display font, version and commit, the full
  name "Holonomic Estimation Machine", the GPU, and "© 2026 Harcorp Industries. All rights reserved.",
  then the harcorp.ai link and **Close** at the bottom right.
- **Find a command** (Cmd/Ctrl+K, Help menu): a 640 px card with a search field at the
  top (focused, "Type to find a command" in dim text while empty) and ten 32 px rows of
  matches below. Every command of every menu and submenu is listed as its path,
  "Display › Volume (3D) › Cloud", the parts before the command in dim text and the command
  itself in text colour (title colour when highlighted); a 6 px accent dot marks a setting
  that is on or the current choice; the shortcut is right-aligned in mono dim text.
  Typing filters (every word must appear, any case); Up / Down move over the commands that
  can run now (others are dim), Enter or a click runs one and closes the card, Esc or
  Cmd/Ctrl+K again closes it. The list comes from the menus themselves, so a new menu item
  is in the palette with no extra work.
- **Settings** (File > Settings…, Cmd/Ctrl+,): a 760 px card with the categories on the
  left (General, Navigation, Simulation, Display, Device: 32 px rows, the chosen one
  `PRESSED`, others `HOVER` under the pointer) and the chosen category's settings on the
  right, each a toggle or a labelled combo with a dim note under it. Every setting here also
  has its menu item; the card gathers them in one place. Device also shows the workgroup
  shape the field updates use on this GPU ("32 x 8 x 1 (tuned (cached))") with a secondary
  **Tune again** button, which forgets the GPU's entry and times the shapes again on a worker
  thread. HEM tunes each new GPU the same way when it starts, so a first start never waits;
  runs started meanwhile use the built-in 8 x 8 x 4 and later ones the tuned shape.
- **Validation report** (Help menu, `--sheet validation`): a 900 px card listing every
  validation case (docs/validation.md) in 26 px rows: the case id in mono title colour, its
  status (PASS in accent, FAIL or ERROR in alert, "not run" dim) and, dim, the standard's
  edition with the case's title or last message. Above the list, one dim line names the
  standards and says the report is evidence, not a certification; under it, the run's status
  (warn colour while running). **Run quick checks** (primary) runs the quick level on a worker
  thread and writes the report to the settings folder; a **Nightly reports (full set)** link
  opens the nightly workflow; **Close** at the bottom right.
- **Path prompt:** Open and Save as fall back to it when the system has no file dialog
  (Linux without zenity or kdialog): one dim line, a text field focused on open (the cursor
  and the focus ring both start there), and **Open** / **Save** (primary) and **Cancel**.
  A typed path that ends with `.json` saves the scene file; any other saves a project.
  Enter confirms. Tab takes the cursor out of the field and on to the buttons, as in a
  system dialog; Tab back to the field and Space or Enter puts the cursor in it again.

- **Load mesh files from outside the folder?** (a confirmation dialog, `HEM_CONFIRM_MESHES`):
  opening a scene or project that names mesh files outside its own folder
  ([docs/scene-format.md](docs/scene-format.md#security)) asks first. The card is 600 px wide
  (`HEM_UI_DIALOG_W_PATHS`, shrinking to the window less 16 px a side) and as tall as its
  lines: the title, "*document* names *N* mesh files outside its own folder:", up to four
  resolved paths (`HEM_UI_DIALOG_PATHS_MAX`; a long path is cut from its front with an
  ellipsis so the file name stays, and the accessibility tree has it whole), "and *N* more"
  when there are more, and one dim line on the risk. **Don't load** is primary and the
  default: Enter (with the ring on nothing) and Esc choose it, and the document then opens
  without those mesh objects, with a warning notice and the paths in the log. **Load once**
  (secondary) loads them for this open only. Following ISO 9241-110:2020 error robustness
  (the safe answer is the easy one) and [WCAG 2.2](docs/standards.md#wcag) 3.3.4, the dialog
  is the one confirmation whose way out is its default answer rather than a Cancel button;
  `gui.a11y_*` checks that both answers are in its Tab ring with full-size targets and that
  Enter and Esc each answer Don't load, and `gui.mesh_dialog*` open a real scene with it (a
  screenshot of the card at 1600 x 900 and 900 x 640, and Enter opening the scene without the
  outside mesh). An agent never sees the dialog: its open fails with the paths unless it
  passed `allow_outside_meshes`.

### Keyboard focus

Every control takes the keyboard focus (`hem_ui_focus_widget()`): buttons, icon buttons,
toggles, segmented controls, tree rows, the Settings categories, number and text fields
(`hem_ui_focus_edit()`) and choices (`hem_ui_combo()`). Tab moves a **3 px ring of 70 % white**
(`HEM_COL_FOCUS`), 2 px outside the control and following its radius, to the next one in drawing order (Shift+Tab
back); Space or Enter activates it: a button acts, a field takes the cursor (Enter again
commits and leaves the ring on it), a choice moves to its next item. The ring only appears
after Tab, so pointer use looks the same as before; a click anywhere or Esc removes it. Text
fields keep Tab for themselves while they are being edited, except the path prompt's field,
which hands Tab on to its buttons like a field in a system dialog.

Each window has its own ring (`HemUiFocus` in its `HemWindow`): Tab in a view window or a
panel's window moves through that window's controls only. A sheet or dialog has a ring of its
own (`modal_focus`): while it is up, Tab moves through its controls only, the panels behind it
keep their places without showing the ring, and when it closes the ring is back on the control
it was on. The start screen's buttons, cards and links take the focus too. A control the ring
reaches outside its panel's visible area scrolls into view (`hem_ui_focus_widget()` takes the
control's layout rect even when it is scrolled away). The panels are drawn in reading order,
which is the Tab order: the top bar, the left column, the working area from top to bottom,
the right column, the log. Every command is also reachable
without the pointer: the menus (F10, or Alt and a letter), the command palette (Cmd/Ctrl+K)
and the context menu of the place under the pointer (Shift+F10 or the Menu key).

The ring lies outside its control, so a control at the edge of its panel's area would lose
part of it to that edge: `hem_ui_focus_target()` draws the ring with the area grown by the
ring's width, and the accessibility check fails if a ring is still cut off.

### Empty, loading and error states (`hem_ui_state()`)

A panel or view with nothing to show says why and what to do, centred in its area: a title
in the title colour and one dim hint line (the hint is left out when the area is too low;
in a narrow area each line ends in an ellipsis, and the whole text stays in the
accessibility node). The Sound and Flow views use the same state.
**Empty** says what is missing and how to add it ("No probes": "Insert > Probe, or Probe at
the pointer on the slice"); **loading** is a title whose dots move ("Computing the far
field", with its progress as the hint; "Recording"; "Sweep running"); an **error** has the
title in the alert colour after "Error:", so the colour is never the only sign.

| Place | States |
| --- | --- |
| Slice, 3D view | No scene loaded |
| Far field | No far-field box · Computing the far field (progress) · Not computed yet |
| S-parameters | No ports · Sweep running · No S-parameters yet |
| Photons | No photon detector · Not ready · No light at the detector yet |
| Sketch | Start a sketch (the XY, YZ and XZ planes; the sketches, each with Edit) |
| Probe plot | No scene · Not built yet · No probes · Recording · No signal yet |
| Scene panel | No scene open (with the ways to open one); a load error as an alert note |
| Properties | Select an item above to edit it |
| Log | No messages yet |

### Buttons (`hem_ui_button`, `hem_ui_icon_button`)

| Kind | Idle | Hover | Press | Label |
| --- | --- | --- | --- | --- |
| Primary | `PRIMARY` (white) | `PRIMARY_HOVER` (`#EBEBEB`) | `PRIMARY_PRESS` (`#F0F0F0`) | `ON_PRIMARY` (black) |
| Secondary | `HEADER` | `HOVER` | `PRESSED` | text → title |
| Danger | `DANGER` (`#D70015`) | `DANGER_HOVER` (`#C60013`) | `DANGER_PRESS` (`#CA0014`) | white (5.38:1) |

- There is **one primary button per view**, at most. Today that is Run / Pause, white
  whatever the run's state (the status tag says Running, in words and orange).
- **Icons** are 10 px vector shapes drawn in the label colour, with a 7 px gap before any
  text. The set is play, pause, step, reset, load, reload, demo, minus, plus, save, export
  and home.
- **Icon-only buttons** must have a tooltip that includes the shortcut key, for example, "Run (Space)".
- **Destructive actions** (Reset, Delete, Don't save, Cancel sweep, Stop) and only they use
  Danger: red-filled with white text from the start, so the action is red before the pointer
  reaches it.
- **Clicks:** a button, toggle, segment, card or legend entry acts when the left button is
  released over it *and* was pressed on it (`hem_ui_clicked()`), so a drag that ends over a
  control (an orbit in 3D ending on Delete) does nothing.

### Segmented control (`hem_ui_segmented`)

A recessed `WELL` track (on a glass panel, the glass itself) with a white indicator inset by
3 px that slides to the selected segment on Harc's spring. The selected label is black on
white, so the selection is a fill change of 13.71:1 against the track, not a colour alone; a
hovered one is text colour, and the rest are dim. Use it for small exclusive sets such as the
X / Y / Z plane picker. Its segments are equal; the content-sized variant
(`hem_ui_segmented_fit`, the view switch) gives each segment its label's width plus
`HEM_UI_SEG_PAD_X` (12 px) on each side and can wrap into rows, so a long set of choices
never shortens a label.

### Toggle switch (`hem_ui_toggle`)

Harc's switch at HEM's size: a 28 × 16 px pill with no rim. Off, the track is the solid
`TOGGLE_OFF` fill (3.79:1 on the panel) with a white knob; on, the track is white with a black
knob. The knob slides on Harc's spring (instant under Reduce Motion). The label sits 8 px to
the right and brightens on hover. Over the live 3D view a switch sits on a solid `RAISED`
patch. Use switches for on/off view settings instead of checkboxes.

### Status tag (`hem_ui_tag`)

A status mark followed by title-colour words: an error is a red disc with a cross, a warning
an orange triangle with a bar and a dot, OK, ready and complete a white check mark, anything
else a dot. While the simulation is running the mark is an orange dot with a soft halo that
pulses (sin at 4 rad/s), except under Reduce Motion. Notes (`hem_ui_note`) use the same
marks. Colour is never the only cue: every mark has its words.

### Section title (`hem_ui_section`)

Inter Medium in title colour on a 26 px row. It has no rule, underline or background:
spacing does the separating.

### Trees and lists

The scene tree is drawn by `tree_group()` and `tree_row()` in `src/app/panels.c` so that
every label starts on one text column 16 px in from the panel padding: group headers put a
dim triangle in those first 16 px and their label (`Objects  3`, dim, text on hover) on the
column; rows ("Grid and time" and the items) put their text on the same column. Rows are
24 px high and selectable with an 8 px radius: hover shows `HOVER`, and the selected row is
white with black text (18.20:1 against the panel), so the selection is a fill change, not a
colour alone. The tree follows the scene: **Grid and time**,
**Boundaries** ("absorbing", "metal", "periodic" or "mixed"), **Materials**, **Objects**,
**Sources** (the plane wave, ports, the S-parameter sweep while there are ports, point
sources) and **Measurement** (probes, field monitors and photon detectors with their plane,
the far-field box); every row selects its editor. With charged particles a **Particles**
group follows:
"Particle settings" (the store, static fields, then the collisions with a gas and the
secondary emission, each a switch that opens its settings and a list of sets or rules with
Add and Remove buttons), then each species ("electrons · electron, weight 1e+05") and each
particle source ("gun · Beam, 20 keV, 500 mA"; plasmas give density and temperature,
cathodes their direction).

### Inputs, sliders, combos

- **Inputs and combos:** fields are filled `FIELD` and combos `HEADER`, with no border. A
  field's caret is white, and selected text is black on white. A combo ends in a small
  label-2 chevron (`hem_ui_combo_chevron`), not Nuklear's triangle.
- **Sliders:** a 4 px bar that fills in accent, with a 14 px title-colour knob that turns
  white on hover and accent while dragged.
- **The Slice slider** (Display, `hem_ui_slider_cells`): a press anywhere on it takes the knob
  there; while it is dragged the knob follows the pointer exactly and the plane is the cell
  nearest to it (rounded), so the plane never trails the pointer by a cell, and on release the
  knob settles on that cell. (Nuklear's own slider moves only by whole steps once the pointer
  is a step's width from the knob's centre, so its knob trailed the pointer by up to a cell
  and fell further behind on planes with more cells: the XZ and YZ planes of the demo, 141,
  against XY's 81.) While it is dragged during a run the recording keeps to its plane (the
  playback bar stays, offering Recorded plane) and starts again on the plane reached when the
  slider is let go. `gui.slice_drag_planes_slice` and `_3d` drag it by a scripted pointer on
  each plane and fail if it leaves the pointer's cell, the bar goes, or a plane drags slower
  than XY.

### Property editors

Each property row has a dim label on the left (40 %), a quantity field
(`hem_ui_quantity()`) and − / + steppers (24 px each). A field shows its value with the SI
prefix that suits it ("30 mm", "10 nm", "6 GHz") and takes typed values with or without a
unit: "10 nm", "2.5e-8", "1.2 um", "500 THz"; a bare number keeps the prefix on show, and
Enter or leaving the field applies it. The steppers move by a round step about 1 % of the
value (`hem_si_step()`), so they work the same for 10 nm and for 100 mm. Vectors use a
caption row followed by three fields for x, y and z. Values are stored in SI. Ranges:
lengths 1 pm to 10 km, frequencies 1 Hz to 100 PHz, times up to 1 ks.

Edits go into the in-memory scene straight away, but the grid is only rebuilt when you
**Apply**, or when the solver is started: **Run**, **Step** and **Reset** apply pending edits
first, like the agent's run, so a run always uses what the editors show. While there are unapplied edits, a warn-colour tag ("Edited, not applied yet")
appears above the editors together with **Apply** (primary) and **Revert** (secondary).
That makes Apply the one primary button in the Scene panel. Only the built-in vacuum and
PEC materials and the read-outs (a mesh's file, triangle count and size) are read-only
key–value rows; everything else in the scene format has an editor.

**Editors come from the option schema** (`src/schema/`): each scene item kind
describes its options once, with the JSON ([RFC 8259](docs/standards.md#json)) key, a sentence-case label, a one-line help
text, type, SI unit and range. `edit_options()` in `src/app/panels.c` draws them with the
rows above (numbers and quantities, three-field vectors, combos for choices, toggles,
names as text fields, frequency lists with a count, a nested caption for a signal) and
shows the help as the label's tooltip; the MCP server can give agents the same
description (`hem_option_set_json_schema()`), and a unit test checks that every option
reaches the scene file. A new kind of item (or a new physics module) gets its editor by
adding an option set; don't hand-write a property panel.

**Settings kept as JSON** (the world model) use the same schema: `edit_json_options()` draws
each option of a set from the scene's document with the same rows (numbers with their unit,
or the unit in the label when it is not a plain SI unit; three-field vectors; combos for
choices and for references to frames, regions and objects, with "(default)" first; toggles;
text for names, fields and paths; a property as one value with "Vary with temperature", or
as (At, Value) rows with "Add point" / "Remove last point" / "One value"; a composition as
name and value rows with a field and "Add"; a nested set under its caption; a list of
entries of another set, such as a heat module's boundaries, sources and contacts, as one
caption per entry ("Heat boundary 1") with that set's editors and "Remove Heat boundary 1",
then "Add Heat boundary", which adds an entry with its required keys at their defaults). Every change is a
`property.set` operator; a refused change leaves the scene as it was and the reason shows as
an alert note under the editors. The scene tree's **World** group lists World, Environment,
and the Frames, Regions, Physics, Couplings and Outputs lists with their entries; a list's
row shows its count and an "Add frame" (region, ...) button, an entry shows its editors and
"Remove region" (...). Once the document defines a custom feature type
(docs/scene-format.md, "feature_types and features"), the group also lists **Feature types**
(each type's name, title and description) and **Features** (the calls: a call's type, then
"Parameters" with its type's own options, edited like any other option; "Add feature" adds a
call of the first type). A physics module's kind is a combo of the module kinds the schema
knows. An optional property that is set has a "Clear density" (...) button; a shared one
(a material's density) shows "Shared with Thermal, Acoustic" under it, since setting or
clearing it changes every group. Materials show their physical property groups under their EM
options (each with
"Add thermal properties" / "Remove thermal properties"); objects show their frame.

| Selection | Editors |
| --- | --- |
| Grid and time | Scene name, length as steps or as a time, Courant, conformal PEC, field precision (Full, or Preview speed with a warn-colour note that the results are approximate), cell size, domain |
| Boundaries | Each face: absorbing (PML), metal (PEC) or periodic; PML thickness, grading order, σ factor, κ max, α max while a face absorbs |
| Material | Name, perfect conductor, εr, μr, σ, σm, dispersion terms (Lorentz / Drude / Debye, up to four, each removable) |
| Object | Name, material, the shape's geometry |
| Point source | Name, component, position, signal |
| Plane wave | Travel axis and sense, E-field axis, own box (min / max), signal |
| Port | Name, axis, min / max, impedance, driven, signal |
| S-parameter sweep | Points, start, stop |
| Probe | Name, component, position |
| Field monitor | Name, normal, position, frequencies (up to 8) |
| Photon detector | Name, normal, position, frequency, photons, random seed, optional rectangle |
| Far-field box | Box min / max, frequencies |
| Particles | as before, with editable names |

A signal (waveform) is a caption followed by its shape (Gaussian, modulated Gaussian,
Ricker, continuous wave), amplitude, the frequencies that shape uses and its delay (0:
automatic).

While an S-parameter sweep runs the scene can't be edited (every port must run the same
scene): the Insert list, Duplicate / Delete and the editors give way to a warn note
saying so, and fixes, undo and redo wait until the sweep is done or cancelled.

### Scene panel actions

- **Files:** opening, saving, reloading and exporting are in the File menu (and Cmd/Ctrl+N,
  O, S, Shift+S), not in the panel. The panel starts with the scene's name (cut with an
  ellipsis when long) and its tree. If no file has been chosen yet, Save behaves like Save
  as. Save always writes the scene's own file (the one it was loaded from or last saved
  to); Reload reads it again. Exports are named after the scene's file too.
- **Projects (`.hem`, docs/hem-format.md):** Save as writes a project: the scene with its
  materials, the view settings (view, slice, camera, volume, run speed, particles, the Flow
  and Sound views, the selection, hidden objects) and the workspace layout (column sizes,
  collapsed panels, focus, view and panel windows). Open takes a project or a scene file
  (`.json`, imported as before); a project reopens as it was left, its windows included.
  A scene opened from a `.json` file is saved back to that file by Save, so a scene file is
  never turned into something else unasked; Save as offers the same name with `.hem`, and
  File > Export > Scene (.json)… writes the scene alone without changing the open file. Mesh
  files go into the project (Settings > Projects > Mesh files: Embed in the project, or Refer
  to their files), so it opens on any machine. A
  project's settings or layout that do not pass their option sets (`project.settings`,
  `project.layout`) are left out with a warning in the log; the scene still opens. Saving
  goes through a `.part` file that is checked before it replaces the old project, so a full
  disk or a crash never damages it; a failed save says why in a notice.
- **The run in a project:** Save keeps the run's state (the solver and the world), so Open
  brings the run back paused where it stopped and Run (Space) goes on, bit for bit as if it
  had never stopped. It is not kept while the scene has edits that are not applied (the log
  says so), during an S-parameter sweep, or after the run went unstable. A project whose
  scene was changed after its run was saved opens without the run, with a warning in the
  log. MCP's `project_open` with mode `resume` (and `app_control`'s `project_open` action)
  opens and runs on at once.
- **Autosave and crash recovery:** Settings > Projects > Autosave (Off, every 1, 2, 5, 10 or
  15 minutes; 5 by default) keeps a copy of the work, its run included, in the recovery
  folder of the settings folder, apart from the user's files: only when the scene or the run
  changed since the last save or autosave, and never during a sweep. Each running HEM writes
  its own copy beside a lock file with its process id and removes both when it closes
  normally. At the next start, a copy whose session is no longer running opens the
  "Recover unsaved work?" card (the confirmation card: **Recover** primary, **Discard**
  danger, **Not now** secondary). Recover opens it as unsaved work that belongs to its own
  file, so Save writes there; Discard deletes the copy; Not now keeps it for the next start.
  Scripted runs (smoke tests, the tour) neither autosave nor offer recovery.
- **The recording in a project:** Save also keeps the timeline's frames and every probe, so a
  finished run replays and scrubs without running again; Open loads them into the timeline
  on the recorded plane (mode `replay` plays them from the first frame). Settings >
  Projects holds what Save keeps: Keep the run, Keep the recording, and Recording: Exact
  (lossless) or Within an error bound, with the electric and magnetic bounds as quantity
  fields. A recording kept within a bound says so above the colour bar while it is replayed
  ("Recorded within ±1 mV/m"), so the bound is shown wherever its frames are. The parameters of
  Save and Open are the option sets `op.project.save` and `op.project.open`, which MCP's
  `project_save` and `project_open` take too.
- **The recording budget before a run:** under Run, above the pre-run checks, one dim note
  says what the timeline will record of the plane on view before the run starts ("Recording:
  600 frames of 101 × 101, 147 MB on the GPU, about 70 MB saved"), with "(not saved)" when
  Settings > Projects does not keep the recording, and the saved size within a bound when one
  is set, so the memory and the file's size are known before they are spent. The note goes
  once the run starts (step 0 only), so it takes no room from the panel while it runs.
- **Native file pickers:** `src/platform/file_dialog.c` uses NSOpenPanel / NSSavePanel on
  macOS, the common file dialogs on Windows, and zenity or kdialog on Linux. If none is
  available, the path prompt sheet asks for the path instead.
- **Load errors** show as an alert note under the title.
- **Add item:** a combo below the scene tree offers Box, Sphere, Cylinder, Thin wire,
  Sheet, Source, Probe, Material, Mesh, Particle species, Particle beam, Plasma and Cathode
  (emission). A beam, plasma or cathode added to a scene without species brings an electron
  species weighted for about 8 macro-particles per cell of the plasma (a beam: about 20 per
  step). A new item gets a unique name, is placed at the domain centre, and is selected
  right away so it can be edited.
- **Duplicate** (secondary) and **Delete** (danger) appear above the editors whenever an
  item is selected:
  - A copy is shifted 4 cells along +x so it doesn't sit on top of the original.
  - Built-in materials, and materials that an object still uses, can't be deleted. Trying
    logs a WARN explaining why.

### Start screen

`src/app/start.c`. It opens at launch when no scene file was given (the **Show at
startup** toggle turns that off) and from File or Help > Welcome screen. It replaces the
Scene, viewport and Simulation columns with one panel, and the log stays, so load errors
remain visible. There is no separate header bar: the brand line (the mark, HEM, the version,
the divider and the HARCORP wordmark) sits on the page at the top left, with its controls on
the right as plain controls, no bar background behind them: they share the page's one glass
layer (Background, below). Where the menus
are the system's (macOS) the top bar is not drawn and the page starts at the top; where HEM
draws its own menus (Windows, Linux) they stay above the page as plain controls, with no bar.

- **Layout:** a centred column at most 1180 px wide, 24 px from the panel's top and bottom,
  in three bands on one left and right edge:
  - **Header (48 px):** the 32 px mark, **HEM** in the display font (Inter Medium ×1.75)
    and the version in dim text on the same baseline; on the right **Pause background**
    (secondary, while the background is shown), **Open scene…** (primary, 152 px) and
    **Continue to editor** (secondary, 168 px), 32 px high and centred in the band.
  - **Body:** scrolls when the window is short. One lead line in text colour (Inter
    ×1.22), then examples on the left and a 320 px side column on the right.
  - **Footer (24 px):** dim "HEM version (commit) · GPU · backend" (cut with an ellipsis
    when long), then the **Show at startup** toggle, **Keyboard shortcuts** and
    **Documentation** links (text colour, title colour on hover), and "© 2026 Harcorp
    Industries" right-aligned.
- **Examples:** cards (`hem_ui_card`) in three columns, or two when narrow, 124 px high,
  with 16 px inner padding.
  Each has a dim kicker naming the category (accent for the built-in demo), a title and a
  wrapped dim description. A card loads its example and opens the view that suits it
  (S-parameters for port examples, 3D for the STL mesh).
- **Recent and Tips:** a 320 px side column. Recent files are 60 px cards; files that no
  longer exist are hidden. A scene file's card has its name as title and its folder as body.
  A project's card says what it is from its manifest alone (no chunk is read): its title, a
  kicker with the run's state in words ("Not run", "Paused at step 400 of 1000", "Done",
  "Failed: …"; paused in the warning colour, failed in the alert colour, the others dim) and
  its file and folder as body. Under a project that kept its run or its recording, one row
  of up to three buttons goes straight back into it: **Resume** (primary: opens it and the
  run goes on; only for a run that is not done or failed), **Replay** (the recording plays
  from the first frame) and **Open** (as saved; so does a click on the card). Each button's
  name for screen readers includes the project's title ("Resume Patch antenna"). Tips are
  one-line dim hints.
- **Cards:** `HEADER` fill with an 8 px radius, easing to `HOVER` and `PRESSED` like a
  secondary button. No border, no shadow. The fill is solid, so a card's text keeps its
  contrast whatever the background does.
- **Background** (`src/app/welcome_bg.c`, `shaders/backdrop.wgsl`; PLAN.md Phase 12b item 6):
  the whole page, the brand line and HEM's own menus included, sits on one glass layer over a
  bright, slow background, as in the approved mock-ups: a dark sky (`HEM_COL_WELCOME_TOP` to
  `HEM_COL_WELCOME_BASE`), three soft lights (warm upper left, cool right, deep at the bottom;
  `HEM_COL_WELCOME_*` and their `HEM_A_WELCOME_*` opacities in `theme.h`) drifting and
  breathing on 32, 40 and 36 s cycles, and two faint ripples (rings `HEM_UI_WELCOME_RING_GAP`
  apart, at most 5 % white) growing and fading on a 20 s cycle (the mock-ups' 16 s, lengthened
  to the plan's 20 s or more). It is decoration: no meaning rides on its colours, and no data
  is drawn on it.
  - **Contrast** ([WCAG 2.2](docs/standards.md#wcag) 1.4.3). The page's glass takes its
    adaptive tint from the brightest channel of the background under it, so label and
    label-2 keep 4.5:1 over every frame; label-3 steps up to label-2 on the page
    (`hem_ui_glass_text`), coloured text keeps its solid patch (rule (a)), and cards and
    buttons are solid fills. `unit.welcome_bg` computes the background on the CPU with the
    shader's sums over a 48 × 27 grid every 0.5 s for 400 s, at 1x and 2x, and checks label
    and label-2 on the glass at every point (lowest 11.21:1 and 5.41:1).
  - **No flashing** (2.3.1). Every cycle is 20 s or longer, and no point's relative luminance
    changes by 0.1 within a third of a second even before the glass blurs it (the largest
    change is 0.027; `unit.welcome_bg`).
  - **Pause** (2.2.2). **Pause background** in the header (a secondary button with the pause
    icon, before **Open scene…**; **Play background** when paused) stops it where it is; it
    is in the Tab order, a named button for screen readers, and the same setting as
    Settings > Appearance > Moving welcome background and MCP `app_control` view
    `welcome_motion` (saved in the prefs).
  - **When it moves.** Only while the welcome screen is open on the main window, the window
    has the focus, glass is drawn and motion is not reduced (the system's setting or HEM's
    own), and it isn't paused. Otherwise it holds still where it was (and with glass drawn
    solid the page is solid `HEM_COL_PANEL` as before, the background not drawn at all).
    The state's `view.welcome_background` is `moving`, `still` or `hidden`.
  - **Cost.** While the background is the only thing that moves, the app draws
    `HEM_WELCOME_FPS` (15) frames a second and waits for input between them, instead of
    drawing at the display's rate; still, it goes idle as before. A light's edge moves about
    1 px a frame and the page's glass blurs it by 28 px, so 15 frames look smooth. The
    background is one full-window triangle of a few dozen arithmetic operations a pixel, and
    the page glass is one blur (the live setting, 28 px, with no bend: rule (e)). Over a
    moving background the glass is the live kind; held still, it is static and may bend.
    `gui.idle_welcome` counts the frames drawn in 3 s with it moving (at most 18 a second)
    and `gui.idle_welcome_reduced` with Reduce Motion (at most 4). Measured on an M3 Pro at
    2x, 1600 × 900 logical px, over 10 s: moving, 13.9 frames a second and 0.19 s of CPU a
    second for the whole app; held still (Reduce Motion), 1 frame a second and 0.12 s.
  - **Screenshots.** `gui.smoke_start_glass` (`--welcome-time 16`: the lights halfway) and
    `gui.smoke_start_reduced` (Reduce Motion: the same page, still).
- **Keys:** Esc closes the screen; the menus and the file shortcuts (New, Open, Quit, F1)
  work, other shortcuts are ignored while it is open.
- **Settings:** recent files and the startup toggle are saved in `prefs.txt` in the user
  settings folder (`~/Library/Application Support/HEM`, `%APPDATA%\HEM`, or
  `~/.config/hem`).

### Undo, redo and unsaved changes

`src/app/history.c` keeps the undo steps in the document history that hem-mcp keeps too
(`src/doc/history.c`, docs/suite/cad.md "History"): each step is the change as a pair of
merge patches with a label, not a copy of the scene. An edit becomes a step once the pointer
and the text fields are let go in every window, so dragging a value is one step wherever it
is dragged.

- **Named steps.** Edit > Undo and Redo name the step they take: "Undo Set world end time",
  "Redo Add object plate". An edit made in the panels is named from what changed (one value:
  "Set plate material"; one item added, removed or renamed: "Add object plate", "Rename plate
  to lid"; more: "Edit world"); an agent's edit by the operator that made it ("Add line",
  "Add line and 2 more" for a batch).
- **Memory, not a count.** The history holds as many steps as fit in Settings > Projects >
  Undo memory (16 MiB to 4 GiB, 256 MiB by default); past it the oldest steps are folded
  into the history's starting point and can no longer be undone. A one-value step costs a
  few hundred bytes, so the budget holds far more than the 100 states the app kept before.
- **Kept in the project, when asked.** Settings > Projects > Keep the undo history when saving
  (off by default, so a shared project holds no past edits) saves the steps in the project; it
  then reopens with them.

Undo covers every change to the scene, whatever made it: the panels and inspectors of any
window, the menus, context menus and command palette, the world settings (each a document
operator), and the agent link, since each step is the scene as it then was. What is not part
of the scene changes at once and is not undone: the view (plane, camera, colour map), the
layout, preferences and which objects are hidden in the 3D view.

- **Where:** Edit > Undo and Redo, and their shortcuts.
- **Revert** goes back to the last applied state (one undoable step) instead of reloading
  the file.
- **Title bar:** `<file> (edited) - HEM <version>`, or `Untitled` for a scene without a
  file.
- **Save changes?** Quitting, opening, reloading or loading an example while there are
  unsaved changes asks first: a 460 px card on `HEM_COL_PANEL` over the window dimmed with
  `HEM_COL_BG` at 67 % opacity. Title in the title font, one dim line, then right-aligned
  **Cancel** (secondary), **Don't save** (danger) and **Save** (primary). Esc cancels. The
  panels behind it get no input.
- **Opening from the file manager.** A `.hem` project (or a JSON scene through Open With)
  opened from Finder, Explorer or a Linux file manager, or dropped on HEM's Dock icon, opens
  as File > Open does (docs/hem-format.md, "How the operating system recognises a .hem
  file"). When HEM runs, its main window comes to the front (restored if minimised) and the
  file replaces the scene, after **Save changes?** when there are unsaved changes; Cancel
  keeps the open scene and drops the request. While a question is up, the request waits until
  it is answered. A file that cannot be opened gives the same notice as File > Open ("Could
  not open ..."). macOS and Windows keep one HEM: the file goes to the HEM that runs, never
  to a second window; Linux opens a new window. When HEM starts for the file, the welcome
  screen is skipped, as for a file on the command line. HEM holds one project, so of several
  files opened together the last one is opened, and the log says how many were left. A path
  in any script opens, on Windows too (the command line is read in UTF-16 and converted to
  UTF-8; docs/hem-format.md).
- **Discard the run?** Reset, R, Run on a finished run, and Run or Step with pending edits
  throw the fields, probe traces and recording away. Once the solver has taken a step, the
  same card asks first ("Discard the run at step 1250?") with **Cancel** and one danger
  button named for the action: **Reset**, **Run again** or **Apply**.
- **Undo past the applied state** marks the scene "Edited, not applied yet"; it never
  rebuilds the grid (and so never ends a run) on its own.

### Timeline

`src/app/timeline.c` records the plane on screen while the solver runs (all six components,
up to 600 frames spread over the run, at most 256 MiB of GPU memory) so a run can be
replayed and scrubbed. The solver only runs forward; the timeline replays what was recorded.
Rebuilding the grid, resetting, or moving the plane while the solver runs starts a new
recording (a drag of the Slice slider starts it once, when it is let go). Looking at another plane of a paused or finished run keeps it: the bar comes back
with the recording when the view returns to its plane.

- **Bar:** one 40 px row of glass (a panel over the viewport, no shadow) along the bottom of
  the field view, across its whole width inside the insets, everything vertically centred on
  it. The colour bar is on its own chip above the row at the right: a solid well
  (`HEM_COL_WELL`, radius `HEM_UI_R_CHIP`, 8 px inside), since data is never drawn on glass,
  holding the bar with its tick labels under it; in 3D the volume's colour bar (when a volume
  is shown) is on the same chip with its title over it. Nothing else is drawn in this band,
  and the slice is fitted above the chip, so nothing covers it at zoom 1. The 3D view draws no
  navigation hint line (the user's decision, so the view keeps that space): the gestures are
  in Help > Keyboard shortcuts and the command palette, under Navigate (orbit, pan, zoom,
  select, fit), so keyboard and screen-reader users still find them
  ([WCAG 2.2](docs/standards.md#wcag) 3.3.2, 2.1.1). The order is the same at every width.
  `gui.overlap_3d` and `gui.overlap_3d_narrow` fail if two labels on the view are drawn over
  one another (`--draw-check-here`). It shows once two frames exist. Left to right:
  previous frame, Play / Pause (the one white primary button), next frame, 8 px apart; 16 px;
  the scrubber, which takes the remaining width; 8 px; **Loop and markers** (a "more" button,
  below); 16 px; **Go to** and a typed step field (the
  recorded frame at or before that solver step is shown); the time in JetBrains Mono,
  right-aligned in a fixed width (the run's longest), so the digits never jitter; **Speed**, a
  menu of 0.25x, 1x, 4x and 16x (of 30 recorded frames a second), 30 fps and 60 fps; on the
  right a **Live** status tag (white, pulsing while the solver runs) or, while replaying, a
  **Live** button that returns to the current fields; 16 px, a 1 px divider, 16 px, and the
  **Focus on the working area** button (maximise; restore while in the mode), the row's last,
  drawn whenever the bar is: the row has room for 16 controls (it holds 13 at most, with
  Recorded plane), and `gui.timeline_button_*` check the button lies inside the bar on the
  recorded plane, another plane, replaying and in and out of focus mode, at 900 to 2560 px
  wide and 1x to 2x, in the slice and the 3D view.
  Views without the bar reach the mode from View > Focus on the working area and
  Cmd/Ctrl+Shift+F. The row is padded 8 px. When it is too
  narrow for a 120 px scrubber, Speed goes first, then Go to, then the time; nothing
  overlaps.
- **Everywhere a run is shown:** the bar is on screen whenever there is a recording, in the
  slice and the 3D view, on the recorded plane or not. On another plane it stays usable (the
  probe plot, charts and particles follow the scrubber) and shows **Recorded plane**, which puts
  the slice back on the plane it recorded (also Simulation > Show recorded plane, the command
  palette, and MCP `timeline_seek` `recorded_plane`). Switching between 3D and the slice never
  moves the plane. `gui.timeline_views` runs the demo to its end, then goes 3D, slice, 3D,
  slice, to another plane and back, and fails if the bar goes away.
- **Loop and markers** (`src/app/timeline_marks.c`): a loop between an in and an out point,
  and up to 32 markers, each kept as the solver step of a recorded frame, so they stay put
  while a run goes on recording; a new recording drops them. Setting the in point after the
  out point clears the out point, and the other way round; with only one point set, the loop
  runs from it to the recording's end or from its start. While a loop is set, Play starts at
  its first frame (unless the frame on screen is inside it) and playback goes round it until
  paused. On the track the loop is the track twice as thick (8 px) between two white ticks the
  height of the thumb, played and unplayed as along the rest, and a marker is an 8 px white
  diamond just above the track: shapes and thickness tell them apart, not colour
  ([WCAG 2.2](docs/standards.md#wcag) 1.4.1). They are white rather than the layout canvas's
  orange because the bar is glass over the live view, where a coloured mark would need a solid
  patch (rule (a)); white on glass over a white backdrop is 9.89:1 (3:1 needed, 1.4.11). The
  commands are in one place, the timeline's context menu, which the bar's **Loop and markers**
  button (Tab to it, Space) opens: Set loop in (I), Set loop out (O), Clear loop in
  (Shift+I), Clear loop out (Shift+O), Clear loop; Add marker (M), Remove marker (Shift+M),
  Previous marker (Up), Next marker (Down), Go to marker (a list of every marker by step and
  time) and Clear markers. The same commands are under Simulation > Loop and markers and Go to
  marker, so the command palette and the macOS menu bar find them. I with an object selected
  stays Isolate; Shift+I and the menu still reach the loop then. MCP `timeline_seek` takes
  `loop_in`, `loop_out` (a solver step, or −1 to clear), `clear_loop`, `add_marker`,
  `remove_marker`, `clear_markers` and `marker` (`next`, `previous`), and the state reports
  `timeline.loop` (`in`, `out`, `on`, `first_frame`, `last_frame`) and `timeline.markers`.
  `unit.timeline_marks` tests the points, the markers and playback round a loop;
  `gui.smoke_timeline_row_marks` takes a close-up of the row with a loop and three markers.
- **Still to come:** in the layout canvas the bar runs across the window's whole bottom edge,
  with the side panels ending above it; here it spans the view's width between the panels.
  That changes the window's layout (and so when the panels give up room), and is left for its
  own change.
- **Scrubber** (`hem_ui_scrubber`): one 4 px track, the part played filled white and the rest
  the off-track fill (3.79:1), an 18 px white thumb (the layout canvas's knob); the loop's ticks
  stay 12 px high and the markers sit just above them; click or drag anywhere on it; a named
  slider for screen readers. `gui.timeline_button_*` also check every frame that the bar spans
  the view and the colour bar's chip lies above it inside the view. `gui.smoke_timeline_row`, `_review`, `_narrow` and `_marks` take close-up
  screenshots of the row (`--timeline-shot`).
- **Replaying:** the time turns warn coloured, and the probe plot gets a title-coloured
  marker at the replayed step next to the warn line at the live step. Play runs at the chosen
  speed (30 recorded frames a second at 1x) and stops on the last frame; Play on the last
  frame starts again from the first.
- **Keys:** Left / Right step one recorded frame while the bar is on screen, Shift with them
  ten; J one frame back, K pause, L play; I and O set the loop's in and out point, Shift+I and
  Shift+O clear them; M adds a marker, Shift+M removes it, Up and Down go to the previous and
  next marker; Space runs or pauses the solver; Esc returns to live. The MCP `timeline_seek`
  tool takes `step` (Go to), `speed`, `play` and the loop and marker fields above, and the
  state reports `timeline.step`, `timeline.speed`, `timeline.loop` and `timeline.markers`.

### Agent link

`src/app/agent.c` hosts the MCP server (`src/mcp/`) over HTTP on 127.0.0.1 so an AI agent
works on the scene in the window. Requests arrive on server threads and are carried out by
the main loop once per frame, so every change shows up as it happens. Each scene change the
agent makes is one undo step; its runs drive the app's own Run, and it can ask for a picture
of the window.

- **Agent menu:** Start / Stop link (starting opens the card), Show link details (the
  card), Copy client config. While the link runs, an **Agent on** tag (accent, pulsing
  while the agent works) sits in the top bar; clicking it opens or closes the card.
- **Card:** 392 px wide, at the right of the viewport under the view tabs (8 px below them,
  16 px from the edge), on the normal panel background. Section title "AI agent link", a note (dim while off, accent
  while on), then while on three key–value rows in mono: **Address**
  (`http://127.0.0.1:PORT/mcp`), **Token** and **Activity** (a pulsing "Agent working" tag
  for 2 s after each request, else the request count). Buttons on a 30 px row: **Start
  link** or **Copy client config** (primary, copies a client configuration with the address
  and token), **Stop** (danger, while on) and **Close**.
- **Input:** pointer input over the card never reaches the viewport.
- **Port:** 47800 by default, or any free port when it is taken; `hem --agent-port PORT`
  starts the link at launch and logs the address and token.
- **The user's work comes first:** the agent's `open` is refused while the scene has unsaved
  changes (the agent saves first or asks), and while a Save changes? / Discard the run?
  question is up the agent can look (scene, screenshot) but not change anything.

### Pre-run checks

`src/scene/checks.c` looks at the scene and `checks_block()` in `src/app/panels.c` shows the
result under the run controls in the Simulation panel. They refresh every 15 frames and
right after a load or a fix.

- **All clear:** an accent status tag, **Ready**, with a dim right-aligned line such as
  "14 cells per wavelength at 6 GHz".
- **Issues:** up to four notes (`hem_ui_note`), most severe first. A note is an 8 px dot
  in the level colour (alert for errors, warn for warnings, text dim for suggestions)
  followed by wrapped body text that starts with "Error:" or "Warning:" (suggestions have
  no prefix). A fix, when there is one, is a secondary button below the
  text, indented to line up with it ("Use 2.5 mm cells", "Enlarge domain", "Run for
  1.3 ns", "Add source", "Add probe"). A fix changes the scene and applies it straight
  away.
- **Wording:** say what is wrong and what it does to the result, in one or two short
  sentences, with numbers and units. No jargon where a plain word works ("absorbing
  boundary", not "CPML").
- **Coupling advice** (`src/app/couplings_ui.c`, the first slice of rule C.9's health list and
  of rule A.4's suggestions): under the checks, each place where two physics of the scene
  interact (docs/world.md, "Couplings found, not only declared") is one note that starts with
  what it is in words ("Coupled:", "Proposed coupling:", "Suggestion:"), then the title, the
  estimate with numbers and units, and the reason. Below it, indented like a fix, its secondary
  buttons: the action ("Couple", "Couple both ways", "Turn on Heat") for a proposal or a
  suggestion, and **Not now**. A coupling that is wired already has only **Not now**, in dim
  text, since nothing is wrong. Each button's name for screen readers adds the item's title
  ("Not now: EM losses heat 'slab'"; WCAG 2.2 4.1.2). A button changes the scene as one undo
  step; Not now hides the item until its estimate changes by an order of magnitude. Nothing is
  ever applied, and no module is ever turned on, without the button.
- **Outside the model** (the same file): after the advice, one note per validity warning
  (docs/world.md, "Validity limits") in the warning colour, starting "Outside the model:", with
  the numbers and what to use instead ("Instead: the compressible solver"). No button: the fix is
  a design decision. A world's fields are read for it only while the world is paused or done.

- **Backdrop:** a rounded 8 px card (`shaders/backdrop.wgsl`) with a quiet 22 px dot grid
  and a very soft edge falloff. The 3D view has the card plain, with no dot grid: a grid fixed
  to the screen behind a moving scene read as part of it, and the view has its own ground
  grid on the floor ("3D view navigation"). The slice and the other views keep the dots.
- **Overlays:**
  - Slice outline and axis ticks: accent at reduced alpha.
  - TF/SF box and source markers: warn. A source marker pulses while it is radiating.
  - Probe markers: accent.
  - Info text: title colour at the top left, with a dim second line.
- **View markers** (`slice_markers()` in `src/app/panels.c`): a source is a 12 px diamond,
  a probe a 12 px ring (12 segments, not the 22 of large circles) with four ticks.
  - Only markers on the plane, or one cell from it (at 47 % opacity), get a glyph. Markers
    further off are 2 px dots at 27 % opacity with no name, at most one per 3 px bin, so a
    scene with thousands of sources costs no more than the view's area.
  - A marker on the plane is named right of its glyph, else left, above or below: the
    first place wholly in the view that covers no other label (the axis lengths, the header,
    the colour bar, TF/SF and the names already placed). A name with no clear place is
    left out.
  - With more than 40 markers on the plane (`HEM_VIEW_NAMES_MAX`), no names are drawn. The
    pointer readout names the marker under the pointer (within 10 px) instead, after the
    value: "X 3 mm  Y 4 mm  Ez +1.2 V/m  ·  w1234".
  - The axis caption is drawn after the markers, so a glyph never covers it.
  - All markers go into the overlay's one command buffer, so they reach the GPU in one draw
    call.
- The legacy **Effects** toggle (scanlines and vignette) is off by default.

### 3D view

`src/app/view3d.c`, `shaders/view3d.wgsl`. Rendered offscreen with 4× MSAA and depth, then
composited (premultiplied) over the backdrop card, plain here (no dot grid; the ground grid
takes its place).

- **Shading:** two-sided head-light diffuse with a soft rim. No specular, shadows or
  gradients.
- **Object colours:** PEC `#A9B4C0`. Other materials cycle `#4FA3FF`, `#FF8A3D`, `#B07CFF`,
  `#3DD6C6`, `#F2D04B`, `#FF5C8A` by material index. Resistive sheets are `#D49A5A`.
  Vacuum objects, which carve holes, are drawn as a dim outline only.
- **Selection:** the fill is mixed 55 % toward accent, with an accent bounding box.
- **Lines:**
  - The domain box is text colour at 55 %, and the PML outer box is text dim.
  - The TF/SF box is warn, and the far-field box is `#4FA3FF`.
  - The axis triad at the domain minimum uses X `#FF5C5C`, Y accent and Z `#4FA3FF`.
- **Markers:** sources are warn octahedra, probes `#3DD6C6`, and ports warn boxes. They're
  part of the scene's mesh, built again only when the scene changes, and have no names, so
  thousands of them cost one draw call and no UI vertices.
- **Field slice:** the live slice texture is drawn in place at 85 % opacity.
- **Navigation:** the gizmo and the column under it at the top right, the corner label at
  the bottom left and the ground grid (see "3D view navigation" below). There is no toolbar
  row: the old Fit and X / Y / Z buttons are the column's **Frame all** and the gizmo.
- **Input:**
  - Drag (or two-finger scroll) to orbit; Shift or Option/Alt + drag, Shift + two fingers,
    or right- or middle-drag to pan; pinch, the wheel or Cmd/Ctrl + scroll to zoom; a
    two-finger rotation turns the view (macOS).
  - A click (under 4 px of travel) selects the object, source or probe under the pointer
    by ray casting against the exact shapes. STL meshes are tested per triangle, and thin
    wires and sheets get a 7 px tolerance. Clicking empty space clears the selection.

### 3D view navigation

`src/app/cam3d.c` (the camera as plain maths, `unit.cam3d`), `src/app/view3d.c`, the
`view3d_overlay` part of `src/app/panels.c`. The approved design (option A of the 3D view
review): the view's corner keeps the controls that turn and frame the camera, the way
modelling tools do, and nothing sits over the scene's top edge but the tabs.

- **Axes.** Right-handed coordinates with Z up ([ISO 80000-2:2019](docs/standards.md#iso-80000-2)), the
  colours of the axes `HEM_COL_AXIS_X` (red), `_Y` (green), `_Z` (blue), always with a
  letter or a name beside the colour ([WCAG 2.2](docs/standards.md#wcag) 1.4.1). The six
  views: **Right** from +X (Y to the right), **Left** from −X, **Back** from +Y (X to the
  left), **Front** from −Y (X to the right), **Top** from +Z (X right, Y up), **Bottom** from
  −Z (X right, Y down); Z is up in the four side views. The mock-up named +Y "front"; that
  would make the frame left-handed with X to the right and Z up, so front is −Y here.
- **Gizmo** (top right, 12 px down like the tabs): a 132 px square at 1x, scaled with the
  interface size, as large as the room right of the tabs allows and never under 100 px (the
  tabs keep that room, wrapping to two rows sooner in 3D). Drawn bare on the view, with no
  disc or glass behind it: three axis lines (3 px) from its centre to the filled **+X**,
  **+Y**, **+Z** circles (15 px radius) with their letter in near-black, and the hollow
  **−X**, **−Y**, **−Z** circles (12 px radius, a 2.5 px rim in the axis colour over a 14 %
  fill). It turns with the camera; the circles are drawn back to front, so the nearer is on
  top, and a letter is left out where a nearer circle covers its own. Every line and circle
  has a 1.5 px near-black halo at 75 %, so it keeps 3:1 against the bright field or a white
  object behind it ([WCAG 2.2](docs/standards.md#wcag) 1.4.11). The circles are exact at any
  size because the 3D view draws them, as part of its picture, after its image
  (`hem_view3d_mark_*`, `fs_mark` in `shaders/view3d.wgsl`); the letters are the app's text
  on top. The UI renderer's 8 px radius cap ("Corner radii") still holds for every component:
  these are marks in the view, like its markers and the far-field sphere, not components.
  - Under the pointer or the keyboard ring a circle grows by 3 px and gets a white ring; a
    negative one fills near-black and shows its name (−X). The tooltip reads "Look from −X
    (left)"; the accessible name "Look from minus X (left)".
  - A click looks along that axis from that side; a click on the side already looked from
    (the circle in the middle) looks from the opposite side. A drag anywhere on the gizmo
    orbits like a drag on the view; while it is dragged a faint disc (22 %) shows the area.
  - The camera eases there in 0.28 s (smoothstep, the short way round), at once under the
    system's reduce motion (or Settings > Appearance > Reduce motion).
- **Column** (under the gizmo, 12 px below it, one glass panel with 6 px padding): icon
  buttons of 40 px (WCAG 2.5.8: at least 24 px), the camera's group, a 1 px divider, then the
  display's: **Orthographic / Perspective** (a box in perspective while perspective, a square
  with a cross, on the white primary fill, while orthographic; named "Orthographic (now
  perspective)" or "Perspective (now orthographic)"), **Frame all** (the domain, from the
  same direction), **Frame selected** (the object, source or probe selected; a notice when
  nothing is), then **X-ray** and **Slice** (toggle buttons, pressed state for screen
  readers, the white fill while on) and **Volume** (on while a volume shows; it opens a glass
  popover left of it with Off, Cloud, Isosurfaces, Cloud + isosurfaces, the current one
  primary, closed by a choice or a click elsewhere; B still cycles them). Each has a tooltip
  with its key. In a short view the buttons shrink to 28 px; when even that does not fit
  above the bottom band, the column becomes two columns of three with the divider between.
  It never reaches the timeline or the volume's colour bar and its title.
- **Order.** Tab goes from the view tabs to the gizmo's circles in a fixed order (+X, −X, +Y,
  −Y, +Z, −Z, whatever their depth), then the column top to bottom, then the timeline
  ([WCAG 2.2](docs/standards.md#wcag) 2.4.3); Space or Enter acts.
- **Projection.** Orthographic keeps the perspective view's height at the target, so
  switching keeps the scene's size; its rays are parallel, so picking, the slice, the volume's
  ray marching (rays start on the near plane, `shaders/volume.wgsl`), the shading's view
  direction and the far-field and TF/SF boxes all follow it. The eye stays outside the scene
  at any zoom. Top and bottom are exact (pitch ±90°): the camera keeps no roll there.
- **Corner label** (bottom left, above the timeline): the view, " · ", then Perspective or Orthographic,
  the view one of the six names or "User view" off them ("Top · Orthographic"), and under it,
  dim, the grid's spacing ("Grid 10 mm").
- **Ground grid:** lines on the XY plane at the domain's floor (z = the domain's lowest z),
  so it lies under the scene and never cuts through it; 40 spacings each way about the point
  under the camera's target, snapped to the spacing; the spacing is the 1-2-5 step that keeps
  lines at least 24 px apart at the target (`hem_grid_spacing`), shown in the corner label;
  every tenth line brighter (34 % against 16 %), all fading out towards the edge; the X axis
  (y = 0) red and the Y axis (x = 0) green where they cross it. View > Ground grid, Alt+G,
  MCP `grid`; kept in `prefs.txt` (`grid3d`).
- **Keys** (they show the 3D view): the axis views as on a numeric keypad, 1 front, 3 right,
  7 top, with Cmd/Ctrl the opposite side (back, left, bottom), 5 perspective or
  orthographic, from the keypad or with Alt (Option) on the number row, since plain 1, 2, 3
  pick the slice's plane; Home or F frames everything, Shift+F (or the keypad's decimal
  point) the selection. View > Look from, Orthographic, Frame selected and Ground grid have
  them too, and MCP `app_control` `view` takes `look_from`, `projection`, `frame` and `grid`
  (docs/mcp.md).
- **Tests:** `unit.cam3d` (both signs of every axis view and their screen axes, the
  projections against the picking rays, the gizmo's layout and hit test, the grid's steps);
  `gui.gizmo_*` (a scripted pointer clicks the ends, the flip, a drag and Orthographic at 1x,
  narrow, 200 % and 2x); `gui.smoke_3d_top_ortho`, `gui.smoke_3d_narrow`,
  `gui.smoke_3d_2x`, `gui.smoke_3d_volume_menu` (screenshots); `gui.a11y_3d_*` (the walk
  over the gizmo and the column); `gui.agent_view3d` (MCP).

### Sketcher

`src/app/design_ui.c`, with the document side in `src/cad/` (docs/suite/cad.md, "The app:
placement of the Sketcher", the owner's approved placement). The Sketcher belongs to the
**Modelling** capability. Everything it changes is a document operator (`variable.*`,
`datum.*`, `sketch.*`) run through `hem_inspect_run`, so the app and MCP make the same calls and
undo the same steps (`unit.operator_parity`, `unit.option_parity`).

- **Scene tree.** A **Design** group after World, with three rows, **Variables**, **Datums** and
  **Sketches**, each followed by its items: a variable as `width = 30 mm`, a datum with its
  kind, a sketch with its state in words (`Sketch1 · Fully defined`, `· 2 degrees of freedom`,
  `· Over-defined: D3 conflicts with K7`). Selecting a list row shows its count and its add
  buttons (Add variable; Add plane, axis, point or coordinate system; New sketch); selecting
  an item shows it in Properties.
- **Properties of a variable**: name (renaming it renames it in every expression), expression
  with units, description, its value in words (`30 mm`, or the error), the items that use it,
  and Delete variable (refused while used, with the users named).
- **Properties of a datum**: name, kind, how it is placed (fixed; offset from a plane; through
  three or two points) with only the fields that method uses, the base plane and the offset as
  an expression, the world frame it is placed in, description, Delete datum.
- **Properties of a sketch**: name, plane (XY, YZ, ZX or a plane datum), its state as a tag in
  words and colour (text colour when fully defined, the warning tone when redundant, the error
  tone when conflicting; never colour alone, WCAG 2.2 1.4.1), **Show free points** (lists the
  free entities and their degrees of freedom), **Constraints and dimensions** (each row:
  name, kind, what it holds, a dimension's value, and `Conflicting` or `Redundant` in words;
  picking one opens its value as an expression field with units, Driving, and Delete), and
  **Geometry** (each entity with its kind, `construction` and `free` in words; picking one opens
  its name, Construction geometry, its position or radius, and Delete geometry; Shift or
  Cmd/Ctrl adds to the picks). Then Description, Solve again and Delete sketch.
- **Expression fields** keep what is typed until Enter or leaving the field, then run the
  operator; a value the document refuses (an unknown variable, an angle where a length is
  needed) leaves the document as it was and says why under the page ("Not changed: ...").
- **Design tools** (under Properties until the left panel's Tools tab lands): every operator
  of the variable, datum and sketch categories, ranked by relevance to the selection
  (`hem_operator_relevant`): with geometry picked, one tool per constraint that takes it
  (two lines: Parallel, Perpendicular, Collinear, Equal, Angle, Distance), added with one
  click; then the rest under **Other design tools**. Each row shows the tool's name and default
  key; choosing a tool opens its description and its parameters, drawn from its option set
  (text, choices, yes / no / default), with **Run** and **Close**. Nothing opens over the view.
- **Starting a sketch** is never more than one step away while Modelling is on, and every
  way runs `sketch.create` (one undo step, as MCP runs it), then opens the new sketch in the
  Sketch view: the Sketch view's **Start a sketch** card (the XY, YZ and XZ planes; XZ is the
  document's ZX plane), **Insert > New sketch** (on XY; also in the Scene panel's Insert list
  and Find a command…), the Tools tab's **New sketch** (listed with nothing or a sketch
  selected), the dashed **New sketch** row right under the sketches in the Design group (on
  XY), and the Sketches row's New sketch. Turning Modelling on (File > Capabilities, the
  Capabilities page, an undo or an agent's `project.capability.set`) opens the Design group of
  the scene tree, so its Sketches and New sketch are in view.
- **Edit sketch** (the sketch page's first button, a double click or Enter on its row in the
  Design group, or Edit by its name in the Sketch view's empty state) opens the **Sketch view**
  (`src/app/sketch_view.c`): a working-area view whose **Sketch** tab is there whenever
  Modelling is on, also in view windows. With no sketch open it shows its empty state, the
  owner's **Start a sketch** card: floating glass in the middle of the view with the title,
  "Pick the plane to draw on. You can change it later in Properties.", three plane tiles side
  by side (each the plane drawn in its normal's axis colour, its name, "top, normal to z" /
  "side, normal to x" / "front, normal to y"; screen readers get "New sketch on the XY plane"
  ...), **Or keep working on one** with a row per sketch (a dot, its name, its plane and state
  in words: "fully defined", "3 left to define"; the dot in the colours the view draws defined
  and free geometry in, so never colour alone; and an **Edit** button, named "Edit Sketch1",
  primary as the mockup has it: each starts the sketch's own view), and under a hairline where
  else New sketch is. Rows that do not fit are counted in the caption ("2 more in the Design
  group"). Every control is in the Tab order, at least 24 × 24 px, its colours from the tokens
  (`HEM_COL_RAISED` tiles and rows, `HEM_COL_HOVER` and `HEM_COL_PRESSED` states, hairlines of
  `HEM_COL_TEXT` at `HEM_A_SK_EDGE`, the planes in `HEM_COL_AXIS_*`). Deleting the open sketch,
  or undoing its creation, leaves the empty state; turning Modelling off closes the sketch and
  the tab. It looks straight at
  the sketch plane: the 3D view's grid in 1-2-5 steps with the plane's x axis in red and y in
  green, each with its letter; the right or middle button pans, the wheel zooms about the
  pointer, F fits the sketch into the room the bars leave; no orbit.
- **The toolbar** (the owner's Main mockup, which revises the earlier "no tool rows over the
  view" for the Sketch view only; `src/app/sketch_ui.c`), always there while a sketch is
  open, on glass with Harc tokens: a **rail** down the left with the drawing tools (Select,
  Line, Polyline, Rectangle, Circle, Arc, Ellipse, Spline, Point) and, under a separator, the
  **Construction geometry** switch; a **bar** along the top with the constraints (Coincident,
  Horizontal, Vertical, Parallel, Perpendicular, Equal, Tangent, Fix), **Dimension**, **Edit ▾**
  (Trim, Extend, Split, Offset, Mirror, Fillet, Chamfer, Pattern), Undo, Redo and the primary
  **Finish sketch**. Buttons are 44 × 44 px with a 20 px icon drawn as vectors; the active tool
  is filled with the primary colour (and told to screen readers as selected); a tool that needs
  a selection is dimmed and disabled, and its tooltip says what to select. Hovering a button
  shows a glass card with its name, its key and one line on how to use it. When the bar does
  not fit, the constraints fold into a **Constrain ▾** menu, then Undo and Redo into **More**,
  then Finish sketch keeps only its icon; a short view puts the rail in two columns. No label
  is ever cut.
- **Guidance.** A **hint line** at the bottom names the tool and its step ("Line · Click the
  end point") with the keys that help now (0-9 length, Tab angle, Esc end, ? keys), dropping
  key hints before it would cut anything; screen readers hear it as a polite status. While a
  tool draws, **value fields** beside the pointer show the live length and angle (width and
  height for a rectangle, radius for a circle or arc): typing a number starts them, Tab moves
  to the next, Enter places the point there, and a typed length is kept as a length dimension
  (a level angle as horizontal or vertical). A bare number is in millimetres or degrees; any
  expression with units works. The snap cue names its kind.
- **State.** Geometry is drawn in the state colours (roles `HEM_COL_SK_UNDER`, `_DEFINED`,
  `_CONFLICT`): under-defined in blue, fully defined in near-white, clashing in orange and
  dashed, so colour is never the only cue; a **Sketch state** legend above the hint line at
  the right shows the three and the count left to define ("2 left to define", "Fully defined",
  "3 constraints clash"). A clash opens the **conflict card** at the right: "These three can't
  all hold", each clashing constraint in words (`Length 32 mm · D4`) with **Remove**, and the
  undo key.
- **Geometry** in the view: free points as rings (filled when defined), construction geometry
  dashed, picked geometry thicker on a dark halo; Show free points rings each free point.
  Every curve is drawn whole at every zoom, however many points its tessellation has. The
  agent's view state gives `curve_points`: on the last frame, the solid curves' points
  `tessellated` and `drawn`, which are equal (`gui.agent_sketch_extremes` checks this for a
  circle of radius 1e6 m zoomed far in).
- **Direct manipulation.** In Select, dragging a point or a curve moves it as far as its
  remaining freedom allows (`sketch.drag`, which takes a curve as `entity` with `from`, where
  it was grabbed). Dragging on empty space draws a selection box: from left to right it is
  solid and takes what lies wholly inside, from right to left it is dashed and takes what it
  crosses; Shift adds to the selection, Delete removes it. A right click that does not move
  opens a menu on glass at the pointer with what fits the selection: the constraints that
  take it, Dimension, Make construction, Trim, Extend or Split there, the editing tools that
  take it, and Delete; on a constraint, Change value and Delete constraint; on nothing, Zoom
  to fit, the grid, Undo, Redo and Shortcuts. F zooms to fit; G, the rail's Grid switch and
  the menu show and hide the grid (snapping to it stays).
- **First-use tip.** The first time a sketch opens, a small glass card right of the rail says
  how to start ("Pick a tool on the left, or press its key ... Press ? for every key"); Got it
  closes it for good (the preferences keep it).
- **Smoothness.** While a sketch is open in the Sketch view and the run goes, the run keeps to
  the drag's frame budget (`HEM_SIM_DRAG_BUDGET`, the same as for any drag), so the frame
  stays for sketching; the Simulation panel says "The run slows down while you draw, so
  sketching stays smooth. It goes back to full speed when you stop." A drag's solve that takes
  longer than its 8 ms budget lets the next frames pass with the last good shape, and the hint
  line says "Solving...", rather than holding the frame.
- **Accessibility.** Every tool, constraint and menu row is a named button or menu item of at
  least 24 × 24 px in the Tab order; the canvas follows the toolbar in the Tab order and is
  described in words; disabled tools say what to select; the hint line is a polite live
  status; the value fields are text fields screen readers can set. Nothing in the view
  animates, so Reduce Motion has nothing to stop; Increase Contrast draws the glass solid and
  every curve as thick as a clashing one.
- **Constraint badges and dimensions.** Each geometric constraint is a 24 px badge with its
  icon by what it holds; hovering one names it on a card ("Horizontal · L1", what it keeps,
  "Click to select it; Delete removes it") and lights its curves; the selected or hovered badge
  is filled; a clashing one has a dashed orange ring, a redundant one a dashed ring in the
  warning tone. Dimensions keep their lines and values (`width = 30 mm`, `R 4 mm`, `30°`; a
  driven one in brackets; a clashing one orange with `!`). A double click on a dimension's
  value edits it in place (an expression with units or variables; Enter sets it, Esc leaves
  it); Dimension on picked geometry adds the dimension that fits and opens its value.
- **Keys in the Sketch view only** (they never reach the app's own shortcuts while it has a
  sketch open, so the global keymap is unchanged): Select (Esc), Line (L), Polyline (P),
  Rectangle (R), Circle (C), Arc (A), Ellipse (E), Spline (S), Point (.), Dimension (D), Trim
  (T), Offset (O), Mirror (M), Construction geometry (X), Fit (F), Grid (G), and **?** for the
  **shortcut sheet** (the owner's Shortcuts mockup). The constraints act on the picks:
  H, V, Shift+C coincident, Shift+O point on curve, Shift+P parallel, Shift+N perpendicular,
  Shift+T tangent, Shift+M concentric, =, Shift+S symmetric, Shift+F fix, Shift+D length,
  Shift+R radius, Shift+A angle. Delete removes the picks or the picked constraint. Esc steps
  back: a value being typed, the clicks of the tool, then the tool (back to Select), then the
  picks, then Finish sketch, which returns to the view shown before.
- **Editing tools** (`sketch.trim`, `extend`, `split`, `offset`, `mirror`, `fillet`,
  `chamfer`, `pattern`, wrapping `src/cad/sketch_edit.c`): Trim, Extend and Split are tools
  that act on the curve clicked; Offset, Fillet, Chamfer and Pattern act on the selection and
  ask for their value in a card over the hint line; Mirror mirrors the selection about the
  line picked last. Kept geometry keeps its id, new geometry records its origin, and the
  constraints an edit breaks are removed and listed in the result.
- **Snapping** (`src/cad/snap.c`) while a tool draws: the cue is a marker shaped by its kind
  (a square at an end point, a triangle at a midpoint, a circle at a centre, a cross at an
  intersection or on a curve, a dashed guide for alignment) with its name on a chip. A snap
  becomes a constraint: coincident at an end point, midpoint, point on the curve, horizontal or
  vertical when aligned. A tool's whole addition, with those constraints, is one undo step.
- **Dragging a point** (Select) runs `sketch.drag` as the pointer moves: the point follows as
  far as the constraints allow; the drag is one undo step.
- **The 3D view** draws every sketch as curves on its plane (the open one thicker,
  construction geometry dashed), under the navigation gizmo.
- The Sketch view is described for screen readers and agents as an image ("Plate on XY: 8
  entities, 7 constraints; fully defined"); everything it does is also reachable from
  Properties and the tools, by keyboard and through `app_ui_act` (`gui.agent_sketcher_*`).
- Every row, field and button is in the Tab order, named for screen readers and at least
  24 × 24 px (`gui.a11y`).

### Volume

`src/app/volume.c`, `shaders/volume.wgsl`, helpers in `src/io/volume_map.c`. The 3D view can
show the field inside the domain as a volume, not only one slice.

- **Data:** a compute pass samples the live field (the slice's component) at grid nodes into
  a 3D RGBA8 texture holding the value already shaped for display (the slice's linear 0.6
  gamma or log scale over its range; signed components as 0.5 ± half), so 8 bits are
  enough and the hardware filters it. At most 256 texels per axis and 8 M in all: larger
  grids take every 2nd, 3rd… node, the same stride on every axis. The absorbing layers are
  left out unless Display > Absorbing boundary is on. Rebuilt when the step, the component,
  the scale or the range (to ~1 %) changes. The range follows the volume's own maximum
  like the slice's auto range (sources' own cells left out), or the manual range.
- **Drawing:** after the geometry pass, a full-screen pass ray-marches the box of the
  sampled nodes into the resolved 3D image (premultiplied, front to back). Rays stop at
  the depth of the solid geometry (read from the multisampled depth buffer), so objects
  hide the field behind them; in X-ray mode nothing writes depth and the whole volume
  shows through. The start of each ray is jittered per pixel against banding. Rays stop
  early at 98.5 % opacity.
- **Cloud:** emission and absorption with exactly the slice's colour map, so the colour
  bar reads the same. Opacity per cell rises over 0.15 above the threshold to the opacity
  setting and is corrected for the step length.
- **Isosurface:** the first sample past a level, refined by bisection, shaded with the
  view's head light from the gradient (two-sided, soft rim). Magnitudes: accent green, the
  second level warn amber at 35 % (Viridis and Cividis: the map's colour). Signed components: amber
  where positive, cyan where negative, the second level lighter. 85 % opaque, 55 % over a
  cloud.
- **Quality:** Fast, Balanced, Fine: 160, 320, 640 steps at most, 1, 0.6, 0.35 texels a
  step. While the camera moves or the solver runs, half the steps at twice the length.
- **Legend:** the slice's colour bar bottom right with the volume's range, and left of it
  on the labels' row (the timeline sits above) a dim line naming the component and the
  isosurface levels.
- **Shortcut:** **B** cycles off, cloud, isosurface, both (from the slice view it opens
  3D with the cloud).

### Charged particles

`src/app/particles_view.c`. The solver keeps its particles on the GPU. At most five times a
second while the run moves, the GPU sums the kinetic and field energies (one value per 256
particles or nodes comes back) and picks an even sample of up to 200,000 particles for
drawing; both are read back asynchronously, so the app and the solver never wait for them.

- **On the slice:** particles within a slab around the plane (2 cells across by default;
  Display > Particles) are 3 px squares at 92 % opacity under the source and probe markers,
  at most 30,000 (a larger sample is thinned evenly).
- **In 3D:** up to 40,000 small crosses (0.6 cell) drawn with the line pipeline.
- **Colour by energy** (default): kinetic energy on a log scale from a decade below the
  slowest to a decade above the fastest, on a ramp of its own so particles stand apart
  from the field maps: `#5B2A9B` → `#B0368F` → `#F05F5A` → `#FFAA66` → `#FFF3B0`.
  **Colour by species:** `#4FA3FF`, `#FF8A3D`, `#3DD6C6`, `#F2D04B`, `#FF5C8A`, `#B07CFF`.
- **Legend:** at the bottom right above the field's colour bar (in a narrow viewport above
  the timeline): a dim title ("Particle energy, 2-cell slab"), a 180 × 8 px ramp and its
  end values in eV with SI prefixes; by species, a square and the name per species.
- **Particles plot** (under the probes in the right column): the plot well (72 px) with
  count, kinetic and field energy over the run in trace colours 1 to 3, each scaled to its
  own largest value, then rows with a colour square, a label and the value in mono:
  Particles, Kinetic energy, Field energy, and Current into each of the first six metal
  objects (from the collected charge between the last two reads). A warn line says how
  many were dropped when the store is full.
- **Colour by particle:** one of the species colours per particle (its id), so single
  particles can be followed through a replay.
- **Colour by plastic strain** and **Colour by stress** (material points of the material
  point method): the frame's plastic strain or von Mises stress on the energy ramp, from zero
  to the frame's largest, which the module's legend line names ("sand: 2,048 at 0.4 s (frame
  20 of 30, latest), stress to 2.1 kPa"); other particles sit at the ramp's low end, and
  charged particles keep their energy.
- **Colour by pressure:** SPH ([Monaghan 2005](docs/standards.md#sph)) liquid and wall particles (method `sph`) on the energy ramp,
  linear from the frame's lowest to its highest pressure; each module's legend line adds the
  range ("water: 1,418 at 120 ms (frame 12 of 60, latest), pressure −52 Pa to 1.31 kPa").
  Particles without a pressure (charged particles, other methods) keep the energy colouring.
- **Colour by rotation (grains)** and **Colour by contacts (grains)**: grains of particle
  modules on the energy ramp by their angular speed (0 to the fastest of the frame) or by their
  contacts with other grains (0 to 12); a dim line under the modules' lines in the legend says
  which ("Grains by angular speed, 0 to the fastest"). Other particles take the ramp's first
  colour.
- **Particle modules** (the `lagrangian` world module, docs/physics/particles.md): the 3D
  view draws them with the same crosses and colours as charged particles: one renderer for
  every source, up to 40,000 crosses in all (each source thinned evenly), 0.6 of the smallest
  cell. They come from the frame each module recorded last (frames are taken every
  `record_interval`, by default at every window), or from an earlier frame: Display >
  Particles has **Follow the latest frame**, **Earlier frame** and **Later frame** (stepping
  past the last frame follows the latest again); colour by energy is the speed on the energy
  ramp, from zero to the frame's fastest. The legend gets one dim line per module (at most
  three) above the ramp: "dust: 4,000 at 1.2 s (frame 25 of 40, latest)". The agent link
  takes `particle_color` (`energy`, `species`, `id`, `plastic_strain`, `stress`, `pressure`, `rotation`, `contacts`) and
  `particle_frame` (-1 follows the
  latest) and lists `particle_modules` (name, frames, the frame shown, its time and
  particles) in its state; projects keep the colouring and the frame shown.
- **Editors:** Particle settings (most particles, seed, static E and B, hold voltage, and
  "Collisions with a gas": the gas from the `collisions` option set, then one "Collisions of
  [species]" group per set from `collision_set`, each with Remove set, and Add electron set /
  Add ion set buttons that pick the first species of the right sign without a set),
  species (kind: electron, positron, proton or custom; charge in e; mass in kg; weight) and
  particle sources (type; species; a beam's disc, direction, energy, current and optional
  current waveform; a plasma's box, density, temperature and drift; a cathode's direction,
  plane, area and energy) use the property editors and their SI units (eV, A, T, V/m).

### Results views

- **View switch:** a segmented control in the viewport's top-left corner (every view: the
  top-right corner stays free, for the 3D view's gizmo) switches between
  **Slice**, **3D**, **Far field**, **S-parameters**, **Photons**, **Sound**, **Flow** and
  **Structures** (`src/app/results.c`), each only while its capability is on ("One tool,
  not a bundle", rule A.1: Slice and 3D always; Far field and S-parameters with
  Electromagnetics, Photons with Particles, Sound with Acoustics, Flow with Fluids,
  Structures with Structures). A view whose capability is turned off goes back to the Slice;
  asking for it (`--view`, the command search) turns its capability on. Its names are never shortened: each segment is as
  wide as its name plus 12 px on each side (`hem_ui_segmented_fit`), so all eight take one
  row (about 520 px at 1x) while the view has room for them. In a narrower view the switch
  wraps into two rows (all eight: four and four, Slice to S-parameters, then Photons to Structures), 56 px
  high, as the S-parameter legend wraps; the indicator slides between the rows, and the
  overlays under it (the agent card, the slice) move down with it. The other views replace the field slice and keep the same rounded card
  behind them.
- **Flow view** (`src/app/flow_view.c`): its quantity list holds only what the module publishes,
  so a compressible run adds **Mach number** (viridis, like every magnitude) and its side bar
  swaps the lattice Boltzmann solver's relaxation time for the density range (kg/m³), the sound
  speed and the gas's heat capacity ratio, each row with its unit. Agents pick the same quantity
  with `app_control` view `flow_quantity: mach`.
- **Empty states:** when there is nothing to show, the view gives a centred title-colour
  line and a dim hint naming the scene block or example that would enable it.
- **Far field:**
  - A polar plot of bistatic RCS ([IEEE Std 686-2024](docs/standards.md#rcs)) over a 40 dB range, with rings every 10 dB and spokes
    every 30°. The two great-circle planes (φ 0°/180° and φ 90°/270°) are drawn as trace
    colours 1 and 2.
  - A segmented frequency picker.
  - A side bar with peak, backscatter and forward values in mono.
  - Computed after the run across frames, 10 ms a frame, with its progress shown: each cut's
    91 directions in batches (`hem_nf2ff_rcs_many`), as many as the frame's 10 ms takes at the
    last batch's pace, so the UI keeps its frame rate while the pattern fills in about a tenth
    of the time one direction at a time took.
- **S-parameters:**
  - **Run sweep** (primary) drives each port in turn and turns into **Cancel sweep**
    (danger) with a pulsing warn tag while it runs.
  - |S| (dB) and phase are plotted against frequency, with a Smith chart of the S_ii
    terms. Every frequency of the sweep is drawn, however many there are, in pieces of 4096
    points that share their end points (a Nuklear polyline counts its points in 16 bits).
    The accessible table of the traces lists the first 2048 frequencies.
  - Clicking a legend entry toggles its trace. The legend wraps onto more rows when the
    ports don't fit on one.
  - Hovering a plot shows a cursor readout box (`HEADER` fill, 6 px radius, mono text in
    the trace colours) and marks the same frequency on the Smith chart.
- **Photons** (`src/app/photons_view.c`), light as particles on a photon detector:
  - A segmented **Photons / Intensity** switch, a detector picker when there is more than
    one, **Replay** and **Export .csv** (secondary buttons).
  - The detector plane in a well: photons appear one by one and build up the pattern, on a
    logarithmic clock from 1 to all events over 6 s (Replay starts again). The newest 400
    photons are near-white `#EBFFF0` dots (3 px); older ones merge into a viridis
    density grid (about 2,400 cells, so the draw list stays within 16-bit indices).
    Intensity shows the flux on the same grid. A thin plane (a 2-D scene) is stretched to
    half the well's height, and the axis label says so. Plane extents are labelled in mm in
    the small font.
  - Below it, photons per bin along the detector as accent bars (alpha 170) against the
    count the flux predicts as a warn line, with a legend (Detected / Predicted by the wave).
  - A side bar (when the view is wider than 700 px) with the detector name, frequency,
    photons shown / drawn, energy and photons per hertz, and photon energy in mono, and a
    dim note that the picture is semi-classical.
  - Empty states: no detector in the scene, not applied yet, and no light at the detector
    yet. The app draws at most 100,000 photons; the export writes the scene's full count.
- **Sound** (`src/app/sound_view.c`), the scene's acoustics modules (the world of the scene
  runs in the app: `src/app/world_run.c`, a few windows per frame within 12 ms):
  - A run bar: **Run world** (primary, play icon; **Pause** with the pause icon while it
    runs), the world's state and time in text dim (the error in alert red when it failed),
    and **Rebuild** (secondary).
  - The probe's pressure over time above its spectrum, each in a well with the small-font
    title above its top-left corner. The pressure is drawn as one minimum and maximum per
    pixel column (trace colour 1, 1.2 px), so a long impulse response stays within the
    draw list; **Pressure in dB** (context menu) shows its level instead, 80 dB deep. The
    spectrum (trace colour 3, 1.5 px) is the level of the Fourier transform in dB re
    20 µPa/Hz on a logarithmic frequency axis from the time step's Nyquist frequency down
    three decades, 60 dB deep, with decade lines brighter.
  - A side bar (when the view is wider than 760 px) in a `HEADER` card: **Room
    acoustics**, a table of EDT, T30 (T20 when the decay is shorter), C80 and D50
    ([ISO 3382-1:2009](docs/standards.md#reverberation-time)) for the
    whole band (title colour) and each octave from 63 Hz to 8 kHz (text colour), an em dash
    where the decay is too short to measure.
  - Hovering a plot replaces the module, probe and sample count in the top-right corner with
    the time and pressure, or the frequency and level, under the pointer.
  - The context menu exports the probe's series (.csv), what it hears (.wav, 48 kHz, -1
    dBFS) and the room acoustics (.csv), picks the probe and what is shown, and runs or
    rebuilds the world.
  - Empty states: no acoustics module in the scene (the hint names
    `examples/world/acoustics_room.json`), and no sound recorded yet.
- **Structures** (`src/app/struct_view.c`, its model in `struct_model.c`), the scene's
  structures module (docs/physics/structures.md, "In the app"):
  - The run bar of the Sound view, then the controls in groups that flow left to right onto
    as many rows as the view's width needs: **Show** (a combo of the twelve quantities),
    **Plane** (a segmented x / y / z) with its position (a value field in metres),
    **Deformed shape** (a switch), **Scale** (a value field) with **Auto** (primary while the
    scale is automatic, secondary once one is typed), and for a modal analysis **Mode** (a combo
    of the modes with their frequencies). The value fields have accessible names of their
    own ("Plane position", "Deformation scale"); the others are named by their labels.
  - The plane in a `WELL` card, a pixel per cell in the Flow view's colour maps, void cells
    empty. With the deformed shape the card fills the plot area, the plane keeps 12 % of its
    size free on each side, its undeformed picture is drawn at alpha 56 and the deformed one
    over it as one filled quad per block of cells (at most 2,500, so the draw list stays within
    16-bit indices) whose corners move by the mean in-plane displacement of the cells around
    them times the scale, clipped to the card.
  - The colour bar, the axes chip and the hover readout as in the Flow view; the readout names
    the module, the quantity, the plane and the scale when nothing is hovered.
  - A side bar (when the view is wider than 720 px) in a `HEADER` card: the module's name in
    title colour, then rows of dim keys and text values (analysis, solid cells and device,
    steps or solves, energy, the largest displacement and von Mises stress) and for a modal
    analysis **Natural frequencies**, one row per mode, the one shown in title colour and
    marked "(shown)" in words.
  - The mode picker edits the scene (`mode_shown`), so it is one undo step; the other controls
    are view settings, like the Flow view's.
  - Empty state: no structures module in the scene (the hint names
    `examples/world/struct_bracket.json`).
- **Plot styling:** plot wells use `#0C0F0E`, grid lines `#1C2420` with a brighter
  `#27312C` for outer rings and axes, and labels use the small font in text dim. The probe
  plot in the Simulation panel uses the same well (6 px radius, no outline), grid and
  centre axis.

### Log

The log uses the mono font with a dim timestamp `[T+mm:ss.mmm]`, and the level tag is
coloured by severity (INFO accent, WARN warn, FAIL alert). It follows the tail while it
is scrolled to the bottom, scrolling by whole lines so the top line is never cut in half;
scroll up to read back and it stays put until you scroll down again.

### Notices

The result of an action shows where the user looks, not only in the log: a one-line card on
`HEADER` (8 px radius) centred near the bottom of the viewport, with a dot in accent (done:
"Saved …", "Probes written to …"), warn or alert. Every WARN or FAIL log line shows here too
(a refused delete, a sweep that can't start, a failed export or agent link). It stays 6 s
(8 s for warnings) or until clicked.

## Branding

### HEM's mark

The **faceted lotus atom**: eight solid diamond petals (the tips of four orbits) around a solid
nucleus, in **one colour, white**, with softly rounded corners and clean gaps of negative
space between the pieces. As a flower it is an eight-petal lotus seen from above, opening
from a single point; as physics it is an atom.

- **Geometry** (100-unit design, `assets/brand/hem_mark.svg`, centre 50,50): each petal runs
  along its axis (every 45°, the first pointing up) from an inner point at 19 to its widest
  at 27 (half-width 7.8) and an outer point at 42; corners rounded by a 3.2 stroke; nucleus
  radius 9. `hem_ui_draw_mark` draws the 6..94 part of it into its box.
- **Colour:** `HEM_COL_TITLE` near-white in the app; white on the app icon's flat `#0A0A0A`
  tile; near-black (`hem_mark_dark.svg`) on light backgrounds and in print. Never two
  colours, never a gradient.
- **App icon** (`hem_icon.svg`, `packaging/make_icons.py`): the mark at 80 % on a flat
  near-black tile rounded at 22 %. Solid shapes stay crisp when small, so every size uses
  the same drawing.
- **Sizes:** top bar 20 px, welcome header 32 px, About 40 px.

HEM is made by **Harcorp Industries** (<https://harcorp.ai>). The company's logo in HEM is
the **HARCORP wordmark** alone, with no symbol and no INDUSTRIES line (`assets/brand/`, see
its README for the rules). It is embedded in the app and drawn as an image
(`src/app/brand.c`); HEM's own product mark (`hem_ui_draw_mark`) stays separate and is the
app's icon and top-bar mark.

- **Wordmark:** `harcorp_wordmark.png`, rasterised from `harcorp_wordmark.svg` by
  `packaging/make_wordmark.py`. HARCORP's capitals are the image's full height, kept at
  16 px or more, twice the capitals of HEM's smallest text (character height,
  ISO 9241-303:2011 clause 5.5.4). `hem_brand_draw_wordmark` draws it and gives screen
  readers one image named "Harcorp", the word it shows (Label in Name, WCAG 2.2 SC 2.5.3).
- **Where:** the welcome screen's header (after HEM and its version: a 1 px `PRESSED`
  hairline, then the wordmark, centred on the band, before the buttons) and the **About**
  sheet (under a hairline: the wordmark 24 px tall, then "HEM by Harcorp Industries", the
  copyright and a **harcorp.ai** link in the accent colour). The welcome footer's copyright
  is a link to the site. Nowhere else in the app: not on panels, not in the top bar.
- **Size (responsive, `src/app/brand_fit.c`):** sized for a desktop screen seen from 50 to
  70 cm, in logical px, so the display scale (100 % to 300 %) and the interface size (100 %
  to 200 %) multiply it. The header's wordmark grows with the window: 16 px tall at 1280
  logical px wide or less, 1 px more per 80 px, 20 px from 1600. At 96 px per inch 16 px is
  4.2 mm, about 24 arcminutes at 60 cm (21 at 70 cm); 20 px is about 30. About keeps 24 px.
  When room is short, the padding shrinks first (the gaps around the header's hairline from
  20 and 16 px to 12 and 8), then the wordmark, never under `HEM_UI_BRAND_MIN_H` (16 px);
  if even that does not fit it is left out, never clipped or drawn over anything. At HEM's
  smallest window (1024 × 640) the header has room to spare. The sizes are the
  `HEM_UI_BRAND_*` tokens; `unit.brand_fit` tests the rules.
- **Rules:** white at full opacity on HEM's dark surfaces only (13.9:1 or more on every
  surface), proportions kept, clear space of at least half the wordmark's height (16 px above
  and 12 px below it in About). The wordmark is baked at the exact pixel size it is drawn,
  again whenever that size changes (window, display scale, interface size), by area
  averaging (the UI sampler has no mipmaps), so it stays sharp. The embedded image is 147 px
  tall, enough for About at 300 % display scale and 200 % interface size (144 px).
- **Check:** `hem --brand-check` (with `--smoke-test`) checks the last frame: the wordmark
  drawn, at least 16 logical px tall, wholly inside its room and the window, and over none of
  the labels and buttons beside it, the size and overlap rules of `--a11y-test` applied to
  the logo. CI runs it with the welcome and About screenshots at the smallest window,
  1280 × 720, 1440 × 900, 1600 × 900, 1920 × 1080, 2560 × 1440 and 3840 × 2160, at 200 % and
  300 %, and at 200 % interface size (`gui.smoke_start*`, `gui.smoke_about*`,
  `gui.brand_*`).
- **Words:** "HEM by Harcorp Industries" is the credit line (About, the MCP server's title,
  the second line of `hem`, `hem-cli` and `hem-mcp --version`). The window title is
  "*scene* [•]—HEM—Harcorp Industries": the scene first (macOS centres titles), a dot
  while there are unsaved changes. View and panel windows follow the same pattern with what
  they show first ("3D—HEM—Harcorp Industries", "Log—HEM—Harcorp Industries").
- **Packages:** macOS Info.plist (copyright and get-info string), the Windows version
  resource of each executable (company, product, copyright) and the installer (publisher,
  site, version info), the Linux desktop entry's comment.

## Motion

Animation state is kept per widget in a small slot table keyed by window, label and
position. `hem_ui_frame(dt)` advances it once per frame.

State changes (a switch's knob, the segmented indicator) move on Harc's spring: 0.28 s
(`HEM_UI_DUR`) along cubic-bezier(.32,.72,0,1) (`HEM_UI_EASE_SPRING`), restarting from where
the value is when the target changes. Hover and press fade exponentially toward their target,
`v += (target − v) · (1 − e^(−rate·dt))`:

| Transition | Curve | Settles in about |
| --- | --- | --- |
| Hover in / out | exponential, rate 20 / s | 150 ms |
| Press | exponential, rate 30 / s | 100 ms |
| Switch knob, segmented indicator | Harc's spring | 280 ms |

Because both use frame time, they behave the same at any frame rate. First appearance never
animates: switches and segmented controls start at their current value. Under Reduce Motion
(the system's or HEM's own setting, "OS preferences" above) every value jumps to its target,
the running status stops pulsing, glass doesn't bend and the welcome screen's background
holds still.

**Idle:** when nothing moves (no run, sweep, timeline playback, photon build-up, fading
notice, drag or read in flight), frames continue for 1 s after the last input so easing and
reads settle, then the app waits for the next event and draws once a second for the clock.
The welcome screen's moving background alone draws 15 frames a second ("Start screen").
Any input or agent request wakes it at once. While a run moves, the solver's steps run on
the GPU while the app builds the frame, and the app waits for them only before drawing.

**A hidden window.** When the system says the main window cannot be seen (covered by other
windows, on another Space, minimised), its frames are not drawn. The loop then waits up to
16 ms for events so it does not spin, except while the solver runs at auto speed: its steps
(about 12 ms of solver time a turn) set the pace, and the wait had cost a covered window's
run most of its speed (one step a turn of 16 ms or more). Measured on an Apple M3 Pro with the
window minimised (the demo scene, `hem --perf-run 6`, three runs alternating, other GPU load
on the machine): 28.8, 28.6 and 28.1 steps a second before, 103.6, 105.4 and 106.9 after.

**Auto speed.** Simulation > Auto speed runs as many solver steps a frame as take about
12 ms of GPU time (`src/app/sim_speed.h`). It times the steps alone one turn in 16: the GPU
first finishes what is queued ahead of them (the frame drawn last), and the steps are waited
for at once; the median of the last five timings, a step each, sets the speed, smoothed over
a couple of timings. It used to time every frame's steps from their submission, which
counted the frame drawn before them on the same queue (on an M3 Pro at Retina resolution
that frame was about 10 ms of GPU time), and truncated its smoothing each frame, which held a
low speed where it was; together they kept the demo scene at one step a frame. The run's
results are the same; only how many steps a frame changes. Measured on an Apple M3 Pro (the
demo scene unpaced, `hem --perf-run 6`, three runs alternating, other GPU load on the machine
at the time): 21.2, 27.9 and 29.0 steps a second before and 53.2, 31.9 and 57.1 after; with
the glass passes grouped ("How HEM draws glass") 32.6, 32.2 and 32.8 before and 46.0, 46.3
and 42.7 after, at 26 to 29 frames a second. `unit.sim_speed` checks that the speed reaches
what fits from any start and that a stray timing does not move it.

**Dragging during a run.** While a control is dragged (the Slice slider, a splitter, the
view), the solver's steps per frame are held to 4 ms of solver time at the measured rate
(`HEM_SIM_DRAG_BUDGET`), so the frame stays near 16 ms; auto speed doesn't learn from those
frames, and the usual pace comes back on release. The run's results are the same; only its
pace changes. When the Slice slider moves the plane while the panels are built, the slice is
updated again in the same frame, so the handle, the readout and the image always show the
same cell (the slider moves a whole cell at a time). `gui.slice_drag` times a scripted drag
during a run against the same run undisturbed and fails when the drag's 95th-percentile
frame time is over 33 ms and 1.5 times the undisturbed one; `gui.slice_drag_before` reports
the same without the budget, for comparison.

**Frame pacing during a run.** While a solver runs, the picture changes only because the
run moves on, and drawing it costs time the steps could use (measured below: with one step a frame, a frame
still took 25 to 30 ms on an M3 Pro at Retina resolution). So while a run goes on and
nothing else changes, the loop draws at most 30 frames a second (`HEM_RUN_FPS` in
`src/app/main_app.c`) on a display that refreshes faster; the loop's turns in between only
step the solver (and keep the timeline and particle totals with every step), and the agent
link is served as usual. The rules:

- Any input draws the frame at once: a key, a typed character, a click, a scroll, a gesture,
  the pointer moving, focus, a dropped file, or an event in a view window. Hover, typing and
  dragging therefore keep the display's own rate, and the response to input does not wait.
- Anything else that moves draws every frame as before: a drag during a run (which has its
  own budget, above), orbiting or panning, timeline playback, the tour, a sweep, the far-field
  transform, a fading notice, a click still to hand to the UI.
- It applies only while the electromagnetic solver runs. A world run alone (Sound, Flow)
  draws as before, since its views read the world as they draw.
- It adds no animation and removes none: transitions use frame time, so they look the same,
  and Reduce Motion behaves as before ("Motion" above). A lower frame rate shows the field
  change in larger steps, never faster, so it adds no flashing ([WCAG 2.2](docs/standards.md#wcag)
  2.3.1) and nothing moves that did not move before (2.3.3, 2.2.2).
- `HEM_RUN_FPS=0` in the environment turns it off, another value sets the rate (to measure
  against); it is not a setting.

Measured on an Apple M3 Pro (120 Hz built-in display, window 1600 x 900 points, Release
build, `hem --perf-run 6`, three runs alternating with the pacing off): the demo scene ran
75.6, 56.9 and 73.9 steps a second unpaced and 141.2, 152.6 and 115.9 paced; a 3.3-million-node
box 37.7, 37.3 and 24.6 against 71.2, 73.3 and 71.8 (slice view) and 36.8, 37.5 and 37.6
against 75.3, 44.0 and 72.1 (3D view); a 0.5-million-node box 337 and 378 against 601 and 600 (a third pair, 31
against 85, ran while the machine was busy). Frames drawn fell from 30 to 38 a second to 25 to
29. While paced, auto speed learns its steps per frame only from the turns that just step
(`HemSim.hold_speed`): the drawn frames' time is mostly drawing.
A cap of 60 changed nothing (the frames there take longer than 1/60 s), so the rate is 30.
`gui.run_pacing` runs the demo and fails if more frames than the rate allows were drawn while
it ran, or if the solver did not step.

**Where a frame's time goes.** `hem --perf-run S --frame-profile` also logs the wall-clock
time of each part of a drawn frame, in milliseconds a frame (and the longest): input, the
solver's submission, the slice, the UI build (Nuklear layout, text and shapes), the wait for
the solver (`hem_sim_settle`), `prepare_frame` (the view's uniforms, `nk_convert` and the
vertex upload, the glass regions and tints), acquiring the drawable, encoding (and of it the
glass blurs and `wgpuCommandEncoderFinish`), submit, present, the view windows and the agent
link, and how many frames the system refused as occluded. `--frame-profile-sync` also waits
for each frame's own GPU work after its submit, to time it (this serialises the GPU, so its
steps a second are not the app's). The window floats above others while profiling, since the
system stops drawing a covered window. A frame of the demo scene running unpaced on an Apple
M3 Pro (120 Hz, window 1600 x 900 points at Retina, Release, machine otherwise idle):

| Part of the frame | ms a frame |
| --- | --- |
| frame, start to start | 16.8 |
| input events, requests | 0.2 |
| solver steps submitted | 0.2 |
| slice colour map recorded, timeline | 0.3 |
| UI build (panels) | 1.0 |
| wait for the solver and the GPU (settle) | 9.7 |
| `prepare_frame`: uniforms 0.15, `nk_convert` and upload 0.5, glass 0.3 | 0.9 |
| encode (of it `wgpuCommandEncoderFinish` 3.5) | 3.7 |
| queue submit | 0.8 |
| acquire and present | 0.1 |
| GPU: the frame's own work (`-sync`) | 9.7 to 10.7 |
| GPU: the same with glass drawn solid | 3.1 |

The frame was GPU-bound: its own GPU work (mostly the glass passes: eight panels made 65
passes, and each split of the frame's pass loads and stores the 3200 x 1800 target) left the
solver about 2 ms a frame, and auto speed held one step a frame. With the window covered by
another app every frame was refused as occluded and 19 of its 25 ms were the loop's wait for
events. `gui.frame_profile` runs the profile for 2 s and checks the report is logged.

## Keyboard

Cmd/Ctrl shortcuts, the function keys and the Menu key work wherever the pointer is; the
plain keys below act when the pointer is not over a panel or a control. A control being
changed (a drag in progress, a text field with the cursor) keeps every key.

| Key | Action |
| --- | --- |
| Tab / Shift+Tab | Move the focus ring over buttons, switches, segmented controls, icon buttons and tree rows, in the order they are drawn |
| Space / Enter (with a focus ring) | Activate that control (a segmented control takes the next choice, a tree row is selected); Esc or a click drops the ring |
| Space | Run / pause (applies pending edits first) |
| . | Step once |
| R | Reset fields (asks first once the solver has run) |
| 1 / 2 / 3 | Slice plane X / Y / Z |
| [ / ] | Previous / next slice |
| F | Fit view (reset zoom and pan; in 3D, frame the domain from the same direction) |
| Alt+1 / 3 / 7, keypad 1 / 3 / 7 | 3D: look from the front (−Y), right (+X), top (+Z) |
| Cmd/Ctrl+Alt+1 / 3 / 7, Cmd/Ctrl+keypad | 3D: look from the back (+Y), left (−X), bottom (−Z) |
| Alt+5, keypad 5 | 3D: perspective or orthographic |
| Home | 3D: frame all |
| Shift+F, keypad . | 3D: frame the selection |
| Alt+G | 3D: the ground grid on or off |
| V | Switch between the slice and the 3D view |
| B | 3D volume: off, cloud, isosurface, both (opens the 3D view) |
| Wheel, pinch, Cmd/Ctrl+scroll | Zoom about the pointer |
| Drag, two fingers | Pan the slice; orbit the 3D view |
| Shift+drag, Option/Alt+drag, right-drag | Pan (Shift+two fingers in 3D) |
| Click (3D) | Select the object under the pointer |
| Scroll over the timeline | Step through the recorded frames |
| Cmd/Ctrl+Z | Undo |
| Cmd/Ctrl+Shift+Z, Ctrl+Y | Redo |
| Cmd/Ctrl+N, O | New scene, Open |
| Cmd/Ctrl+S, +Shift | Save, Save as |
| Cmd/Ctrl+D, Delete | Duplicate, delete the selection |
| Cmd/Ctrl+Enter | Apply edits |
| Cmd/Ctrl+Q; Alt+F4 on Windows | Quit, or Exit on Windows (asks about unsaved changes) |
| Cmd/Ctrl+1, 2, 3 | Show or hide the Scene panel, the Simulation panel, the log |
| Cmd/Ctrl+K | Find a command |
| Cmd/Ctrl+=, Cmd/Ctrl+-, Cmd/Ctrl+0 | Interface size: larger, smaller (5 % steps, 75 % to 200 %), 100 % |
| Cmd/Ctrl+Shift+F | Focus on the working area (and back) |
| F11, Ctrl+Cmd+F | Full screen |
| Drag / double-click a gap | Resize the panels beside it / back to the default size |
| Alt, F10, Alt+letter | Open the menus (in the window; on macOS Ctrl+F2 reaches the system menu bar) |
| Shift+F10, Menu key, right click | The context menu of the place under the pointer |
| F2 | Rename the selection |
| H, I | Hide (or show) the selected object, isolate it |
| F1 | Keyboard shortcuts |
| Left / Right | Step through the recorded frames (Shift: ten at a time) |
| J / K / L | One recorded frame back, pause, play the recording |
| I / O, Shift+I / Shift+O | Set the timeline's loop in / out point at the frame on screen; clear it (I with an object selected isolates it) |
| M, Shift+M | Add a marker on the timeline at the frame on screen, remove it |
| Up / Down | Previous / next marker on the timeline |
| Esc | Close a menu, sheet, the start screen, cancel the dialog, cancel the tool open in the Tools tab, or leave the replay |
| Enter (a tool open in the Tools tab, no field focused) | OK: run the tool with its settings |

Shortcuts are ignored while a text field has focus. The same list is in Help > Keyboard
shortcuts.

### Platform conventions

The menus, the shortcut list and the command palette follow each platform's guidelines:

- the Apple Human Interface Guidelines ([Apple HIG, Fluent 2, GNOME HIG](docs/standards.md#platform-hig));
- Microsoft Fluent 2 and the Windows app guidance;
- the GNOME Human Interface Guidelines.

These are living documents with no editions. They were last checked on 2026-12-10. The
labels per platform live in one place, `src/app/keys.h`.

| | macOS | Windows | Linux (GNOME and others) |
| --- | --- | --- | --- |
| Command modifier | Cmd | Ctrl | Ctrl |
| Redo shown as | Cmd+Shift+Z | Ctrl+Y | Ctrl+Shift+Z |
| Leave the app | HEM ▸ Quit HEM, Cmd+Q | File ▸ Exit, Alt+F4 | File ▸ Quit, Ctrl+Q |
| Full screen | Ctrl+Cmd+F | F11 | F11 |
| Settings | HEM ▸ Settings…, Cmd+, | File ▸ Settings…, Ctrl+, | File ▸ Settings…, Ctrl+, |
| Menus | The system menu bar, with the application menu (About, Settings, Hide, Quit) and a Window menu | In the window's top bar; Alt or F10 opens them, Alt+letter opens one | As on Windows |
| File dialogs | NSOpenPanel / NSSavePanel | The common file dialog (`GetOpenFileNameW`, shown in the Explorer style) | zenity (GNOME) or kdialog (KDE); a path sheet when neither is installed |

Every platform also accepts the other platforms' shortcuts: Ctrl+Y redoes everywhere,
Ctrl+Q quits everywhere, and F11 toggles full screen everywhere.

A menu item that asks for more before it acts ends in the ellipsis character `…`. Examples
are Open…, Save as…, Settings…, Find a command… and Mesh (STL)…. The macOS system menu
turns any `...` it is given into `…` as well.

A greyed-out menu item says why while the pointer or the keyboard is on it. The reason
replaces the shortcut, for example "Open a scene first" or "Not during a port sweep". This
is a self-descriptiveness finding of the ISO 9241-110 ([ISO 9241-110:2020](docs/standards.md#iso-9241-110)) review.

On Linux the app does not use the XDG desktop portal (`org.freedesktop.portal.FileChooser`).
The portal gives the desktop's own file chooser, also in a Flatpak sandbox, and is the most
native choice there. It needs a D-Bus client and an asynchronous response, which HEM does
not have yet, so it is left for when HEM ships as a Flatpak.

### Trackpad and mouse

The viewport is built to be used from a laptop trackpad as easily as from a mouse
(`src/io/scroll_input.c`, `src/platform/gestures.c`).

- **Which device:** a notched mouse wheel moves in whole vertical steps; trackpads,
  precision touchpads and smooth mice report fractional amounts, often with a sideways part.
  macOS says which one each event came from (precise deltas, momentum); elsewhere the
  amounts decide, and a gesture that started on a trackpad stays one until it pauses for
  0.25 s.
- **Mouse wheel:** zooms about the pointer, 1.15x per notch.
- **Two-finger scroll:** pans the slice and orbits the 3D view (Shift: pans it); the content
  follows the fingers. The glide after the fingers lift (momentum) carries on moving but never
  zooms.
- **Pinch:** zooms about the pointer, in proportion to the pinch. macOS pinch (and rotate,
  and the two-finger double tap, which fits the view like F) are taken from the window's
  NSView through the Objective-C runtime, since GLFW does not report them. Windows precision
  touchpads send a pinch as Ctrl + wheel, which zooms. On Linux, Ctrl + scroll zooms.
- **Cmd/Ctrl + scroll:** zooms with any device, by the distance scrolled.
- **Drag:** pans the slice and orbits the 3D view; Shift or Option/Alt + drag pans in both
  (no right button needed). Right- and middle-drag still pan.
- **Over the timeline:** scrolling sideways (or down) steps through the recording, the
  whole recording across the bar, at least 6 px per frame.
- **View > Trackpad scroll zooms:** for those who prefer it, trackpad scrolling zooms like a
  wheel again (kept in the settings file as `scroll_zoom`).
- Neither the slice nor the 3D view draws a hint line over the view ("One tool, not a bundle",
  rule B): Help > Keyboard shortcuts lists the gestures, and the command palette finds them
  under Navigate.

## Accessibility

HEM follows the [WCAG 2.2](docs/standards.md#wcag) level AA success criteria (W3C
Recommendation, 2024-12-12 update) as tested here, applied to a desktop app the way
[WCAG2ICT (W3C Group Note)](docs/standards.md#wcag2ict) describes, with
[ISO 9241-171:2025](docs/standards.md#iso-9241-171) (software accessibility) as guidance.
[EN 301 549 V4.1.1](docs/standards.md#en-301-549) (2026) brings in WCAG 2.2 and is awaiting
its listing in the EU's Official Journal; until then V3.2.1, which takes its software
requirements from WCAG 2.1, is the version harmonised under the European Accessibility Act.
[WCAG 3.0 (Working Draft)](docs/standards.md#wcag-3) is tracked, not followed. These tests check
the criteria below and the screen-reader ones under "Screen readers"; they are not a
certification.

| Criterion | What the app does | Test |
| --- | --- | --- |
| 1.4.1 Use of colour | States have a word next to their dot; an error in red starts with "Error:" | `gui.a11y` (every red status and notice drawn is read back) |
| 1.4.3 Contrast (minimum) | Every text colour is at least 4.5:1 on every surface (lowest 4.6:1) | `unit.contrast` |
| 1.4.4 Resize text | View > Interface size takes text and controls to 200 %; nothing is cut off or drawn over another control | `gui.a11y_size` (200 % on 1920 x 1080), `unit.a11y` |
| 1.4.11 Non-text contrast | Focus ring, selection bar and switch tracks are at least 3:1 on their surfaces | `unit.a11y` |
| 2.1.1 Keyboard | Every control takes the focus (Tab), Space or Enter uses it; sheets, dialogs and the start screen too | `gui.a11y` (Tab round the window, every sheet, a dialog) |
| 2.1.2 No keyboard trap | Tab goes round and back to the first control; Esc closes every sheet and dialog, and each sheet but the command palette has a Close or Cancel button that Tab reaches | `gui.a11y` |
| 2.4.3 Focus order | Tab follows reading order and stays in an open sheet; the ring comes back when it closes | `gui.a11y`, `unit.a11y` |
| 2.4.7 Focus visible | A 2 px accent ring, 2 px outside the control | `gui.a11y` (drawn on every stop), `unit.a11y` (3:1) |
| 2.4.11 Focus not obscured (minimum) | The focused control scrolls into view and no notice or sheet covers it | `gui.a11y` |
| 2.4.12 Focus not obscured (enhanced, AAA, met) | The focused control scrolls wholly into view and nothing covers any of it; panels that size their content to fit (Probes) leave room for every row | `gui.a11y`, `gui.a11y_size`, `gui.a11y_flow`, `gui.a11y_window` (every Tab stop wholly in view) |
| 2.4.13 Focus appearance (AAA, met) | The ring is 2 px thick all round and 3:1 against what it replaces | `unit.a11y` |
| 2.5.8 Target size (minimum) | Pointer targets are at least 24 x 24 px, or spaced so a 24 px circle on each meets no other | `gui.a11y`, `gui.a11y_size`, `unit.a11y` |

`hem --a11y-test` drives the real window: after the scene settles it records every focusable
control (`HemUiAudit` in `ui_widgets.h`), checks sizes and overlaps, then presses Tab once per
control with a notice on screen, Shift+Tab, then opens every sheet in turn (Settings, About
HEM, Keyboard shortcuts, Validation report, the Open and Save as path prompts, Find a
command). In each sheet it checks that every control is wholly on the screen, Tabs once round
from where the ring starts (it must reach a Close or Cancel button; the command palette's
search field must have the cursor instead), and presses Esc, which must close the sheet and
put the ring back where it was. Then it opens "Discard this run?" and Tabs through it; it must
reach Cancel. On the first frame it also checks that no two labels drawn straight on a view
(captions, axis lengths, hints, readouts: `hem_ui_audit_text()`) cover each other, and every
Tab stop checks that the ring is drawn whole. Any failure names the criterion, the control's
place in the Tab order and where it is. Sizes are in logical pixels, which stand for CSS
pixels.

### Screen readers

The UI is drawn by the app (Nuklear on the GPU), so the system sees one window with nothing in
it unless the app describes it. HEM builds an **accessibility tree** every frame from the same
widget calls that draw the window (while something reads it: screen-reader support is on, or
an agent asked for the tree), and hands it to the platform's accessibility interface
through [AccessKit 0.24.0](docs/standards.md#accesskit):
[NSAccessibility, UI Automation, AT-SPI](docs/standards.md#platform-accessibility-api), that
is NSAccessibility (VoiceOver) on macOS, UI Automation (Narrator, NVDA, JAWS) on Windows and
AT-SPI (Orca) on Linux. User instructions are in
[docs/accessibility.md](docs/accessibility.md).

- **The tree** (`src/app/a11y_tree.c`) is plain data, tested on its own. Each node has:
  - a role, a name, a value and a description;
  - its state (on or off, open or closed, selected, disabled, modal, live);
  - a number with its range, its bounds and the actions it takes;
  - its place in the Tab order, and for every text field (`hem_ui_edit()`) the caret and
    the selection.

  Node ids are stable from frame to frame, so a reader keeps its place. A panel is a pane
  named after its panel; a sheet or a question is a modal dialog named by its title.
- **The widgets** (`src/app/a11y_ui.c`) add their own nodes as they draw.
  - A control is named by its label, its tooltip, or the label drawn just before it in the
    same panel (`hem_ui_label()`), or explicitly (`hem_a11y_ui_name_next()`).
  - The control with the focus ring is the screen reader's focus. A screen reader moving
    the focus moves the ring (`hem_ui_focus_set()`).
  - Actions a reader asks for (press, set a value, step it, open or close) are queued from
    the platform's thread and taken by the same widget on the next frame. They do exactly
    what a click or a key does.
- **Live regions:**
  - the run status is a polite status;
  - errors are assertive, warnings and notices polite;
  - the top bar's time, step and speed are plain labels, so a running simulation does not
    talk over everything.
- **Text alternatives** (`hem_a11y_ui_plot()`, `hem_a11y_ui_image()`): the field view, the
  3D view (objects, field and slice, volume, camera), the Flow and Structures planes and the
  photon detector are images described in words. Every plot's description names its series, the axes with
  their units, each series' range and its peak and where; under it a table holds the data
  (12 rows spread over it; File > Export has every point). Side-bar numbers are labels.
- **The adapters** are `src/app/a11y_adapter_macos.c`, `_windows.c` and `_linux.c`. Each is
  made before the main window is first shown, which UI Automation needs, and told when the
  window gains or loses the focus.
  - The tree is published only when it changes, and passed on only while a reader listens.
  - The shared library of [AccessKit 0.24.0](docs/standards.md#accesskit) is loaded at run
    time from beside the app (`cmake/AccessKit.cmake`, pinned and checksummed). Without it, the app logs a warning and runs on.
  - The switch is Settings > General > Screen reader support, `--no-screen-reader` or
    `HEM_SCREEN_READER=0`.
- **Agents** read the same tree over the app's agent link: `app_ui_tree` returns it as data
  and `app_ui_act` acts on a node (docs/mcp.md, "The UI tree"). Both go through the screen
  reader's path, so the interface has one description and one way in for every assistive
  client, human or not.
  - `src/app/a11y_json.c` (plain data, `unit.a11y_json`) turns a window's tree into JSON with
    text ids, the caps, filters and paging, and revisions: each node keeps the revision at
    which it last changed, so an agent can ask for what changed since its last look.
  - `src/app/agent_ui.c` serves the requests on the main thread. An action is queued like a
    screen reader's and answered two frames later with the node's new state; one no widget
    took is reported as refused. Controls behind a modal sheet or dialog are refused, as the
    pointer is, and so is everything while the app asks the user a question.
  - Every window (the main one and each view window) has a tree and a hub whether or not
    screen-reader support is on; the tree is built only while a screen reader or an agent
    reads it (an agent: for 30 s after its last request, or while it subscribes to
    `hem://ui/tree`), so it costs nothing otherwise. Subscribers hear of changes at most four
    times a second.
  - A password-like field's value and the agent link's token are never in an answer.
  - A control with no visible label of its own still gets a name: the log scale's range field
    is "Log scale range" (`hem_a11y_ui_name_next()`), for screen readers and agents alike.

| Requirement | What the app does | Test |
| --- | --- | --- |
| WCAG 2.2 SC 4.1.2 Name, Role, Value | Every control has a node with a role, a name, its state and value, and its actions | `gui.a11y`, `gui.a11y_size`, `gui.a11y_flow` (every control in view has a named node in its Tab place; the reader's focus follows the ring), `unit.a11y_tree` |
| The UI tree over MCP (agents) | `app_ui_tree` and `app_ui_act` read the tree and act through the screen reader's path, with screen-reader support off too | `unit.a11y_json`, `unit.mcp_ui`, `gui.agent_ui_tree`, `gui.agent_ui_tree_env` |
| WCAG 2.2 SC 1.3.1 Info and Relationships | Panes, dialogs, headings, labels linked to their controls, radio groups, tree items | `unit.a11y_tree` |
| WCAG 2.2 SC 4.1.3 Status Messages | Run status, errors, warnings and notices are live regions | `unit.a11y_tree` (live updates) |
| WCAG 2.2 SC 1.1.1 Non-text Content | The field and 3D views, the planes and every plot are described in words; plot data is a table | `gui.a11y` (the field view's description, the probe plot's summary and table) |
| ISO 9241-171:2025 | The interface is exposed to assistive technology through the platform's accessibility services, with focus and actions both ways | `hem --a11y-adapter-test` on every CI runner |
| EN 301 549 V4.1.1 clause 11 (software), 11.5.2 interoperability with assistive technology | The platform accessibility service is used; objects report role, name, state, value, bounds and actions; focus and changes are notified; a reader can set focus, values and states | `hem --a11y-adapter-test`, `unit.a11y_tree`, `gui.a11y` |

`hem --a11y-adapter-test` starts the adapter on a window with a small tree on every runner
and asks the platform for it in this process:

- **macOS:** the content view's accessibility children, walked to the "Run" button, which
  must be an `AXButton`.
- **Windows:** `WM_GETOBJECT` for UI Automation's root, which must return a provider.
- **Linux:** the tree published on a test session's accessibility bus; then
  `tools/atspi_readback.py` reads it back over AT-SPI from another process with pyatspi, as
  Orca does, and checks the pane, the "Run" push button, the "Smooth field" switch (on) and
  the status by role and name.

`--a11y-adapter-test missing` runs the app with the library absent and checks it runs on.

Every OS window (the main one and each view or panel window, `src/app/windows.c`) has its
own tree (`HemA11yUi`), hub (`HemA11yHub`: the published tree and the action queue its adapter
shares) and adapter, made before the window is first shown and freed before it closes.

## Adding UI

- Take colours and radii from `theme.h`. If a new tone is truly needed, add it to the
  palette or the derived-tones table here. Don't hard-code it in a panel.
- Reuse the widgets in `ui_widgets.h` before writing new drawing code. Any new widget should
  be flat, borderless, at most 8 px radius, and animate its hover through an `AnimSlot`.
- Every control the pointer can use registers with `hem_ui_focus_widget()` (or
  `hem_ui_focus_target()` when its target is larger than its ring), also when it is
  scrolled out of view, and is at least 24 × 24 px or spaced as 2.5.8 allows. `gui.a11y`
  fails otherwise (see "Accessibility").
- Put live numbers in the mono font with SI units.
- UI code follows [docs/coding-standard.md](docs/coding-standard.md) like the rest of HEM:
  integer loop counters (a float counter can stall, as the Sound view's frequency decades
  once did for a spectrum starting at 0 Hz) and value comparisons, not `memcmp`, for
  settings structs.
- A damaged line in the preferences file keeps that setting's default (a panel width or a
  volume setting is never set to NaN), and saving the preferences reports a failed write.
- Check the result in the `gui-smoke` CI screenshot artifacts. Besides the 1600 × 900 shots
  there are `smoke_narrow.png` and `smoke_start_narrow.png` (1024 × 640, the smallest
  window), `smoke_hidpi.png` (scale 1.5), `smoke_menu.png` (File > Export open),
  `smoke_menu_narrow.png` (Display > Component at 1024 × 640), `smoke_context_object.png`
  `smoke_context_tree.png` and `smoke_context_slice.png` (context menus),
  `smoke_shortcuts.png`,
  `smoke_layout.png` (resized panels), `smoke_focus.png` (working area maximised),
  `smoke_short.png` (1440 × 640: the side panels scroll) and `smoke_nano.png` (a 5 nm grid).
  Nothing may overlap or be cut off in any of them.
