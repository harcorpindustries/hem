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

**View > Interface size** (or **Cmd/Ctrl+=**, **Cmd/Ctrl+-** and **Cmd/Ctrl+0**) makes text and
controls larger together, from 100 % to 200 % in 25 % steps. **Settings > General** has the same
choice.

## Screen readers

HEM passes what is on the screen to the system's screen reader through
[AccessKit 0.24.0](standards.md#accesskit) and the platform's accessibility interface
([NSAccessibility, UI Automation, AT-SPI](standards.md#platform-accessibility-api)):

| System | Screen readers | Interface |
|---|---|---|
| macOS | VoiceOver | NSAccessibility ([NSAccessibility, UI Automation, AT-SPI](standards.md#platform-accessibility-api)) |
| Windows | Narrator, NVDA, JAWS | UI Automation |
| Linux | Orca | AT-SPI (on the desktop's accessibility bus) |

Screen reader support is on by default. To turn it off, use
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
- **The field view** is described in words: the field component, the plane and its position,
  the colour range, the step and the run state.
- **Text fields**: the value fields report their text, the caret and the selection.

### Not covered yet

- **View windows**: a view opened in its own window (View > New view window) is not passed
  to screen readers yet. The same views are in the main window.
- **Plots** (the probe plot, the far field ([IEEE Std 145-2025](standards.md#far-field)),
  S-parameters ([Kurokawa 1965](standards.md#s-parameters)), photons, the Sound view) are shown
  as pictures without a description in words. Their numbers can be exported from File >
  Export and read in another program.
- **The 3D view** is not described in words yet.
- **Other text fields** (names, paths, the command palette's search) report their text but
  not the caret.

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
  - **Linux**: the tree must be published on the accessibility bus of a test session.
