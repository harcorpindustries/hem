# Accessibility

This page explains how to use HEM with a keyboard, with a larger interface and with a screen
reader. It also lists what is covered and what is not yet. The design rules and the tests
behind them are in [DESIGN.md](../DESIGN.md#accessibility).

HEM follows the success criteria of [WCAG 2.2](standards.md#wcag) level AA that its tests
check, applied to a desktop app. It also follows [ISO 9241-171:2025](standards.md#iso-9241-171)
and the software clause of [EN 301 549 V4.1.1](standards.md#en-301-549) as guidance. No body
certifies this, and HEM claims no conformance.

## Keyboard

- **Tab** and **Shift+Tab** move the focus ring over every control in the window, in reading
  order. **Space** or **Enter** uses the control with the ring. **Esc** drops the ring.
- In a sheet or a dialog (Settings, Save changes?), Tab stays inside it. When it closes, the
  ring goes back to where it was.
- **Alt** or **F10** opens the menus (on macOS, **Ctrl+F2** reaches the system menu bar).
  **Shift+F10** opens the context menu, and **Cmd/Ctrl+K** finds any command.
- **F1** lists every shortcut.

## Interface size

HEM sizes text and controls for the screen it is on. **Auto** (the default) starts from the
system's display scale and fine-tunes it, by at most 20 % smaller or 25 % larger, so that
capital letters of the body text are about 21 minutes of arc tall at a 600 mm viewing distance,
the comfortable size of ISO 9241-303 ([ISO 9241-303:2011](standards.md#iso-9241-303)), worked out
from the monitor's physical size. When the monitor doesn't report a believable size, Auto
keeps the system's scale. Moving the window to another monitor sizes it for that one.

**View > Interface size** (or **Cmd/Ctrl+=**, **Cmd/Ctrl+-** and **Cmd/Ctrl+0**) makes text and
controls larger or smaller together, from 75 % to 200 % of the system's scale in 25 % steps;
**Cmd/Ctrl+0** goes back to Auto. **Settings > General** has the same choice. Whatever you
choose, text never gets smaller than 16 minutes of arc and controls never smaller than the
24 CSS pixel target of WCAG ([WCAG 2.2](standards.md#wcag)) 2.5.8, where the monitor's size is
known.

When the window is narrow (under 1200 logical pixels) the side columns close to their strips,
which open as drawers, so the view keeps its room; they open again when the window widens.
When it is wide (2200 and more), the Simulation and Probes panels sit side by side so the plots
get the room.

## Screen readers

HEM passes what is on the screen to the system's screen reader through
[AccessKit 0.24.0](standards.md#accesskit) and the platform's accessibility interface
([NSAccessibility, UI Automation, AT-SPI](standards.md#platform-accessibility-api)):

| System | Screen readers | Interface |
| --- | --- | --- |
| macOS | VoiceOver | NSAccessibility ([NSAccessibility, UI Automation, AT-SPI](standards.md#platform-accessibility-api)) |
| Windows | Narrator, NVDA, JAWS | UI Automation |
| Linux | Orca | AT-SPI (on the desktop's accessibility bus) |

Every window has its own tree: the main window, and each view or panel opened in a window
of its own (View > New view window). Screen reader support is on by default. To turn it off, use
**Settings > General > Screen reader support**, start HEM with `--no-screen-reader`, or set
`HEM_SCREEN_READER=0`. The change applies the next time HEM starts. When no screen reader is
running, the support costs almost nothing: the system asks for the tree only when one is.

### What a screen reader is told

- **Panels** (Scene, Properties, Simulation, Probes, Log, the top bar) are regions with
  their names. **Sheets and dialogs** are modal dialogs named by their titles.
- **Controls** have a role, a name and their state:
  - buttons and links;
  - switches (on or off);
  - segmented controls (a group of radio buttons);
  - choice lists (the chosen item);
  - value fields (the text, and the value as a number in SI base units,
    [SI Brochure 9th ed.](standards.md#si-units));
  - scene-tree items (selected; groups open or closed);
  - sliders (the slice and the recorded frame);
  - menus and menu items (checked, disabled, with the shortcut).
- A control is named by the label next to it, or by its tooltip.
- **The keyboard focus**: the control with the focus ring is the screen reader's focus.
  Moving the screen reader's focus moves the ring.
- **Actions**: a screen reader can do what the keyboard and pointer do:
  - press a button, a link, a card or a menu item;
  - toggle a switch;
  - pick a choice;
  - set a value or step it up and down;
  - open or close a tree group or a menu.
- **Status**:
  - The run status (Ready, Running, Paused, Unstable) is a status that is read out when it
    changes.
  - Errors and warnings are read out when they appear, errors at once.
  - Notices (Saved, Exported) are read out when the reader is idle.
  - The time, step and speed read-outs change while a run goes. They are read when asked
    for, not at every step.
- **Pictures in words** (WCAG 2.2 SC 1.1.1):
  - the field view: the field component, the plane and its position, the colour range, the
    step and the run state;
  - the 3D view: the objects (and how many are hidden), the field on its slice and where,
    the volume display, and the camera's distance and angles;
  - every plot (probe signals, charged particles, the far-field pattern
    ([IEEE Std 145-2025](standards.md#far-field)), S-parameters
    ([Kurokawa 1965](standards.md#s-parameters)), the Sound view's pressure and spectrum,
    photon hits): its series, the axes with their units,
    the range of each series and its peak and where it is;
  - the Flow view's plane and the photon detector: what is shown, where, and the range;
  - the side bars' numbers (forces, flow rates, room acoustics, RCS
    ([IEEE Std 686-2024](standards.md#rcs))) as text.
- **Plot data as a table**: under each plot's description, a table of its data (12 rows
  spread evenly over the data; File > Export saves every point).
- **Text fields**: every text field (values, names, paths, the command search) reports its
  text, the caret and the selection, and takes a value set by the screen reader.

### Not covered yet

## Testing

Each pull request runs these checks in CI:

- `unit.a11y_tree` checks the tree: roles, names, focus order and live updates.
- `gui.a11y` and `gui.a11y_size` walk the real window with the keyboard. Every control in
  view must have a named node in the tree, and the screen reader's focus must follow the ring.
- `hem --a11y-adapter-test` starts the platform's adapter on every runner and asks the
  platform for the tree:
  - **macOS**: the window's content view is asked for its accessibility children, as
    VoiceOver does, and must return the "Run" button as an `AXButton`.
  - **Windows**: the window is asked for its UI Automation provider.
  - **Linux**: the tree must be published on the accessibility bus of a test session, and
    `tools/atspi_readback.py` reads it back over AT-SPI as Orca would, checking each node's
    role, name and state.
