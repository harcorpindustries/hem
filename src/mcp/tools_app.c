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
    char *req = cJSON_PrintUnformatted(args);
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
     "Control the simulation open in the HEM app, which the user is watching: action run "
     "(start or resume; edits are applied first), pause, reset, step (with steps), sweep "
     "(S-parameter sweep), view (mode field / far_field / sparams / 3d, and for the field view "
     "axis, component and position in metres), or status. Returns the app's state: run state, "
     "step, time and view. Analysis runs that the user need not watch can use run instead.",
     "{'type':'object','properties':{'action':{'type':'string','enum':['status','run','pause',"
     "'reset','step','sweep','view']},'steps':{'type':'integer'},"
     "'mode':{'type':'string','enum':['field','far_field','sparams','3d']},"
     "'axis':{'type':'string','enum':['x','y','z']},"
     "'component':{'type':'string','enum':['Ex','Ey','Ez','Hx','Hy','Hz','E','H']},"
     "'position':{'type':'number'}},'required':['action']}",
     MCP_HOST_ONLY, t_app_control},
    {"app_screenshot", "Screenshot of the app",
     "A picture of the HEM app window as the user sees it now (field view, plots, panels).",
     "{'type':'object','properties':{}}", MCP_HOST_ONLY | MCP_READ_ONLY, t_app_screenshot},
};
const int mcp_tools_app_count = (int)(sizeof mcp_tools_app / sizeof mcp_tools_app[0]);
