/*
 * Which mesh files a document may name (mesh_gate.h; docs/scene-format.md, "Security").
 */
#if defined(__linux__) && !defined(_XOPEN_SOURCE)
#define _XOPEN_SOURCE 700 /* realpath, O_CLOEXEC, fdopen */
#endif

#include "scene/mesh_gate.h"

#include "io/sha256.h"
#include "platform/thread.h"

#include <cJSON.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#if defined(_WIN32)
#define HOST_WINDOWS 1
#else
#define HOST_WINDOWS 0
#endif

#define PATH_BUF 4096

/* ------------------------------------------------------------------ pure path strings */

static int is_sep_style(char ch, int windows) {
    return ch == '/' || (windows && ch == '\\');
}

static int is_drive_letter(char ch) {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
}

int hem_path_is_absolute_style(const char *p, int windows) {
    if (!p || !p[0]) {
        return 0;
    }
    if (!windows) {
        return p[0] == '/';
    }
    return p[0] == '/' || p[0] == '\\' || (is_drive_letter(p[0]) && p[1] == ':');
}

int hem_path_is_absolute(const char *p) {
    return hem_path_is_absolute_style(p, HOST_WINDOWS);
}

static char fold(char ch, int windows) {
    if (windows && ch >= 'A' && ch <= 'Z') {
        return (char)(ch - 'A' + 'a');
    }
    if (windows && ch == '\\') {
        return '/';
    }
    return ch;
}

int hem_path_within_style(const char *dir, const char *path, int windows) {
    if (!dir || !path || !dir[0] || !hem_path_is_absolute_style(dir, windows) ||
        !hem_path_is_absolute_style(path, windows)) {
        return 0;
    }
    size_t n = strlen(dir);
    while (n > 1 && is_sep_style(dir[n - 1], windows)) {
        --n; /* "/a/b/" is the folder "/a/b"; "/" stays the root */
    }
    for (size_t i = 0; i < n; ++i) {
        if (fold(dir[i], windows) != fold(path[i], windows)) {
            return 0; /* also when path is shorter: its NUL differs */
        }
    }
    const int dir_ends_in_sep = is_sep_style(dir[n - 1], windows);
    if (dir_ends_in_sep) {
        return path[n] != '\0' && !is_sep_style(path[n], windows); /* "/" + "x" */
    }
    /* the next character is a separator and something follows it */
    if (!is_sep_style(path[n], windows)) {
        return 0; /* "/a/bc" is not in "/a/b" */
    }
    const char *rest = path + n;
    while (is_sep_style(*rest, windows)) {
        ++rest;
    }
    return *rest != '\0';
}

int hem_path_within(const char *dir, const char *path) {
    return hem_path_within_style(dir, path, HOST_WINDOWS);
}

void hem_path_dir_of(const char *file, char *out, size_t size) {
    if (!out || size == 0) {
        return;
    }
    out[0] = '\0';
    if (!file) {
        return;
    }
    const char *cut = NULL;
    for (const char *p = file; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            cut = p;
        }
    }
    if (cut && (size_t)(cut - file) + 2 <= size) {
        memcpy(out, file, (size_t)(cut - file) + 1);
        out[cut - file + 1] = '\0';
    }
}

/* ------------------------------------------------------------------ resolving */

#if defined(_WIN32)
static int to_wide(const char *s, wchar_t *w, int wn) {
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, wn) > 0 ? 0 : -1;
}
#endif

int hem_path_resolve(const char *path, char *out, size_t size) {
    if (!path || !path[0] || !out || size == 0) {
        return -1;
    }
    out[0] = '\0';
#if defined(_WIN32)
    wchar_t *wp = (wchar_t *)malloc(sizeof(wchar_t) * PATH_BUF);
    wchar_t *fp = (wchar_t *)malloc(sizeof(wchar_t) * PATH_BUF);
    int rc = -1;
    if (wp && fp && to_wide(path, wp, PATH_BUF) == 0) {
        /* no access is asked for, so a file another program holds open still resolves;
         * backup semantics let a folder open too */
        HANDLE h = CreateFileW(wp, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            const DWORD n =
                GetFinalPathNameByHandleW(h, fp, PATH_BUF, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
            (void)CloseHandle(h);
            if (n > 0 && n < PATH_BUF && size > 2) {
                /* "\\?\UNC\server\share" is "\\server\share"; "\\?\C:\" is "C:\" */
                const wchar_t *s = fp;
                char *o = out;
                int room = (int)size;
                if (wcsncmp(s, L"\\\\?\\UNC\\", 8) == 0) {
                    s += 8;
                    o[0] = '\\';
                    o[1] = '\\';
                    o += 2;
                    room -= 2;
                } else if (wcsncmp(s, L"\\\\?\\", 4) == 0) {
                    s += 4;
                }
                rc = WideCharToMultiByte(CP_UTF8, 0, s, -1, o, room, NULL, NULL) > 0 ? 0 : -1;
            }
        }
    }
    free(wp);
    free(fp);
    if (rc != 0) {
        out[0] = '\0';
    }
    return rc;
#else
    char *real = realpath(path, NULL);
    if (!real) {
        return -1;
    }
    const size_t n = strlen(real);
    int rc = -1;
    if (n + 1 <= size) {
        memcpy(out, real, n + 1);
        rc = 0;
    }
    free(real);
    return rc;
#endif
}

FILE *hem_open_regular(const char *path, char *why, size_t why_size) {
    if (why && why_size) {
        why[0] = '\0';
    }
#if defined(_WIN32)
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (why && why_size) {
            snprintf(why, why_size, "cannot open");
        }
        return NULL;
    }
    struct _stat64 st;
    if (_fstat64(_fileno(f), &st) != 0 || (st.st_mode & _S_IFMT) != _S_IFREG ||
        GetFileType((HANDLE)_get_osfhandle(_fileno(f))) != FILE_TYPE_DISK) {
        (void)fclose(f); /* read only */
        if (why && why_size) {
            snprintf(why, why_size, "not a regular file");
        }
        return NULL;
    }
    return f;
#else
    /* non-blocking, so a FIFO or a device does not hold the open up; checked on the open
     * descriptor itself, so nothing can be swapped in between */
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOCTTY);
    if (fd < 0) {
        if (why && why_size) {
            snprintf(why, why_size, "cannot open");
        }
        return NULL;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        (void)close(fd); /* read only */
        if (why && why_size) {
            snprintf(why, why_size, "not a regular file");
        }
        return NULL;
    }
    const int fl = fcntl(fd, F_GETFL);
    if (fl == -1 || fcntl(fd, F_SETFL, fl & ~O_NONBLOCK) == -1) {
        (void)close(fd); /* read only */
        if (why && why_size) {
            snprintf(why, why_size, "cannot open");
        }
        return NULL;
    }
    FILE *f = fdopen(fd, "rb");
    if (!f) {
        (void)close(fd); /* read only */
        if (why && why_size) {
            snprintf(why, why_size, "cannot open");
        }
    }
    return f;
#endif
}

/* ------------------------------------------------------------------ the mesh cache */

int hem_mesh_cache_dir(char *out, size_t n, int create) {
    const char *over = getenv("HEM_MESH_CACHE");
    const char *tmp = over && over[0] ? NULL : getenv("TMPDIR");
#if defined(_WIN32)
    if (!tmp || !tmp[0]) {
        tmp = getenv("TEMP");
    }
#endif
    int w;
    if (over && over[0]) {
        w = snprintf(out, n, "%s", over);
    } else {
        w = snprintf(out, n, "%s/hem-meshes", tmp && tmp[0] ? tmp : "/tmp");
    }
    if (w <= 0 || (size_t)w >= n) {
        return -1;
    }
    if (create) {
#if defined(_WIN32)
        (void)_mkdir(out);
#else
        (void)mkdir(out, 0700);
#endif
    }
    return 0;
}

static int is_lower_hex(char ch) {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
}

int hem_mesh_cache_holds(const char *resolved) {
    char dir[PATH_BUF], real_dir[PATH_BUF];
    if (!resolved || hem_mesh_cache_dir(dir, sizeof dir, 0) != 0 ||
        hem_path_resolve(dir, real_dir, sizeof real_dir) != 0 ||
        !hem_path_within(real_dir, resolved)) {
        return 0;
    }
    /* directly in the cache folder, named <64 lowercase hex digits>.stl */
    const char *name = resolved + strlen(real_dir);
    while (*name == '/' || *name == '\\') {
        ++name;
    }
    if (strlen(name) != 2 * HEM_SHA256_BYTES + 4 || strcmp(name + 2 * HEM_SHA256_BYTES, ".stl")) {
        return 0;
    }
    for (int i = 0; i < 2 * HEM_SHA256_BYTES; ++i) {
        if (!is_lower_hex(name[i])) {
            return 0;
        }
    }
    FILE *f = hem_open_regular(resolved, NULL, 0);
    if (!f) {
        return 0;
    }
    HemSha256 h;
    hem_sha256_init(&h);
    unsigned char buf[65536];
    size_t got;
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) {
        hem_sha256_update(&h, buf, got);
    }
    const int bad = ferror(f);
    (void)fclose(f); /* read only */
    if (bad) {
        return 0;
    }
    unsigned char d[HEM_SHA256_BYTES];
    char hex[2 * HEM_SHA256_BYTES + 1];
    hem_sha256_final(&h, d);
    hem_sha256_hex(d, hex);
    return strncmp(hex, name, 2 * HEM_SHA256_BYTES) == 0;
}

/* ------------------------------------------------------------------ where a path leads */

HemMeshPlace hem_mesh_place(const char *doc_dir, const char *file, char *resolved, size_t size) {
    if (resolved && size) {
        resolved[0] = '\0';
    }
    if (!file || !file[0] || !resolved || size == 0) {
        return HEM_MESH_PLACE_MISSING;
    }
    char full[PATH_BUF];
    const char *base = doc_dir ? doc_dir : "";
    if ((size_t)snprintf(full, sizeof full, "%s%s", hem_path_is_absolute(file) ? "" : base, file) >=
        sizeof full) {
        return HEM_MESH_PLACE_MISSING;
    }
    if (hem_path_resolve(full, resolved, size) != 0) {
        return HEM_MESH_PLACE_MISSING;
    }
#if defined(_WIN32)
    struct _stat64 st;
    if (_stat64(resolved, &st) != 0) {
        return HEM_MESH_PLACE_MISSING;
    }
    if ((st.st_mode & _S_IFMT) != _S_IFREG) {
        return HEM_MESH_PLACE_NOT_FILE;
    }
#else
    struct stat st;
    if (stat(resolved, &st) != 0) {
        return HEM_MESH_PLACE_MISSING;
    }
    if (!S_ISREG(st.st_mode)) {
        return HEM_MESH_PLACE_NOT_FILE;
    }
#endif
    /* the document's own folder, resolved the same way (it may be reached through a link) */
    char dir[PATH_BUF], real_dir[PATH_BUF];
    snprintf(dir, sizeof dir, "%s", base[0] ? base : ".");
    if (hem_path_resolve(dir, real_dir, sizeof real_dir) == 0 &&
        hem_path_within(real_dir, resolved)) {
        return HEM_MESH_PLACE_INSIDE;
    }
    return hem_mesh_cache_holds(resolved) ? HEM_MESH_PLACE_CACHE : HEM_MESH_PLACE_OUTSIDE;
}

/* ------------------------------------------------------------------ loaded meshes */

static HemOnce g_once = HEM_ONCE_INIT;
static HemMutex g_lock;
static char **g_loaded;
static size_t g_n, g_cap;

static void init_lock(void) {
    hem_mutex_init(&g_lock);
}

void hem_mesh_mark_loaded(const char *resolved) {
    if (!resolved || !resolved[0]) {
        return;
    }
    hem_once(&g_once, init_lock);
    hem_mutex_lock(&g_lock);
    int seen = 0;
    for (size_t i = 0; i < g_n && !seen; ++i) {
        seen = strcmp(g_loaded[i], resolved) == 0;
    }
    if (!seen && g_n == g_cap) {
        const size_t cap = g_cap ? 2 * g_cap : 32;
        char **q = (char **)realloc(g_loaded, cap * sizeof *q);
        if (q) {
            g_loaded = q;
            g_cap = cap;
        }
    }
    if (!seen && g_n < g_cap) {
        const size_t len = strlen(resolved) + 1;
        char *copy = (char *)malloc(len);
        if (copy) {
            memcpy(copy, resolved, len);
            g_loaded[g_n++] = copy;
        }
    }
    hem_mutex_unlock(&g_lock);
}

int hem_mesh_was_loaded(const char *path) {
    char real[PATH_BUF];
    if (!path || hem_path_resolve(path, real, sizeof real) != 0) {
        return 0;
    }
    hem_once(&g_once, init_lock);
    hem_mutex_lock(&g_lock);
    int seen = 0;
    for (size_t i = 0; i < g_n && !seen; ++i) {
        seen = strcmp(g_loaded[i], real) == 0;
    }
    hem_mutex_unlock(&g_lock);
    return seen;
}

/* ------------------------------------------------------------------ outside files */

void hem_mesh_gate_list(const HemMeshGate *g, char *out, size_t size) {
    if (!out || size == 0) {
        return;
    }
    out[0] = '\0';
    if (!g) {
        return;
    }
    size_t len = 0;
    for (int i = 0; i < g->n_listed && len < size; ++i) {
        const char *sep = i == 0                                                  ? ""
                          : (i + 1 == g->n_listed && g->n_outside <= g->n_listed) ? " and "
                                                                                  : ", ";
        const int w = snprintf(out + len, size - len, "%s'%s'", sep, g->outside[i]);
        if (w < 0) {
            break;
        }
        len += (size_t)w;
    }
    if (len < size && g->n_outside > g->n_listed) {
        (void)snprintf(out + len, size - len, " and %d more", g->n_outside - g->n_listed);
    }
}

void hem_mesh_gate_add(HemMeshGate *g, const char *resolved) {
    if (!g) {
        return;
    }
    g->n_outside++;
    for (int i = 0; i < g->n_listed; ++i) {
        if (strncmp(g->outside[i], resolved, HEM_MESH_GATE_PATH - 1) == 0) {
            g->n_outside--; /* the same file for another object: counted once */
            return;
        }
    }
    if (g->n_listed < HEM_MESH_GATE_LIST) {
        /* a path longer than the list's room is kept by its start (the message says more) */
        size_t n = strlen(resolved);
        n = n < HEM_MESH_GATE_PATH - 1 ? n : HEM_MESH_GATE_PATH - 1;
        memcpy(g->outside[g->n_listed], resolved, n);
        g->outside[g->n_listed++][n] = '\0';
    }
}

int hem_scene_outside_meshes(const char *text, const char *file, HemMeshGate *g) {
    if (!g) {
        return -1;
    }
    g->n_outside = g->n_listed = 0;
    cJSON *doc = text ? cJSON_Parse(text) : NULL;
    if (!doc) {
        return -1;
    }
    char dir[PATH_BUF];
    hem_path_dir_of(file, dir, sizeof dir);
    const cJSON *objs = cJSON_GetObjectItemCaseSensitive(doc, "objects");
    const cJSON *o;
    const cJSON *list = objs;
    if (!cJSON_IsArray(list)) {
        list = NULL;
    }
    cJSON_ArrayForEach(o, list) {
        const char *type = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, "type"));
        const char *path = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, "file"));
        char real[PATH_BUF];
        if (type && strcmp(type, "mesh") == 0 && path && path[0] &&
            hem_mesh_place(dir, path, real, sizeof real) == HEM_MESH_PLACE_OUTSIDE) {
            hem_mesh_gate_add(g, real);
        }
    }
    cJSON_Delete(doc);
    return g->n_outside;
}

int hem_scene_file_outside_meshes(const char *path, HemMeshGate *g) {
    if (!g) {
        return -1;
    }
    g->n_outside = g->n_listed = 0;
    FILE *f = path ? fopen(path, "rb") : NULL;
    if (!f) {
        return -1;
    }
    long len = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (len >= 0 && fseek(f, 0, SEEK_SET) != 0) {
        len = -1;
    }
    char *buf = len >= 0 && len <= (64L << 20) ? (char *)malloc((size_t)len + 1) : NULL;
    const size_t got = buf ? fread(buf, 1, (size_t)len, f) : 0;
    (void)fclose(f); /* read only */
    if (!buf) {
        return -1;
    }
    buf[got] = '\0';
    const int n = hem_scene_outside_meshes(buf, path, g);
    free(buf);
    return n;
}
