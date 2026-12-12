#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* getcwd */
#endif
#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_XOPEN_SOURCE)
#define _XOPEN_SOURCE 700 /* realpath */
#endif

#include "mcp/internal.h"

#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/stat.h>
#include <sys/types.h>

#if defined(_WIN32)
#include <direct.h>
#define getcwd   _getcwd
#define MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#include <unistd.h>
#define MKDIR(p) mkdir(p, 0755)
#endif

/* ------------------------------------------------------------------ results */

int mcp_fail(McpResult *r, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r->error, sizeof r->error, fmt, ap);
    va_end(ap);
    r->is_error = 1;
    return -1;
}

static cJSON *content(McpResult *r) {
    if (!r->content) {
        r->content = cJSON_CreateArray();
    }
    return r->content;
}

void mcp_add_png(McpResult *r, const unsigned char *png, size_t size) {
    char *b64 = mcp_base64(png, size);
    if (!b64) {
        return;
    }
    cJSON *img = cJSON_CreateObject();
    cJSON_AddStringToObject(img, "type", "image");
    cJSON_AddStringToObject(img, "data", b64);
    cJSON_AddStringToObject(img, "mimeType", "image/png");
    cJSON_AddItemToArray(content(r), img);
    free(b64);
}

void mcp_add_file_link(McpResult *r, const char *path, const char *mime, const char *about) {
    const size_t n = strlen(path) + 16;
    char *uri = (char *)malloc(n);
    if (!uri) {
        return;
    }
    /* file URIs use forward slashes; Windows drive paths get a leading slash */
    snprintf(uri, n, "file://%s%s", path[0] == '/' ? "" : "/", path);
    for (char *p = uri; *p; ++p) {
        if (*p == '\\') {
            *p = '/';
        }
    }
    const char *base = path;
    for (const char *p = path; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    cJSON *link = cJSON_CreateObject();
    cJSON_AddStringToObject(link, "type", "resource_link");
    cJSON_AddStringToObject(link, "uri", uri);
    cJSON_AddStringToObject(link, "name", base);
    if (about) {
        cJSON_AddStringToObject(link, "description", about);
    }
    cJSON_AddStringToObject(link, "mimeType", mime ? mime : mcp_mime_for(path));
    cJSON_AddItemToArray(content(r), link);
    free(uri);
}

/* ------------------------------------------------------------------ arguments */

const char *mcp_arg_str(const cJSON *args, const char *key) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(args, key);
    return cJSON_IsString(it) && it->valuestring[0] ? it->valuestring : NULL;
}

int mcp_arg_num(const cJSON *args, const char *key, double *out, McpResult *r) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(args, key);
    if (!it || cJSON_IsNull(it)) {
        return 0;
    }
    if (!cJSON_IsNumber(it) || !isfinite(it->valuedouble)) {
        return mcp_fail(r, "'%s' must be a number", key);
    }
    *out = it->valuedouble;
    return 1;
}

int mcp_clamp_int(double v, int lo, int hi) {
    if (!(v >= (double)lo)) {
        return lo; /* below, or NaN */
    }
    if (v >= (double)hi) {
        return hi;
    }
    return (int)v;
}

int mcp_arg_bool(const cJSON *args, const char *key, int def) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(args, key);
    return cJSON_IsBool(it) ? cJSON_IsTrue(it) : def;
}

int mcp_arg_vec3(const cJSON *args, const char *key, double out[3], McpResult *r) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(args, key);
    if (!it || cJSON_IsNull(it)) {
        return 0;
    }
    if (cJSON_IsNumber(it)) {
        out[0] = out[1] = out[2] = it->valuedouble;
        return 1;
    }
    if (!cJSON_IsArray(it) || cJSON_GetArraySize(it) != 3) {
        return mcp_fail(r, "'%s' must be [x, y, z]", key);
    }
    for (int i = 0; i < 3; ++i) {
        const cJSON *v = cJSON_GetArrayItem(it, i);
        if (!cJSON_IsNumber(v)) {
            return mcp_fail(r, "'%s' must be [x, y, z] numbers", key);
        }
        out[i] = v->valuedouble;
    }
    return 1;
}

/* ------------------------------------------------------------------ paths */

static int is_sep(char c) {
#if defined(_WIN32)
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

static int is_absolute(const char *p) {
#if defined(_WIN32)
    return (p[0] && p[1] == ':') || (is_sep(p[0]) && is_sep(p[1]));
#else
    return p[0] == '/';
#endif
}

/* Remove "." and ".." segments and doubled separators in place (absolute paths). */
static void normalise(char *path) {
    char *segs[256];
    int n = 0;
    char prefix[8] = "";
    char *p = path;
#if defined(_WIN32)
    if (p[0] && p[1] == ':') {
        snprintf(prefix, sizeof prefix, "%c:", p[0]);
        p += 2;
    }
#endif
    char *save = NULL;
    char buf[MCP_PATH_MAX];
    snprintf(buf, sizeof buf, "%s", p);
    for (char *tok = buf; tok && n < 256; tok = save) {
        save = NULL;
        char *s = tok;
        while (*s && !is_sep(*s)) {
            ++s;
        }
        if (*s) {
            *s = '\0';
            save = s + 1;
        }
        if (tok[0] == '\0' || strcmp(tok, ".") == 0) {
            continue;
        }
        if (strcmp(tok, "..") == 0) {
            n = n > 0 ? n - 1 : 0;
            continue;
        }
        segs[n++] = tok;
    }
    char out[MCP_PATH_MAX];
    size_t len = (size_t)snprintf(out, sizeof out, "%s", prefix);
    for (int i = 0; i < n && len < sizeof out; ++i) {
        len += (size_t)snprintf(out + len, sizeof out - len, "/%s", segs[i]);
    }
    if (n == 0 && len < sizeof out - 1) {
        out[len++] = '/';
        out[len] = '\0';
    }
    memcpy(path, out, strlen(out) + 1);
}

/* `abs` with symbolic links resolved into `out`, so a link inside the allowed folder cannot
 * lead outside it. Parts that do not exist yet (a file about to be written) are kept as
 * written below the deepest folder that exists. Windows: unchanged. */
static void resolve_links(const char *abs, char *out, size_t size) {
    snprintf(out, size, "%s", abs);
#if !defined(_WIN32)
    char probe[MCP_PATH_MAX];
    snprintf(probe, sizeof probe, "%s", abs);
    size_t cut = strlen(probe);
    for (;;) {
        char *real = realpath(probe, NULL);
        if (real) {
            const char *tail = abs + cut;
            const int root_only = strcmp(real, "/") == 0;
            snprintf(out, size, "%s%s", root_only && tail[0] ? "" : real, tail);
            free(real);
            return;
        }
        char *slash = strrchr(probe, '/');
        if (!slash || slash == probe) {
            return; /* nothing exists: keep the path as written */
        }
        *slash = '\0';
        cut = (size_t)(slash - probe);
    }
#endif
}

int mcp_path(McpServer *srv, const char *path, char *out, size_t size, McpResult *r) {
    if (!path || !path[0]) {
        return mcp_fail(r, "empty path");
    }
    char abs[MCP_PATH_MAX];
    if (strncmp(path, "file://", 7) == 0) {
        path += 7;
#if defined(_WIN32)
        if (path[0] == '/' && path[1] && path[2] == ':') {
            ++path;
        }
#endif
    }
    if (is_absolute(path)) {
        if (strlen(path) >= sizeof abs) {
            return mcp_fail(r, "path too long");
        }
        memcpy(abs, path, strlen(path) + 1);
    } else {
        /* relative paths are taken from the output folder, the agent's workspace */
        if ((size_t)snprintf(abs, sizeof abs, "%s/%s", srv->out_dir, path) >= sizeof abs) {
            return mcp_fail(r, "path too long");
        }
    }
    normalise(abs);
    if (srv->root[0]) {
        char real[MCP_PATH_MAX];
        resolve_links(abs, real, sizeof real);
        const size_t n = strlen(srv->root);
        if (strncmp(real, srv->root, n) != 0 || (real[n] != '\0' && !is_sep(real[n]) && n > 1)) {
            return mcp_fail(r, "'%s' is outside the folder this server may use (%s)", abs,
                            srv->root);
        }
    }
    if (strlen(abs) >= size) {
        return mcp_fail(r, "path too long");
    }
    memcpy(out, abs, strlen(abs) + 1);
    return 0;
}

static int make_dirs(const char *dir) {
    char tmp[MCP_PATH_MAX];
    snprintf(tmp, sizeof tmp, "%s", dir);
    for (char *p = tmp + 1; *p; ++p) {
        if (is_sep(*p)) {
            const char c = *p;
            *p = '\0';
#if defined(_WIN32)
            const int drive = p == tmp + 2 && tmp[1] == ':';
#else
            const int drive = 0;
#endif
            if (!drive && MKDIR(tmp) != 0 && errno != EEXIST) {
                return -1;
            }
            *p = c;
        }
    }
    if (MKDIR(tmp) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

int mcp_out_path(McpServer *srv, const char *path, const char *default_name, char *out, size_t size,
                 McpResult *r) {
    if (mcp_path(srv, path && path[0] ? path : default_name, out, size, r) != 0) {
        return -1;
    }
    char dir[MCP_PATH_MAX];
    snprintf(dir, sizeof dir, "%s", out);
    char *slash = NULL;
    for (char *p = dir; *p; ++p) {
        if (is_sep(*p)) {
            slash = p;
        }
    }
    if (slash && slash != dir) {
        *slash = '\0';
        if (make_dirs(dir) != 0) {
            return mcp_fail(r, "cannot create folder %s", dir);
        }
    }
    return 0;
}

const char *mcp_mime_for(const char *path) {
    static const struct {
        const char *ext, *mime;
    } k[] = {{".json", "application/json"}, {".csv", "text/csv"},     {".png", "image/png"},
             {".vti", "application/xml"},   {".md", "text/markdown"}, {".stl", "model/stl"},
             {".txt", "text/plain"}};
    const char *dot = strrchr(path, '.');
    for (size_t i = 0; dot && i < sizeof k / sizeof k[0]; ++i) {
        if (strcmp(dot, k[i].ext) == 0) {
            return k[i].mime;
        }
    }
    if (dot && dot[1] == 's' && dot[strlen(dot) - 1] == 'p') {
        return "text/plain"; /* Touchstone .sNp */
    }
    return "application/octet-stream";
}

void mcp_resolve_root(char *root, size_t size) {
    char real[MCP_PATH_MAX];
    resolve_links(root, real, sizeof real);
    snprintf(root, size, "%s", real);
}

char *mcp_read_file(const char *path, size_t *size, long long max) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    /* regular files only (not devices or pipes, which may never end), and not huge ones; the
     * open file is checked, so it cannot be swapped between the check and the read */
#if defined(_WIN32)
    struct _stat64 st;
    const int bad_kind =
        _fstat64(_fileno(f), &st) != 0 || (st.st_mode & _S_IFMT) != _S_IFREG || st.st_size > max;
#else
    struct stat st;
    const int bad_kind =
        fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > (off_t)max;
#endif
    if (bad_kind) {
        (void)fclose(f); /* read only */
        return NULL;
    }
    char *buf = NULL;
    size_t len = 0, cap = 0;
    for (;;) {
        if (len + 65536 + 1 > cap) {
            cap = cap ? cap * 2 : 131072;
            char *p = (char *)realloc(buf, cap);
            if (!p) {
                free(buf);
                (void)fclose(f); /* read only */
                return NULL;
            }
            buf = p;
        }
        const size_t got = fread(buf + len, 1, 65536, f);
        len += got;
        if (got < 65536 || (long long)len > max) {
            break; /* end of file, or a file that grew past the limit while being read */
        }
    }
    const int bad = ferror(f) || (long long)len > max;
    (void)fclose(f); /* read only */
    if (bad) {
        free(buf);
        return NULL;
    }
    buf[len] = '\0';
    if (size) {
        *size = len;
    }
    return buf;
}

char *mcp_base64(const unsigned char *data, size_t size) {
    static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char *out = (char *)malloc((size + 2) / 3 * 4 + 1);
    if (!out) {
        return NULL;
    }
    size_t o = 0;
    for (size_t i = 0; i < size; i += 3) {
        const unsigned v = (unsigned)data[i] << 16 |
                           (i + 1 < size ? (unsigned)data[i + 1] << 8 : 0u) |
                           (i + 2 < size ? (unsigned)data[i + 2] : 0u);
        out[o++] = k[(v >> 18) & 63];
        out[o++] = k[(v >> 12) & 63];
        out[o++] = i + 1 < size ? k[(v >> 6) & 63] : '=';
        out[o++] = i + 2 < size ? k[v & 63] : '=';
    }
    out[o] = '\0';
    return out;
}

size_t mcp_add_series(cJSON *obj, const char *key, const float *v, size_t n, size_t stride_in,
                      size_t max_points) {
    size_t step = 1;
    if (max_points > 0 && n > max_points) {
        step = (n + max_points - 1) / max_points;
    }
    cJSON *arr = cJSON_AddArrayToObject(obj, key);
    for (size_t i = 0; i < n; i += step) {
        const double x = (double)v[i * stride_in];
        cJSON_AddItemToArray(arr, isfinite(x) ? cJSON_CreateNumber(x) : cJSON_CreateNull());
    }
    return step;
}
