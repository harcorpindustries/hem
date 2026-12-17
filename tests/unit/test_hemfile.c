/*
 * The .hem container (src/io/hemfile.c, docs/hem-format.md) and SHA-256 (src/io/sha256.c):
 * FIPS 180-4 test vectors; chunks of every kind round-trip bit for bit; writing replaces a file
 * only once the new one reads back; every damaged, truncated, mismatched or newer file is
 * refused with a message and never returns different data.
 *
 * usage: test_hemfile [OUTPUT_DIR]
 */
#include "hem_test.h"

#include "io/hemfile.h"
#include "io/sha256.h"

#include <cJSON.h>
#include <zstd.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *g_dir = ".";

static int digest_is(const void *data, size_t n, const char *hex) {
    unsigned char d[32];
    char h[65];
    hem_sha256(data, n, d);
    hem_sha256_hex(d, h);
    return strcmp(h, hex) == 0;
}

static void test_sha256(void) {
    /* FIPS 180-4 examples (NIST CSRC "Examples with intermediate values") */
    CHECK(digest_is("", 0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    CHECK(digest_is("abc", 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    const char *two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    CHECK(digest_is(two, strlen(two),
                    "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    /* one million 'a', fed in uneven pieces */
    static char a[1000000];
    memset(a, 'a', sizeof a);
    HemSha256 s;
    hem_sha256_init(&s);
    size_t at = 0, step = 1;
    while (at < sizeof a) {
        const size_t n = sizeof a - at < step ? sizeof a - at : step;
        hem_sha256_update(&s, a + at, n);
        at += n;
        step = step * 3 % 997 + 1;
    }
    unsigned char d[32];
    char h[65];
    hem_sha256_final(&s, d);
    hem_sha256_hex(d, h);
    CHECK(strcmp(h, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0") == 0);
    /* every length around the padding boundaries */
    for (size_t n = 50; n < 70; ++n) {
        unsigned char x[32], y[32];
        hem_sha256(a, n, x);
        hem_sha256_init(&s);
        hem_sha256_update(&s, a, n / 2);
        hem_sha256_update(&s, a + n / 2, n - n / 2);
        hem_sha256_final(&s, y);
        CHECK(memcmp(x, y, 32) == 0);
    }
    unsigned char p[32];
    CHECK(hem_sha256_parse("BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD", p) ==
          0);
    hem_sha256(a, 0, d);
    CHECK(hem_sha256_parse("xyz", p) == -1);
    CHECK(hem_sha256_parse("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015a", p) ==
          -1);
}

static void test_names_versions(void) {
    CHECK(hem_file_name_ok("scene.json"));
    CHECK(hem_file_name_ok("run/em/E"));
    CHECK(hem_file_name_ok("recording/frame-000001_x.f32"));
    CHECK(!hem_file_name_ok(""));
    CHECK(!hem_file_name_ok("/abs"));
    CHECK(!hem_file_name_ok("dir/"));
    CHECK(!hem_file_name_ok("a//b"));
    CHECK(!hem_file_name_ok("a/../b"));
    CHECK(!hem_file_name_ok("./a"));
    CHECK(!hem_file_name_ok("a b"));
    CHECK(!hem_file_name_ok("a\\b"));
    char longname[200];
    memset(longname, 'x', sizeof longname);
    longname[HEM_FILE_MAX_NAME] = '\0';
    CHECK(hem_file_name_ok(longname));
    longname[HEM_FILE_MAX_NAME] = 'x';
    longname[HEM_FILE_MAX_NAME + 1] = '\0';
    CHECK(!hem_file_name_ok(longname));
    CHECK(hem_file_version_cmp("1.0.0", "1.0.0") == 0);
    CHECK(hem_file_version_cmp("1.0.0", "1.1.0") < 0);
    CHECK(hem_file_version_cmp("1.10.0", "1.9.9") > 0);
    CHECK(hem_file_version_cmp("2.0.0", "1.99.99") > 0);
    CHECK(hem_file_version_cmp("1.0", "1.0.0") == -2);
    CHECK(hem_file_version_cmp("01.0.0", "1.0.0") == -2);
    CHECK(hem_file_version_cmp("1.0.0-rc1", "1.0.0") == -2);
    char now[32];
    hem_file_time_now(now);
    CHECK(hem_file_time_ok(now));
    CHECK(hem_file_time_ok("2026-12-16T09:30:00Z"));
    CHECK(!hem_file_time_ok("2026-13-16T09:30:00Z"));
    CHECK(!hem_file_time_ok("2026-12-16 09:30:00Z"));
    CHECK(!hem_file_time_ok("2026-12-16T09:30:00+01:00"));
}

/* a file with a JSON chunk, a binary32 field, raw bytes stored as is, an empty chunk and meta */
static float g_field[3000];

static void *make_file(size_t *size) {
    for (int i = 0; i < 3000; ++i) {
        g_field[i] = (float)sin(0.01 * i) * 1e-3f + (i % 7 == 0 ? -0.0f : 0.0f);
    }
    HemFileWriter *w = hem_file_writer_memory();
    char err[256] = "";
    CHECK(w != NULL);
    cJSON *attrs = cJSON_CreateObject();
    cJSON_AddStringToObject(attrs, "unit", "V/m");
    CHECK(hem_file_add_json(w, "scene.json", "{\"name\":\"t\",\"n\":[1,2,3]}", 1, err,
                            sizeof err) == 0);
    CHECK(hem_file_add_f32(w, "run/em/E", g_field, 3000, attrs, 1, err, sizeof err) == 0);
    const HemFileSpec raw = {
        "thumb.png", HEM_FILE_BYTES, HEM_FILE_FILTER_NONE, HEM_FILE_CODEC_NONE, 0, NULL, 0.0};
    CHECK(hem_file_add(w, &raw, "\x89PNGdata", 8, err, sizeof err) == 0);
    const HemFileSpec empty = {
        "empty", HEM_FILE_BYTES, HEM_FILE_FILTER_NONE, HEM_FILE_CODEC_ZSTD, 0, NULL, 0.0};
    CHECK(hem_file_add(w, &empty, NULL, 0, err, sizeof err) == 0);
    cJSON_Delete(attrs);
    cJSON *meta = cJSON_CreateObject();
    cJSON_AddStringToObject(meta, "state", "paused");
    void *data = NULL;
    CHECK(hem_file_writer_take(w, meta, &data, size, err, sizeof err) == 0);
    if (err[0]) {
        printf("make_file: %s\n", err);
    }
    cJSON_Delete(meta);
    return data;
}

static void check_contents(HemFile *f) {
    char err[256] = "";
    int v[3];
    hem_file_version(f, v);
    CHECK(v[0] == HEM_FILE_MAJOR && v[1] == HEM_FILE_MINOR && v[2] == HEM_FILE_PATCH);
    CHECK(strncmp(hem_file_writer_name(f), "HEM ", 4) == 0);
    CHECK(hem_file_time_ok(hem_file_created(f)) && hem_file_time_ok(hem_file_modified(f)));
    const cJSON *meta = hem_file_meta(f);
    CHECK(meta && strcmp(cJSON_GetObjectItem(meta, "state")->valuestring, "paused") == 0);
    CHECK(hem_file_chunk_count(f) == 4);
    CHECK(hem_file_find(f, "nope") == -1);
    cJSON *scene = hem_file_read_json(f, "scene.json", err, sizeof err);
    CHECK(scene && cJSON_GetArraySize(cJSON_GetObjectItem(scene, "n")) == 3);
    cJSON_Delete(scene);
    const int e = hem_file_find(f, "run/em/E");
    const HemFileChunk *c = hem_file_chunk(f, e);
    CHECK(c && c->dtype == HEM_FILE_F32 && c->filter == HEM_FILE_FILTER_SHUFFLE4 &&
          c->size == sizeof g_field && c->required && c->stored < c->size);
    CHECK(c && c->attrs && strcmp(cJSON_GetObjectItem(c->attrs, "unit")->valuestring, "V/m") == 0);
    float back[3000];
    CHECK(hem_file_read(f, e, back, sizeof back, err, sizeof err) == 0);
    CHECK(memcmp(back, g_field, sizeof back) == 0); /* bit for bit, signed zeros too */
    CHECK(hem_file_read(f, e, back, sizeof back - 4, err, sizeof err) == -1);
    size_t n = 0;
    char *png =
        (char *)hem_file_read_alloc(f, hem_file_find(f, "thumb.png"), 100, &n, err, sizeof err);
    CHECK(png && n == 8 && memcmp(png, "\x89PNGdata", 8) == 0);
    free(png);
    CHECK(hem_file_read_alloc(f, e, 100, &n, err, sizeof err) == NULL); /* over the limit */
    CHECK(strstr(err, "larger than") != NULL);
    void *z = hem_file_read_alloc(f, hem_file_find(f, "empty"), 100, &n, err, sizeof err);
    CHECK(z && n == 0);
    free(z);
    CHECK(hem_file_verify(f, err, sizeof err) == 0);
}

static void test_roundtrip_memory(void) {
    size_t size = 0;
    void *data = make_file(&size);
    char err[256] = "";
    HemFile *f = hem_file_open_memory(data, size, err, sizeof err);
    CHECK(f != NULL);
    if (f) {
        check_contents(f);
    }
    hem_file_close(f);
    free(data);
}

static void path_in(char *out, size_t n, const char *name) {
    snprintf(out, n, "%s/%s", g_dir, name);
}

static int file_exists(const char *p) {
    FILE *fp = fopen(p, "rb");
    if (fp) {
        (void)fclose(fp);
    }
    return fp != NULL;
}

static void test_roundtrip_file(void) {
    char path[1024], part[1100], err[256] = "";
    path_in(path, sizeof path, "test_hemfile.hem");
    snprintf(part, sizeof part, "%s.part", path);
    (void)remove(path);
    size_t size = 0;
    void *data = make_file(&size);
    HemFile *src = hem_file_open_memory(data, size, err, sizeof err);
    /* copy the memory file's chunks into a file through the writer */
    HemFileWriter *w = hem_file_writer_create(path, err, sizeof err);
    CHECK(w != NULL);
    for (int i = 0; w && src && i < hem_file_chunk_count(src); ++i) {
        const HemFileChunk *c = hem_file_chunk(src, i);
        size_t n = 0;
        void *p = hem_file_read_alloc(src, i, 1u << 20, &n, err, sizeof err);
        const HemFileSpec s = {c->name,     c->dtype, c->filter,     c->codec,
                               c->required, c->attrs, c->error_bound};
        CHECK(hem_file_add(w, &s, p, n, err, sizeof err) == 0);
        free(p);
    }
    CHECK(file_exists(part) && !file_exists(path)); /* nothing at the target until finished */
    CHECK(hem_file_writer_finish(w, hem_file_meta(src), err, sizeof err) == 0);
    CHECK(file_exists(path) && !file_exists(part));
    HemFile *f = hem_file_open(path, err, sizeof err);
    CHECK(f != NULL);
    if (f) {
        check_contents(f);
        CHECK(hem_file_size(f) > 0);
    }
    hem_file_close(f);
    /* an abandoned write leaves the old file as it was */
    w = hem_file_writer_create(path, err, sizeof err);
    CHECK(hem_file_add_json(w, "scene.json", "{}", 1, err, sizeof err) == 0);
    hem_file_writer_abort(w);
    CHECK(!file_exists(part));
    f = hem_file_open(path, err, sizeof err);
    CHECK(f && hem_file_chunk_count(f) == 4);
    hem_file_close(f);
    /* a failed write (a bad chunk) leaves it too */
    w = hem_file_writer_create(path, err, sizeof err);
    const float nan_value[2] = {1.0f, NAN};
    CHECK(hem_file_add_f32(w, "bad", nan_value, 2, NULL, 0, err, sizeof err) == -1);
    CHECK(strstr(err, "not finite") != NULL);
    CHECK(hem_file_add_json(w, "scene.json", "{}", 1, err, sizeof err) == -1); /* refused now */
    CHECK(hem_file_writer_finish(w, NULL, err, sizeof err) == -1);
    CHECK(!file_exists(part));
    f = hem_file_open(path, err, sizeof err);
    CHECK(f && hem_file_chunk_count(f) == 4);
    hem_file_close(f);
    /* replacing keeps the created time when asked */
    w = hem_file_writer_create(path, err, sizeof err);
    hem_file_writer_created(w, "2020-01-02T03:04:05Z");
    CHECK(hem_file_add_json(w, "scene.json", "[]", 1, err, sizeof err) == 0);
    CHECK(hem_file_writer_finish(w, NULL, err, sizeof err) == 0);
    f = hem_file_open(path, err, sizeof err);
    CHECK(f && strcmp(hem_file_created(f), "2020-01-02T03:04:05Z") == 0);
    CHECK(f && hem_file_chunk_count(f) == 1 && cJSON_GetArraySize(hem_file_meta(f)) == 0);
    hem_file_close(f);
    /* no folder to write into */
    char nodir[1100];
    snprintf(nodir, sizeof nodir, "%s/no-such-folder/x.hem", g_dir);
    CHECK(hem_file_writer_create(nodir, err, sizeof err) == NULL);
    CHECK(hem_file_open(nodir, err, sizeof err) == NULL);
    hem_file_close(src);
    free(data);
    (void)remove(path);
}

static void test_writer_refusals(void) {
    char err[256] = "";
    HemFileWriter *w = hem_file_writer_memory();
    CHECK(hem_file_add_json(w, "a", "{}", 0, err, sizeof err) == 0);
    CHECK(hem_file_add_json(w, "a", "{}", 0, err, sizeof err) == -1); /* twice */
    CHECK(strstr(err, "two chunks") != NULL);
    hem_file_writer_abort(w);
    w = hem_file_writer_memory();
    CHECK(hem_file_add_json(w, "../a", "{}", 0, err, sizeof err) == -1);
    hem_file_writer_abort(w);
    w = hem_file_writer_memory();
    CHECK(hem_file_add_json(w, "a", "{not json", 0, err, sizeof err) == -1);
    hem_file_writer_abort(w);
    w = hem_file_writer_memory();
    const HemFileSpec odd = {
        "odd", HEM_FILE_BYTES, HEM_FILE_FILTER_SHUFFLE4, HEM_FILE_CODEC_ZSTD, 0, NULL, 0.0};
    CHECK(hem_file_add(w, &odd, "abc", 3, err, sizeof err) == -1);
    hem_file_writer_abort(w);
    const float inf_value = INFINITY;
    w = hem_file_writer_memory();
    CHECK(hem_file_add_f32(w, "x", &inf_value, 1, NULL, 0, err, sizeof err) == -1);
    hem_file_writer_abort(w);
    /* many chunks: names stay unique and findable */
    w = hem_file_writer_memory();
    for (int i = 0; i < 2000; ++i) {
        char name[32];
        snprintf(name, sizeof name, "frames/%05d", i);
        const float v = (float)i;
        CHECK(hem_file_add_f32(w, name, &v, 1, NULL, 0, err, sizeof err) == 0);
    }
    void *data = NULL;
    size_t size = 0;
    CHECK(hem_file_writer_take(w, NULL, &data, &size, err, sizeof err) == 0);
    HemFile *f = hem_file_open_memory(data, size, err, sizeof err);
    CHECK(f && hem_file_chunk_count(f) == 2000);
    float v = 0.0f;
    CHECK(hem_file_read(f, hem_file_find(f, "frames/01234"), &v, 4, err, sizeof err) == 0 &&
          v == 1234.0f);
    hem_file_close(f);
    free(data);
}

/* A file around a manifest given as text: header, one chunk of 8 bytes stored as is, the
 * manifest, the trailer (with the manifest's real digest). */
static unsigned char *craft(const char *manifest, unsigned major, size_t *size) {
    const size_t mn = strlen(manifest);
    const size_t bound = ZSTD_compressBound(mn);
    unsigned char *b = (unsigned char *)calloc(16 + 8 + bound + 64, 1);
    static const unsigned char sig[8] = {0x89u, 'H', 'E', 'M', 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    memcpy(b, sig, 8);
    b[8] = (unsigned char)major;
    memcpy(b + 16, "ABCDEFGH", 8);
    const size_t z = ZSTD_compress(b + 24, bound, manifest, mn, 3);
    unsigned char *t = b + 24 + z;
    for (int i = 0; i < 8; ++i) {
        t[i] = (unsigned char)((uint64_t)24 >> (8 * i));
        t[8 + i] = (unsigned char)((uint64_t)z >> (8 * i));
        t[16 + i] = (unsigned char)((uint64_t)mn >> (8 * i));
    }
    hem_sha256(manifest, mn, t + 24);
    memcpy(t + 56, "HEM-END\x1a", 8);
    *size = 24 + z + 64;
    return b;
}

/* the digest of "ABCDEFGH" */
#define ABC_SHA "9ac2197d9258257b1ae8463e4214e4cd0a578bc1517f2415928b91be4283fc48"

static char *manifest_with(const char *version, const char *req, const char *chunks) {
    static char m[4096];
    snprintf(m, sizeof m,
             "{\"media_type\":\"application/vnd.harcorp.hem\",\"version\":\"%s\",\"requires\":"
             "\"%s\",\"writer\":\"HEM 9.9.9\",\"created\":\"2026-01-01T00:00:00Z\","
             "\"modified\":\"2026-01-01T00:00:00Z\",\"chunks\":[%s]}",
             version, req, chunks);
    return m;
}

static int opens(const char *manifest, unsigned major, char *err, size_t en) {
    size_t n = 0;
    unsigned char *b = craft(manifest, major, &n);
    HemFile *f = hem_file_open_memory(b, n, err, en);
    int ok = f != NULL;
    if (f && hem_file_verify(f, err, en) != 0) {
        ok = 0;
    }
    hem_file_close(f);
    free(b);
    return ok;
}

#define RAW_CHUNK(name, extra)                                                                     \
    "{\"name\":\"" name "\",\"dtype\":\"bytes\",\"filter\":\"none\",\"codec\":\"none\","           \
    "\"offset\":16,\"stored\":8,\"size\":8,\"sha256\":\"" ABC_SHA "\"" extra "}"

static void test_versions_and_manifest(void) {
    char err[512] = "";
    CHECK(digest_is("ABCDEFGH", 8, ABC_SHA));
    CHECK(opens(manifest_with("1.0.0", "1.0.0", RAW_CHUNK("a", "")), 1, err, sizeof err));
    /* a newer minor version opens (it only adds); a chunk this HEM cannot decode is skipped
     * unless it is required */
    CHECK(opens(manifest_with("1.4.0", "1.0.0",
                              "{\"name\":\"new\",\"dtype\":\"f64\",\"filter\":\"none\","
                              "\"codec\":\"brotli\",\"offset\":16,\"stored\":8,\"size\":8,"
                              "\"sha256\":\"" ABC_SHA "\"}"),
                1, err, sizeof err) == 0); /* header says 1.0.0 */
    {
        size_t n = 0;
        unsigned char *b =
            craft(manifest_with("1.4.0", "1.0.0",
                                "{\"name\":\"new\",\"dtype\":\"f64\",\"filter\":\"none\","
                                "\"codec\":\"brotli\",\"offset\":16,\"stored\":8,\"size\":8,"
                                "\"sha256\":\"" ABC_SHA "\"}"),
                  1, &n);
        b[10] = 4; /* minor 4 */
        HemFile *f = hem_file_open_memory(b, n, err, sizeof err);
        CHECK(f && hem_file_chunk_count(f) == 1 && !hem_file_chunk(f, 0)->usable);
        CHECK(f && hem_file_verify(f, err, sizeof err) == 0);
        char buf[8];
        CHECK(f && hem_file_read(f, 0, buf, 8, err, sizeof err) == -1);
        hem_file_close(f);
        free(b);
    }
    /* a file that needs a newer reader says which */
    CHECK(!opens(manifest_with("1.0.0", "1.2.0", RAW_CHUNK("a", "")), 1, err, sizeof err));
    CHECK(strstr(err, "needs a newer HEM") && strstr(err, "1.2.0") && strstr(err, "HEM 9.9.9"));
    CHECK(!opens(manifest_with("2.0.0", "2.0.0", RAW_CHUNK("a", "")), 2, err, sizeof err));
    CHECK(strstr(err, "newer HEM") && strstr(err, "2.0.0"));
    CHECK(!opens(manifest_with("1.0.0", "1.0.0",
                               RAW_CHUNK("a", ",\"required\":true") "," RAW_CHUNK("a", "")),
                 1, err, sizeof err));
    /* refusals of the manifest */
    const char *bad[] = {
        RAW_CHUNK("a/../b", ""),
        RAW_CHUNK("a", ",\"required\":1"),
        RAW_CHUNK("a", ",\"attrs\":[]"),
        "{\"name\":\"a\",\"dtype\":\"bytes\",\"filter\":\"none\",\"codec\":\"none\","
        "\"offset\":16,\"stored\":8,\"size\":9,\"sha256\":\"" ABC_SHA "\"}",
        "{\"name\":\"a\",\"dtype\":\"bytes\",\"filter\":\"none\",\"codec\":\"none\","
        "\"offset\":15,\"stored\":8,\"size\":8,\"sha256\":\"" ABC_SHA "\"}",
        "{\"name\":\"a\",\"dtype\":\"bytes\",\"filter\":\"none\",\"codec\":\"none\","
        "\"offset\":16,\"stored\":9,\"size\":9,\"sha256\":\"" ABC_SHA "\"}",
        "{\"name\":\"a\",\"dtype\":\"bytes\",\"filter\":\"none\",\"codec\":\"none\","
        "\"offset\":16.5,\"stored\":8,\"size\":8,\"sha256\":\"" ABC_SHA "\"}",
        "{\"name\":\"a\",\"dtype\":\"bytes\",\"filter\":\"none\",\"codec\":\"none\","
        "\"offset\":-16,\"stored\":8,\"size\":8,\"sha256\":\"" ABC_SHA "\"}",
        "{\"name\":\"a\",\"dtype\":\"bytes\",\"filter\":\"none\",\"codec\":\"none\","
        "\"offset\":16,\"stored\":8,\"size\":8,\"sha256\":\"00\"}",
        "{\"name\":\"a\",\"dtype\":\"f32\",\"filter\":\"shuffle4\",\"codec\":\"none\","
        "\"offset\":16,\"stored\":8,\"size\":8,\"sha256\":\"" ABC_SHA "\"}",
        "{\"name\":\"a\",\"dtype\":\"bytes\",\"filter\":\"none\",\"codec\":\"none\","
        "\"offset\":16,\"stored\":8,\"size\":8,\"sha256\":\"" ABC_SHA "\"},"
        "{\"name\":\"b\",\"dtype\":\"bytes\",\"filter\":\"none\",\"codec\":\"none\","
        "\"offset\":20,\"stored\":4,\"size\":4,\"sha256\":\"" ABC_SHA "\"}",
        "{\"name\":\"a\",\"dtype\":\"x\",\"filter\":\"none\",\"codec\":\"none\","
        "\"offset\":16,\"stored\":8,\"size\":8,\"required\":true,\"sha256\":\"" ABC_SHA "\"}",
        "7",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        err[0] = '\0';
        const int ok = opens(manifest_with("1.0.0", "1.0.0", bad[i]), 1, err, sizeof err);
        CHECK(!ok && err[0]);
        if (ok) {
            printf("accepted bad manifest %zu\n", i);
        }
    }
    const char *bad_top[] = {
        "[]",
        "{\"media_type\":\"application/json\"}",
        "{\"media_type\":\"application/vnd.harcorp.hem\",\"version\":\"1.0.0\",\"requires\":"
        "\"1.0.0\",\"created\":\"yesterday\",\"modified\":\"2026-01-01T00:00:00Z\",\"chunks\":[]}",
        "{\"media_type\":\"application/vnd.harcorp.hem\",\"version\":\"1.0.1\",\"requires\":"
        "\"1.0.0\",\"created\":\"2026-01-01T00:00:00Z\",\"modified\":\"2026-01-01T00:00:00Z\","
        "\"chunks\":[]}",
        "{\"media_type\":\"application/vnd.harcorp.hem\",\"version\":\"1.0.0\",\"requires\":"
        "\"one\",\"created\":\"2026-01-01T00:00:00Z\",\"modified\":\"2026-01-01T00:00:00Z\","
        "\"chunks\":[]}",
        "{\"media_type\":\"application/vnd.harcorp.hem\",\"version\":\"1.0.0\",\"requires\":"
        "\"1.0.0\",\"created\":\"2026-01-01T00:00:00Z\",\"modified\":\"2026-01-01T00:00:00Z\","
        "\"chunks\":{}}",
        "{\"media_type\":\"application/vnd.harcorp.hem\",\"version\":\"1.0.0\",\"requires\":"
        "\"1.0.0\",\"created\":\"2026-01-01T00:00:00Z\",\"modified\":\"2026-01-01T00:00:00Z\","
        "\"chunks\":[],\"meta\":3}",
        "{not json",
    };
    for (size_t i = 0; i < sizeof bad_top / sizeof bad_top[0]; ++i) {
        err[0] = '\0';
        CHECK(!opens(bad_top[i], 1, err, sizeof err) && err[0]);
    }
}

/* Every single-byte change and every truncation of a real file is refused, or (where a byte
 * does not change the meaning, such as a Zstandard window size) reads back the same data. */
static void test_damage(void) {
    size_t size = 0;
    unsigned char *good = (unsigned char *)make_file(&size);
    unsigned char *b = (unsigned char *)malloc(size);
    char err[256];
    long refused = 0, same = 0;
    for (size_t i = 0; i < size; ++i) {
        memcpy(b, good, size);
        b[i] ^= (unsigned char)(1u << (i % 8));
        HemFile *f = hem_file_open_memory(b, size, err, sizeof err);
        if (!f || hem_file_verify(f, err, sizeof err) != 0) {
            ++refused;
        } else {
            float back[3000];
            const int e = hem_file_find(f, "run/em/E");
            CHECK(e >= 0 && hem_file_read(f, e, back, sizeof back, err, sizeof err) == 0 &&
                  memcmp(back, g_field, sizeof back) == 0);
            ++same;
        }
        hem_file_close(f);
    }
    printf("  %ld of %zu one-byte changes refused, %ld harmless\n", refused, size, same);
    CHECK(refused > (long)size * 9 / 10);
    for (size_t n = 0; n < size; ++n) {
        HemFile *f = hem_file_open_memory(good, n, err, sizeof err);
        CHECK(f == NULL);
        hem_file_close(f);
    }
    /* a binary32 chunk with a NaN slipped in (digest made to match) is refused as non-finite */
    {
        float v[4] = {1.0f, 2.0f, 3.0f, 4.0f};
        HemFileWriter *w = hem_file_writer_memory();
        const HemFileSpec s = {"x",  HEM_FILE_F32, HEM_FILE_FILTER_NONE, HEM_FILE_CODEC_NONE, 1,
                               NULL, 0.0};
        CHECK(hem_file_add(w, &s, v, sizeof v, err, sizeof err) == 0);
        void *data = NULL;
        size_t n = 0;
        CHECK(hem_file_writer_take(w, NULL, &data, &n, err, sizeof err) == 0);
        HemFile *f = hem_file_open_memory(data, n, err, sizeof err);
        const HemFileChunk *c = hem_file_chunk(f, 0);
        CHECK(c != NULL);
        if (c) {
            unsigned char *p = (unsigned char *)data + c->offset;
            const uint32_t qnan = 0x7FC00000u;
            for (int k = 0; k < 4; ++k) {
                p[4 + k] = (unsigned char)(qnan >> (8 * k));
            }
            unsigned char d[32];
            hem_sha256(p, 16, d);
            memcpy((unsigned char *)c->sha256, d, 32); /* as if the manifest said so */
            float back[4];
            CHECK(hem_file_read(f, 0, back, sizeof back, err, sizeof err) == -1);
            CHECK(strstr(err, "not finite") != NULL);
        }
        hem_file_close(f);
        free(data);
    }
    free(b);
    free(good);
}

/* Recordings may keep binary32 within an absolute bound (filter quant): every value comes back
 * within the bound, the bound is in the entry, and a bound too small for the values, or a
 * quantised chunk without one, is refused. */
static void test_bounded(void) {
    enum { N = 5000 };
    static float v[N];
    for (int i = 0; i < N; ++i) {
        v[i] = (float)(sin(0.003 * i) * 37.5 + 1e-4 * (i % 13));
    }
    char err[256] = "";
    HemFileWriter *w = hem_file_writer_memory();
    const double bound = 1e-3;
    CHECK(hem_file_add_f32_bounded(w, "rec/e", v, N, bound, NULL, 0, err, sizeof err) == 0);
    CHECK(hem_file_add_f32_bounded(w, "rec/exact", v, N, 0.0, NULL, 0, err, sizeof err) == 0);
    void *data = NULL;
    size_t size = 0;
    CHECK(hem_file_writer_take(w, NULL, &data, &size, err, sizeof err) == 0);
    HemFile *f = hem_file_open_memory(data, size, err, sizeof err);
    const HemFileChunk *c = hem_file_chunk(f, hem_file_find(f, "rec/e"));
    CHECK(c && c->filter == HEM_FILE_FILTER_QUANT && c->error_bound == bound);
    CHECK(c && c->attrs && cJSON_GetObjectItem(c->attrs, "error_bound")->valuedouble == bound);
    static float back[N];
    CHECK(f &&
          hem_file_read(f, hem_file_find(f, "rec/e"), back, sizeof back, err, sizeof err) == 0);
    double worst = 0.0;
    for (int i = 0; i < N; ++i) {
        const double d = fabs((double)back[i] - (double)v[i]);
        /* within the bound, give or take the binary32 rounding of the value read back */
        worst = d > worst ? d : worst;
        CHECK(d <= bound + 4e-7 * fabs((double)v[i]) + 1e-12);
    }
    printf("  bounded: worst error %.3g for a bound of %.3g; %llu bytes stored against %llu "
           "exact\n",
           worst, bound, (unsigned long long)c->stored,
           (unsigned long long)hem_file_chunk(f, hem_file_find(f, "rec/exact"))->stored);
    CHECK(f &&
          hem_file_read(f, hem_file_find(f, "rec/exact"), back, sizeof back, err, sizeof err) ==
              0 &&
          memcmp(back, v, sizeof back) == 0);
    hem_file_close(f);
    free(data);
    /* a bound too small for the values */
    w = hem_file_writer_memory();
    const float big = 1e30f;
    CHECK(hem_file_add_f32_bounded(w, "x", &big, 1, 1e-12, NULL, 0, err, sizeof err) == -1);
    CHECK(strstr(err, "too small") != NULL);
    hem_file_writer_abort(w);
    /* a quantised chunk without a bound */
    char e2[512];
    CHECK(!opens(manifest_with("1.0.0", "1.0.0",
                               "{\"name\":\"q\",\"dtype\":\"f32\",\"filter\":\"quant\","
                               "\"codec\":\"none\",\"offset\":16,\"stored\":8,\"size\":8,"
                               "\"sha256\":\"" ABC_SHA "\"}"),
                 1, e2, sizeof e2));
    CHECK(strstr(e2, "error_bound") != NULL);
}

int main(int argc, char **argv) {
    if (argc > 1) {
        g_dir = argv[1];
    }
    RUN_TEST(test_sha256);
    RUN_TEST(test_names_versions);
    RUN_TEST(test_roundtrip_memory);
    RUN_TEST(test_roundtrip_file);
    RUN_TEST(test_writer_refusals);
    RUN_TEST(test_versions_and_manifest);
    RUN_TEST(test_damage);
    RUN_TEST(test_bounded);
    return TEST_EXIT();
}
