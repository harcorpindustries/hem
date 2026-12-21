/*
 * Agent link: the app hosts the MCP server over HTTP on 127.0.0.1 so an AI agent works on
 * the open scene. Requests arrive on server threads and are carried out by the main loop
 * (hem_agent_frame), so the agent's edits, runs and view changes happen in the app the user
 * is watching, and each scene change is one undo step.
 */
#ifndef HEM_APP_AGENT_H
#define HEM_APP_AGENT_H

#include <stddef.h>

struct App;

typedef enum HemAgentKind {
    HEM_AGENT_NONE = 0,
    HEM_AGENT_GET,     /* scene JSON and path */
    HEM_AGENT_SET,     /* replace the scene */
    HEM_AGENT_SAVE,    /* save (path or the scene's own file) */
    HEM_AGENT_CONTROL, /* run / pause / reset / step / sweep / view / status */
    HEM_AGENT_SHOT,    /* PNG of the window */
    HEM_AGENT_UI       /* the UI tree: read it, or act on a node (agent_ui.c) */
} HemAgentKind;

/** The resource whose subscribers hear that the UI tree changed. */
#define HEM_AGENT_UI_URI "hem://ui/tree"

/** Start serving on `port` (0: any free port). 0 on success. */
int hem_agent_start(struct App *app, int port);
void hem_agent_stop(struct App *app);
int hem_agent_running(const struct App *app);
int hem_agent_port(const struct App *app);
const char *hem_agent_token(const struct App *app);
long hem_agent_requests(const struct App *app);
/** Seconds since the agent last used the link (large when never). */
double hem_agent_idle(const struct App *app);
/** Client configuration for this link (JSON) into out. */
void hem_agent_config(const struct App *app, char *out, size_t size);

/** Main loop, once per frame after the frame is presented: carry out a waiting request, and
 *  tell the clients that watch the UI tree that it changed (at most every 250 ms). */
void hem_agent_frame(struct App *app);

/** 1 while an agent reads the UI tree (it asked in the last seconds, or watches
 *  hem://ui/tree): the windows build their accessibility trees even with screen-reader
 *  support off. 0 otherwise, so the trees cost nothing while nobody reads them. */
int hem_agent_wants_ui(const struct App *app);
/** A window's tree changed this frame (its subscribers are told, debounced). */
void hem_agent_ui_changed(struct App *app);

/** A UI tree request (JSON: op tree or act, and the tool's arguments), on the main thread:
 *  0 with the answer in *out (malloc'd), -1 with a message, or 1 when it needs another frame
 *  (call again with first 0). agent_ui.c. */
int hem_app_agent_ui(struct App *app, const char *request, int first, char **out, char *err,
                     size_t err_size);

/** While a HEM_AGENT_SET request is carried out: what its step is, as JSON {label, calls}
 *  (MCP op_call and batch say), or NULL. */
const char *hem_agent_step(void);

/** Carried out on the main thread (main_app.c). `out` receives malloc'd text or PNG bytes. */
int hem_app_agent_request(struct App *app, HemAgentKind kind, const char *in, char **out,
                          size_t *out_size, char *path, size_t path_size, char *err,
                          size_t err_size);

#endif
