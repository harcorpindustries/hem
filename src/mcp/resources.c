/*
 * Resources: the scene format and MCP guide (embedded), the example scenes, the open scenes
 * and any file by file:// URI (result files are linked that way).
 */
#include "io/parse_num.h"
#include "mcp/internal.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "embed/mcp_md.h"
#include "embed/scene_format_md.h"

typedef struct Doc {
    const char *uri, *name, *title, *about;
    const char *text;
} Doc;

static const Doc k_docs[] = {
    {"hem://docs/scene-format", "scene-format", "Scene file format",
     "Every key of the HEM scene JSON format with units, defaults and limits. Read before "
     "writing or editing scenes.",
     hem_embed_scene_format_md},
    {"hem://docs/mcp", "mcp-guide", "Using HEM from an agent",
     "How the HEM tools fit together, with worked examples.", hem_embed_mcp_md},
};

static void add_resource(cJSON *arr, const char *uri, const char *name, const char *title,
                         const char *about, const char *mime) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "uri", uri);
    cJSON_AddStringToObject(o, "name", name);
    cJSON_AddStringToObject(o, "title", title);
    if (about) {
        cJSON_AddStringToObject(o, "description", about);
    }
    cJSON_AddStringToObject(o, "mimeType", mime);
    cJSON_AddItemToArray(arr, o);
}

cJSON *mcp_resources_list(McpServer *srv) {
    cJSON *res = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(res, "resources");
    for (size_t i = 0; i < sizeof k_docs / sizeof k_docs[0]; ++i) {
        add_resource(arr, k_docs[i].uri, k_docs[i].name, k_docs[i].title, k_docs[i].about,
                     "text/markdown");
    }
    hem_mutex_lock(&srv->lock);
    for (int i = 0; i < srv->n_scenes; ++i) {
        char uri[128], title[160];
        snprintf(uri, sizeof uri, "hem://scene/%s", srv->scenes[i].id);
        snprintf(title, sizeof title, "Open scene %s", srv->scenes[i].id);
        add_resource(arr, uri, srv->scenes[i].id, title, "current scene JSON", "application/json");
    }
    hem_mutex_unlock(&srv->lock);
    if (srv->has_host) {
        char uri[128];
        snprintf(uri, sizeof uri, "hem://scene/%s", srv->host.id);
        add_resource(arr, uri, srv->host.id, "The scene open in the app", "current scene JSON",
                     "application/json");
        if (srv->host.ui) {
            add_resource(arr, MCP_UI_TREE_URI, "ui-tree", "The app's UI tree",
                         "The visible accessibility tree of the app's main window, as "
                         "app_ui_tree returns it by default; subscribe to hear when it changes",
                         "application/json");
        }
    }
    return res;
}

cJSON *mcp_resource_templates(void) {
    cJSON *arr = cJSON_CreateArray();
    static const char *const t[][4] = {
        {"hem://examples/{name}", "example", "Example scene",
         "A bundled example scene (names from the examples tool)"},
        {"hem://scene/{id}", "scene", "Open scene", "The current JSON of an open scene"},
        {"hem://job/{id}", "job", "Job", "State and progress of a job (subscribe for changes)"},
        {"hem://world/{id}", "world", "World",
         "Time, energies and couplings of an open world (subscribe for changes)"},
        {"file:///{path}", "file", "File", "A file, such as a result written by a tool"},
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; ++i) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "uriTemplate", t[i][0]);
        cJSON_AddStringToObject(o, "name", t[i][1]);
        cJSON_AddStringToObject(o, "title", t[i][2]);
        cJSON_AddStringToObject(o, "description", t[i][3]);
        cJSON_AddItemToArray(arr, o);
    }
    return arr;
}

static cJSON *text_contents(const char *uri, const char *mime, const char *text) {
    cJSON *arr = cJSON_CreateArray();
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "uri", uri);
    cJSON_AddStringToObject(o, "mimeType", mime);
    cJSON_AddStringToObject(o, "text", text);
    cJSON_AddItemToArray(arr, o);
    return arr;
}

static int is_text_mime(const char *mime) {
    return strncmp(mime, "text/", 5) == 0 || strcmp(mime, "application/json") == 0 ||
           strcmp(mime, "application/xml") == 0;
}

cJSON *mcp_resource_read(McpServer *srv, const char *uri, char *err, size_t err_size) {
    for (size_t i = 0; i < sizeof k_docs / sizeof k_docs[0]; ++i) {
        if (strcmp(uri, k_docs[i].uri) == 0) {
            return text_contents(uri, "text/markdown", k_docs[i].text);
        }
    }
    McpResult r;
    memset(&r, 0, sizeof r);
    if (strcmp(uri, MCP_UI_TREE_URI) == 0) {
        if (!srv->has_host || !srv->host.ui) {
            snprintf(err, err_size, "only available when the HEM app hosts the server");
            return NULL;
        }
        char *text = srv->host.ui(srv->host.user, "{\"op\":\"tree\"}", err, err_size);
        if (!text) {
            return NULL;
        }
        cJSON *out = text_contents(uri, "application/json", text);
        free(text);
        return out;
    }
    if (strncmp(uri, "hem://scene/", 12) == 0) {
        char id[64];
        char *json = mcp_scene_json(srv, uri + 12, id, &r);
        if (!json) {
            snprintf(err, err_size, "%s", r.error);
            return NULL;
        }
        cJSON *doc = cJSON_Parse(json);
        char *pretty = doc ? cJSON_Print(doc) : NULL;
        cJSON *out = text_contents(uri, "application/json", pretty ? pretty : json);
        free(pretty);
        cJSON_Delete(doc);
        free(json);
        return out;
    }
    if (strncmp(uri, "hem://job/", 10) == 0 || strncmp(uri, "hem://world/", 12) == 0) {
        const int job = uri[6] == 'j';
        int id = -1;
        cJSON *st = NULL;
        if (hem_parse_int(uri + (job ? 10 : 12), 0, INT_MAX, &id) == 0) {
            st = job ? mcp_job_resource(srv, id) : mcp_world_resource(srv, id);
        }
        if (!st) {
            snprintf(err, err_size, "no such %s", job ? "job" : "world");
            return NULL;
        }
        char *text = cJSON_Print(st);
        cJSON_Delete(st);
        cJSON *out = text_contents(uri, "application/json", text ? text : "{}");
        free(text);
        return out;
    }
    char path[MCP_PATH_MAX];
    if (strncmp(uri, "hem://examples/", 15) == 0) {
        const char *name = uri + 15;
        if (!srv->examples_dir[0] || strchr(name, '/') || strchr(name, '\\') ||
            strstr(name, "..")) {
            snprintf(err, err_size, "no example '%s'", name);
            return NULL;
        }
        const size_t n = strlen(name);
        if ((size_t)snprintf(path, sizeof path, "%s/%s%s", srv->examples_dir, name,
                             n > 5 && strcmp(name + n - 5, ".json") == 0 ? "" : ".json") >=
            sizeof path) {
            snprintf(err, err_size, "path too long");
            return NULL;
        }
    } else if (strncmp(uri, "file://", 7) == 0) {
        if (mcp_path(srv, uri, path, sizeof path, &r) != 0) {
            snprintf(err, err_size, "%s", r.error);
            return NULL;
        }
    } else {
        snprintf(err, err_size, "unknown resource %.200s", uri);
        return NULL;
    }
    size_t size = 0;
    char *data = mcp_read_file(path, &size, srv->limits.max_file);
    if (!data) {
        snprintf(err, err_size, "cannot read %.400s (missing, not a regular file or over %d MiB)",
                 path, (int)(srv->limits.max_file >> 20));
        return NULL;
    }
    const char *mime = mcp_mime_for(path);
    cJSON *out;
    if (is_text_mime(mime) && strlen(data) == size) {
        out = text_contents(uri, mime, data);
    } else {
        char *b64 = mcp_base64((const unsigned char *)data, size);
        out = cJSON_CreateArray();
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "uri", uri);
        cJSON_AddStringToObject(o, "mimeType", mime);
        cJSON_AddStringToObject(o, "blob", b64 ? b64 : "");
        cJSON_AddItemToArray(out, o);
        free(b64);
    }
    free(data);
    return out;
}
