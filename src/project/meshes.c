/*
 * Mesh files in a project (project.h, "meshes"): embedded by default, so a project opens on
 * any machine; or referred to by path.
 *
 *   meshes.json       [{"file": the path the scene names, "chunk": "meshes/<n>", "sha256"}]
 *   meshes/<n>        the file's bytes (as they are: STL is binary or text)
 *
 * Opening a project with embedded meshes writes each one, once, to a cache folder named by its
 * digest (the contents decide the name, so nothing else can be written there under it) and
 * points the scene's mesh objects at those copies.
 */
#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* getpid, mkdir */
#endif
#include "project/project.h"

#include "io/sha256.h"

#include <cJSON.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <process.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#define MAX_MESH_FILE ((uint64_t)512 << 20) /* bytes of one mesh file */
#define MAX_MESHES    256

/* every mesh object's "file" in a scene document */
static int mesh_objects(cJSON *doc, cJSON **files, int max) {
    int n = 0;
    const cJSON *objs = cJSON_GetObjectItemCaseSensitive(doc, "objects");
    cJSON *o;
    cJSON_ArrayForEach(o, objs) {
        const char *type = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, "type"));
        cJSON *file = cJSON_GetObjectItemCaseSensitive(o, "file");
        if (type && strcmp(type, "mesh") == 0 && cJSON_IsString(file) && n < max) {
            files[n++] = file;
        }
    }
    return n;
}

static unsigned char *read_whole(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    unsigned char *buf = NULL;
    size_t n = 0, cap = 0;
    for (;;) {
        if (n == cap) {
            cap = cap ? 2 * cap : 65536;
            if ((uint64_t)cap > MAX_MESH_FILE + 1u) {
                free(buf);
                (void)fclose(f);
                return NULL;
            }
            unsigned char *q = (unsigned char *)realloc(buf, cap);
            if (!q) {
                free(buf);
                (void)fclose(f);
                return NULL;
            }
            buf = q;
        }
        const size_t got = fread(buf + n, 1, cap - n, f);
        n += got;
        if (got == 0) {
            break;
        }
    }
    const int bad = ferror(f);
    (void)fclose(f); /* read only */
    if (bad) {
        free(buf);
        return NULL;
    }
    *size = n;
    return buf;
}

int hem_project_put_meshes(HemFileWriter *w, const char *scene_json, char *err, size_t n) {
    cJSON *doc = cJSON_Parse(scene_json);
    if (!doc) {
        return 0; /* the scene is checked elsewhere */
    }
    cJSON *files[MAX_MESHES];
    const int nf = mesh_objects(doc, files, MAX_MESHES);
    cJSON *index = cJSON_CreateArray();
    int rc = index ? 0 : -1, added = 0;
    for (int i = 0; i < nf && rc == 0; ++i) {
        const char *path = files[i]->valuestring;
        int seen = 0; /* one copy of a file several objects use */
        const cJSON *e;
        cJSON_ArrayForEach(e, index) {
            seen |= strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(e, "file")),
                           path) == 0;
        }
        if (seen) {
            continue;
        }
        size_t size = 0;
        unsigned char *data = read_whole(path, &size);
        if (!data) {
            snprintf(err, n,
                     "mesh '%s' cannot be read to embed it (refer to it by path, or "
                     "check the file)",
                     path);
            rc = -1;
            break;
        }
        unsigned char d[HEM_SHA256_BYTES];
        char hex[65], name[64];
        hem_sha256(data, size, d);
        hem_sha256_hex(d, hex);
        snprintf(name, sizeof name, "meshes/%d", added);
        const HemFileSpec spec = {
            name, HEM_FILE_BYTES, HEM_FILE_FILTER_NONE, HEM_FILE_CODEC_ZSTD, 0, NULL, 0.0};
        rc = hem_file_add(w, &spec, data, size, err, n);
        free(data);
        if (rc == 0) {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "file", path);
            cJSON_AddStringToObject(o, "chunk", name);
            cJSON_AddStringToObject(o, "sha256", hex);
            cJSON_AddItemToArray(index, o);
            ++added;
        }
    }
    if (rc == 0 && added) {
        char *text = cJSON_PrintUnformatted(index);
        rc = text ? hem_file_add_json(w, HEM_PROJECT_MESHES, text, 0, err, n) : -1;
        cJSON_free(text);
    }
    cJSON_Delete(index);
    cJSON_Delete(doc);
    return rc == 0 ? added : -1;
}

/* The cache folder for embedded meshes: HEM_MESH_CACHE, else hem-meshes in the system's
 * temporary folder. */
static int cache_dir(char *out, size_t n) {
    const char *over = getenv("HEM_MESH_CACHE");
    const char *tmp = over && over[0] ? NULL : getenv("TMPDIR");
#ifdef _WIN32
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
#ifdef _WIN32
    (void)_mkdir(out);
#else
    (void)mkdir(out, 0700);
#endif
    return 0;
}

/* 1 when `path` holds exactly the bytes whose digest is `hex` */
static int cached_ok(const char *path, const char *hex) {
    size_t size = 0;
    unsigned char *data = read_whole(path, &size);
    if (!data) {
        return 0;
    }
    unsigned char d[HEM_SHA256_BYTES];
    char h[65];
    hem_sha256(data, size, d);
    free(data);
    hem_sha256_hex(d, h);
    return strcmp(h, hex) == 0;
}

int hem_project_get_meshes(HemFile *f, char **scene_json, char *err, size_t n) {
    if (hem_file_find(f, HEM_PROJECT_MESHES) < 0) {
        return 0;
    }
    cJSON *index = hem_file_read_json(f, HEM_PROJECT_MESHES, err, n);
    cJSON *doc = index ? cJSON_Parse(*scene_json) : NULL;
    char dir[1024];
    int rc = index && doc && cJSON_IsArray(index) && cJSON_GetArraySize(index) <= MAX_MESHES &&
                     cache_dir(dir, sizeof dir) == 0
                 ? 0
                 : -1;
    if (rc != 0 && !err[0]) {
        snprintf(err, n, "the project's mesh index is not valid");
    }
    cJSON *files[MAX_MESHES];
    const int nf = doc ? mesh_objects(doc, files, MAX_MESHES) : 0;
    int done = 0;
    const cJSON *e;
    const cJSON *list = rc == 0 ? index : (const cJSON *)NULL;
    cJSON_ArrayForEach(e, list) {
        const char *file = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(e, "file"));
        const char *chunk = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(e, "chunk"));
        const char *hex = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(e, "sha256"));
        unsigned char dig[HEM_SHA256_BYTES];
        const int ci = chunk ? hem_file_find(f, chunk) : -1;
        if (!file || ci < 0 || !hex || hem_sha256_parse(hex, dig) != 0) {
            snprintf(err, n, "the project's mesh index is not valid");
            rc = -1;
            break;
        }
        /* the copy is named by its digest, in lowercase hexadecimal only */
        char canon[65], path[1200];
        hem_sha256_hex(dig, canon);
        snprintf(path, sizeof path, "%s/%s.stl", dir, canon);
        if (!cached_ok(path, canon)) {
            size_t size = 0;
            unsigned char *data =
                (unsigned char *)hem_file_read_alloc(f, ci, MAX_MESH_FILE, &size, err, n);
            unsigned char d[HEM_SHA256_BYTES] = {0};
            if (data) {
                hem_sha256(data, size, d);
            }
            if (!data || memcmp(d, dig, HEM_SHA256_BYTES) != 0) {
                if (data) {
                    snprintf(err, n, "embedded mesh '%s' does not match its digest", file);
                }
                free(data);
                rc = -1;
                break;
            }
            char part[1300];
#ifdef _WIN32
            snprintf(part, sizeof part, "%s.%d.part", path, _getpid());
#else
            snprintf(part, sizeof part, "%s.%d.part", path, (int)getpid());
#endif
            FILE *o = fopen(part, "wb");
            int ok = o && fwrite(data, 1, size, o) == size;
            ok = o && fclose(o) == 0 && ok;
            free(data);
            (void)remove(path); /* Windows renames only onto nothing */
            if (!ok || rename(part, path) != 0) {
                (void)remove(part);
                snprintf(err, n, "cannot write the embedded mesh '%s' to %s", file, dir);
                rc = -1;
                break;
            }
        }
        for (int i = 0; i < nf; ++i) {
            if (strcmp(files[i]->valuestring, file) == 0) {
                cJSON_SetValuestring(files[i], path);
                ++done;
            }
        }
    }
    if (rc == 0) {
        char *text = cJSON_PrintUnformatted(doc);
        if (!text) {
            rc = -1;
            snprintf(err, n, "out of memory");
        } else {
            free(*scene_json);
            const size_t len = strlen(text) + 1;
            *scene_json = (char *)malloc(len);
            if (*scene_json) {
                memcpy(*scene_json, text, len);
            }
            cJSON_free(text);
            rc = *scene_json ? 0 : -1;
        }
    }
    cJSON_Delete(doc);
    cJSON_Delete(index);
    return rc == 0 ? done : -1;
}

int hem_project_scene_digest_json(const char *scene_json, char hex[65]) {
    /* the scene as it runs, with each mesh file named by what is in it: a project whose
     * meshes were embedded and extracted elsewhere is the same scene */
    cJSON *doc = cJSON_Parse(scene_json);
    if (!doc) {
        hex[0] = '\0';
        return -1;
    }
    cJSON *files[MAX_MESHES];
    const int nf = mesh_objects(doc, files, MAX_MESHES);
    for (int i = 0; i < nf; ++i) {
        size_t size = 0;
        unsigned char *data = read_whole(files[i]->valuestring, &size);
        if (data) {
            unsigned char d[HEM_SHA256_BYTES];
            char h[72];
            hem_sha256(data, size, d);
            memcpy(h, "sha256:", 7);
            hem_sha256_hex(d, h + 7);
            free(data);
            cJSON_SetValuestring(files[i], h);
        }
    }
    char *text = cJSON_PrintUnformatted(doc);
    cJSON_Delete(doc);
    if (!text) {
        hex[0] = '\0';
        return -1;
    }
    unsigned char d[HEM_SHA256_BYTES];
    hem_sha256(text, strlen(text), d);
    cJSON_free(text);
    hem_sha256_hex(d, hex);
    return 0;
}
