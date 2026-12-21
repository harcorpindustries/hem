/*
 * The option sets of projects (project.h): the parameters of Save and Open (shared by the app's
 * File menu, hem-cli and the MCP tools project_save and project_open, whose input schemas are
 * made from these sets), and the settings and layout a project keeps (settings.json and
 * layout.json, checked against these sets when a project is opened).
 */
#include "project/project.h"

#include "schema/options.h"

#include <stddef.h>

/* clang-format off */
#define P(k, t, u, lo, hi, d, ds, ch, h, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .def = (d), \
     .def_str = (ds), .choices = (ch), .help = (h), .offset = HEM_NO_OFFSET, .ref = (r)}
#define PR(k, t, u, lo, hi, d, ds, ch, h) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .required = 1, .def = (d), \
     .def_str = (ds), .choices = (ch), .help = (h), .offset = HEM_NO_OFFSET}
#define BIG 1e300
/* clang-format on */

/* ------------------------------------------------------------------ Save and Open */

static const HemOption k_save[] = {
    P("path", HEM_OPT_STRING, "", 0, 4095, 0.0, NULL, NULL,
      "Where to save the project (.hem). Empty: the project's own file.", NULL),
    P("run", HEM_OPT_BOOL, "", 0, 0, 1.0, NULL, NULL,
      "Keep the run's state, so it resumes from where it stopped, bit for bit.", NULL),
    P("recording", HEM_OPT_BOOL, "", 0, 0, 1.0, NULL, NULL,
      "Keep the run's recording (the timeline's frames and every probe), so it replays without "
      "running again.",
      NULL),
    P("recording_error_e", HEM_OPT_NUMBER, "V/m", 0.0, 1e30, 0.0, NULL, NULL,
      "Keep the recording's electric field within this absolute error (0: exact). Never used "
      "for the run's state or the probes.",
      NULL),
    P("recording_error_h", HEM_OPT_NUMBER, "A/m", 0.0, 1e30, 0.0, NULL, NULL,
      "Keep the recording's magnetic field within this absolute error (0: exact).", NULL),
    P("meshes", HEM_OPT_ENUM, "", 0, 0, 0.0, "embed", "embed|reference",
      "embed: mesh files go into the project, so it opens on any machine; reference: the "
      "project names their paths.",
      NULL),
    P("history", HEM_OPT_BOOL, "", 0, 0, 0.0, NULL, NULL,
      "Keep the undo history, so the project reopens with its undo steps (off: a shared "
      "project holds no past edits). The app's default is Settings > Projects.",
      NULL),
    P("level", HEM_OPT_INTEGER, "1", 1, 19, 3.0, NULL, NULL,
      "Zstandard compression level: higher is smaller and slower to save (any level opens "
      "equally fast).",
      NULL),
};

static const HemOption k_open[] = {
    PR("path", HEM_OPT_STRING, "", 0, 4095, 0.0, NULL, NULL,
       "The project (.hem) or scene (.json) to open."),
    P("mode", HEM_OPT_ENUM, "", 0, 0, 0.0, "open", "open|resume|replay",
      "open: the project as it was saved, its run paused where it stopped; resume: the same, "
      "and the run goes on; replay: its recording plays from the first frame.",
      NULL),
    P("allow_outside_meshes", HEM_OPT_BOOL, "", 0, 0, 0.0, NULL, NULL,
      "Also load mesh files the project or scene names outside its own folder, for this open "
      "only. Off: they are refused and the error names each one (the app asks the user).",
      NULL),
};

/* ------------------------------------------------------------------ settings.json */

static const HemOption k_slice[] = {
    P("axis", HEM_OPT_ENUM, "", 0, 0, 0.0, "z", "x|y|z", "Normal of the slice plane.", NULL),
    P("index", HEM_OPT_INTEGER, "1", 0, 1e9, 0.0, NULL, NULL,
      "Grid node of the plane along its normal.", NULL),
    P("component", HEM_OPT_ENUM, "", 0, 0, 0.0, "E", "Ex|Ey|Ez|Hx|Hy|Hz|E|H",
      "Field shown: a component, or the magnitude of E or H.", NULL),
    P("colormap", HEM_OPT_ENUM, "", 0, 0, 0.0, "auto", "auto|night|diverging|viridis|cividis",
      "Colour map of the field.", NULL),
    P("auto_range", HEM_OPT_BOOL, "", 0, 0, 1.0, NULL, NULL,
      "Colour range follows the field shown.", NULL),
    P("range", HEM_OPT_NUMBER, "", 0, BIG, 1.0, NULL, NULL,
      "Colour range when not automatic (the field's unit).", NULL),
    P("log_scale", HEM_OPT_BOOL, "", 0, 0, 0.0, NULL, NULL, "Logarithmic colour scale.", NULL),
    P("log_db", HEM_OPT_NUMBER, "dB", 1, 400, 60.0, NULL, NULL,
      "Dynamic range of the logarithmic scale.", NULL),
    P("materials", HEM_OPT_BOOL, "", 0, 0, 1.0, NULL, NULL, "Material outlines drawn.", NULL),
    P("pml", HEM_OPT_BOOL, "", 0, 0, 0.0, NULL, NULL, "Absorbing boundary (PML) shown.", NULL),
    P("effects", HEM_OPT_BOOL, "", 0, 0, 0.0, NULL, NULL, "Scanlines and vignette.", NULL),
    P("smooth", HEM_OPT_BOOL, "", 0, 0, 1.0, NULL, NULL, "Field interpolated between cells.", NULL),
    P("zoom", HEM_OPT_NUMBER, "1", 1e-3, 1e6, 1.0, NULL, NULL, "Zoom of the slice view.", NULL),
    P("pan_x", HEM_OPT_NUMBER, "1", -1e6, 1e6, 0.0, NULL, NULL,
      "Horizontal pan of the slice view, in view widths.", NULL),
    P("pan_y", HEM_OPT_NUMBER, "1", -1e6, 1e6, 0.0, NULL, NULL,
      "Vertical pan of the slice view, in view heights.", NULL),
};

static const HemOption k_camera[] = {
    P("target", HEM_OPT_VEC3, "m", -BIG, BIG, 0.0, NULL, NULL, "Point the 3D view orbits about.",
      NULL),
    P("yaw", HEM_OPT_NUMBER, "rad", -1e6, 1e6, 0.0, NULL, NULL, "Turn of the 3D view.", NULL),
    P("pitch", HEM_OPT_NUMBER, "rad", -2.0, 2.0, 0.0, NULL, NULL, "Tilt of the 3D view.", NULL),
    P("distance", HEM_OPT_NUMBER, "m", 0.0, BIG, 1.0, NULL, NULL,
      "Distance of the 3D camera from its target.", NULL),
    P("projection", HEM_OPT_ENUM, "", 0, 0, 0.0, "perspective", "perspective|orthographic",
      "The 3D view's projection (orthographic keeps the perspective view's height at the "
      "target).",
      NULL),
};

static const HemOption k_volume[] = {
    P("mode", HEM_OPT_ENUM, "", 0, 0, 0.0, "off", "off|cloud|iso|both",
      "The field as a volume in the 3D view.", NULL),
    P("threshold", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0.25, NULL, NULL,
      "Cloud: weaker field stays clear (0 to 1 on the colour scale).", NULL),
    P("opacity", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0.5, NULL, NULL, "Cloud: opacity per cell.", NULL),
    P("iso_level_db", HEM_OPT_NUMBER, "dB", 0.0, 400.0, 6.0, NULL, NULL,
      "First isosurface, dB below the colour range.", NULL),
    P("iso_level2_db", HEM_OPT_NUMBER, "dB", 0.0, 400.0, 0.0, NULL, NULL,
      "Second isosurface, dB below the colour range (0: none).", NULL),
    P("quality", HEM_OPT_ENUM, "", 0, 0, 0.0, "medium", "low|medium|high",
      "Sampling of the volume.", NULL),
};

static const HemOption k_run[] = {
    P("auto_speed", HEM_OPT_BOOL, "", 0, 0, 1.0, NULL, NULL,
      "Steps per frame chosen to keep the view smooth.", NULL),
    P("steps_per_frame", HEM_OPT_INTEGER, "1", 1, 1e6, 4.0, NULL, NULL,
      "Steps run each frame when the speed is fixed.", NULL),
};

static const HemOption k_particles[] = {
    P("show", HEM_OPT_BOOL, "", 0, 0, 1.0, NULL, NULL, "Charged particles drawn.", NULL),
    P("color", HEM_OPT_ENUM, "", 0, 0, 0.0, "energy", "energy|species",
      "What colours the particles.", NULL),
    P("slab", HEM_OPT_INTEGER, "1", 0, 1e6, 0.0, NULL, NULL,
      "Cells around the slice whose particles are drawn (0: all).", NULL),
};

static const HemOption k_flow[] = {
    P("quantity", HEM_OPT_STRING, "", 0, 47, 0.0, NULL, NULL, "Flow quantity shown.", NULL),
    P("axis", HEM_OPT_ENUM, "", 0, 0, 0.0, "auto", "auto|x|y|z",
      "Normal of the flow plane (auto: the thinnest axis).", NULL),
    P("position", HEM_OPT_NUMBER, "m", -BIG, BIG, 0.0, NULL, NULL,
      "Position of the flow plane along its axis (absent: the middle).", NULL),
    P("arrows", HEM_OPT_BOOL, "", 0, 0, 0.0, NULL, NULL, "In-plane velocity arrows.", NULL),
    P("range", HEM_OPT_ARRAY, "", -BIG, BIG, 0.0, NULL, NULL,
      "Colour range [low, high]; high not above low: automatic.", NULL),
};

static const HemOption k_sound[] = {
    P("probe", HEM_OPT_INTEGER, "1", 0, 1e6, 0.0, NULL, NULL,
      "Probe shown, in the order of the acoustics module's probes.", NULL),
    P("show", HEM_OPT_ENUM, "", 0, 0, 0.0, "both", "both|signal|spectrum",
      "The pressure over time, its spectrum, or both.", NULL),
    P("log_time", HEM_OPT_BOOL, "", 0, 0, 0.0, NULL, NULL,
      "The pressure in dB (an envelope of the decay).", NULL),
};

static const HemOption k_selection[] = {
    P("kind", HEM_OPT_INTEGER, "1", 0, 64, 0.0, NULL, NULL,
      "What is selected (the app's selection kinds; 0: nothing).", NULL),
    P("index", HEM_OPT_INTEGER, "1", 0, 1e9, 0.0, NULL, NULL, "Which one of that kind.", NULL),
};

static const HemOption k_settings[] = {
    P("view", HEM_OPT_ENUM, "", 0, 0, 0.0, "field", "field|far_field|sparams|3d|photons|sound|flow",
      "What the working area shows.", NULL),
    P("slice", HEM_OPT_OBJECT, "", 0, 0, 0.0, NULL, "project.slice", "The slice view.", NULL),
    P("camera", HEM_OPT_OBJECT, "", 0, 0, 0.0, NULL, "project.camera", "The 3D view's camera.",
      NULL),
    P("volume", HEM_OPT_OBJECT, "", 0, 0, 0.0, NULL, "project.volume",
      "The field as a volume in the 3D view.", NULL),
    P("run", HEM_OPT_OBJECT, "", 0, 0, 0.0, NULL, "project.run", "How fast the run goes.", NULL),
    P("particles", HEM_OPT_OBJECT, "", 0, 0, 0.0, NULL, "project.particles",
      "How charged particles are drawn.", NULL),
    P("flow", HEM_OPT_OBJECT, "", 0, 0, 0.0, NULL, "project.flow", "The Flow view.", NULL),
    P("sound", HEM_OPT_OBJECT, "", 0, 0, 0.0, NULL, "project.sound", "The Sound view.", NULL),
    P("selection", HEM_OPT_OBJECT, "", 0, 0, 0.0, NULL, "project.selection", "What was selected.",
      NULL),
    P("hidden_objects", HEM_OPT_ANY, "", 0, 0, 0.0, NULL, NULL,
      "Names of the objects hidden in the views (a list of up to 64 names).", NULL),
};

/* ------------------------------------------------------------------ layout.json */

static const HemOption k_window[] = {
    PR("kind", HEM_OPT_ENUM, "", 0, 0, 0.0, NULL, "view|scene|simulation|log",
       "A view window, or a panel in a window of its own."),
    P("mode", HEM_OPT_ENUM, "", 0, 0, 0.0, "field", "field|far_field|sparams|3d|photons|sound|flow",
      "What a view window shows.", NULL),
    P("x", HEM_OPT_INTEGER, "1", -1e5, 1e5, 0.0, NULL, NULL, "Left edge on the desktop (points).",
      NULL),
    P("y", HEM_OPT_INTEGER, "1", -1e5, 1e5, 0.0, NULL, NULL, "Top edge on the desktop (points).",
      NULL),
    P("width", HEM_OPT_INTEGER, "1", 0, 1e5, 0.0, NULL, NULL, "Width in points (0: default).",
      NULL),
    P("height", HEM_OPT_INTEGER, "1", 0, 1e5, 0.0, NULL, NULL, "Height in points (0: default).",
      NULL),
};

static const HemOption k_layout[] = {
    P("left_width", HEM_OPT_NUMBER, "1", 0, 1e5, 0.0, NULL, NULL,
      "Width of the left column in points (0: default).", NULL),
    P("right_width", HEM_OPT_NUMBER, "1", 0, 1e5, 0.0, NULL, NULL,
      "Width of the right column in points (0: default).", NULL),
    P("log_height", HEM_OPT_NUMBER, "1", 0, 1e5, 0.0, NULL, NULL,
      "Height of the log in points (0: default).", NULL),
    P("split_left", HEM_OPT_NUMBER, "1", 0, 1, 0.0, NULL, NULL,
      "The Scene tree's share of the left column (0: default).", NULL),
    P("split_right", HEM_OPT_NUMBER, "1", 0, 1, 0.0, NULL, NULL,
      "The Simulation panel's share of the right column (0: default).", NULL),
    P("left", HEM_OPT_ENUM, "", 0, 0, 0.0, "open", "open|collapsed|hidden", "The left column.",
      NULL),
    P("right", HEM_OPT_ENUM, "", 0, 0, 0.0, "open", "open|collapsed|hidden", "The right column.",
      NULL),
    P("log", HEM_OPT_ENUM, "", 0, 0, 0.0, "open", "open|collapsed|hidden", "The log.", NULL),
    P("focus", HEM_OPT_BOOL, "", 0, 0, 0.0, NULL, NULL, "The working area maximised.", NULL),
    P("windows", HEM_OPT_ARRAY, "", 0, 0, 0.0, NULL, NULL,
      "View and panel windows that were open (at most 6).", "project.window"),
};

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))
/* clang-format off */
#define S(i, t, loc, d, opts) \
    {.id = (i), .title = (t), .location = (loc), .description = (d), .options = (opts), \
     .count = N(opts), .strict = 0}
/* clang-format on */

static const HemOptionSet k_sets[] = {
    S("op.project.save", "Save project", "operator",
      "Parameters of saving a project (File > Save, Save as; MCP project_save; hem-cli "
      "project save).",
      k_save),
    S("op.project.open", "Open project", "operator",
      "Parameters of opening a project (File > Open, the welcome screen's Resume and Replay; MCP "
      "project_open; hem-cli run and project).",
      k_open),
    S("project.settings", "Project settings", "project:settings.json",
      "View and run settings a project keeps, so it reopens as it was left.", k_settings),
    S("project.slice", "Slice view", "project:settings.json slice", "The slice view.", k_slice),
    S("project.camera", "3D camera", "project:settings.json camera", "The 3D view's camera.",
      k_camera),
    S("project.volume", "Volume", "project:settings.json volume",
      "The field as a volume in the 3D view.", k_volume),
    S("project.run", "Run speed", "project:settings.json run", "How fast the run goes.", k_run),
    S("project.particles", "Particle display", "project:settings.json particles",
      "How charged particles are drawn.", k_particles),
    S("project.flow", "Flow view", "project:settings.json flow", "The Flow view.", k_flow),
    S("project.sound", "Sound view", "project:settings.json sound", "The Sound view.", k_sound),
    S("project.selection", "Selection", "project:settings.json selection", "What was selected.",
      k_selection),
    S("project.layout", "Workspace layout", "project:layout.json",
      "The panels and windows of the workspace.", k_layout),
    S("project.window", "Window", "project:layout.json windows[]",
      "A view window or a panel in its own window.", k_window),
};

const HemOptionSet *hem_project_option_sets(int *count) {
    *count = N(k_sets);
    return k_sets;
}
