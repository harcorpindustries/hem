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

const McpTool mcp_tools_app[] = {
    {"app_control", "Drive the app",
     "Control the HEM app the user is watching. Actions: status; run (start or resume; edits "
     "are applied first); pause; reset; step (steps); sweep (S-parameter sweep); undo; redo; "
     "open (path or example: replaces the app's scene); timeline (frame or fraction to replay "
     "a recorded frame, play true/false, live true to go back); view (mode field / far_field / "
     "sparams / 3d / photons, axis, component, position in metres, colormap, log_db (0: linear), "
     "range (0: automatic), show_materials, show_pml, smooth (interpolated field), "
     "far_field_freq_index, show_particles, particle_color energy / species, particle_slab "
     "(cells around the slice whose particles are drawn, 0: all), and in 3d the field as a "
     "volume: volume off / cloud / iso / both, volume_threshold (0..1 on the colour scale), "
     "volume_opacity (per cell, 0..1), iso_level_db and iso_level2_db (isosurfaces in dB "
     "below the range; iso_level2_db 0 turns the second off), volume_quality low / medium / "
     "high, xray). Returns the app's state: "
     "run state, step, time, view, timeline, undo state and, with charged particles, their "
     "count, energies and escaped charge. Analysis runs the user need not watch can use run "
     "instead.",
     "{'type':'object','properties':{'action':{'type':'string','enum':['status','run','pause',"
     "'reset','step','sweep','undo','redo','open','timeline','view']},'steps':{'type':'integer'},"
     "'path':{'type':'string'},'example':{'type':'string'},'frame':{'type':'integer'},"
     "'fraction':{'type':'number'},'play':{'type':'boolean'},'live':{'type':'boolean'},"
     "'mode':{'type':'string','enum':['field','far_field','sparams','3d','photons']},"
     "'axis':{'type':'string','enum':['x','y','z']},"
     "'component':{'type':'string','enum':['Ex','Ey','Ez','Hx','Hy','Hz','E','H']},"
     "'position':{'type':'number'},"
     "'colormap':{'type':'string','enum':['auto','night','diverging','viridis']},"
     "'log_db':{'type':'number'},'range':{'type':'number'},'show_materials':{'type':'boolean'},"
     "'show_pml':{'type':'boolean'},'smooth':{'type':'boolean'},"
     "'far_field_freq_index':{'type':'integer'},'show_particles':{'type':'boolean'},"
     "'particle_color':{'type':'string','enum':['energy','species']},"
     "'particle_slab':{'type':'number'},"
     "'volume':{'type':'string','enum':['off','cloud','iso','both']},"
     "'volume_threshold':{'type':'number'},'volume_opacity':{'type':'number'},"
     "'iso_level_db':{'type':'number'},'iso_level2_db':{'type':'number'},"
     "'volume_quality':{'type':'string','enum':['low','medium','high']},"
     "'xray':{'type':'boolean'}},"
     "'required':['action']}",
     MCP_HOST_ONLY, t_app_control},
    {"app_screenshot", "Screenshot of the app",
     "A picture of the HEM app window as the user sees it now (field view, plots, panels).",
     "{'type':'object','properties':{}}", MCP_HOST_ONLY | MCP_READ_ONLY, t_app_screenshot},
};
const int mcp_tools_app_count = (int)(sizeof mcp_tools_app / sizeof mcp_tools_app[0]);
