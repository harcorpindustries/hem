/*
 * Tools that exist only when the desktop app hosts the server: drive the app's own run and
 * view (the user watches it happen) and look at the app window.
 */
#include "mcp/internal.h"

#include <stdlib.h>
#include <string.h>

static int t_app_control(McpCall *c, const cJSON *args, McpResult *r) {
    McpServer *srv = c->srv;
    if (!srv->has_host || !srv->host.control) {
        return mcp_fail(r, "only available when the HEM app hosts the server");
    }
    /* a file to open goes through the same path rules as every other tool (relative to the
     * output folder, inside --root when one is set); examples are opened by bare name */
    cJSON *copy = cJSON_Duplicate(args, 1);
    if (!copy) {
        return mcp_fail(r, "out of memory");
    }
    cJSON *path = cJSON_GetObjectItemCaseSensitive(copy, "path");
    if (path) {
        char abs[MCP_PATH_MAX];
        if (!cJSON_IsString(path) || mcp_path(srv, path->valuestring, abs, sizeof abs, r) != 0) {
            cJSON_Delete(copy);
            return cJSON_IsString(path) ? -1 : mcp_fail(r, "path must be a string");
        }
        cJSON_SetValuestring(path, abs);
    }
    char *req = cJSON_PrintUnformatted(copy);
    cJSON_Delete(copy);
    char err[512] = "";
    char *state = req ? srv->host.control(srv->host.user, req, err, sizeof err) : NULL;
    free(req);
    if (!state) {
        return mcp_fail(r, "%s", err[0] ? err : "the app did not answer");
    }
    cJSON *doc = cJSON_Parse(state);
    free(state);
    if (!doc) {
        return mcp_fail(r, "bad answer from the app");
    }
    cJSON_Delete(r->data);
    r->data = doc;
    return 0;
}

/* The tools below are single app_control actions with a schema of their own: `args` go to
 * the app with `action` set (the same functions as the app's menus and context menus). */
static int app_action(McpCall *c, const char *action, const cJSON *args, McpResult *r) {
    McpServer *srv = c->srv;
    if (!srv->has_host || !srv->host.control) {
        return mcp_fail(r, "only available when the HEM app hosts the server");
    }
    cJSON *req = args ? cJSON_Duplicate(args, 1) : cJSON_CreateObject();
    if (!req) {
        return mcp_fail(r, "out of memory");
    }
    cJSON_DeleteItemFromObjectCaseSensitive(req, "action");
    cJSON_AddStringToObject(req, "action", action);
    char *text = cJSON_PrintUnformatted(req);
    cJSON_Delete(req);
    char err[512] = "";
    char *state = text ? srv->host.control(srv->host.user, text, err, sizeof err) : NULL;
    free(text);
    if (!state) {
        return mcp_fail(r, "%s", err[0] ? err : "the app did not answer");
    }
    cJSON *doc = cJSON_Parse(state);
    free(state);
    if (!doc) {
        return mcp_fail(r, "bad answer from the app");
    }
    cJSON_Delete(r->data);
    r->data = doc;
    return 0;
}

static int t_view_visibility(McpCall *c, const cJSON *args, McpResult *r) {
    return app_action(c, "visibility", args, r);
}

static int t_slice_set(McpCall *c, const cJSON *args, McpResult *r) {
    return app_action(c, "slice", args, r);
}

static int t_probe_add_at(McpCall *c, const cJSON *args, McpResult *r) {
    return app_action(c, "probe_at", args, r);
}

static int t_timeline_seek(McpCall *c, const cJSON *args, McpResult *r) {
    cJSON *req = args ? cJSON_Duplicate(args, 1) : cJSON_CreateObject();
    if (!req) {
        return mcp_fail(r, "out of memory");
    }
    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "start"))) {
        cJSON_DeleteItemFromObjectCaseSensitive(req, "frame");
        cJSON_AddNumberToObject(req, "frame", 0); /* the first recorded frame */
    }
    const int rc = app_action(c, "timeline", req, r);
    cJSON_Delete(req);
    return rc;
}

static int t_log_get(McpCall *c, const cJSON *args, McpResult *r) {
    return app_action(c, "log", args, r);
}

static int t_log_clear(McpCall *c, const cJSON *args, McpResult *r) {
    return app_action(c, "log_clear", args, r);
}

static int t_panel_set(McpCall *c, const cJSON *args, McpResult *r) {
    return app_action(c, "panel", args, r);
}

static int t_window_open(McpCall *c, const cJSON *args, McpResult *r) {
    return app_action(c, "window_open", args, r);
}

static int t_window_close(McpCall *c, const cJSON *args, McpResult *r) {
    return app_action(c, "window_close", args, r);
}

static int t_window_list(McpCall *c, const cJSON *args, McpResult *r) {
    (void)args;
    return app_action(c, "status", NULL, r);
}

static int t_app_screenshot(McpCall *c, const cJSON *args, McpResult *r) {
    (void)args;
    McpServer *srv = c->srv;
    if (!srv->has_host || !srv->host.screenshot) {
        return mcp_fail(r, "only available when the HEM app hosts the server");
    }
    size_t size = 0;
    char err[512] = "";
    unsigned char *png = srv->host.screenshot(srv->host.user, &size, err, sizeof err);
    if (!png) {
        return mcp_fail(r, "%s", err[0] ? err : "no picture");
    }
    mcp_add_png(r, png, size);
    free(png);
    cJSON_AddNumberToObject(r->data, "png_bytes", (double)size);
    return 0;
}

/* The UI tree: the request goes to the app with `op` set; the app checks every argument (it
 * reads the tree on its own thread, where the arguments are applied). */
static int ui_call(McpCall *c, const char *op, const cJSON *args, McpResult *r) {
    McpServer *srv = c->srv;
    if (!srv->has_host || !srv->host.ui) {
        return mcp_fail(r, "only available when the HEM app hosts the server");
    }
    if (args && !cJSON_IsObject(args)) {
        return mcp_fail(r, "arguments must be an object");
    }
    cJSON *req = args ? cJSON_Duplicate(args, 1) : cJSON_CreateObject();
    if (!req) {
        return mcp_fail(r, "out of memory");
    }
    cJSON_DeleteItemFromObjectCaseSensitive(req, "op");
    cJSON_AddStringToObject(req, "op", op);
    char *text = cJSON_PrintUnformatted(req);
    cJSON_Delete(req);
    char err[512] = "";
    char *answer = text ? srv->host.ui(srv->host.user, text, err, sizeof err) : NULL;
    free(text);
    if (!answer) {
        return mcp_fail(r, "%s", err[0] ? err : "the app did not answer");
    }
    cJSON *doc = cJSON_Parse(answer);
    free(answer);
    if (!doc) {
        return mcp_fail(r, "bad answer from the app");
    }
    cJSON_Delete(r->data);
    r->data = doc;
    return 0;
}

static int t_app_ui_tree(McpCall *c, const cJSON *args, McpResult *r) {
    return ui_call(c, "tree", args, r);
}

static int t_app_ui_act(McpCall *c, const cJSON *args, McpResult *r) {
    return ui_call(c, "act", args, r);
}

const McpTool mcp_tools_app[] = {
    {"app_control", "Drive the app",
     "Control the HEM app the user is watching. Actions: status; run (start or resume; edits "
     "are applied first); pause; reset; step (steps); sweep (S-parameter sweep); undo; redo; "
     "open (path or example: replaces the app's scene; allow_outside_meshes true also loads "
     "mesh files it names outside its own folder, this once); timeline (frame or fraction to "
     "replay "
     "a recorded frame, play true/false, live true to go back); world (world_action run / "
     "pause / rebuild: the scene's world of acoustics, heat and other modules, whose sound the "
     "Sound, Flow and Structures views show); view (mode field / far_field / sparams / 3d / "
     "photons / sound / flow / structures, axis, "
     "component, position in metres, colormap, log_db (0: linear), "
     "range (0: automatic), show_materials, show_pml, smooth (interpolated field), "
     "far_field_freq_index, show_particles, particle_color energy / species / id / "
     "plastic_strain / stress (the last two: material points of mpm species) / pressure (SPH) / "
     "rotation / contacts (the last two: grains of particle modules), particle_slab "
     "(cells around the slice whose particles are drawn, 0: all), and in 3d the field as a "
     "volume: volume off / cloud / iso / both, volume_threshold (0..1 on the colour scale), "
     "volume_opacity (per cell, 0..1), iso_level_db and iso_level2_db (isosurfaces in dB "
     "below the range; iso_level2_db 0 turns the second off), volume_quality low / medium / "
     "high, xray, show_slice (the field slice in 3d), the 3d camera: look_from +x / -x / +y / "
     "-y / +z / -z (look along that axis from that side: right, left, back, front, top, "
     "bottom; Z up, right-handed), projection perspective / orthographic, frame all / "
     "selected (selected needs a selection), grid (the ground grid on the XY plane at the "
     "domain's floor; the state's view.camera has the view's name, projection, grid spacing "
     "and whether the camera is still moving), "
     "effects (scanlines and vignette), scroll_zoom (trackpad scrolling zooms), "
     "interface_size (text and controls in percent of the system's display scale, 75 to 200 "
     "in steps of 5; 100 is the system's own size: View > Interface size), "
     "interface_size_comfortable (true: the system's scale first fine-tuned to the screen's "
     "physical size; the state's view.display_size says how, and view.interface_size the "
     "size in effect after the window's limit), "
     "reduce_transparency, increase_contrast and reduce_motion (system / on / off: follow the "
     "system's setting or override it; Settings > Appearance; either of the first two draws "
     "menus, sheets and the panels over the view solid instead of glass, the third stops "
     "springs and the glass bend; the state's view.glass, view.motion and view.system_display "
     "say what is in effect and what the system asks), glass_transparency (0 the most solid "
     "glass .. 1 the lightest tint that keeps text at 4.5:1; never past that) and "
     "refraction_bend (Settings > Appearance), welcome_motion (false pauses the welcome "
     "screen's background, as its Pause background button does; the state's "
     "view.welcome_background says moving, still or hidden), "
     "and the Flow view's flow_quantity (speed / ux / uy / uz / p / vorticity / rho / T / "
     "lighthill / wall_heat / mach or a scalar's name; the state's view.flow.quantities lists "
     "them), "
     "flow_axis x / y / z / auto (the thinnest axis), flow_position (m along it, null the "
     "middle), flow_arrows, flow_range ([low, high], 0 automatic), and the Structures view's "
     "struct_quantity (displacement / ux / uy / uz / von_mises / sxx / syy / szz / syz / sxz / "
     "sxy / yield_ratio), struct_axis x / y / z / auto, struct_position (m, null the middle), "
     "struct_range ([low, high], 0 automatic), struct_deformed (the deformed shape), "
     "struct_magnification (of the displacements drawn, 0 automatic) and struct_mode (the "
     "mode a modal analysis shows, 1 the lowest: sets the scene's mode_shown, an undoable "
     "edit); the state's view.structures has them with the module's report and frequencies; "
     "and sketch (a sketch's name or id: opens it in the Sketch view, mode sketch, as Edit "
     "sketch does; \"\" finishes it; the state's view.sketch is the open one's id, \"\" none; "
     "mode sketch with none open shows the Start a sketch card (XY / YZ / XZ planes and the "
     "sketches), the app's own way to op_call sketch.create then view sketch), sketch_zoom "
     "(pixels per metre, 1e-3 to 1e12, as the wheel zooms; 0 fits, as F) and sketch_centre "
     "([u, v] m in the plane at the view's centre, as panning; the state's view.sketch_zoom and "
     "view.sketch_centre)); "
     "speed (auto_speed, steps_per_frame); layout (preset: a layout preset, Simulate / Model "
     "/ Results as the project's capabilities offer them, or one of the person's own by name: "
     "arranges the panels and the view, never the scene; save_as name keeps the current "
     "layout, remove name drops one; the state's panels.layout, presets and yours; side_tab "
     "project / tools: the left "
     "panel's tab, whose Tools tab lists the tools for the selection (op_list with selection "
     "gives the same list); capabilities_page true / false: the project home's Capabilities "
     "page, File > Project capabilities; focus on the working area, fullscreen, "
     "reset true for the default layout; panel_set opens or collapses one panel); apply and "
     "revert (Edit > Apply edits / Revert edits: the grid follows the edited scene, or the "
     "edits are dropped); project_save and project_open (File > Save as and Open, with the "
     "parameters of project_save and project_open); autosave (minutes, 0 off; now true "
     "autosaves at once: Settings > Projects); history (the undo history: each step's label, "
     "operator calls, site, time and size; undo or redo that many steps; budget_bytes, the "
     "memory it may hold, 16 MiB to 4 GiB, and save_with_project, whether Save keeps it in the "
     "project: Settings > Projects); recovery (op list: what a session that did not "
     "close left; recover or discard the one offered at start, or the one at path); "
     "new_project (File > New project: an empty scene with the capabilities of template, one "
     "of capabilities_get's templates, or none; refused while the open scene has unsaved "
     "changes); search "
     "(the command search, Help > Find a command: the commands whose words match query, those "
     "of a project capability that is off too, each with capability_off and its hint 'Turn on "
     "Fluids to use this'; run (an index into the matches) runs one as choosing it does, "
     "turning its capability on first in one undo step). A view of a capability that is off is "
     "refused; the state lists the capabilities that are on and view.available. Returns "
     "the app's state: "
     "run state, step, time, view, timeline, undo state and, with charged particles, their "
     "count, energies and escaped charge. Analysis runs the user need not watch can use run "
     "instead.",
     "{'type':'object','properties':{'action':{'type':'string','enum':['status','run','pause',"
     "'reset','step','sweep','world','undo','redo','open','timeline','view','speed','layout','"
     "apply',"
     "'revert','project_save','project_open','autosave','history','recovery','recent','search',"
     "'new_project']},'template':{'type':'string'},"
     "'query':{'type':'string'},'run':{'type':'integer','minimum':0},"
     "'steps':{'type':'integer'},"
     "'minutes':{'type':'integer','minimum':0,'maximum':60},'now':{'type':'boolean'},"
     "'budget_bytes':{'type':'integer','minimum':16777216,'maximum':4294967296},"
     "'save_with_project':{'type':'boolean'},'undo':{'type':'integer','minimum':1},"
     "'redo':{'type':'integer','minimum':1},"
     "'op':{'type':'string','enum':['list','recover','discard']},"
     "'effects':{'type':'boolean'},'scroll_zoom':{'type':'boolean'},"
     "'interface_size':{'type':'integer','minimum':75,'maximum':200},"
     "'interface_size_comfortable':{'type':'boolean'},"
     "'reduce_transparency':{'type':'string','enum':['system','on','off']},"
     "'increase_contrast':{'type':'string','enum':['system','on','off']},"
     "'reduce_motion':{'type':'string','enum':['system','on','off']},"
     "'glass_transparency':{'type':'number','minimum':0,'maximum':1},"
     "'refraction_bend':{'type':'boolean'},"
     "'welcome_motion':{'type':'boolean'},"
     "'auto_speed':{'type':'boolean'},'steps_per_frame':{'type':'integer'},"
     "'side_tab':{'type':'string','enum':['project','tools']},'preset':{'type':'string'},"
     "'save_as':{'type':'string'},'remove':{'type':'string'},"
     "'capabilities_page':{'type':'boolean'},"
     "'focus':{'type':'boolean'},'fullscreen':{'type':'boolean'},'reset':{'type':'boolean'},"
     "'path':{'type':'string'},'example':{'type':'string'},"
     "'allow_outside_meshes':{'type':'boolean'},'frame':{'type':'integer'},"
     "'fraction':{'type':'number'},'play':{'type':'boolean'},'live':{'type':'boolean'},"
     "'mode':{'type':'string','enum':['field','far_field','sparams','3d','photons',"
     "'sound','flow','structures','sketch']},'sketch':{'type':'string'},"
     "'sketch_zoom':{'type':'number','minimum':0},"
     "'sketch_centre':{'type':'array','items':{'type':'number'},'minItems':2,'maxItems':2},"
     "'world_action':{'type':'string','enum':['run','pause','rebuild']},"
     "'flow_quantity':{'type':'string'},"
     "'flow_axis':{'type':'string','enum':['x','y','z','auto']},"
     "'flow_position':{'type':['number','null']},'flow_arrows':{'type':'boolean'},"
     "'flow_range':{'type':['array','number'],'items':{'type':'number'}},"
     "'struct_quantity':{'type':'string','enum':['displacement','ux','uy','uz','von_mises',"
     "'sxx','syy','szz','syz','sxz','sxy','yield_ratio']},"
     "'struct_axis':{'type':'string','enum':['x','y','z','auto']},"
     "'struct_position':{'type':['number','null']},"
     "'struct_range':{'type':['array','number'],'items':{'type':'number'}},"
     "'struct_deformed':{'type':'boolean'},'struct_magnification':{'type':'number','minimum':0},"
     "'struct_mode':{'type':'integer','minimum':1},"
     "'axis':{'type':'string','enum':['x','y','z']},"
     "'component':{'type':'string','enum':['Ex','Ey','Ez','Hx','Hy','Hz','E','H']},"
     "'position':{'type':'number'},"
     "'colormap':{'type':'string','enum':['auto','night','diverging','viridis','cividis']},"
     "'log_db':{'type':'number'},'range':{'type':'number'},'show_materials':{'type':'boolean'},"
     "'show_pml':{'type':'boolean'},'smooth':{'type':'boolean'},"
     "'far_field_freq_index':{'type':'integer'},'show_particles':{'type':'boolean'},"
     "'particle_color':{'type':'string','enum':['energy','species','id','plastic_strain',"
     "'stress','pressure','rotation','contacts']},"
     "'particle_slab':{'type':'number'},"
     "'volume':{'type':'string','enum':['off','cloud','iso','both']},"
     "'volume_threshold':{'type':'number'},'volume_opacity':{'type':'number'},"
     "'iso_level_db':{'type':'number'},'iso_level2_db':{'type':'number'},"
     "'volume_quality':{'type':'string','enum':['low','medium','high']},"
     "'xray':{'type':'boolean'},'show_slice':{'type':'boolean'},"
     "'look_from':{'type':'string','enum':['+x','-x','+y','-y','+z','-z']},"
     "'projection':{'type':'string','enum':['perspective','orthographic']},"
     "'frame':{'type':'string','enum':['all','selected']},'grid':{'type':'boolean'}},"
     "'required':['action']}",
     MCP_HOST_ONLY, t_app_control},
    {"app_screenshot", "Screenshot of the app",
     "A picture of the HEM app window as the user sees it now (field view, plots, panels).",
     "{'type':'object','properties':{}}", MCP_HOST_ONLY | MCP_READ_ONLY, t_app_screenshot},
    {"view_visibility", "Hide or show objects",
     "Which objects the app's 3D view shows (View > Hide, Isolate, Show all; a view setting "
     "kept with the user's preferences, not in the scene). op hide / show / isolate (hide "
     "every object but this one) take the object's name; show_all needs none. Returns the "
     "app's state with hidden_objects.",
     "{'type':'object','properties':{'op':{'type':'string','enum':['hide','show','isolate',"
     "'show_all']},'object':{'type':'string'}},'required':['op']}",
     MCP_HOST_ONLY, t_view_visibility},
    {"slice_set", "Set the slice",
     "Show the field on the plane normal to axis at position (metres) in the app (Display > "
     "Cut across here and Slice through the selection do the same at the pointer or the "
     "selection).",
     "{'type':'object','properties':{'axis':{'type':'string','enum':['x','y','z']},"
     "'position':{'type':'number'}},'required':['position']}",
     MCP_HOST_ONLY, t_slice_set},
    {"probe_add_at", "Add a probe at a point",
     "Add a probe (Ez) at position [x, y, z] in metres to the app's scene and select it, as "
     "Insert > Probe at the pointer does; one undo step. item_add adds one with every field.",
     "{'type':'object','properties':{'position':{'type':'array','items':{'type':'number'},"
     "'minItems':3,'maxItems':3}},'required':['position']}",
     MCP_HOST_ONLY, t_probe_add_at},
    {"timeline_seek", "Replay or go live",
     "Move the app's timeline: start true replays from the first recorded frame (Simulation > "
     "Replay from the start), frame or fraction picks one, step goes to the recorded frame at "
     "or before that solver step (the timeline's Go to), live true goes back to the live "
     "fields (Back to live), play starts or stops playback, speed sets how fast it plays (the "
     "timeline's Speed: 0.25x, 1x, 4x or 16x of 30 frames a second, or 30 fps, 60 fps), "
     "recorded_plane true puts the slice back on the recorded plane (Show recorded plane). "
     "The loop and markers (the timeline's Loop and markers): loop_in and loop_out set the "
     "loop's in and out point at the recorded frame at or before a solver step (-1 clears "
     "one; an in point after the out point clears the out point, and the other way round), "
     "clear_loop clears both, and playback then loops between them; add_marker and "
     "remove_marker take a solver step, clear_markers removes every marker, and marker "
     "'next' or 'previous' shows the next or previous marker from the frame on screen. "
     "Returns the app's state (timeline.step, timeline.speed, timeline.loop with in, out, on, "
     "first_frame and last_frame, and timeline.markers, the markers' steps).",
     "{'type':'object','properties':{'start':{'type':'boolean'},'frame':{'type':'integer'},"
     "'fraction':{'type':'number'},'step':{'type':'integer','minimum':0},"
     "'live':{'type':'boolean'},'play':{'type':'boolean'},'recorded_plane':{'type':'boolean'},"
     "'speed':{'type':'string','enum':['0.25x','1x','4x','16x','30 fps','60 fps']},"
     "'loop_in':{'type':'integer','minimum':-1},'loop_out':{'type':'integer','minimum':-1},"
     "'clear_loop':{'type':'boolean'},'add_marker':{'type':'integer','minimum':0},"
     "'remove_marker':{'type':'integer','minimum':0},'clear_markers':{'type':'boolean'},"
     "'marker':{'type':'string','enum':['next','previous']}}}",
     MCP_HOST_ONLY, t_timeline_seek},
    {"log_get", "Read the app's log",
     "The lines of the app's log panel, oldest first: time (s), level and text; last limits "
     "them to the newest ones.",
     "{'type':'object','properties':{'last':{'type':'integer'}}}", MCP_HOST_ONLY | MCP_READ_ONLY,
     t_log_get},
    {"log_clear", "Clear the app's log", "Empty the app's log panel (View > Log lines > Clear).",
     "{'type':'object','properties':{}}", MCP_HOST_ONLY, t_log_clear},
    {"panel_set", "Open, collapse or hide a panel",
     "Show a panel of the app open, collapsed to a strip or hidden: panel scene / simulation / "
     "log (View > Collapse and the Scene panel, Simulation panel and Log items).",
     "{'type':'object','properties':{'panel':{'type':'string','enum':['scene','simulation',"
     "'log']},'state':{'type':'string','enum':['open','collapsed','hidden']}},"
     "'required':['panel','state']}",
     MCP_HOST_ONLY, t_panel_set},
    {"window_open", "Open an app window",
     "Open a window of the app (View > New view window, ... in a window): kind view (a second "
     "working area showing mode field / far_field / sparams / 3d / photons / sound / flow / "
     "structures) or "
     "the "
     "scene, "
     "simulation or log panel in its own window (the panel leaves the main window). It opens "
     "on the app's next frame; window_list shows it.",
     "{'type':'object','properties':{'kind':{'type':'string','enum':['view','scene',"
     "'simulation','log']},'mode':{'type':'string','enum':['field','far_field','sparams','3d',"
     "'photons','sound','flow','structures']}},'required':['kind']}",
     MCP_HOST_ONLY, t_window_open},
    {"window_close", "Close an app window",
     "Close the app window at index (from window_list; a panel goes back into the main "
     "window), or all true for every one (View > Put everything back). Done on the next frame.",
     "{'type':'object','properties':{'index':{'type':'integer'},'all':{'type':'boolean'}}}",
     MCP_HOST_ONLY, t_window_close},
    {"window_list", "List the app's windows",
     "The app's state, whose windows lists the open view and panel windows (index, kind, and "
     "mode for a view).",
     "{'type':'object','properties':{}}", MCP_HOST_ONLY | MCP_READ_ONLY, t_window_list},
    {"app_ui_tree", "Read the app's UI tree",
     "The app's interface as a screen reader gets it (its accessibility tree): every panel, "
     "sheet, menu and control with a stable id, role, name, value, description, states "
     "(focused, selected, checked, expanded, disabled, modal, offscreen), the actions it takes "
     "and its bounds in logical pixels. Built on demand, also with screen-reader support off. "
     "root: a node id, or a name: window, scene, properties, simulation, probes, log, view, "
     "timeline, results, top, menu, sheet (the dialog in front) or any panel's or control's "
     "name. window: a view window's index (window_list), default the main window. filter: "
     "visible (default, a tree), all (a tree), focused (the focused control and the nodes "
     "above it), interactive (every node that takes an action, a list), changed_since (what "
     "changed after revision since, a list, with the ids removed). The default answer is a "
     "summary: max_depth (default 4, at most 16) levels and max_nodes (default 150, at most "
     "2048), breadth first; a node with more has that many children left out (call again with "
     "root set to it), and lists page with cursor / next_cursor. include_text gives whole "
     "descriptions (else cut to 120 bytes). Every answer has the tree's revision; the "
     "resource hem://ui/tree tells subscribers when it changes. Act on a node with "
     "app_ui_act.",
     "{'type':'object','properties':{'root':{'type':'string','maxLength':95},"
     "'window':{'type':['integer','string']},"
     "'filter':{'type':'string','enum':['visible','all','focused','interactive',"
     "'changed_since']},"
     "'since':{'type':'integer','minimum':0},"
     "'max_depth':{'type':'integer','minimum':1,'maximum':16},"
     "'max_nodes':{'type':'integer','minimum':1,'maximum':2048},"
     "'cursor':{'type':['string','integer']},'include_text':{'type':'boolean'}}}",
     MCP_HOST_ONLY | MCP_READ_ONLY | MCP_IDEMPOTENT, t_app_ui_tree},
    {"app_ui_act", "Act on a UI control",
     "Do one thing to a node of the app's UI tree (from app_ui_tree), through the same path a "
     "screen reader uses, so the app does exactly what the control does when the user uses "
     "it: click, focus, set_value (value: text, or a number in SI base units for a value "
     "field), increment, decrement, expand, collapse, scroll_into_view (moves the focus there, "
     "which scrolls its panel). Refused, with the reason, for an id not in the tree now, a "
     "disabled control, an action the control does not take, a control behind an open dialog "
     "(act inside the dialog or close it), and while the app waits for the user to answer a "
     "question. Returns the node's state after the action (node null and gone true when it "
     "went away, as a Close button does), the focus and the tree's revision.",
     "{'type':'object','properties':{'id':{'type':'string','maxLength':17},"
     "'action':{'type':'string','enum':['click','focus','set_value','increment','decrement',"
     "'expand','collapse','scroll_into_view']},"
     "'value':{'type':['string','number'],'maxLength':159},"
     "'window':{'type':['integer','string']}},'required':['id','action']}",
     MCP_HOST_ONLY | MCP_DESTRUCTIVE, t_app_ui_act},
};
const int mcp_tools_app_count = (int)(sizeof mcp_tools_app / sizeof mcp_tools_app[0]);
