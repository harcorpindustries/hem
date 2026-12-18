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

At 100 %, the default, HEM is the size the system gives apps: the display scale set in the
system's settings. **View > Interface size** and **Settings > Appearance** make text and
controls larger or smaller together, from 75 % to 200 % in 5 % steps (the slider shows the
value); **Cmd/Ctrl+=** and **Cmd/Ctrl+-** move it 5 % and **Cmd/Ctrl+0** goes back to 100 %.
200 % is what WCAG ([WCAG 2.2](standards.md#wcag)) 1.4.4 asks text to reach. At 100 % controls
are 24 logical pixels, the 24 CSS pixel target of WCAG 2.5.8. On a small screen the largest
size is what still leaves the layout 960 x 540 points; the slider ends there and says so.

**Comfortable for this screen** sizes text for reading at arm's length from the monitor's
physical size: capital letters about 21 minutes of arc tall at 600 mm, after ISO 9241-303
([ISO 9241-303:2011](standards.md#iso-9241-303)), never under 16 (values not checked against
the standard's text, which isn't freely available). It is off by default: at 100 % text can be
under that size on common monitors. Moving the window to another monitor sizes it for that
one.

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
  - the Flow and Structures views' planes and the photon detector: what is shown, where, and
    the range (and for structures the largest displacement and how the deformed shape is
    drawn);
  - the side bars' numbers (forces, flow rates, room acoustics, a structure's report and
    natural frequencies, RCS
    ([IEEE Std 686-2024](standards.md#rcs))) as text.
- **Plot data as a table**: under each plot's description, a table of its data (12 rows
  spread evenly over the data; File > Export saves every point).
- **Text fields**: every text field (values, names, paths, the command search) reports its
  text, the caret and the selection, and takes a value set by the screen reader.

### Not covered yet

## The tree for agents

The same tree is open to an AI agent connected to the app's agent link (Agent > Start link),
through two tools of the Model Context Protocol ([MCP 2026-07-28](standards.md#mcp)):
`app_ui_tree` reads it and `app_ui_act` acts on a node. An agent sees what a screen reader is
told, and can do what a screen reader can do, by the same path: its action goes into the
screen reader's queue, and the control carries it out on the next frame. A control that works
with VoiceOver, Narrator or Orca works for the agent; nothing else does. The reference, with
every field and example, is in [docs/mcp.md](mcp.md#the-ui-tree-app-link-only), and
[a how-to guide](how-to/drive-the-app-through-the-ui-tree.md) walks through a session.

What the agent gets:

- **The tree as data** ([RFC 8259](standards.md#json) JSON): each node's id, role, name,
  value, description, number and range, states, actions and bounds in logical pixels, the
  same information WCAG 2.2 SC 4.1.2 Name, Role, Value asks for.
- **Ids that stay put**: a node's id comes from its panel, role, name and place, so it is the
  same from frame to frame and across calls.
- **A summary first**: a few levels and at most 150 nodes unless the agent asks for more,
  breadth first, with a count of what was left out under each node. Lists of the focused
  control, of everything that takes an action, or of what changed since a revision, page
  with a cursor.
- **Changes**: every answer carries the tree's revision, and the resource `hem://ui/tree`
  tells a subscribed agent when the tree changes, so it need not ask again and again.

How it differs from the screen reader's side:

- **It does not need screen-reader support.** With Settings > General > Screen reader
  support off, `--no-screen-reader` or `HEM_SCREEN_READER=0`, the system's adapter does not
  start, but the app still builds the tree while an agent reads it (and for 30 s after its
  last request). While neither a screen reader nor an agent reads it, the app does not build
  it.
- **The same limits as a person at the window.** A control behind an open sheet or dialog
  cannot be used until the dialog closes, a disabled control refuses with the reason the app
  shows, and while the app asks the user a question (Save changes?) the agent waits.
- **Private things stay private.** The tools exist only on the agent link, which listens on
  this computer only and needs its token; `hem-mcp` on its own never offers them. A
  password-like field's value and the link's token are never in an answer, and every string
  is bounded.

## Testing

Each pull request runs these checks in CI:

- `unit.a11y_tree` checks the tree: roles, names, focus order and live updates.
- `unit.a11y_json` checks the agents' view of it: stable ids, filters, caps and paging,
  changes since a revision, and that secrets are left out. `unit.mcp_ui` checks that the
  tools and the resource exist only on the app's link.
- `gui.agent_ui_tree` and `gui.agent_ui_tree_env` start the app with screen-reader support
  off (the flag, then the environment variable). An agent reads the tree, turns on the log
  scale with its switch, sets the range field, and opens and closes Settings through the
  tree alone.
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
