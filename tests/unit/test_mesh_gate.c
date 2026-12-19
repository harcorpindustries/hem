/*
 * Mesh files a document may name (src/scene/mesh_gate.h; docs/scene-format.md, "Security";
 * CWE-22, CWE-59, CWE-200): a scene file or project loads a mesh file only from its own
 * folder (resolved with every link) or from the checked mesh cache; anything else is refused,
 * named by its resolved path, unless this open allows it; devices, pipes and folders are never
 * meshes; a project embeds only meshes this process loaded. The path rules are also checked as
 * pure strings in both the POSIX and the Windows style, so every platform tests both.
 *
 * usage: test_mesh_gate OUT_DIR EXAMPLES_DIR
 */
#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* setenv, symlink, mkfifo */
#endif
#include "hem_test.h"

#include "hem/scene.h"
#include "io/sha256.h"
#include "mcp/mcp.h"
#include "platform/thread.h"
#include "project/project.h"
#include "scene/mesh_gate.h"
#include "scene/scene_json.h"
#include "schema/options.h"

#include <cJSON.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#include <unistd.h>
#define MKDIR(p) mkdir((p), 0700)
#endif

static const char *g_dir = ".", *g_examples = "examples";
static char g_doc[1024], g_out[1024], g_stl[1024];

static void path_in(char *out, size_t n, const char *a, const char *b) {
    snprintf(out, n, "%s/%s", a, b);
}

static int copy_file(const char *from, const char *to) {
    FILE *a = fopen(from, "rb"), *b = a ? fopen(to, "wb") : NULL;
    int ok = a && b;
    char buf[8192];
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof buf, a)) > 0) {
        ok = fwrite(buf, 1, n, b) == n;
    }
    if (a) {
        (void)fclose(a);
    }
    if (b) {
        ok = fclose(b) == 0 && ok;
    }
    return ok ? 0 : -1;
}

static int write_text(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        return -1;
    }
    const size_t n = strlen(text);
    int ok = fwrite(text, 1, n, f) == n;
    ok = fclose(f) == 0 && ok;
    return ok ? 0 : -1;
}

/* A scene naming each of `files` as a mesh object; malloc'd. */
static char *scene_with(const char *const *files, int n) {
    cJSON *doc = cJSON_Parse("{\"schema_version\":1,\"name\":\"gate\",\"domain\":{\"min\":[-0.1,"
                             "-0.1,-0.1],\"max\":[0.1,0.1,0.1],\"cell\":0.01},"
                             "\"time\":{\"steps\":4}}");
    cJSON *objs = cJSON_AddArrayToObject(doc, "objects");
    for (int i = 0; i < n; ++i) {
        cJSON *o = cJSON_CreateObject();
        char name[32];
        snprintf(name, sizeof name, "m%d", i);
        cJSON_AddStringToObject(o, "name", name);
        cJSON_AddStringToObject(o, "type", "mesh");
        cJSON_AddStringToObject(o, "material", "pec");
        cJSON_AddStringToObject(o, "file", files[i]);
        cJSON_AddNumberToObject(o, "scale", 0.001);
        cJSON_AddItemToArray(objs, o);
    }
    char *t = cJSON_PrintUnformatted(doc);
    cJSON_Delete(doc);
    return t;
}

/* Load a scene document at g_doc/name naming `files`, with `policy`; the return of the load,
 * the shapes loaded in *shapes, the outside files found in *outside, the message in err. */
static int load_doc(const char *name, const char *const *files, int n, HemMeshPolicy policy,
                    int *shapes, int *outside, char *err, size_t en) {
    char path[1024];
    path_in(path, sizeof path, g_doc, name);
    char *t = scene_with(files, n);
    CHECK(t && write_text(path, t) == 0);
    free(t);
    HemMeshGate g;
    memset(&g, 0, sizeof g);
    g.policy = policy;
    HemScene s;
    err[0] = '\0';
    const int rc = hem_scene_load_json_gated(path, &s, &g, err, en);
    *shapes = rc == 0 ? s.n_shapes : -1;
    *outside = g.n_outside;
    if (rc == 0) {
        hem_scene_free(&s);
    }
    return rc;
}

/* ------------------------------------------------------------------ pure strings */

static void test_absolute(void) {
    CHECK(hem_path_is_absolute_style("/a/b.stl", 0));
    CHECK(!hem_path_is_absolute_style("a/b.stl", 0));
    CHECK(!hem_path_is_absolute_style("../b.stl", 0));
    CHECK(!hem_path_is_absolute_style("C:\\x.stl", 0)); /* a file name on POSIX */
    CHECK(!hem_path_is_absolute_style("", 0));
    CHECK(hem_path_is_absolute_style("C:\\Users\\x.stl", 1));
    CHECK(hem_path_is_absolute_style("c:/Users/x.stl", 1));
    CHECK(hem_path_is_absolute_style("C:x.stl", 1)); /* drive-relative: never inside */
    CHECK(hem_path_is_absolute_style("\\\\server\\share\\x.stl", 1));
    CHECK(hem_path_is_absolute_style("//server/share/x.stl", 1));
    CHECK(hem_path_is_absolute_style("\\\\?\\C:\\x.stl", 1));
    CHECK(hem_path_is_absolute_style("\\x.stl", 1));
    CHECK(!hem_path_is_absolute_style("models\\x.stl", 1));
    CHECK(!hem_path_is_absolute_style("..\\x.stl", 1));
}

static void test_within(void) {
    /* POSIX */
    CHECK(hem_path_within_style("/home/u/proj", "/home/u/proj/m.stl", 0));
    CHECK(hem_path_within_style("/home/u/proj/", "/home/u/proj/sub/m.stl", 0));
    CHECK(!hem_path_within_style("/home/u/proj", "/home/u/proj", 0));
    CHECK(!hem_path_within_style("/home/u/proj", "/home/u/proj/", 0));
    CHECK(!hem_path_within_style("/home/u/proj", "/home/u/project/m.stl", 0));
    CHECK(!hem_path_within_style("/home/u/proj", "/home/u/m.stl", 0));
    CHECK(!hem_path_within_style("/home/u/proj", "/etc/passwd", 0));
    CHECK(!hem_path_within_style("/home/u/Proj", "/home/u/proj/m.stl", 0)); /* case counts */
    CHECK(hem_path_within_style("/", "/m.stl", 0));
    CHECK(!hem_path_within_style("proj", "proj/m.stl", 0)); /* both must be resolved */
    CHECK(hem_path_within_style("/home/u/proj", "/home/u/proj\\..\\m.stl", 0) == 0);
    /* Windows: drive letters, separators and case */
    CHECK(hem_path_within_style("C:\\Users\\u\\proj", "C:\\Users\\u\\proj\\m.stl", 1));
    CHECK(hem_path_within_style("C:\\Users\\u\\proj", "c:/users/U/PROJ/sub/m.stl", 1));
    CHECK(!hem_path_within_style("C:\\Users\\u\\proj", "D:\\Users\\u\\proj\\m.stl", 1));
    CHECK(!hem_path_within_style("C:\\Users\\u\\proj", "C:\\Users\\u\\projx\\m.stl", 1));
    CHECK(!hem_path_within_style("C:\\Users\\u\\proj", "C:\\Windows\\win.ini", 1));
    CHECK(hem_path_within_style("C:\\", "C:\\m.stl", 1));
    /* UNC shares */
    CHECK(hem_path_within_style("\\\\server\\share\\proj", "\\\\SERVER\\share\\proj\\m.stl", 1));
    CHECK(!hem_path_within_style("\\\\server\\share\\proj", "\\\\server\\share\\projx\\m.stl", 1));
    CHECK(!hem_path_within_style("\\\\server\\share\\proj", "\\\\other\\share\\proj\\m.stl", 1));
    CHECK(!hem_path_within_style("C:\\proj", "\\\\server\\share\\proj\\m.stl", 1));
}

static void test_dir_of(void) {
    char d[256];
    hem_path_dir_of("/a/b/scene.json", d, sizeof d);
    CHECK(strcmp(d, "/a/b/") == 0);
    hem_path_dir_of("C:\\a\\scene.json", d, sizeof d);
    CHECK(strcmp(d, "C:\\a\\") == 0);
    hem_path_dir_of("scene.json", d, sizeof d);
    CHECK(strcmp(d, "") == 0);
    hem_path_dir_of(NULL, d, sizeof d);
    CHECK(strcmp(d, "") == 0);
}

/* ------------------------------------------------------------------ documents */

static void test_inside_and_outside(void) {
    char err[4096];
    int shapes = 0, outside = 0;
    /* in its folder, below it, or back into it through "..": loaded */
    const char *in[] = {"part.stl", "sub/part2.stl", "sub/../part.stl", "./part.stl"};
    CHECK(load_doc("in.json", in, 4, HEM_MESH_REFUSE, &shapes, &outside, err, sizeof err) == 0);
    if (err[0]) {
        fprintf(stderr, "  inside: %s\n", err);
    }
    CHECK(shapes == 4 && outside == 0);
    /* an absolute path into its own folder is inside too */
    char abs_in[1024];
    path_in(abs_in, sizeof abs_in, g_doc, "part.stl");
    const char *ai[] = {abs_in};
    CHECK(load_doc("abs_in.json", ai, 1, HEM_MESH_REFUSE, &shapes, &outside, err, sizeof err) == 0);
    /* "..", and an absolute path elsewhere: refused, by resolved path, with the opt-in named */
    char abs_out[1024];
    path_in(abs_out, sizeof abs_out, g_out, "secret.stl");
    const char *up[] = {"part.stl", "../outside/secret.stl"};
    CHECK(load_doc("up.json", up, 2, HEM_MESH_REFUSE, &shapes, &outside, err, sizeof err) != 0);
    CHECK(outside == 1 && strstr(err, "outside its folder") && strstr(err, "secret.stl") &&
          strstr(err, "allow_outside_meshes"));
    CHECK(strstr(err, "..") == NULL); /* named resolved, not as written */
    const char *ab[] = {abs_out};
    CHECK(load_doc("abs.json", ab, 1, HEM_MESH_REFUSE, &shapes, &outside, err, sizeof err) != 0);
    CHECK(outside == 1);
    /* skip: opens without it; allow: loads it, this once */
    CHECK(load_doc("up.json", up, 2, HEM_MESH_SKIP, &shapes, &outside, err, sizeof err) == 0);
    CHECK(shapes == 1 && outside == 1);
    CHECK(load_doc("up.json", up, 2, HEM_MESH_ALLOW, &shapes, &outside, err, sizeof err) == 0);
    CHECK(shapes == 2 && outside == 1);
    /* the same outside file named twice counts once; many are listed with "and N more" */
    const char *twice[] = {"../outside/secret.stl", abs_out};
    CHECK(load_doc("twice.json", twice, 2, HEM_MESH_REFUSE, &shapes, &outside, err, sizeof err) !=
          0);
    CHECK(outside == 1);
    /* a file that is not there is said as before */
    const char *none[] = {"nothing.stl"};
    CHECK(load_doc("none.json", none, 1, HEM_MESH_REFUSE, &shapes, &outside, err, sizeof err) != 0);
    CHECK(strstr(err, "cannot open mesh") != NULL);
    /* the scan the app asks with finds the same, without loading */
    char path[1024];
    path_in(path, sizeof path, g_doc, "up.json");
    HemMeshGate g;
    CHECK(hem_scene_file_outside_meshes(path, &g) == 1 && g.n_listed == 1 &&
          strstr(g.outside[0], "secret.stl"));
    char list[2048];
    hem_mesh_gate_list(&g, list, sizeof list);
    CHECK(strstr(list, "secret.stl") != NULL);
    /* the public loader refuses too */
    HemScene s;
    CHECK(hem_scene_load_json(path, &s, err, sizeof err) != 0);
    CHECK(strstr(err, "outside its folder") != NULL);
    /* text from a project: relative to the project's folder, held to it */
    char *t = scene_with(up, 2);
    char proj[1024];
    path_in(proj, sizeof proj, g_doc, "p.hem");
    CHECK(t && hem_scene_parse_json_in(t, proj, &s, err, sizeof err) != 0);
    free(t);
}

static void test_links(void) {
#if !defined(_WIN32)
    char err[4096], target[1024], link[1024];
    int shapes = 0, outside = 0;
    /* a link in the folder that leads out of it: outside */
    path_in(target, sizeof target, g_out, "secret.stl");
    path_in(link, sizeof link, g_doc, "escape.stl");
    (void)remove(link);
    CHECK(symlink(target, link) == 0);
    const char *esc[] = {"escape.stl"};
    CHECK(load_doc("escape.json", esc, 1, HEM_MESH_REFUSE, &shapes, &outside, err, sizeof err) !=
          0);
    CHECK(outside == 1 && strstr(err, "secret.stl") != NULL);
    /* a linked folder that leads out of it: outside */
    path_in(link, sizeof link, g_doc, "elsewhere");
    (void)remove(link);
    CHECK(symlink(g_out, link) == 0);
    const char *dir[] = {"elsewhere/secret.stl"};
    CHECK(load_doc("dirlink.json", dir, 1, HEM_MESH_REFUSE, &shapes, &outside, err, sizeof err) !=
          0);
    CHECK(outside == 1);
    /* a link that stays inside: inside */
    path_in(target, sizeof target, g_doc, "part.stl");
    path_in(link, sizeof link, g_doc, "alias.stl");
    (void)remove(link);
    CHECK(symlink(target, link) == 0);
    const char *alias[] = {"alias.stl"};
    CHECK(load_doc("alias.json", alias, 1, HEM_MESH_REFUSE, &shapes, &outside, err, sizeof err) ==
          0);
    CHECK(shapes == 1 && outside == 0);
    /* the document reached through a linked folder: its real folder is the one that counts */
    char doclink[1024];
    path_in(doclink, sizeof doclink, g_dir, "doc_link");
    (void)remove(doclink);
    CHECK(symlink(g_doc, doclink) == 0);
    char via[1024];
    path_in(via, sizeof via, doclink, "in.json");
    HemScene s;
    CHECK(hem_scene_load_json(via, &s, err, sizeof err) == 0);
    if (err[0]) {
        fprintf(stderr, "  via link: %s\n", err);
    }
    hem_scene_free(&s);
#endif
}

static void test_not_files(void) {
    char err[4096];
    int shapes = 0, outside = 0;
    /* a folder named like a mesh */
    char d[1024];
    path_in(d, sizeof d, g_doc, "folder.stl");
    (void)MKDIR(d);
    const char *fo[] = {"folder.stl"};
    CHECK(load_doc("folder.json", fo, 1, HEM_MESH_ALLOW, &shapes, &outside, err, sizeof err) != 0);
    CHECK(strstr(err, "not a regular file") != NULL);
    CHECK(hem_mesh_load_stl(d, err, sizeof err) == NULL);
#if !defined(_WIN32)
    /* a pipe in the document's folder: refused at once, never waited on */
    char fifo[1024];
    path_in(fifo, sizeof fifo, g_doc, "pipe.stl");
    (void)remove(fifo);
    CHECK(mkfifo(fifo, 0600) == 0);
    const char *pi[] = {"pipe.stl"};
    CHECK(load_doc("pipe.json", pi, 1, HEM_MESH_ALLOW, &shapes, &outside, err, sizeof err) != 0);
    CHECK(strstr(err, "not a regular file") != NULL);
    CHECK(hem_mesh_load_stl(fifo, err, sizeof err) == NULL);
    CHECK(strstr(err, "not a regular file") != NULL);
    CHECK(hem_open_regular(fifo, NULL, 0) == NULL);
    /* a device: even allowed, never a mesh */
    const char *dev[] = {"/dev/zero"};
    CHECK(load_doc("dev.json", dev, 1, HEM_MESH_ALLOW, &shapes, &outside, err, sizeof err) != 0);
    CHECK(strstr(err, "not a regular file") != NULL);
    CHECK(hem_mesh_load_stl("/dev/zero", err, sizeof err) == NULL);
    CHECK(hem_mesh_load_stl("/dev/null", err, sizeof err) == NULL);
#endif
}

#if defined(_WIN32)
/* Windows only: devices, drive-letter forms and the "\\?\" prefix GetFinalPathNameByHandleW
 * gives (stripped), with the folder compared without case. */
static void test_windows(void) {
    char err[4096];
    CHECK(hem_mesh_load_stl("NUL", err, sizeof err) == NULL);
    CHECK(hem_mesh_load_stl("CON", err, sizeof err) == NULL);
    CHECK(hem_open_regular("NUL", NULL, 0) == NULL);
    char real[4096], doc_real[4096];
    char part[1024];
    path_in(part, sizeof part, g_doc, "part.stl");
    CHECK(hem_path_resolve(part, real, sizeof real) == 0);
    CHECK(strncmp(real, "\\\\?\\", 4) != 0 && real[1] == ':');
    CHECK(hem_path_resolve(g_doc, doc_real, sizeof doc_real) == 0);
    CHECK(hem_path_within(doc_real, real));
    /* the same file with its drive letter's case swapped, and with forward slashes */
    char swapped[1024];
    snprintf(swapped, sizeof swapped, "%s", real);
    swapped[0] = (char)(swapped[0] ^ 0x20);
    for (char *p = swapped; *p; ++p) {
        *p = *p == '\\' ? '/' : *p;
    }
    int shapes = 0, outside = 0;
    const char *sw[] = {swapped};
    CHECK(load_doc("swapped.json", sw, 1, HEM_MESH_REFUSE, &shapes, &outside, err, sizeof err) ==
          0);
    /* a drive-letter path elsewhere on the disk: outside */
    char sec[1024], sec_real[4096];
    path_in(sec, sizeof sec, g_out, "secret.stl");
    CHECK(hem_path_resolve(sec, sec_real, sizeof sec_real) == 0);
    const char *so[] = {sec_real};
    CHECK(load_doc("drive.json", so, 1, HEM_MESH_REFUSE, &shapes, &outside, err, sizeof err) != 0);
    CHECK(outside == 1);
    /* drive-relative "C:name" is never inside */
    char rel[16];
    snprintf(rel, sizeof rel, "%c:part.stl", real[0]);
    const char *dr[] = {rel};
    CHECK(load_doc("driverel.json", dr, 1, HEM_MESH_REFUSE, &shapes, &outside, err, sizeof err) !=
          0);
}
#endif

/* ------------------------------------------------------------------ the mesh cache */

static int sha_hex_of(const char *path, char hex[65]) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    HemSha256 h;
    hem_sha256_init(&h);
    unsigned char buf[8192];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        hem_sha256_update(&h, buf, n);
    }
    (void)fclose(f);
    unsigned char d[HEM_SHA256_BYTES];
    hem_sha256_final(&h, d);
    hem_sha256_hex(d, hex);
    return 0;
}

static void test_cache(void) {
    char cache[1024], hex[65], copy[1200], real[4096], err[4096];
    CHECK(hem_mesh_cache_dir(cache, sizeof cache, 1) == 0);
    CHECK(sha_hex_of(g_stl, hex) == 0);
    snprintf(copy, sizeof copy, "%s/%s.stl", cache, hex);
    CHECK(copy_file(g_stl, copy) == 0);
    CHECK(hem_path_resolve(copy, real, sizeof real) == 0);
    CHECK(hem_mesh_cache_holds(real));
    /* an embedded mesh's copy may be named by any document */
    const char *c1[] = {real};
    int shapes = 0, outside = 0;
    CHECK(load_doc("cache.json", c1, 1, HEM_MESH_REFUSE, &shapes, &outside, err, sizeof err) == 0);
    /* a changed copy, or another name, is not the cache's */
    char other[1200];
    snprintf(other, sizeof other, "%s/notadigest.stl", cache);
    CHECK(copy_file(g_stl, other) == 0);
    CHECK(hem_path_resolve(other, real, sizeof real) == 0);
    CHECK(!hem_mesh_cache_holds(real));
    CHECK(write_text(copy, "solid x\nendsolid x\n") == 0);
    CHECK(hem_path_resolve(copy, real, sizeof real) == 0);
    CHECK(!hem_mesh_cache_holds(real));
    CHECK(load_doc("cache.json", c1, 1, HEM_MESH_REFUSE, &shapes, &outside, err, sizeof err) != 0);
    (void)remove(copy);
    (void)remove(other);
}

/* ------------------------------------------------------------------ saving */

static void test_embed_only_loaded(void) {
    /* a file no load in this process read: never embedded, whatever the scene text names */
    char never[1024], path[1024], err[1024] = "";
    path_in(never, sizeof never, g_out, "never_loaded.stl");
    CHECK(copy_file(g_stl, never) == 0);
    CHECK(!hem_mesh_was_loaded(never));
    const char *f[] = {never};
    char *t = scene_with(f, 1);
    HemProject p;
    hem_project_init(&p);
    p.scene = t;
    path_in(path, sizeof path, g_dir, "never.hem");
    (void)remove(path);
    CHECK(hem_project_save(path, &p, err, sizeof err) != 0);
    CHECK(strstr(err, "not loaded from a permitted place") != NULL);
    /* nor a file that is not a mesh at all (the scene text never loaded) */
    const char *pw[] = {"/etc/passwd"};
    char *t2 = scene_with(pw, 1);
    free(p.scene);
    p.scene = t2;
    CHECK(hem_project_save(path, &p, err, sizeof err) != 0);
    /* once loaded (here: the user picked it), it is embedded */
    char lerr[256];
    HemMesh *m = hem_mesh_load_stl(never, lerr, sizeof lerr);
    CHECK(m != NULL);
    hem_mesh_release(m);
    CHECK(hem_mesh_was_loaded(never));
    free(p.scene);
    p.scene = scene_with(f, 1);
    err[0] = '\0';
    CHECK(hem_project_save(path, &p, err, sizeof err) == 0);
    if (err[0]) {
        fprintf(stderr, "  embed: %s\n", err);
    }
    hem_project_free(&p);
    (void)remove(path);
}

/* ------------------------------------------------------------------ MCP */

typedef struct Cap {
    McpChannel ch;
    HemMutex lock;
    HemCond cond;
    cJSON *msgs;
} Cap;

static void cap_send(McpChannel *ch, const char *json) {
    Cap *c = (Cap *)ch;
    cJSON *m = cJSON_Parse(json);
    hem_mutex_lock(&c->lock);
    if (m) {
        cJSON_AddItemToArray(c->msgs, m);
    }
    hem_cond_broadcast(&c->cond);
    hem_mutex_unlock(&c->lock);
}

static int g_id = 1;

static cJSON *request(McpServer *srv, Cap *c, const char *method, cJSON *params) {
    cJSON *msg = cJSON_CreateObject();
    const int id = ++g_id;
    cJSON_AddStringToObject(msg, "jsonrpc", "2.0");
    cJSON_AddNumberToObject(msg, "id", id);
    cJSON_AddStringToObject(msg, "method", method);
    cJSON_AddItemToObject(msg, "params", params ? params : cJSON_CreateObject());
    char *text = cJSON_PrintUnformatted(msg);
    cJSON_Delete(msg);
    mcp_server_handle(srv, text, &c->ch);
    free(text);
    cJSON *found = NULL;
    hem_mutex_lock(&c->lock);
    for (int tries = 0; !found && tries < 600; ++tries) {
        for (cJSON *m = c->msgs->child; m; m = m->next) {
            const cJSON *mid = cJSON_GetObjectItemCaseSensitive(m, "id");
            if (cJSON_IsNumber(mid) && mid->valueint == id) {
                found = cJSON_DetachItemViaPointer(c->msgs, m);
                break;
            }
        }
        if (!found) {
            hem_cond_wait(&c->cond, &c->lock, 200);
        }
    }
    hem_mutex_unlock(&c->lock);
    return found;
}

/* tools/call: 1 when it succeeded; its whole response as text in `text` */
static int call(McpServer *srv, Cap *c, const char *tool, cJSON *args, char *text, size_t n) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "name", tool);
    cJSON_AddItemToObject(p, "arguments", args);
    cJSON *r = request(srv, c, "tools/call", p);
    const cJSON *res = cJSON_GetObjectItemCaseSensitive(r, "result");
    const int ok = res && !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(res, "isError"));
    char *s = r ? cJSON_PrintUnformatted(r) : NULL;
    snprintf(text, n, "%s", s ? s : "");
    free(s);
    cJSON_Delete(r);
    return ok;
}

static cJSON *open_args(const char *path, int allow) {
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "path", path);
    if (allow) {
        cJSON_AddBoolToObject(a, "allow_outside_meshes", 1);
    }
    return a;
}

static void test_mcp(void) {
    Cap c;
    memset(&c, 0, sizeof c);
    c.ch.send = cap_send;
    hem_mutex_init(&c.lock);
    hem_cond_init(&c.cond);
    c.msgs = cJSON_CreateArray();
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.out_dir = g_dir;
    cfg.backend = HEM_BACKEND_CPU;
    cfg.max_jobs = 1;
    McpServer *srv = mcp_server_create(&cfg, &c.ch);
    CHECK(srv != NULL);
    if (!srv) {
        return;
    }
    /* the option is in both tools' schemas and in the open option set the app uses */
    cJSON *list = request(srv, &c, "tools/list", NULL);
    const cJSON *tools =
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(list, "result"), "tools");
    int seen = 0;
    const cJSON *t;
    cJSON_ArrayForEach(t, tools) {
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(t, "name"));
        if (name && (strcmp(name, "scene_open") == 0 || strcmp(name, "project_open") == 0)) {
            const cJSON *props = cJSON_GetObjectItemCaseSensitive(
                cJSON_GetObjectItemCaseSensitive(t, "inputSchema"), "properties");
            const cJSON *o = cJSON_GetObjectItemCaseSensitive(props, "allow_outside_meshes");
            CHECK(o != NULL);
            seen += o != NULL;
        }
    }
    CHECK(seen == 2);
    cJSON_Delete(list);
    const HemOptionSet *set = hem_option_set_find("op.project.open");
    int in_set = 0;
    for (int k = 0; set && k < set->count; ++k) {
        in_set |= strcmp(set->options[k].key, "allow_outside_meshes") == 0;
    }
    CHECK(in_set);

    char text[8192], doc[1024], ref[1024], err[2048] = "";
    /* scene_open: refused by name, then allowed for this open */
    path_in(doc, sizeof doc, g_doc, "up.json");
    CHECK(!call(srv, &c, "scene_open", open_args(doc, 0), text, sizeof text));
    CHECK(strstr(text, "outside its folder") && strstr(text, "secret.stl"));
    CHECK(call(srv, &c, "scene_open", open_args(doc, 1), text, sizeof text));
    /* the next open asks again: nothing is remembered */
    CHECK(!call(srv, &c, "scene_open", open_args(doc, 0), text, sizeof text));
    /* a project naming the file by reference: project_open and scene_open refuse it */
    HemScene s;
    HemMeshGate g;
    memset(&g, 0, sizeof g);
    g.policy = HEM_MESH_ALLOW;
    CHECK(hem_scene_load_json_gated(doc, &s, &g, err, sizeof err) == 0);
    HemProject p;
    hem_project_init(&p);
    p.scene = hem_scene_to_json(&s);
    p.reference_meshes = 1;
    hem_scene_free(&s);
    path_in(ref, sizeof ref, g_doc, "ref.hem");
    CHECK(hem_project_save(ref, &p, err, sizeof err) == 0);
    hem_project_free(&p);
    CHECK(!call(srv, &c, "project_open", open_args(ref, 0), text, sizeof text));
    CHECK(strstr(text, "secret.stl") != NULL);
    CHECK(!call(srv, &c, "scene_open", open_args(ref, 0), text, sizeof text));
    CHECK(call(srv, &c, "project_open", open_args(ref, 1), text, sizeof text));
    /* embedded, the same scene opens anywhere: its copy in the mesh cache is checked */
    char emb[1024];
    path_in(emb, sizeof emb, g_dir, "embedded.hem");
    hem_project_init(&p);
    CHECK(hem_scene_load_json_gated(doc, &s, &g, err, sizeof err) == 0);
    p.scene = hem_scene_to_json(&s);
    hem_scene_free(&s);
    CHECK(hem_project_save(emb, &p, err, sizeof err) == 0);
    hem_project_free(&p);
    CHECK(call(srv, &c, "project_open", open_args(emb, 0), text, sizeof text));
    (void)remove(emb);
    (void)remove(ref);
    mcp_server_destroy(srv);
    cJSON_Delete(c.msgs);
    hem_cond_destroy(&c.cond);
    hem_mutex_destroy(&c.lock);
}

int main(int argc, char **argv) {
    if (argc > 1) {
        g_dir = argv[1];
    }
    if (argc > 2) {
        g_examples = argv[2];
    }
    /* g_dir/doc: the documents, their meshes and a subfolder; g_dir/outside: elsewhere */
    char real_dir[1024], mesh[1024], cache[1024];
    if (hem_path_resolve(g_dir, real_dir, sizeof real_dir) == 0) {
        g_dir = real_dir;
    }
    path_in(g_doc, sizeof g_doc, g_dir, "doc");
    path_in(g_out, sizeof g_out, g_dir, "outside");
    path_in(cache, sizeof cache, g_dir, "cache");
#if defined(_WIN32)
    _putenv_s("HEM_MESH_CACHE", cache);
#else
    setenv("HEM_MESH_CACHE", cache, 1);
#endif
    char sub[1200];
    (void)MKDIR(g_doc);
    (void)MKDIR(g_out);
    snprintf(sub, sizeof sub, "%s/sub", g_doc);
    (void)MKDIR(sub);
    snprintf(mesh, sizeof mesh, "%s/meshes/corner_reflector.stl", g_examples);
    path_in(g_stl, sizeof g_stl, g_dir, "source.stl");
    char a[1200], b[1200], o[1200];
    snprintf(a, sizeof a, "%s/part.stl", g_doc);
    snprintf(b, sizeof b, "%s/sub/part2.stl", g_doc);
    snprintf(o, sizeof o, "%s/secret.stl", g_out);
    CHECK(copy_file(mesh, g_stl) == 0 && copy_file(mesh, a) == 0 && copy_file(mesh, b) == 0 &&
          copy_file(mesh, o) == 0);
    RUN_TEST(test_absolute);
    RUN_TEST(test_within);
    RUN_TEST(test_dir_of);
    RUN_TEST(test_inside_and_outside);
    RUN_TEST(test_links);
    RUN_TEST(test_not_files);
#if defined(_WIN32)
    RUN_TEST(test_windows);
#endif
    RUN_TEST(test_cache);
    RUN_TEST(test_embed_only_loaded);
    RUN_TEST(test_mcp);
    return TEST_EXIT();
}
