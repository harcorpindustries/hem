# HEM for AI agents (MCP)

`hem-mcp` makes HEM available to AI agents through the Model Context Protocol (MCP,
[revision 2025-11-25](standards.md#mcp)). An agent
connected to it can do everything the app and the command line can: open and build scenes,
check them, run them on the GPU, look at the fields, read probes, monitors, far field ([IEEE Std 145-2025](standards.md#far-field)) and
S-parameters ([Kurokawa 1965](standards.md#s-parameters)), and export files.

## Setting it up

`hem-mcp` ships with HEM:

| Platform | Location |
| --- | --- |
| macOS | `/Applications/HEM.app/Contents/MacOS/hem-mcp` |
| Windows | `hem-mcp.exe` next to `hem.exe` (the installer puts both in `%LOCALAPPDATA%\Programs\HEM`) |
| Linux | `hem-mcp` next to `hem` in the archive; `usr/bin/hem-mcp` inside the AppImage |

Most MCP clients take a configuration like this one:

```json
{
  "mcpServers": {
    "hem": {
      "command": "/Applications/HEM.app/Contents/MacOS/hem-mcp",
      "args": []
    }
  }
}
```

`hem-mcp --print-config` prints it with the right path for your install. The client starts
`hem-mcp` and talks to it over stdin and stdout.

### Options

| Option | Meaning |
| --- | --- |
| `--out-dir DIR` | Folder for result files and for relative paths. Default: `hem-results` in your home folder. |
| `--root DIR` | Read and write files only below `DIR`. Default: anywhere the user can. |
| `--backend auto\|gpu\|cpu` | Solver used by default. `auto` takes the GPU and falls back to the CPU reference solver. |
| `--jobs N` | Simulations that run at the same time (default 1). Others wait their turn. |
| `--http PORT` | Serve over HTTP at `http://127.0.0.1:PORT/mcp` instead of stdio. |
| `--token TOKEN` | With `--http`: require `Authorization: Bearer TOKEN` (8 characters or more). Without it a random token is made up and printed at start. |
| `--no-token` | With `--http`: accept requests without a token. Any program on this computer can then use the server and its files. |
| `--max-…`, `--page-size`, `--http-…` | Safety limits: see [below](#safety-limits-paging-and-subscriptions). |

Folder names in any script work in `--out-dir` and `--root`, on Windows too: `hem-mcp` reads
its command line in UTF-16 and converts it to UTF-8, the encoding of every path it handles
([docs/hem-format.md](hem-format.md#how-the-operating-system-recognises-a-hem-file)).

In practice the limit is the GPU's memory: `device_info` reports it, and `scene_check`
estimates what a scene needs. The scene format has its own limits (up to 1,048,576 cells along
an axis and 700 million in the grid, 10⁹ time steps). `particle_trace` runs its own solver and
takes a run slot like a job, so at most `--jobs` solvers run at once and further traces wait
their turn. In the app, `app_control` `open` with a `path` follows the same path rules as the
other tools.

While a job, `world_run` or `world_step` goes, the server keeps the machine awake and out of
App Nap on macOS (an `NSProcessInfo` user-initiated activity) and out of idle sleep on Windows,
and lets it sleep again when the last one stops ([architecture](architecture.md)).

### Safety limits, paging and subscriptions

There is **no rate limiting** of tool calls. A few **safety limits** keep a malformed or runaway
client from exhausting the computer; each has a generous default, can be raised with a flag or
an environment variable (`HEM_MCP_MAX_CALLS`, ...), and is reported to the client in the
`initialize` and `server/discover` answers (`capabilities.experimental.hem.limits`, with
`rate_limit: "none"` and `pagination: "cursor"`):

| Flag | Default | Limits |
| --- | --- | --- |
| `--max-calls N` | 256 | tool calls in progress at once |
| `--max-jobs N` | 1024 | jobs kept (`job_close` frees finished ones) |
| `--max-file BYTES` | 1 GiB | bytes read from one file |
| `--max-worlds N` | 64 | worlds open at once |
| `--max-windows N` | 10⁹ | windows one `world_step` / `world_run` call takes |
| `--max-library N` | 4096 | materials in the session library |
| `--max-subscriptions N` | 4096 | resource subscriptions |
| `--page-size N` | 100,000 | items per page of a long answer |
| `--http-max-conns N` | 256 | HTTP connections at once |
| `--http-max-body BYTES` | 256 MiB | bytes of one HTTP request |
| `--http-read-timeout-s S` | 60 | seconds before a stalled HTTP client is dropped |
| `--max-history BYTES` | 256 MiB | bytes one scene's undo history may hold; past it the oldest steps are folded away |

**Nothing is cut off.** Long answers come in pages with a cursor: `tools/list` (`nextCursor`),
`world_field_read` (`next_cursor`: every value of a field, a page at a time; `max_values` asks
for an overview of every n-th value instead) and `photons` (`hits_next_cursor`, with the same
`seed`). Follow the cursor until it is absent.

Resource IDs and numbers on the command line are read strictly: `hem://job/1abc` is an
unknown resource, not job 1. Over HTTP, a request whose request line cannot be read gets
400 Bad Request.

**Subscriptions.** `resources/subscribe` to `hem://scene/{id}`, `hem://job/{id}` or
`hem://world/{id}` sends `notifications/resources/updated` when the scene is edited, the job
finishes, or the world steps; `resources/read` gives the new state. Notifications go to the
server's own channel (stdio, and the app's agent link); the HTTP transport has no server-sent
stream yet, so HTTP clients read the resources when they need them.

**Subscriptions.** HEM sends `notifications/resources/updated` for `hem://scene/{id}`,
`hem://job/{id}` and `hem://world/{id}` when the scene is edited, the job finishes or the
world steps; `resources/read` gives the new state. How a client asks for them depends on the
protocol revision:

- **2026-07-28**: `subscriptions/listen` with `notifications.resourceSubscriptions` (a list of
  URIs). The server first sends `notifications/subscriptions/acknowledged` with what it will
  send, then each update. Every message on the stream carries
  `_meta["io.modelcontextprotocol/subscriptionId"]`, the id of the listen request. Over HTTP
  the answer is an event stream that stays open (a comment line every 15 s keeps it alive);
  closing it ends the subscription. Over stdio, `notifications/cancelled` with the listen
  request's id ends it. When the server shuts down it answers the listen request (an empty
  result) before it closes. Only resource updates are offered: the tool, prompt and resource
  lists do not change while the server runs, so the acknowledgement leaves those types out.
- **2025-11-25 and earlier**: `resources/subscribe` and `resources/unsubscribe`. Updates go
  to the server's own channel (stdio, and the app's agent link); over HTTP these revisions
  have no stream for them, so use `subscriptions/listen` or read the resources when needed.

Both kinds count towards `--max-subscriptions`.

Over HTTP the server listens on 127.0.0.1 only, and refuses requests whose `Origin` or `Host`
header names another site (a web page cannot reach it). With `--root`, paths are checked
after following symbolic links (on macOS and Linux), and so are the mesh files a scene
names.

### Working on the scene open in the app

The desktop app can host the server itself: click **Agent** in the top bar, then **Start
link** (or start the app with `hem --agent-port PORT`). The card shows the address
(`http://127.0.0.1:47800/mcp` unless that port is taken) and a token, new at each start
unless the `HEM_AGENT_TOKEN` environment variable sets one (16 characters or more); the
token is not written to the log. **Copy client config**
copies a configuration for clients that connect over HTTP:

```json
{
  "mcpServers": {
    "hem-app": {
      "type": "http",
      "url": "http://127.0.0.1:47800/mcp",
      "headers": { "Authorization": "Bearer <token>" }
    }
  }
}
```

In this mode the open scene has the id `app`: the scene tools read and change it, you see
each change as it happens, and every change is one step of the app's undo history. Two more
tools exist only here: `app_control` drives the app's own run and view (run, pause, reset,
step, sweep, view) and `app_screenshot` returns a picture of the window. `run` still starts
separate jobs for analysis the user need not watch. With charged particles, the view action
also takes `show_particles`, `particle_color` (`energy`, `species`, `id`, for material
points `plastic_strain` and `stress`, or for SPH ([Monaghan 2005](standards.md#sph)) liquids `pressure`) and `particle_slab`
(cells around the slice whose particles are drawn, 0 for all), and the app's state carries
the particle count, energies and escaped charge. In the 3D view, the view action shows the
field as a volume: `volume` (`off`, `cloud`, `iso` or `both`), `volume_threshold` (0 to 1 on
the colour scale: weaker field stays clear), `volume_opacity` (per cell, 0 to 1),
`iso_level_db` and `iso_level2_db` (isosurfaces in dB below the colour range; 0 turns the
second off), `volume_quality` (`low`, `medium` or `high`), `xray` and `show_slice`.
`app_screenshot` then shows it, and the state reports the settings and the volume's range.

The view action also moves the 3D view's camera as the navigation gizmo and its column do
(DESIGN.md, "3D view navigation"; right-handed axes with Z up, [ISO 80000-2:2019](standards.md#iso-80000-2)):
`look_from` (`+x`, `-x`, `+y`, `-y`, `+z` or `-z`: look along that axis from that side, the
Right, Left, Back, Front, Top or Bottom view; always that side, the gizmo's flip on a second
click is the app's), `projection` (`perspective` or `orthographic`), `frame` (`all`, the
domain from the same direction, or `selected`, the selection, refused when nothing is
selected) and `grid` (the ground grid on the XY plane at the domain's floor). Each shows the
3D view. The state's `view.camera` reports `projection`, `look_from` (null in a user view),
`view_name` (as the corner label), `yaw_deg`, `pitch_deg`, `distance`, `target`, `moving`
(an eased move still under way: wait for false before a screenshot), `grid` and
`grid_spacing` (metres).

The view action's `colormap`, like the `colormap` argument of the picture tools, is `auto`
(viridis ([viridis (2015), cividis (Nuñez et al. 2018)](standards.md#colormaps)) for magnitudes, the cyan–amber diverging map for signed components), `viridis`,
`cividis` (even for every kind of colour vision), `diverging` or `night`. DESIGN.md
("Field colormaps") says how they are checked for colour-vision deficiency ([Machado et al. 2009](standards.md#cvd-simulation)).

`app_control` also covers the rest of the menus: `view` takes `effects` (scanlines and
vignette), `scroll_zoom` (trackpad scrolling zooms instead of panning) and `interface_size`
(text and controls in percent of the system's display scale, 75 to 200 in steps of 25: View >
Interface size; 75 to 200 in 5 % steps, 100 the system's own size;
`interface_size_comfortable` true sizes it for the screen first), `speed` sets
`auto_speed` or a fixed `steps_per_frame` (Simulation > Auto speed, Steps per frame),
`layout` sets `focus` (Focus on the working area) and `fullscreen` or, with `reset` true,
restores the default layout, and `apply` / `revert` are Edit > Apply edits / Revert edits.
The state reports them (`view.effects`, `view.scroll_zoom`, `view.interface_size` (the size in
effect, after the window's limit), `view.interface_size_chosen`, `view.interface_size_comfortable`,
`view.display_size` (the scale, the system's scale, the
monitor's density, the capital height in minutes of arc, whether a floor applied and the
layout class), `speed`,
`focus`, `fullscreen`, `edits_pending`). The Flow view (view mode `flow`) takes
`flow_quantity`, `flow_axis`, `flow_position`, `flow_arrows` and `flow_range`, reported under
`view.flow` in the state. The Structures view (view mode `structures`) takes `struct_quantity`,
`struct_axis`, `struct_position`, `struct_range`, `struct_deformed`, `struct_magnification` (0
automatic) and `struct_mode`, the mode a modal analysis shows: it sets the scene's `mode_shown`,
an edit that `undo` takes back. The state reports them under `view.structures` with the module,
its analysis, its report, the natural frequencies and the mode shown
(docs/physics/structures.md, "In the app"). The Sketch view (view mode `sketch`, while
Modelling is on) takes `sketch`: a sketch's name or id opens it there, as Edit sketch does,
and `""` finishes it, as Finish sketch does; `sketch_zoom` (pixels per metre, 1e-3 to 1e12,
as the wheel zooms; 0 fits, as F) and `sketch_centre` (`[u, v]` m in the sketch plane at the
view's centre, as panning). The state reports `view.sketch` (the open sketch's id, `""` with
none), `view.sketch_zoom` and `view.sketch_centre`. The Sketch view's toolbar is there for
agents too: `sketch_tool` chooses a tool by name (`select`, `point`, `line`, `polyline`, `arc`,
`circle`, `ellipse`, `spline`, `rectangle`, `dimension`, `trim`, `extend`, `split`),
`sketch_click` (`[u, v]` m) clicks there on the next frame, snapped as the pointer would be,
`sketch_keys` presses the view's keys by name (`"L"`, `"Shift+H"`, `"Escape"`, `"Enter"`,
`"Tab"`, `"Delete"`, `"Backspace"`, `"?"`), and `sketch_type` types into the value fields
(`"30"`, then `Enter` places the point 30 mm away). The state's `view.sketch_view` gives the
tool, its clicks so far, the hint line, the selection (entity ids), the picked and hovered
constraint, the typed values (`entry`: `kind` none, draw, dimension or value; `field`,
`text`, `target`), the open menu, whether the shortcut sheet is open, the last refusal, and
the sketch's `status`, `dof` and `conflicting` constraints (id, name, kind). `sketch_box`
(`[u0, v0, u1, v1]` m, with `sketch_add: true` to keep the selection) selects as a box dragged
from the first corner to the second does (left to right: what lies inside; right to left: what
it crosses); `sketch_context` (`[u, v]`) opens the right-click menu there, its rows menu items
for `app_ui_act`; `sketch_grid` shows or hides the grid; `sketch_tip` `true` shows the
first-use tip again and `false` dismisses it. The state adds `run_slowed` (the run keeps to
the drag's frame budget while a sketch is open), `grid`, `tip_shown`, `solving`, `solve_ms`
(the last drag solve's time) and `curve_points` (on the last frame, the solid curves' points
`tessellated` and `drawn`: equal, as no path is cut short). Mode `sketch` with no sketch open shows the
view's empty state, the Start a sketch card (the XY, YZ and XZ planes, its buttons named "New
sketch on the XY plane" ..., and the sketches with Edit). The state also
gives `frame_ms`, the last drawn frame's time from its start to presenting, and
`frame_ms_max`, the longest since the state was last read (reading it starts the count
again).

Glass and motion follow the system's accessibility settings unless the user overrides them
(Settings > Appearance; DESIGN.md, "OS preferences"). `view` takes `reduce_transparency`,
`increase_contrast` and `reduce_motion`, each `system` (follow the system), `on` or `off`.
Either of the first two draws menus, sheets, dialogs and the panels over the view solid
instead of glass; the third stops springs and the glass bend. The state reports the three
settings, `view.system_display` (what the system asks, `null` where the platform has no such
setting), `view.glass` (`glass` or `solid`) and `view.motion` (`full` or `reduced`). It also
takes `glass_transparency` (0 the most solid glass, 1 the lightest tint that keeps text at
4.5:1, never past it) and `refraction_bend` (true or false), Settings > Appearance's other two
settings, reported under the same names. `welcome_motion` (true or false) is the welcome
screen's **Pause background** and Settings > Appearance > Moving welcome background: false
holds the welcome screen's background still. The state reports it and
`view.welcome_background`: `moving`, `still` (paused, Reduce Motion, or the window in the
background) or `hidden` (the welcome screen is closed or glass is drawn solid).

The commands of the app's context menus are tools too (app link only), each the same function
the menu item runs:

| Tool | Does | Menu item |
| --- | --- | --- |
| `view_visibility` | `op` `hide`, `show` or `isolate` an `object` (by name), or `show_all`: what the 3D view draws; kept with the user's preferences, not in the scene | View > Hide, Isolate, Show all |
| `slice_set` | the slice plane: `axis` and `position` (metres) | Display > Cut across here, Slice through the selection |
| `probe_add_at` | a probe at `position` [x, y, z], selected; one undo step | Insert > Probe at the pointer |
| `timeline_seek` | `start` true (first recorded frame), `frame`, `fraction`, `step` (the recorded frame at or before that solver step), or `live` true; `play`; `speed` (`0.25x`, `1x`, `4x`, `16x`, `30 fps`, `60 fps`); `recorded_plane` true (the slice back on the recorded plane); the loop and markers: `loop_in` and `loop_out` (a solver step, snapped to the recorded frame at or before it; −1 clears that point), `clear_loop`, `add_marker`, `remove_marker` (solver steps), `clear_markers`, `marker` (`next` or `previous` from the frame on screen); the state's `timeline.loop` (`in`, `out`, `on`, `first_frame`, `last_frame`) and `timeline.markers` (steps, ascending) | Simulation > Replay from the start, Back to live, Loop and markers, Go to marker, the timeline's Go to, Speed and Loop and markers |
| `log_get` | the log panel's lines (time, level, text), the `last` N | (what the log shows) |
| `log_clear` | empty the log panel | View > Log lines > Clear |
| `window_open` | a `view` window (`mode` `field`, `far_field`, `sparams`, `3d`, `photons`, `sound`, `flow` or `structures`) or the `scene`, `simulation` or `log` panel in a window of its own; opens on the next frame | View > New view window, ... in a window |
| `window_close` | the window at `index`, or `all` true | the window's close button, View > Put everything back |
| `window_list` | the app's state; `windows` lists the open ones (index, kind, mode) | View > Open windows |
| `panel_set` | `panel` `scene`, `simulation` or `log` to `state` `open`, `collapsed` or `hidden` | View > Collapse, Scene panel, Simulation panel, Log |

The others have tools already: Rename is `item_update` with a new `name`, Copy value at the
pointer is `field_at`, Copy probe values is `probes`, Copy line / Copy all is `log_get`. The
app's state (`app_control` `status` and every answer above) also lists `hidden_objects` and
the `panels`' states.

### The UI tree (app link only)

`app_ui_tree` and `app_ui_act` let an agent see and use the whole interface, as a screen
reader does: every panel, sheet, menu and control is a node of the app's accessibility tree
(the tree the app hands to [AccessKit 0.24.0](standards.md#accesskit), docs/accessibility.md
"The tree for agents"). Each control that a screen reader can use, an agent can use, through
the same path: the action goes into the screen reader's queue and the control carries it out
on the next frame, exactly as a click or a key would. What has no control has no node, so the
tree never reaches past the interface.

The tree is built on demand: while an agent has read it in the last 30 s or watches
`hem://ui/tree`, even with screen-reader support off (Settings > General, `--no-screen-reader`
or `HEM_SCREEN_READER=0` turn off only the system's adapter). While nobody reads it, the app
does not build it.

`app_ui_tree` (read-only) answers with the tree as JSON ([RFC 8259](standards.md#json)):

| Argument | Meaning |
| --- | --- |
| `root` | Where to start: a node `id`, or a name: `window` (the default), `scene`, `properties`, `simulation`, `probes`, `log`, `view` (the working area), `timeline`, `results`, `top` (the top bar), `menu` (the menu bar: on macOS too, where the menus are in the system menu bar, with the same titles; one used through `app_ui_act` opens its menu in the window), `sheet` (the dialog in front), or any panel's or control's name (letter case ignored) |
| `window` | A view window's `index` (from `window_list`); the main window when absent (or `"main"`) |
| `filter` | `visible` (the default): what is on screen, as a tree. `all`: every node, as a tree (nodes outside their panel carry `offscreen`). `focused`: the focused control and the nodes above it, a list. `interactive`: every node that takes an action, a list. `changed_since`: the nodes changed after revision `since`, a list, with `removed` ids |
| `since` | With `changed_since`: the `revision` of an earlier answer |
| `max_depth` | Levels below the root: default 4, at most 16 |
| `max_nodes` | Nodes in the answer: default 150, at most 2048 |
| `cursor` | The lists: the `next_cursor` of the previous page |
| `include_text` | Whole descriptions (a plot's summary, the field view's description); otherwise each is cut to 120 bytes and marked `description_cut` |

Each node has these fields; a field that does not apply is left out:

| Field | Meaning |
| --- | --- |
| `id` | Stable from frame to frame: `n` and hex digits. It changes only when the control's panel, role or name does |
| `role` | `window`, `pane`, `dialog`, `button`, `switch`, `radio_group`, `radio_button`, `text`, `combo_box`, `tree_item`, `link`, `label`, `status`, `heading`, `image`, `slider`, `menu_bar`, `menu`, `menu_item`, `check_menu_item`, `radio_menu_item`, `tab`, `table`, `row`, `cell`, `column_header` |
| `name`, `value`, `description` | What a screen reader reads: the label, the text or choice, and the tooltip, shortcut, the reason a menu item is greyed out, or a picture described in words |
| `number` | A value field's number in SI base units ([SI Brochure 9th ed.](standards.md#si-units)): `value`, `min`, `max`, `step` |
| `states` | `focused`, `selected`, `checked` / `unchecked`, `expanded` / `collapsed`, `disabled`, `modal`, `offscreen`, `live_polite`, `live_assertive` |
| `actions` | What `app_ui_act` takes on this node (none while it is disabled) |
| `bounds` | `[x, y, width, height]` in logical pixels (the window's pixels over its scale) |
| `rev` | The revision at which the node last changed |
| `children`, `more` | The nodes under it, and how many more were left out by the caps |
| `parent`, `path` | In the lists: the parent's id and the names above it (`Simulation > Display`) |

The answer also has the tree's `revision` (one more each time the tree changes), the
window's `title` and `size`, the `focus`, the open modal `dialog` if any, `shown` and `total`
nodes, and `truncated`. The default answer is a summary that fits a model's context: the
tree is taken breadth first, so the panels are always there before any control, and a node
with `more` can be read in full with `root` set to its id. A `hint` says how to go on, and a
list's `next_cursor` gives the next page. A password-like field's value is never returned
(the node says `redacted`), nor is the agent link's token, wherever it shows.

`app_ui_act` does one thing to one node: `click`, `focus`, `set_value` (`value`: text, or a
number in SI base units for a value field), `increment`, `decrement`, `expand`, `collapse` or
`scroll_into_view` (moves the focus there, which scrolls the control's panel). It answers once
the control has acted, with the node's new state (`node`; `null` and `gone` true when the
control went away, as a Close button does), the `focus` and the `revision`. It is refused,
with the reason, when:

- the id is not in the tree now (a stale id: read the tree again);
- the control is disabled (the message gives the reason the app shows);
- the control does not take that action (see its `actions`);
- a modal dialog is open and the control is behind it: act inside the dialog (`root` `sheet`)
  or close it first, as the user would have to;
- the app waits for the user to answer a question (Save changes?, Discard this run?), the same
  lock as `app_control`;
- no control took the action when it reached the window (the control went away meanwhile).

**Watching for changes.** The resource `hem://ui/tree` reads as `app_ui_tree`'s default
answer. Subscribe to it (`subscriptions/listen` with `resourceSubscriptions`, or
`resources/subscribe` on the earlier revisions) and the app sends
`notifications/resources/updated` when any window's tree changes, at most four times a
second, so an agent need not poll: on a notification, ask for `changed_since` the last
`revision` it read.

**Who can use it.** Like every app tool, both tools and the resource exist only on the app's
agent link, which listens on 127.0.0.1 and needs the link's token. They are never offered by
`hem-mcp`, over stdio or HTTP, which has no app behind it. Text fields can hold file paths and
other things the user typed, so give the token only to agents you would let read the screen.

An example: turn on the field's log scale from the Simulation panel, then set its range.

```text
app_ui_tree {root: "simulation", filter: "interactive"}
  -> nodes: ..., {id: "n6c1f0e9a2b7d4c31", role: "switch", name: "Log",
                  states: ["unchecked"], actions: ["focus", "click", "scroll_into_view"],
                  path: "Simulation"}, ...
app_ui_act {id: "n6c1f0e9a2b7d4c31", action: "click"}
  -> done: true, node: {..., states: ["checked"]}, revision: 42
app_ui_tree {filter: "changed_since", since: 41}
  -> nodes: [the switch, {id: "n91d2...", role: "text", name: "Log scale range",
             value: "60 dB", number: {value: 60, min: 10, max: 120}}]
app_ui_act {id: "n91d2...", action: "set_value", value: 40}
  -> node: {..., value: "40 dB", number: {value: 40, ...}}
```

And open Settings and close it again, with the tree alone:

```text
app_ui_tree {root: "menu"}                       -> the File menu item
app_ui_act {id: <File>, action: "click"}         -> the menu opens
app_ui_tree {filter: "interactive"}              -> "Settings…" in the open menu
app_ui_act {id: <Settings…>, action: "click"}    -> dialog: the Settings sheet's id
app_ui_tree {root: "sheet", max_depth: 8}        -> its tabs, switches and Close button
app_ui_act {id: <Close>, action: "click"}        -> gone: true
```

A step-by-step guide is in
[Drive the app through its UI tree](how-to/drive-the-app-through-the-ui-tree.md).

## How the tools fit together

```text
examples / scene_open / scene_new        get a scene
project_open, project_save, project_info .hem projects: the scene with its settings and layout
project_recording                        replay a project's recording: frames, pictures, probes
scene_get, scene_set, scene_patch,       read and edit it
item_add / _update / _remove / _duplicate
scene_check, scene_fix                   advice before a run
waveform, material_eps, geometry_at      inspect excitations, materials, geometry
options_schema                           every option set of the one schema (JSON schema)
run, sparams_run                         start a job (waits, with progress)
job_status, job_wait, job_continue,      follow and steer jobs
job_cancel, job_close, job_list
probes, ports, field_slice, field_at,    results (also while a job runs)
field_box, monitor, material_slice,
far_field, sparams, photons
particles, particle_trace                 charged particles: totals, energies, tracks
export                                   files: CSV, VTI (ParaView), Touchstone
device_info, selftest, gpu_tune,         system and files
mesh_info
app_control, app_screenshot              the app's own run and window (app link only)
world_schema                             every setting of the world model: type, unit, range
material_physics, material_library       material properties beyond EM; the material library
world_open, world_step, world_run,       build and run a world from a scene's version 2 block
world_status, world_fields,              energy budget, field registry, field values
world_field_read, world_checkpoint,      save / load the whole state
world_frames, world_environment          frames and transforms; the environment at a point
field_catalogue                          the quantities modules exchange and every kind's ports
coupling_advice, coupling_apply,         couplings found in a scene: wired, proposed, suggested;
coupling_dismiss                         apply one (one undo step) or set it aside
model_card, validity_check               each model's assumptions and limits; where a scene or
                                         a world leaves them
op_list, op_call, batch                  operators by name; several as one transaction
capabilities_get                         the project's capabilities: on, used by the contents
prop_get, prop_set                       any property by its path, with its option
entity_get                               an object with all its aspects
sketch_get, design_get                   a sketch solved, with its report and curves; the design
undo, redo, history                      every edit tool makes one undo step
world_list, world_close
heat_setup                               heat physics on an object or region, in one undo step
heat_report, heat_probe                  temperatures, power and energy budget; T at points
acoustics_setup                          acoustics on an object or region (c(T) from heat.T)
acoustics_report, acoustics_probe        sound speed, energy; probe series and spectra, paged
acoustics_map, acoustics_room            DFT and Leq maps, paged; RT60, EDT, C80, D50 per band
acoustics_auralise                       a listener's WAV (optionally a dry recording convolved)
fluid_setup                              flow on an object or region (conjugate_with a heat module)
fluid_report, fluid_series               forces, Cd, Cl, St, flow rates, budgets; probe and force series
rigid_report, rigid_series               bodies, joints, contacts, energy budget; a body's motion, paged
lagrangian_setup                         particles on an object or region (carrier_from, density_from, force_to)
lagrangian_report, lagrangian_particles  counts, species, mass, energy; the particles held, paged
lagrangian_frames                        the frames recorded for replay; one frame's sample, paged
fluid_slice                              any flow quantity on a plane of cells, paged
struct_setup                             structures on an object or region (temperature_from heat.T)
struct_report, struct_series             displacement, stress, energy, solver, modes; probe series, paged
struct_slice, struct_modes               displacement, stress or yield ratio on a plane, paged; modes, mode shown
thermo_state, psychrometrics             fluid properties (ideal gas, Peng-Robinson, IAPWS-IF97); moist air
validation_list, validation_run          the validation report's cases (docs/validation.md): run, results as JSON
view_visibility, slice_set, probe_add_at, the context menus' commands (app link only)
timeline_seek, log_get, log_clear,
panel_set
window_open, window_close, window_list   the app's view and panel windows (app link only)
app_ui_tree, app_ui_act                  the whole interface as its UI tree: read it, act on it
                                         (app link only)
```

Scenes and jobs have ids (`s1`, job `1`). Tools take `scene` or `job`; without one they use
the most recent.

### Scenes

Scenes use the JSON ([RFC 8259](standards.md#json)) scene format (resource `hem://docs/scene-format`). Edits go through the
same loader as files, so a bad edit is rejected with the loader's message and the scene stays
as it was.

- `scene_patch` changes top-level parts with a JSON merge patch: objects merge key by key,
  arrays and values are replaced, `null` removes a key. For example
  `{"time": {"dft_decimation": 4}}` makes DFT monitors, far-field faces and photon
  detectors accumulate every 4th step (`"auto"`, the default, picks it from the sources'
  spectrum; 1 is every step; at most 1024), and `{"time": {"dft_decimation": null}}` goes
  back to auto.
- `item_add`, `item_update` and `item_remove` work on one entry of `materials`, `objects`,
  `sources`, `probes`, `monitors`, `ports`, `species`, `particle_sources`, and the version 2
  lists `regions`, `physics`, `couplings`, `outputs` and `frames`, found by `name` or `index`
  (couplings and outputs by `index`). The `world` block is changed with `scene_patch`. A
  version 1 scene becomes version 2 as soon as it uses something of version 2. The `particles` block (store size, seed, static fields, and its `collisions` with a gas) is changed with
  `scene_patch`.
- `options_schema` describes every option set of the one option schema: scene items and
  settings, materials and their physical groups, the world model (`world`, `environment`,
  `frame`, `region`, `physics`, `module.<kind>`, `units`, `coupling`, `output`, `object`) and
  the operators' parameters (`op.*`). Each set has its `id`, `title`, `location` in the scene
  file (also as `json`, as before), `bound` (a scene item the app edits as a struct), a JSON
  schema with one property per key (label, help, unit, range, choices; nested sets included)
  and `options` with types, defaults, references and flags (`animatable`, `readonly`,
  `advanced`). It is the same description the app's editors and the scene loader use; `set`
  picks one by id. `world_schema` reads the same registry.
- `op_list` lists every operator with its parameters' JSON Schema ([JSON Schema 2020-12](standards.md#json-schema)), its project capability
  (`core`, `modelling`, `physics.heat`, ...), category, undo label, default shortcut and
  whether it is internal (generic edits agents use but the app's Tools tab does not list), and
  the list of capabilities. Given `selection` (property paths, as `prop_get` takes), each
  operator also says whether it is `relevant` to that selection, as the app's Tools tab lists
  operators, and `selection` gives the selection's kind and the Tools tab's title for it ("1
  object selected"). Each operator lists the selection kinds it `applies_to` (`none` is
  nothing selected), and `selection_kinds` lists the kinds (`object`, `region`, `material`,
  ...; each domain adds its own). `op_call` records its undo step under the operator's label.
- Custom features (docs/scene-format.md, "feature_types and features"): a scene's
  `feature_types` are operators too. `op_list` lists them (with `custom` true, their `scene`
  and their parameters' JSON Schema; `scene` picks the scene, default the most recent),
  `options_schema` with `scene` lists their option sets (`feature.<name>`), and `op_call` and
  `batch` run them by name, checking their parameters as a built-in operator's: each call is
  added to `features` and evaluated, one undo step under the type's title. Define or change a
  type with `item_add`, `item_update` or `prop_set` on `feature_types`; every edit evaluates
  the calls again, so they follow their inputs.
- Undo history: every edit tool makes one step, `batch` one step for all its calls (labelled
  `label`, else the first call's label and how many more: "Add line and 2 more"), and the
  list tools a step named by what changed ("Add material copper"). `history` lists the steps
  oldest first, each with its `label`, `id` and `parent` (the step it follows: the steps form
  a tree, ready for branches later), `time` (seconds since 1970 UTC), `site` (`app` or
  `mcp`), `ops` (the operators its calls ran) and `bytes`, and the history's `position`,
  `undo_label`, `redo_label`, `bytes`, `budget_bytes` and `folded` (old steps folded away to
  stay within the budget, `--max-history`). `undo` and `redo` answer the labels they took.
  On the app's scene they are the app's own steps, the ones Edit > Undo names: an MCP edit of
  the app's scene is a step of the app's history under its operator's label, and `undo`
  undoes it there. `project_save` with `history` true keeps a scene's undo steps in the project
  (off by default), and `project_open` takes them back when they lead to the saved scene.
- Project capabilities (DESIGN.md "One tool, not a bundle", rule A; docs/scene-format.md
  `capabilities`): `capabilities_get` lists each capability with `on` and `used` (the scene's
  contents use it) and whether the scene names its set (`chosen`). `op_call` with
  `project.capability.set` `{capability, on}` turns one on or off in one undo step, as the app's
  File > Capabilities does. While a scene names its set, every operator of a capability that is
  off is refused with its name ("Heat is turned off in this project: turn it on to use
  heat.setup"); turn it on first, in the same `batch` if you like. A scene that names no set
  follows its contents and refuses nothing, as before.
- The app's Tools tab (DESIGN.md "One tool, not a bundle", rule B) lists, for the selection,
  what `op_list` with that `selection` marks `relevant`; agents run tools with `op_call`.
  `app_control` `layout` takes `side_tab` (`project` or `tools`), and the app's state gives
  `panels.side_tab`, the tool whose settings are open (`tool`: its `op`, `params` and the
  `error` of a refused OK) and the open `sheet` (0: none).
- Layout presets: `app_control` `layout` with `preset` (Simulate, Model, Results, as the
  capabilities offer them, or a saved layout's name), `save_as` and `remove`; a layout changes
  the panels, the side panel's tab and the view, never the scene.
  follows its contents and refuses nothing, as before. `capabilities_get` also lists the
  `suggestions` (a capability that is off and what in the design it would help with:
  `reason`, `key`; HEM never acts on one by itself; `op_call project.capability.dismiss {key}`
  is Not now) and the project `templates` (`op_call project.template.apply {template}` sets
  exactly a template's capabilities). `app_control` `layout` `capabilities_page` opens or
  closes the Capabilities page; `app_control` `new_project` with `template` opens an empty
  project with that template's capabilities (File > New project).
- Unknown keys are ignored by the loader. Replies show the item as it was stored, so a
  misspelt key is visible there.
- Some options apply only in some contexts (`applies_when` in `options_schema`: an output's
  `axis` and `position` only for slices, `at` only for series). `prop_set` refuses such an
  option where it does not apply and says why. Whole entries and patches (`item_add`,
  `item_update`, `scene_patch`, `scene_set`, `scene_open`, `op_call`, `batch`) still load, for
  compatibility, and the reply carries `warnings`: one message per ignored key, with the same
  reason (`outputs/0/axis: 'axis' applies only when kind is slice, not volume; it is
  ignored`).

### Projects

A project (`.hem`, [docs/hem-format.md](hem-format.md)) holds a scene with its materials, the
app's view settings and workspace layout, and (as later parts of Phase 11b add them) the
run's state and its recording. The parameters of `project_save` and `project_open` are the
option sets `op.project.save` and `op.project.open`, the ones the app's File menu uses, so
their input schemas come from `options_schema` too.

- `project_save` writes a scene as a project: `path` (default: the project's own file, else
  `<scene id>.hem` in the output folder; a `.json` path is refused, `scene_save` writes
  scenes) and `level` (Zstandard ([RFC 8878](standards.md#zstd)) compression, 1 to 19,
  default 3). The file is written next to its target and checked before it replaces it,
  so a failed save never damages the old project. The answer has the project's information.
- `project_save` embeds the mesh files the scene names unless `meshes` is `reference`, so the
  project opens on any machine.
- `project_open` opens a project as a new scene (`id` names it). Its settings and layout are
  kept with the scene and written back by the next `project_save`, so a project made in the
  app keeps them when an agent edits its scene. `scene_open` with a project's `path` does the
  same.
- `scene_open` and `project_open` refuse a scene file or project that names mesh files
  outside its own folder (after every link is resolved; a project's embedded meshes are
  fine), and the error names each file. `allow_outside_meshes: true` loads them for that call
  only; `app_control`'s `open` takes it too. `--root` bounds every mesh path either way
  ([docs/scene-format.md](scene-format.md#security)).
- `project_info` reads what a project file says about itself without opening it: title, run
  state (`new`, `running`, `paused`, `done`, `failed`), steps or simulated time done, the HEM
  that wrote it, and every chunk with its size. `settings` true adds its settings and layout;
  `verify` true reads every chunk and checks its SHA-256 digest ([FIPS 180-4](standards.md#sha2)).
- Runs: `project_save` with `job` (a run job that is paused, done or cancelled) and / or
  `world` (an open world) keeps their state, so the project can resume; the scene saved is
  the one they ran. `project_open` with `mode` `resume` brings the run back: a paused job
  (`job_continue` runs it on) and / or an open world (`world_run`), bit for bit as a run that
  never stopped. It is refused when the project holds no run, when the scene changed after
  the run was saved, or when the job's backend is not the one that saved it.
- `run` takes `record` (`axis` x, y or z, `position` in m, `frames`, default 200, and the
  bounds `error_e` V/m and `error_h` A/m, default 0: exact) to record that field plane while
  the job runs, each frame compressed on a worker thread; `project_save` with that `job`
  keeps the recording (unless `recording` is false), as the app and `hem-cli run --record` do.
- Recordings: `project_save` keeps the app's recording unless `recording` is false;
  `recording_error_e` (V/m) and `recording_error_h` (A/m) keep it within those bounds instead
  of exactly (never the run or the probes). `project_recording` replays a project's recording
  without running it: the plane, the step of every frame and the bounds; with `frame` or
  `step`, that frame's component as a picture and its range (`values` true adds the numbers,
  each within the bound); `probes` true adds every probe's series. In the app,
  `project_open` with mode `replay` loads the recording and plays it.
- Autosave and crash recovery (app link only): `project_autosave` sets the minutes between
  autosaves (0 off) or autosaves `now`; `project_recovery` lists (`op` `list`) what a session
  that did not close left, and recovers or discards the copy the app offered at start (or
  the one at `path`). `app_control` takes the same as the actions `autosave` and
  `recovery`, and its state reports `autosave_minutes` and `recovery_offered`.
- The app's undo history (app link only): `app_control` action `history` answers the steps
  as `history` does, and sets Settings > Projects' `budget_bytes` (16 MiB to 4 GiB, 256 MiB by
  default) and `save_with_project` (Save keeps the undo history; off by default); with `undo`
  or `redo` it takes that many steps. The state reports `undo_label` and `redo_label`.
- `project_recent` (app link) lists the app's recent projects and scenes as its welcome
  screen shows them: for a project its title, state, progress, whether its run and recording
  are kept, and the `actions` it offers (`resume`, `replay`, `open`), each one `project_open`
  with that `mode` and `scene` `app`. `app_control` has it as the action `recent`.
- On the app's scene (`scene` `app`, app link only), `project_save` and `project_open` are
  the app's File > Save as and File > Open, with the same results; `project_open` is refused
  while the app has unsaved changes unless `discard_unsaved` is true. `app_control`
  takes them as the actions `project_save` and `project_open` with the same arguments.

### Jobs

`run` starts a job and, by default, waits for it with progress notifications. With
`wait: false` it returns at once; `job_wait` waits later. With `steps` the run pauses at that
step: read the fields, then `job_continue`. Cancelling the request (or `job_cancel`) stops
the run; the results so far stay readable and the run can continue. Each finished job keeps
its GPU memory until `job_close`.

### Results

- `field_slice` returns a picture of a field plane (E or H magnitude, or one component) with
  statistics; `values: true` adds the numbers. Planes cover the whole grid, absorbing layers
  included; `plane.origin_uv_m` and `cell_uv_m` give the coordinates.
- `probes` gives signals and spectra with their strongest peaks (resonances).
- `monitor` gives frequency-domain planes from DFT monitors.
- `far_field` gives radar cross-section ([IEEE Std 686-2024](standards.md#rcs)): backscatter, theta cuts and the maximum. Every direction it is asked for, and the backscatter, are transformed in one batch (`hem_solver_rcs_many`), about 12 times faster on macOS and 1.6 times elsewhere than one at a time, with the same values.
- `photons` shows light as particles on a photon detector (a monitor of type
  `photon_detector`): detection events drawn from the wave's energy flux at the detector's
  frequency, a histogram along the detector against the counts the flux predicts (with a
  chi-square to compare them), the energy and photons per hertz that crossed it, and a
  picture of where the photons landed. `photons` and `seed` override the scene's values and
  `file` writes every event as CSV ([RFC 4180](standards.md#csv)). This is a semi-classical picture: it does not model
  quantum states of light.
- `particles` reads the charged particles of a run job, while it runs or after: totals now
  and over time (count, injected, removed, kinetic and field energy, charge escaped through
  the boundary, ionisations and secondary electrons), the collisions with a background gas
  (`collisions`: the gas, totals, ionisations, heat given to the gas, energy spent on
  thresholds and counts per species and process), the secondary emission per surface and
  species (`secondary_emission`: impacts, electrons released, the effective yield), a
  breakdown judgement (`breakdown`: for the particle count and the ionisation and emission
  rates the verdict `growing`, `steady`, `decaying` or `unknown`, the growth rate and
  doubling time from a fit over the later half of the history, and the Townsend ionisations
  and secondary electrons per starting electron), the charge each object collected and its
  current, an energy histogram in
  eV, and a phase space (position along `phase_x` against `phase_p`: a momentum component
  gamma·v or the energy) as numbers and a density picture. `species`, `region_min` and
  `region_max` narrow the selection. The totals over time are recorded while the job runs,
  about four times a second of computing time.
- `particle_trace` follows up to 64 particles: it runs the scene on its own solver to
  `start_step`, picks the first `n` particles that match `species` and the region, and
  records their positions and energies for `steps` steps (every `every` steps), with a
  picture of the tracks in `plane`. Particles have no permanent identity, so each one is
  followed by where it should be and its momentum; two particles in the same place with
  nearly the same momentum can be exchanged. It reads the whole store every step, so it
  accepts stores of up to 500,000 particles.
- `sparams` gives the S-matrix in dB and phase; `ports` the port voltages over time.
- `field_box` gives the field on every node (or every n-th) of a 3D box; `material_slice`
  shows which material each grid node got, to check the discretisation.
- `waveform`, `material_eps` and `geometry_at` check the inputs without running: an
  excitation's samples and band, a material's complex permittivity ([IEC 80000-6:2022](standards.md#em-quantities)) over frequency, and which
  objects and material are at given points.
- `run`, `sparams_run`, `particle_trace`, `device_info` and `selftest` take every solver
  option: `backend`
  (auto, gpu, cpu), `fallback_adapter`, `gpu_validation`, `gpu_api` (`vulkan`, `metal`, `dx12`,
  gl) and `gpu_tiling` (true: the field updates go through workgroup memory; same results,
  speed depends on the GPU), `gpus` (a count, `"all"` or `"same:N"`: cut the grid into
  slabs over several GPUs, same results, particles need one GPU) and `halo` (ghost layers
  between slabs). The job's `solver` object reports `gpu_tiling`, `gpus` and `halo`.
- `gpu_tune` reports the workgroup shape the FDTD field updates use on this GPU and where it
  comes from (`action: "show"`, the default), times every candidate shape again and caches
  the fastest (`"run"`, a few seconds; each shape's steps per second come back), or forgets
  this GPU's entry so the next run tunes again (`"forget"`). Every shape gives bit-identical
  results; `hem-cli gpu-tune` and the app's Settings > Device do the same.

- The preview precision is a scene setting (`solver.precision`, `"full"` or `"preview"`):
  `scene_patch {solver: {precision: "preview"}}` or `prop_set` at `solver/precision`. The
  job's `solver` object reports the `precision` that ran (`"full"` on a GPU without 16-bit
  floats).
- `run` and `sparams_run` take `dft_decimation` (`"auto"` or 1 to 1024) to override the
  scene's `time.dft_decimation` for that run; set it in the scene with
  `scene_patch {time: {dft_decimation: 4}}` (read it back with `scene_get`; absent means
  auto). The job's `solver` object reports the `dft_decimation` in use.
- Results that are large come back thinned to `max_points` (set 0 for all); `export` and the
  `file` options write everything. Files are returned as links (`file://`) that can be read
  as resources.

### World model

Everything of the world engine (docs/world.md) is editable here, and the tools, the scene
loader and the app's editors read the same **option schema** (`src/schema/`), so they
cannot drift apart: a CI test sets every option of every schema through these tools and reads it
back from the stored scene, and checks that every key of a stored version 2 scene has a schema.
Another (`unit.option_parity`) sets every option through the app's inspector and through
`prop_set` and requires the same result, and reads every struct-bound option back with
`prop_get`.

- `world_schema` lists the option sets: `material.thermal`, `.fluid`, `.mechanical`,
  `.acoustic`, `.phase_change`, `world`, `region`, `physics`, `coupling`, `output`, and one per
  module kind (`module.source`, `module.relaxation`, `module.em`, ...). With `id` it gives one
  set in full: every key's type, SI unit ([SI Brochure 9th ed.](standards.md#si-units)), range, default and meaning, and a JSON Schema ([JSON Schema 2020-12](standards.md#json-schema)).
- `material_physics` reads a scene material's property groups, sets values (`set: {thermal:
  {conductivity: 401}}`; numbers, `{value}`, or tables `{T: [...], value: [...]}`; `null`
  removes a key), checked against the schema before the scene loader sees them, removes a
  group, and evaluates every property at a `temperature`.
- `material_library` lists and gets the built-in library (every value with its source; read
  only), keeps a session library of your own (`put`, `remove`, `save` and `load` a file), and
  copies a material into a scene (`use`, with `as` for its name there).
- `world_open` builds a world from a scene's regions, physics and couplings (each module's
  options checked against its schema) and returns its id and field registry. `world_step`
  advances whole windows, `world_run` advances to a time (default the scene's
  `world.end_time`) with progress and cancellation. `world_status` gives each module's energy
  (stored, its change since setup, received, emitted, lost, and the parts received from and
  sent to couplings) and steps, every coupling (environment fills too) with what it carries
  (`energy`, `state` or `environment`, and its catalogue quantity), its energy sent, received
  and not covered by the destination, and Picard iterations, and the balance
  `received - lost - (stored - stored at open)` with `unaccounted`, the energy no coupling
  accounts for.
  `world_fields` lists the registry with each field's catalogue quantity and its minimum,
  maximum and mean; `world_field_read` returns
  one component at the sample nearest a point, or its values thinned to `max_values`.
  `world_checkpoint` saves or loads the whole state (a mismatched or damaged file changes
  nothing). `world_close` frees it.
- `field_catalogue` lists the quantities modules exchange (docs/world.md, "Field catalogue"):
  each one's SI unit, components, defining standard and transfer, which fields publish and need
  it, and every module kind's ports with the condition under which the module declares them;
  `quantity` or `kind` narrows it. Coupling ends, `world_field_read` and outputs may name a
  field by its quantity (`heat.temperature` for `heat.T`).
- `coupling_advice` lists where the scene's physics interact (docs/world.md, "Couplings found,
  not only declared"): `wired` (both modules on, one object, a heat source one publishes and the
  other reads; the coupler wires it when the world is built), `proposed` (both on, but whether it
  matters depends on size) and `suggested` (it needs a module that is off, which is never turned
  on by itself). Each item has its id, reason, estimate in words, `measure` and `value` (a
  temperature rise in K, a relative property or sound-speed change, stress over yield strength),
  `power_w` where it is an energy flow, and `apply_calls`, the operator calls that apply it.
  `coupling_apply` runs them as one undo step (the same calls as the app's button);
  `coupling_dismiss` sets an item aside in `world.dismissed` until its estimate changes by an
  order of magnitude. `include_dismissed` lists those too.
- `model_card` gives each model's card (docs/world.md, "Validity limits"): what it assumes, its
  limits (the measure, where it holds, the alternative outside, the source of the limit), the
  standards it follows and its validation evidence. `validity_check` lists where a scene leaves a
  limit before it runs (lumped ports, skin depth, Debye length and plasma period, cells per sound
  or shear wavelength, the linear-acoustics amplitude, the Mach number) and, with `world`, what an
  open world's fields have reached after steps (Mach number, the Boussinesq range, strain and
  yield, boiling, property tables): the limit, the value and bound, the text and the
  alternative, the same list the app shows.
- `world_frames` lists the frame tree and carries a point or vector between two frames at a
  time; `world_environment` gives gravity, magnetic field, pressure, temperature, density and
  irradiance ([ISO 80000-7:2019](standards.md#radiation-quantities)) at a point of a frame, as modules see them. Frames, regions and objects in frames,
  `physics[].units` and the `environment` block are edited like the rest of the scene
  (`item_add` on `frames`, `scene_patch` for `environment`), checked by their option sets
  (`frame`, `environment`, `environment.gravity`, ..., `units`, `object`).
- Objects are **entities** with aspects (docs/architecture.md). `entity_get` shows one object
  (or all) with its shape, material and that material's physical property groups, frame, the
  regions attached to it with their modules, and the couplings that use them. The operators
  `entity.physics.attach` (a region that follows the object's bounds, and modules on it),
  `entity.physics.detach`, `entity.rename` and `entity.remove` keep every reference whole: a
  rename updates the regions that name the object, a removal takes its regions, modules,
  couplings and outputs with it. Call them with `op_call` or in a `batch`; each is one undo step.
- Module kinds available in the world now: `em` (time-harmonic electromagnetics: the
  cycle-averaged absorbed power of the scene's continuous-wave sources, with materials that
  follow a coupled temperature), `heat` (heat conduction, docs/physics/heat.md), and `source`
  and `relaxation`, small reference modules with exact solutions for building and testing
  couplings. Transient electromagnetics runs with `run`.
- Heat: `heat_setup` gives an object (a region that follows its bounds) or a region a heat
  module with its options (scheme, boundaries, sources, contacts, anisotropy, device,
  tolerances; `world_schema` id `module.heat` lists every key) and couples another module's
  power density into it (`source_from`), as one undo step: the operator `heat.setup`, also
  callable with `op_call` and in a `batch`. Every option stays editable afterwards with
  `prop_set` (`physics/heat/boundaries/0/h`) like any other property. After `world_open`,
  `heat_report` gives each heat module's temperatures, source and boundary power, energy budget
  and last solve, and `heat_probe` the temperature at one point or at any number of points a
  page at a time. The ambient and sky temperatures of convection and radiation come from the
  scene's `environment` unless a boundary gives its own.
- Acoustics (docs/physics/acoustics.md): `acoustics_setup` gives an object (a room, an
  enclosure) or a region an acoustics module with its options (background medium, boundaries,
  sources, probes, monitors, air absorption ([ISO 9613-1:1993](standards.md#air-absorption)), device; `world_schema` id `module.acoustics`) and
  couples another module's temperature into it (`temperature_from`, for example, `heat.T`) so the speed
  of sound follows `c(T)`, as one undo step: the operator `acoustics.setup`. Options stay
  editable with `prop_set` (`physics/acoustics/sources/0/frequency`). After `world_open` and
  `world_run`: `acoustics_report` (time step, sound speeds, temperatures, energy, probes,
  monitors, the grid's resolved frequency), `acoustics_probe` (a probe's pressure or velocity
  every step, or its spectrum, a page at a time), `acoustics_map` (a monitor's Leq or DFT map,
  a page at a time), `acoustics_room` ([ISO 3382-1:2009](standards.md#reverberation-time): EDT, T20, T30,
  C50, C80, D50 and centre time, broadband and per octave or third octave
  ([IEC 61260-1:2014](standards.md#octave-bands)), with Sabine's and Eyring's predictions
  ([Sabine 1922, Eyring 1930](standards.md#sabine-eyring)) when given the room's volume, surface
  and absorption) and `acoustics_auralise` (the listener's sound as a
  WAV ([RIFF WAVE 1991](standards.md#wav)) file in the output folder, or a dry recording convolved with the probe's response). A
  recording a source plays (`signal: wav`) is read through the same path rules as every file:
  relative to the output folder, inside the server's root.
- Fluid flow (docs/physics/fluids.md): `fluid_setup` gives an object (a room, a duct, a wind
  tunnel) or a region a fluid module with its options (background fluid, lattice, collision,
  turbulence, heat, boundaries, forces, probes, planes, scalars, sources, initial conditions,
  device; `world_schema` id `module.fluid`) as one undo step: the operator `fluid.setup`. With
  `conjugate_with` it couples a heat module both ways (its `T` into the flow's
  `wall_temperature`, the flow's `wall_heat` into its `source`), turns heat on and makes the
  bodies' surfaces coupled: conjugate heat transfer in one step. Options stay editable with
  `prop_set` (`physics/flow/boundaries/0/velocity`). After `world_open` and `world_run`:
  `fluid_report` (lattice, fluid, Reynolds and Mach numbers, pressures, temperatures, heat into
  bodies, the mass and energy budgets, forces with their mean, Cd, Cl and Strouhal number, flow
  rates through planes, probes, scalars; the projection solver's pressure iterations and
  divergence; the compressible solver's schemes, Mach number, density range, total energy,
  momentum, `gamma` and sound speed), `fluid_series` (a probe's velocity and pressure or a
  force, sample by sample, a page at a time) and `fluid_slice` (speed, a velocity component,
  pressure, density, vorticity, Lighthill's source, temperature, wall heat, the Mach number of a
  compressible run or a scalar on a
  plane of cells, a page at a time).
- Structures (docs/physics/structures.md): `struct_setup` gives an object (a bracket, a beam,
  a block of ground) or a region a structures module with its options (analysis `dynamic`,
  `static` or `modal`, background, boundaries and supports on objects, loads, gravity, sources,
  probes, modes, device; `world_schema` id `module.struct`) as one undo step: the operator
  `struct.setup`. With `temperature_from` it couples another module's temperature (`heat.T`)
  into the module's `temperature` and makes the analysis static with the coupled temperature:
  thermal stress in one step. Options stay editable with `prop_set`
  (`physics/struct/loads/0/amount`). After `world_open` and `world_run`: `struct_report` (the
  largest displacement, von Mises stress and yield ratio; waves: steps, time step, the fastest
  P and slowest S speed and the energy budget; statics: solves, conjugate-gradient iterations
  and residual and the energy bookkeeping; modes: each mode's frequency, participation factors,
  effective masses and mass fractions, and `linear_solver`: `banded_cholesky` when `K + s M`
  was factored once, `pcg` when its solves iterated, with `cg_iterations`), `struct_series` (a probe's velocity and displacement
  every step, a page at a time), `struct_slice` (displacement, velocity, a stress component,
  von Mises stress or yield ratio on a plane of cells, a page at a time) and `struct_modes`
  (the modes; `show` puts a mode's shape in the fields at once and sets the scene's
  `mode_shown`, one undo step, so worlds built later show it too).
- Rigid bodies (docs/physics/rigid.md): a physics entry of kind `rigid` (`world_schema` ids
  `module.rigid`, `rigid.body`, `rigid.joint`) added with `item_add` and edited with `prop_set`
  (`physics/rb/bodies/0/restitution`, `physics/rb/joints/0/axis`) like any other property.
  After `world_open` and `world_run`: `rigid_report` (time step, steps, contacts, the largest
  joint error, the energy budget with the scheme's residual, total momentum and angular
  momentum, and each body's mass, principal moments, position, orientation, velocities,
  energies and coupled force and torque, and each joint) and `rigid_series` (a body's time,
  centre of mass, orientation, velocities and energies sample by sample, a page at a time).
- Particles (docs/physics/particles.md): `lagrangian_setup` gives an object or region a
  particle module in one undo step (the `lagrangian.setup` operator: `options` of
  `module.lagrangian` with its `species`, `sources` and `boundaries`, `carrier_from` a
  flow's velocity such as `flow.u` for tracers to follow and droplets to be dragged by,
  `density_from` a flow's density such as `flow.rho` for the droplets' drag and buoyancy, and
  `force_to` a fluid's `force_density` input such as `flow.force_density` that the droplets'
  drag acts back on); every option is then edited with
  `prop_set` (`physics/dust/species/0/density`, `physics/dust/sources/1/rate`). After
  `world_open` and `world_run`: `lagrangian_report` (device, time, steps, particles held,
  injected, removed and dropped, frames, mass, momentum, kinetic and potential energy, and
  per species its method, particle mass and counts; droplet species add their drag law,
  Stokes relaxation time and settling velocity, and modules with droplets a `carrier` block
  with the exchange (`two_way_implicit` or `one_way`), the carrier's density and viscosity, the
  last window's drag force on it and the drag impulse given so far; with material points
  (method `mpm`) an `mpm` block: the step limit, wave speed, CFL number, plastic strain, von
  Mises stress, pressure and the range of `J`; for SPH ([Monaghan 2005](standards.md#sph)) an
  `sph` object: smoothing length, sound speed, sub-step and sub-steps per `time_step`, largest
  speed, Mach number, largest density error and the pressure range; with grains (method `dem`)
  a `grains` block with the sub-steps, contact and Rayleigh times, contacts, coordination
  number, largest overlap and slots that overflowed, and the energy budget in `energy`:
  rotational, elastic, `loss_damping`, `loss_friction`, `drag_work` and `budget_residual`;
  `fluid_report` gives the fluid's momentum and the coupled force), `lagrangian_particles` (id,
  species, position and velocity of the particles held, then plastic strain, stress, pressure
  and `J` for material points, density and pressure for SPH, radius, angular velocity and
  contacts for grains, a page at a time, optionally one species) and `lagrangian_frames` (the
  frames recorded for replay, and one frame's sample a page at a time, with plastic strain,
  stress, density, pressure, angular speed and contacts). The app's view settings
  `particle_color` (`energy`, `species`, `id`, `plastic_strain`, `stress`, `pressure`,
  `rotation`, `contacts`) and
  `particle_frame` (-1 the latest) go through `app_control`.
- Validation (docs/validation.md): `validation_list` gives the cases with the standard and
  edition whose procedure each follows (IEEE Std 1597.1-2022, ASME V&V 20-2009 (R2021),
  IAPWS-IF97 ([IAPWS R7-97(2012)](standards.md#iapws-if97)), ISO 3382, IEC 61260-1; V&V terms as in
  [ASME VVUQ 1-2022](standards.md#vv-terminology)), the reference, quantity, tolerance and its source, and
  the standards table. `validation_run` runs a case, a group (`em.`) or all of them at the
  `quick` or `full` level, optionally on the GPU, and returns the checks, FSV (ADM, FDM, GDM,
  GRADE, SPREAD), grid studies (observed order, extrapolated value, GCI; [Celik et al. 2008](standards.md#gci)) and E with u_val and
  the expanded U_val = k u_val (k = 2; docs/validation.md, "Measurement uncertainty") as JSON; `report_dir` also writes the report (Markdown, HTML, JSON). The same cases run from
  `hem-cli validate` and the app's Help > Validation report.
- Limits: at most 16 open worlds, 10,000,000 windows per call, 200,000 values per read and 256
  materials in the session library. Each world is locked while a call uses it, so two calls on
  one world take turns; closing a world another call is using frees it when that call ends.

### Design: variables, datums and sketches

The design sections of a scene (docs/scene-format.md, "Version 3"; docs/suite/cad.md) are
edited with operators through `op_call` and `batch`, like everything else, and read with two
tools. A batch is one undo step, so a whole sketch built in one `batch` goes away with one
`undo`.

- Operators: `variable.set` (create, change the expression, rename with `new_name`: every
  expression that uses it follows), `variable.remove` (refused while used; the message names the
  users), `datum.add`, `datum.update`, `datum.remove`, `sketch.create`, `sketch.remove`,
  `sketch.rename`, `sketch.set_plane`, `sketch.add_entity` (its `points` are existing points by
  name or id, or `[x, y]` for new ones), `sketch.add_polyline`, `sketch.add_rectangle`,
  `sketch.remove_entity` (with what depends on it), `sketch.move_point`, `sketch.drag` (the
  solver's drag: the point follows as far as the constraints allow; with `entity`, a curve,
  and `from`, where it was grabbed, each of its points is dragged by `to` less `from`), `sketch.set_construction`,
  `sketch.constrain` (a dimension without `value` keeps the size it has), `sketch.remove_constraint`,
  `sketch.set_dimension` (an expression with units, or `driving: false`), `sketch.solve`, and
  the editing operators: `sketch.trim` and `sketch.split` (`entity`, `at`: the point picked on
  it), `sketch.extend` (`entity`, `end` start or end, or `at` near the end), `sketch.offset`
  (`entity`: a chain or a circle, `distance`, `corner` arc or extend, `constrain`),
  `sketch.mirror` (`entity`, `axis`: a line, `symmetric`), `sketch.fillet` (two curves,
  `radius`), `sketch.chamfer` (two lines, `distance`, `distance2`) and `sketch.pattern`
  (`entity`, `kind` linear with `step` [dx, dy] or circular with `centre` and `angle`,
  `count`). Lengths and angles are numbers or expressions. Kept entities keep their ids; new
  ones carry `origin` (`op`, `op_id`, `from`, `key`); the result lists `created`,
  `created_constraints`, `removed` and `removed_constraints` (each with its `reason`).
  `op_list` gives each one's parameters, its capability (`modelling`), category (`sketch`,
  `datum`, `variable`), default key and whether it is relevant to a `selection` of paths
  (`sketches/Sketch1/entities/L1`): with two lines picked, `sketch.constrain` is relevant.
- Every operator returns the document solved: the sketches it changed, and those that use a
  variable whose value changed (found through the dependency graph), are solved again, and the
  reply's `solved` lists them with their reports. A conflicting constraint is kept with the
  report (`over_conflicting`, the `conflicting` ids) and the geometry as it was, so it can be
  seen and fixed.
- `sketch_get` (`sketch`: name or id; `chord_tolerance`, default 1e-5 m) returns the sketch's
  JSON, its `solve` report, each constraint with the names of what it holds, its value as text
  (`"20 mm"`) and whether it is redundant or conflicting, and `curves`: the plane's frame and
  every curve tessellated in the plane and in world coordinates, with every point.
- In the app, every way to start a sketch (the Sketch view's New sketch on XY / YZ / XZ,
  Insert > New sketch, the Tools tab's New sketch) runs `sketch.create` and then opens the new
  sketch; an agent does the same with `op_call` `sketch.create` (`plane` `XY`, `YZ`, `ZX` or a
  plane datum) and `app_control` `view` with `sketch` set to its name. `app_control` `search`
  with `query` `new sketch` and `run` runs Insert > New sketch itself.
- `design_get` returns the variables with their values (`value` in SI, `text` as `"30 mm"`, or
  the `error`), the datums with the frames planes place (`placed`: origin, axes, normal), and
  each sketch's plane, size, status and degrees of freedom.

## Example session

```text
examples                                  -> pec_cavity, dipole_freespace, ...
scene_open {example: "dipole_freespace"}  -> scene s1
scene_check                               -> no problems; 1.2 M nodes
item_add {list: "probes", item: {name: "far", component: "Ez", position: [0.04, 0, 0]}}
run {steps: 300}                          -> job 1 paused at step 300
field_slice {component: "Ez", axis: "z"}  -> picture of the outgoing wave
job_continue                              -> job 1 done
probes {probes: ["far"]}                  -> signal and spectrum
export {kind: "fields_vti"}               -> file:///.../job1_fields.vti
```

## Resources and prompts

| Resource | Contents |
| --- | --- |
| `hem://docs/scene-format` | The scene format |
| `hem://docs/mcp` | This guide |
| `hem://examples/{name}` | An example scene |
| `hem://scene/{id}` | An open scene |
| `hem://ui/tree` | The app's UI tree, as `app_ui_tree` answers by default; subscribe to hear when it changes (app link only) |
| `file:///{path}` | Any file, for example, a result |

Prompts: `antenna_design`, `rcs_study`, `debug_scene`, `material_sweep`, `beam_study`.

A charged-particle session:

```text
scene_new {size: 0.02, cell: 0.001, steps: 300}          -> scene s1
item_add {list: "species", item: {name: "e", preset: "electron", weight: 1000}}
item_add {list: "particle_sources", item: {type: "beam", species: "e",
          center: [0, 0, -0.006], radius: 0.002, direction: "+z", energy_ev: 2000,
          current: 0.01}}
scene_check                                              -> plasma and store checks
run                                                      -> job 1 done
particles {bins: 40, phase_x: "z", phase_p: "uz"}        -> totals, energies, phase space
particle_trace {n: 8, start_step: 100, steps: 100}       -> tracks and a picture
```

## Protocol

JSON-RPC 2.0 over stdio, one message per line, or Streamable HTTP (POST `/mcp`, answered as
an event stream or as JSON). The server provides tools (with structured results), resources,
resource templates, prompts, completion, logging, progress, cancellation and resource
subscriptions. Over HTTP it listens on 127.0.0.1 only and refuses requests from web pages of
other sites (Origin and Host checks).

It speaks the current MCP revision,
[2026-07-28](https://modelcontextprotocol.io/specification/2026-07-28/changelog), and the
earlier handshake revisions 2025-11-25, 2025-06-18, 2025-03-26 and 2024-11-05, chosen request
by request, so old and new clients work with the same server.

**2026-07-28 (no handshake).** Each request names its revision and the client's capabilities
in `params._meta`:

```json
{"jsonrpc": "2.0", "id": 1, "method": "tools/list", "params": {"_meta": {
  "io.modelcontextprotocol/protocolVersion": "2026-07-28",
  "io.modelcontextprotocol/clientInfo": {"name": "my-agent", "version": "1.0"},
  "io.modelcontextprotocol/clientCapabilities": {}}}}
```

- `server/discover` returns `supportedVersions`, `capabilities`, `instructions` and the
  server's name and version (`_meta["io.modelcontextprotocol/serverInfo"]`). A client that
  speaks both eras can send it first over stdio: an answer means this revision works.
- Every result has `resultType: "complete"` and the server's identity in `_meta`. The
  results of `server/discover`, `tools/list`, `prompts/list`, `resources/templates/list`
  (`ttlMs` 3,600,000: they stay the same while the server runs), `resources/list` and
  `resources/read` (`ttlMs` 0: open scenes and jobs change at any time) carry `ttlMs` and
  `cacheScope: "private"`.
- `tools/list` lists the tools in the same order every time. Each tool has `annotations`
  (read-only, destructive and idempotent hints) and an `inputSchema` in JSON Schema 2020-12;
  a unit test checks every schema against the 2020-12 keywords.
- Log messages (`notifications/message`) are sent only for a request whose `_meta` has
  `io.modelcontextprotocol/logLevel`, on that request's stream, for messages logged while its
  tool runs.
- Errors: a request without the protocol version or the client capabilities gets `-32602`;
  a revision the server does not speak gets `-32022` with `data.supported` and
  `data.requested`; a resource that does not exist gets `-32602` (earlier revisions:
  `-32002`). `initialize`, `ping`, `logging/setLevel` and `resources/subscribe` belong to
  the earlier revisions and get `-32601` here, and so does a request sent in a batch.
- Over HTTP, each POST carries `MCP-Protocol-Version`, `Mcp-Method` and, for `tools/call`,
  `prompts/get` and `resources/read`, `Mcp-Name` (plain, or `=?base64?…?=`), matching the
  body. A missing or different header gets `400` with `-32020` (header mismatch); an
  unsupported revision or a malformed request `400`; an unknown method `404` with `-32601`.
  Closing a request's event stream cancels the request. No session ids are made.

**2025-11-25 and earlier.** The client starts with `initialize` (the answer names the
client's revision when it is one of these, else 2025-11-25) and `notifications/initialized`; `ping`,
`logging/setLevel` and `resources/subscribe` work as before, and results look as they did.

Not implemented from 2026-07-28: multi round-trip requests (`input_required` results) and
the client features they carry (elicitation, and the deprecated roots and sampling), since no
HEM tool asks the client for anything while it runs; and the tasks extension (long runs are
jobs that `run` with `wait: false` starts and `job_status` follows). Logging, deprecated in
2026-07-28, is still served for clients that ask for it.
