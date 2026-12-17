/*
 * The .hem container (hemfile.h, docs/hem-format.md).
 *
 * Layout (integers little-endian):
 *   header   16 bytes   signature 89 48 45 4D 0D 0A 1A 0A, u16 major, u16 minor, u16 patch,
 *                       u16 flags (0)
 *   chunks              each a Zstandard frame (or the bytes as they are), back to back
 *   manifest            JSON, one Zstandard frame
 *   trailer  64 bytes   u64 manifest offset, u64 manifest bytes in the file, u64 manifest
 *                       bytes decoded, SHA-256 of the decoded manifest (32 bytes), signature
 *                       "HEM-END" 1A
 */
#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* fseeko, ftello, fsync, fileno, gmtime_r */
#endif

#include "io/hemfile.h"

#include "hem/version.h"
#include "io/sha256.h"

#include <cJSON.h>
#include <zstd.h>

#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/types.h>
#include <unistd.h>
#endif

static const unsigned char k_sig[8] = {0x89u, 'H', 'E', 'M', 0x0Du, 0x0Au, 0x1Au, 0x0Au};
static const unsigned char k_end[8] = {'H', 'E', 'M', '-', 'E', 'N', 'D', 0x1Au};

#define IO_BLOCK ((size_t)1 << 20) /* bytes read or written at a time */
#define MAX_SAFE ((double)((uint64_t)1 << 53))

/* ------------------------------------------------------------------ small helpers */

static void say(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

static int host_le(void) {
    const uint32_t one = 1u;
    unsigned char b;
    memcpy(&b, &one, 1);
    return b == 1u;
}

static void swap4(unsigned char *p, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        unsigned char *q = p + 4 * i;
        unsigned char t = q[0];
        q[0] = q[3];
        q[3] = t;
        t = q[1];
        q[1] = q[2];
        q[2] = t;
    }
}

static void put16(unsigned char *p, unsigned v) {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

static unsigned get16(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static void put64(unsigned char *p, uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        p[i] = (unsigned char)(v >> (8 * i));
    }
}

static uint64_t get64(const unsigned char *p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) {
        v = (v << 8) | p[i];
    }
    return v;
}

/* every 32-bit word of `p` (little-endian binary32) is finite */
static int f32_finite_le(const unsigned char *p, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        const uint32_t e = ((uint32_t)p[4 * i + 3] << 1 | (uint32_t)p[4 * i + 2] >> 7) & 0xFFu;
        if (e == 0xFFu) {
            return 0;
        }
    }
    return 1;
}

static void shuffle4(const unsigned char *in, unsigned char *out, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        out[i] = in[4 * i];
        out[count + i] = in[4 * i + 1];
        out[2 * count + i] = in[4 * i + 2];
        out[3 * count + i] = in[4 * i + 3];
    }
}

static void unshuffle4(const unsigned char *in, unsigned char *out, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        out[4 * i] = in[i];
        out[4 * i + 1] = in[count + i];
        out[4 * i + 2] = in[2 * count + i];
        out[4 * i + 3] = in[3 * count + i];
    }
}

static int seek64(FILE *fp, uint64_t off) {
    if (off > (uint64_t)INT64_MAX) {
        return -1;
    }
#ifdef _WIN32
    return _fseeki64(fp, (__int64)off, SEEK_SET);
#else
    return fseeko(fp, (off_t)off, SEEK_SET);
#endif
}

static int file_length(FILE *fp, uint64_t *out) {
#ifdef _WIN32
    if (_fseeki64(fp, 0, SEEK_END) != 0) {
        return -1;
    }
    const __int64 n = _ftelli64(fp);
#else
    if (fseeko(fp, 0, SEEK_END) != 0) {
        return -1;
    }
    const off_t n = ftello(fp);
#endif
    if (n < 0) {
        return -1;
    }
    *out = (uint64_t)n;
    return 0;
}

/* ------------------------------------------------------------------ names, versions, times */

static const char *const k_dtype[] = {"bytes", "json", "f32"};
static const char *const k_filter[] = {"none", "shuffle4", "quant"};
static const char *const k_codec[] = {"zstd", "none"};

const char *hem_file_dtype_name(HemFileDtype d) {
    return (int)d >= 0 && (int)d < 3 ? k_dtype[d] : NULL;
}

const char *hem_file_filter_name(HemFileFilter f) {
    return (int)f >= 0 && (int)f < 3 ? k_filter[f] : NULL;
}

/* Bounds a quantised chunk may have: positive, finite, and not so small that a whole number
 * of steps could not be told apart in binary64. */
#define QUANT_MIN 1e-30
#define QUANT_MAX 1e30

/* value of step q at bound e: what the writer hashes and the reader returns */
static float dequant(int32_t q, double bound) {
    return (float)((double)q * (2.0 * bound));
}

const char *hem_file_codec_name(HemFileCodec c) {
    return (int)c >= 0 && (int)c < 2 ? k_codec[c] : NULL;
}

static int lookup(const char *s, const char *const *names, int n) {
    for (int i = 0; i < n; ++i) {
        if (strcmp(s, names[i]) == 0) {
            return i;
        }
    }
    return n;
}

int hem_file_name_ok(const char *name) {
    if (!name) {
        return 0;
    }
    const size_t n = strlen(name);
    if (n == 0 || n > HEM_FILE_MAX_NAME || name[0] == '/' || name[n - 1] == '/') {
        return 0;
    }
    size_t seg = 0; /* start of the current path segment */
    for (size_t i = 0; i <= n; ++i) {
        const char c = name[i];
        if (c == '/' || c == '\0') {
            const size_t len = i - seg;
            if (len == 0 || (len == 1 && name[seg] == '.') ||
                (len == 2 && name[seg] == '.' && name[seg + 1] == '.')) {
                return 0;
            }
            seg = i + 1;
            continue;
        }
        const int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                       c == '.' || c == '_' || c == '-';
        if (!ok) {
            return 0;
        }
    }
    return 1;
}

/* "a.b.c" with each part 0..65535, no leading zeros: 0 and the parts, else -1 */
static int parse_version(const char *s, int v[3]) {
    if (!s) {
        return -1;
    }
    const char *p = s;
    for (int k = 0; k < 3; ++k) {
        if (*p < '0' || *p > '9' || (*p == '0' && p[1] >= '0' && p[1] <= '9')) {
            return -1;
        }
        long x = 0;
        while (*p >= '0' && *p <= '9') {
            x = x * 10 + (*p - '0');
            if (x > 65535) {
                return -1;
            }
            ++p;
        }
        v[k] = (int)x;
        if (k < 2) {
            if (*p != '.') {
                return -1;
            }
            ++p;
        }
    }
    return *p == '\0' ? 0 : -1;
}

int hem_file_version_cmp(const char *a, const char *b) {
    int x[3], y[3];
    if (parse_version(a, x) != 0 || parse_version(b, y) != 0) {
        return -2;
    }
    for (int k = 0; k < 3; ++k) {
        if (x[k] != y[k]) {
            return x[k] < y[k] ? -1 : 1;
        }
    }
    return 0;
}

void hem_file_time_now(char out[32]) {
    const time_t t = time(NULL);
    struct tm tm;
    memset(&tm, 0, sizeof tm);
#ifdef _WIN32
    if (gmtime_s(&tm, &t) != 0) {
        memset(&tm, 0, sizeof tm);
    }
#else
    if (!gmtime_r(&t, &tm)) {
        memset(&tm, 0, sizeof tm);
    }
#endif
    /* every field held to its digits, so the text is always 20 characters */
    const unsigned year = (unsigned)(tm.tm_year + 1900) % 10000u;
    const unsigned mon = (unsigned)(tm.tm_mon + 1) % 100u, day = (unsigned)tm.tm_mday % 100u;
    const unsigned hour = (unsigned)tm.tm_hour % 100u, min = (unsigned)tm.tm_min % 100u;
    const unsigned sec = (unsigned)tm.tm_sec % 100u;
    char buf[64];
    (void)snprintf(buf, sizeof buf, "%04u-%02u-%02uT%02u:%02u:%02uZ", year, mon, day, hour, min,
                   sec);
    memcpy(out, buf, 21);
}

int hem_file_time_ok(const char *s) {
    /* YYYY-MM-DDTHH:MM:SSZ */
    static const char k_shape[] = "dddd-dd-ddTdd:dd:ddZ";
    if (!s || strlen(s) != sizeof k_shape - 1) {
        return 0;
    }
    for (size_t i = 0; i < sizeof k_shape - 1; ++i) {
        if (k_shape[i] == 'd' ? (s[i] < '0' || s[i] > '9') : s[i] != k_shape[i]) {
            return 0;
        }
    }
    const int mon = (s[5] - '0') * 10 + (s[6] - '0'), day = (s[8] - '0') * 10 + (s[9] - '0'),
              hour = (s[11] - '0') * 10 + (s[12] - '0'), min = (s[14] - '0') * 10 + (s[15] - '0'),
              sec = (s[17] - '0') * 10 + (s[18] - '0');
    return mon >= 1 && mon <= 12 && day >= 1 && day <= 31 && hour <= 23 && min <= 59 && sec <= 60;
}

/* ------------------------------------------------------------------ reading */

struct HemFile {
    FILE *fp;
    const unsigned char *mem;
    uint64_t size;
    int version[3];
    char writer[96];
    char created[32], modified[32];
    cJSON *manifest;
    cJSON *empty_meta;
    const cJSON *meta;
    HemFileChunk *chunk;
    int *by_name; /* chunk indices sorted by name */
    int n;
    ZSTD_DCtx *dctx;
    unsigned char *io; /* IO_BLOCK bytes, made on first use */
};

static int src_read(HemFile *f, uint64_t off, void *dst, size_t n) {
    if (off > f->size || (uint64_t)n > f->size - off) {
        return -1;
    }
    if (f->mem) {
        memcpy(dst, f->mem + off, n);
        return 0;
    }
    if (seek64(f->fp, off) != 0) {
        return -1;
    }
    return fread(dst, 1, n, f->fp) == n ? 0 : -1;
}

void hem_file_close(HemFile *f) {
    if (!f) {
        return;
    }
    if (f->fp) {
        (void)fclose(f->fp); /* read only */
    }
    cJSON_Delete(f->manifest);
    cJSON_Delete(f->empty_meta);
    free(f->chunk);
    free(f->by_name);
    ZSTD_freeDCtx(f->dctx);
    free(f->io);
    free(f);
}

/* Sort chunk indices by name: a simple merge sort with the file as context (thread-safe,
 * unlike qsort with a global). */
static void sort_names(const HemFile *f, int *idx, int *tmp, int n) {
    if (n < 2) {
        return;
    }
    const int h = n / 2;
    sort_names(f, idx, tmp, h);
    sort_names(f, idx + h, tmp, n - h);
    int a = 0, b = h, k = 0;
    while (a < h && b < n) {
        tmp[k++] = strcmp(f->chunk[idx[a]].name, f->chunk[idx[b]].name) <= 0 ? idx[a++] : idx[b++];
    }
    while (a < h) {
        tmp[k++] = idx[a++];
    }
    while (b < n) {
        tmp[k++] = idx[b++];
    }
    memcpy(idx, tmp, (size_t)n * sizeof *idx);
}

static void sort_offsets(const HemFile *f, int *idx, int *tmp, int n) {
    if (n < 2) {
        return;
    }
    const int h = n / 2;
    sort_offsets(f, idx, tmp, h);
    sort_offsets(f, idx + h, tmp, n - h);
    int a = 0, b = h, k = 0;
    while (a < h && b < n) {
        tmp[k++] = f->chunk[idx[a]].offset <= f->chunk[idx[b]].offset ? idx[a++] : idx[b++];
    }
    while (a < h) {
        tmp[k++] = idx[a++];
    }
    while (b < n) {
        tmp[k++] = idx[b++];
    }
    memcpy(idx, tmp, (size_t)n * sizeof *idx);
}

/* a non-negative integer of JSON (exactly representable): 0, else -1 */
static int json_u64(const cJSON *o, const char *key, uint64_t *out) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!cJSON_IsNumber(v)) {
        return -1;
    }
    const double d = v->valuedouble;
    if (!(d >= 0.0) || d > MAX_SAFE || d != (double)(uint64_t)d) {
        return -1;
    }
    *out = (uint64_t)d;
    return 0;
}

static const char *json_str(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

static int parse_chunk(HemFile *f, const cJSON *e, int i, uint64_t limit, char *err, size_t en) {
    HemFileChunk *c = &f->chunk[i];
    if (!cJSON_IsObject(e)) {
        say(err, en, "manifest: chunk %d is not an object", i);
        return -1;
    }
    const char *name = json_str(e, "name");
    if (!hem_file_name_ok(name)) {
        say(err, en, "manifest: chunk %d has no valid name", i);
        return -1;
    }
    memcpy(c->name, name, strlen(name) + 1);
    const char *dt = json_str(e, "dtype"), *fl = json_str(e, "filter"), *cd = json_str(e, "codec");
    const char *sha = json_str(e, "sha256");
    if (!dt || !fl || !cd || !sha) {
        say(err, en, "manifest: chunk '%s' lacks dtype, filter, codec or sha256", name);
        return -1;
    }
    c->dtype = (HemFileDtype)lookup(dt, k_dtype, 3);
    c->filter = (HemFileFilter)lookup(fl, k_filter, 3);
    c->codec = (HemFileCodec)lookup(cd, k_codec, 2);
    if (json_u64(e, "offset", &c->offset) != 0 || json_u64(e, "stored", &c->stored) != 0 ||
        json_u64(e, "size", &c->size) != 0) {
        say(err, en, "manifest: chunk '%s' has a bad offset, stored or size", name);
        return -1;
    }
    if (hem_sha256_parse(sha, c->sha256) != 0) {
        say(err, en, "manifest: chunk '%s' has a bad sha256", name);
        return -1;
    }
    const cJSON *req = cJSON_GetObjectItemCaseSensitive(e, "required");
    if (req && !cJSON_IsBool(req)) {
        say(err, en, "manifest: chunk '%s': 'required' is not true or false", name);
        return -1;
    }
    c->required = cJSON_IsTrue(req);
    const cJSON *attrs = cJSON_GetObjectItemCaseSensitive(e, "attrs");
    if (attrs && !cJSON_IsObject(attrs)) {
        say(err, en, "manifest: chunk '%s': 'attrs' is not an object", name);
        return -1;
    }
    c->attrs = attrs;
    c->usable = c->dtype != HEM_FILE_DTYPE_UNKNOWN && c->filter != HEM_FILE_FILTER_UNKNOWN &&
                c->codec != HEM_FILE_CODEC_UNKNOWN;
    if (!c->usable && c->required) {
        say(err, en,
            "chunk '%s' is stored as %s/%s/%s, which needs a newer HEM (this HEM reads format "
            "%d.%d.%d)",
            name, dt, fl, cd, HEM_FILE_MAJOR, HEM_FILE_MINOR, HEM_FILE_PATCH);
        return -1;
    }
    if (c->offset < HEM_FILE_HEADER_BYTES || c->offset > limit || c->stored > limit - c->offset) {
        say(err, en, "manifest: chunk '%s' lies outside the chunk area", name);
        return -1;
    }
    if (c->size > HEM_FILE_MAX_CHUNK) {
        say(err, en, "chunk '%s' is larger than %llu bytes", name,
            (unsigned long long)HEM_FILE_MAX_CHUNK);
        return -1;
    }
    if (c->usable) {
        if (c->codec == HEM_FILE_CODEC_NONE && c->stored != c->size) {
            say(err, en, "manifest: chunk '%s' is stored as is but its sizes differ", name);
            return -1;
        }
        if (c->codec == HEM_FILE_CODEC_ZSTD && c->stored == 0) {
            say(err, en, "manifest: chunk '%s' is empty", name);
            return -1;
        }
        if ((c->dtype == HEM_FILE_F32 || c->filter != HEM_FILE_FILTER_NONE) && c->size % 4u) {
            say(err, en, "manifest: chunk '%s' is not a whole number of 4-byte values", name);
            return -1;
        }
        if (c->filter == HEM_FILE_FILTER_QUANT) {
            const cJSON *b = attrs ? cJSON_GetObjectItemCaseSensitive(attrs, "error_bound") : NULL;
            if (c->dtype != HEM_FILE_F32 || !cJSON_IsNumber(b) ||
                !(b->valuedouble >= QUANT_MIN && b->valuedouble <= QUANT_MAX)) {
                say(err, en, "manifest: quantised chunk '%s' has no valid error_bound", name);
                return -1;
            }
            c->error_bound = b->valuedouble;
        }
    }
    return 0;
}

static int parse_manifest(HemFile *f, uint64_t chunk_end, char *err, size_t en) {
    const cJSON *m = f->manifest;
    if (!cJSON_IsObject(m)) {
        say(err, en, "manifest is not a JSON object");
        return -1;
    }
    const char *mt = json_str(m, "media_type");
    if (!mt || strcmp(mt, HEM_FILE_MEDIA_TYPE) != 0) {
        say(err, en, "not a HEM project (media type)");
        return -1;
    }
    const char *ver = json_str(m, "version"), *req = json_str(m, "requires");
    const char *writer = json_str(m, "writer");
    int v[3];
    if (parse_version(ver, v) != 0 || v[0] != f->version[0] || v[1] != f->version[1] ||
        v[2] != f->version[2]) {
        say(err, en, "manifest version does not match the header");
        return -1;
    }
    snprintf(f->writer, sizeof f->writer, "%s", writer ? writer : "an unknown program");
    char ours[32];
    snprintf(ours, sizeof ours, "%d.%d.%d", HEM_FILE_MAJOR, HEM_FILE_MINOR, HEM_FILE_PATCH);
    const int cmp = hem_file_version_cmp(req, ours);
    if (cmp == -2) {
        say(err, en, "manifest: 'requires' is not a version");
        return -1;
    }
    if (cmp > 0) {
        say(err, en,
            "this file needs a newer HEM: it was written by %s and needs format %s; this HEM "
            "reads format %s",
            f->writer, req, ours);
        return -1;
    }
    const char *cr = json_str(m, "created"), *mo = json_str(m, "modified");
    if (!hem_file_time_ok(cr) || !hem_file_time_ok(mo)) {
        say(err, en, "manifest: 'created' or 'modified' is not an RFC 3339 UTC time");
        return -1;
    }
    memcpy(f->created, cr, strlen(cr) + 1);
    memcpy(f->modified, mo, strlen(mo) + 1);
    const cJSON *meta = cJSON_GetObjectItemCaseSensitive(m, "meta");
    if (meta && !cJSON_IsObject(meta)) {
        say(err, en, "manifest: 'meta' is not an object");
        return -1;
    }
    if (!meta) {
        f->empty_meta = cJSON_CreateObject();
        if (!f->empty_meta) {
            say(err, en, "out of memory");
            return -1;
        }
        meta = f->empty_meta;
    }
    f->meta = meta;
    const cJSON *chunks = cJSON_GetObjectItemCaseSensitive(m, "chunks");
    if (!cJSON_IsArray(chunks)) {
        say(err, en, "manifest: no chunk list");
        return -1;
    }
    const int n = cJSON_GetArraySize(chunks);
    if (n < 0 || n > HEM_FILE_MAX_CHUNKS) {
        say(err, en, "manifest: more than %d chunks", HEM_FILE_MAX_CHUNKS);
        return -1;
    }
    f->chunk = (HemFileChunk *)calloc((size_t)(n ? n : 1), sizeof *f->chunk);
    f->by_name = (int *)calloc((size_t)(n ? n : 1), sizeof *f->by_name);
    int *tmp = (int *)calloc((size_t)(n ? n : 1), sizeof *tmp);
    int *by_off = (int *)calloc((size_t)(n ? n : 1), sizeof *by_off);
    if (!f->chunk || !f->by_name || !tmp || !by_off) {
        free(tmp);
        free(by_off);
        say(err, en, "out of memory");
        return -1;
    }
    int i = 0, rc = 0;
    for (const cJSON *e = chunks->child; e && rc == 0; e = e->next, ++i) {
        rc = parse_chunk(f, e, i, chunk_end, err, en);
        f->by_name[i] = i;
        by_off[i] = i;
    }
    f->n = rc == 0 ? n : 0;
    if (rc == 0) {
        sort_names(f, f->by_name, tmp, n);
        for (int k = 1; k < n && rc == 0; ++k) {
            if (strcmp(f->chunk[f->by_name[k - 1]].name, f->chunk[f->by_name[k]].name) == 0) {
                say(err, en, "manifest: two chunks are called '%s'", f->chunk[f->by_name[k]].name);
                rc = -1;
            }
        }
    }
    if (rc == 0) {
        sort_offsets(f, by_off, tmp, n);
        uint64_t end = HEM_FILE_HEADER_BYTES;
        for (int k = 0; k < n && rc == 0; ++k) {
            const HemFileChunk *c = &f->chunk[by_off[k]];
            if (c->offset < end) {
                say(err, en, "manifest: chunk '%s' overlaps another", c->name);
                rc = -1;
            }
            end = c->offset + c->stored;
        }
    }
    free(tmp);
    free(by_off);
    return rc;
}

/* Decode `stored` bytes at `off` (one Zstandard frame) into exactly `size` bytes of `out`. */
static int unzstd(HemFile *f, uint64_t off, uint64_t stored, unsigned char *out, uint64_t size,
                  const char *what, char *err, size_t en) {
    if (!f->dctx) {
        f->dctx = ZSTD_createDCtx();
        if (!f->dctx) {
            say(err, en, "out of memory");
            return -1;
        }
    }
    (void)ZSTD_DCtx_reset(f->dctx, ZSTD_reset_session_and_parameters);
    if (ZSTD_isError(ZSTD_DCtx_setParameter(f->dctx, ZSTD_d_windowLogMax, 27))) {
        say(err, en, "zstd: cannot limit the window");
        return -1;
    }
    if (!f->mem && !f->io) {
        f->io = (unsigned char *)malloc(IO_BLOCK);
        if (!f->io) {
            say(err, en, "out of memory");
            return -1;
        }
    }
    ZSTD_outBuffer ob = {out, (size_t)size, 0};
    uint64_t done = 0;
    size_t r = 1;
    while (done < stored) {
        const size_t want = stored - done < IO_BLOCK ? (size_t)(stored - done) : IO_BLOCK;
        const unsigned char *src;
        if (f->mem) {
            src = f->mem + off + done;
        } else {
            if (src_read(f, off + done, f->io, want) != 0) {
                say(err, en, "%s: reading failed", what);
                return -1;
            }
            src = f->io;
        }
        ZSTD_inBuffer in = {src, want, 0};
        while (in.pos < in.size) {
            if (r == 0) {
                say(err, en, "%s: bytes after the end of its data", what);
                return -1;
            }
            const size_t ip = in.pos, op = ob.pos;
            r = ZSTD_decompressStream(f->dctx, &ob, &in);
            if (ZSTD_isError(r)) {
                say(err, en, "%s: damaged (%s)", what, ZSTD_getErrorName(r));
                return -1;
            }
            if (in.pos == ip && ob.pos == op) {
                say(err, en, "%s: decodes to more than its %llu bytes", what,
                    (unsigned long long)size);
                return -1;
            }
        }
        done += want;
    }
    if (r != 0 || ob.pos != ob.size) {
        say(err, en, "%s: cut short", what);
        return -1;
    }
    return 0;
}

static HemFile *open_impl(FILE *fp, const unsigned char *mem, uint64_t size, char *err, size_t en) {
    HemFile *f = (HemFile *)calloc(1, sizeof *f);
    if (!f) {
        if (fp) {
            (void)fclose(fp);
        }
        say(err, en, "out of memory");
        return NULL;
    }
    f->fp = fp;
    f->mem = mem;
    f->size = size;
    unsigned char h[HEM_FILE_HEADER_BYTES], t[HEM_FILE_TRAILER_BYTES];
    if (size < HEM_FILE_HEADER_BYTES + HEM_FILE_TRAILER_BYTES || src_read(f, 0, h, sizeof h) != 0 ||
        memcmp(h, k_sig, 8) != 0) {
        say(err, en, "not a HEM project file");
        hem_file_close(f);
        return NULL;
    }
    f->version[0] = (int)get16(h + 8);
    f->version[1] = (int)get16(h + 10);
    f->version[2] = (int)get16(h + 12);
    if (f->version[0] != HEM_FILE_MAJOR) {
        say(err, en, "this project is format %d.%d.%d; this HEM reads format %d.x (%s)",
            f->version[0], f->version[1], f->version[2], HEM_FILE_MAJOR,
            f->version[0] > HEM_FILE_MAJOR ? "it needs a newer HEM" : "it is not a HEM 1 file");
        hem_file_close(f);
        return NULL;
    }
    if (get16(h + 14) != 0) {
        say(err, en, "header flags are not supported");
        hem_file_close(f);
        return NULL;
    }
    if (size > HEM_FILE_MAX_BYTES) {
        say(err, en, "file is larger than %llu bytes", (unsigned long long)HEM_FILE_MAX_BYTES);
        hem_file_close(f);
        return NULL;
    }
    if (src_read(f, size - HEM_FILE_TRAILER_BYTES, t, sizeof t) != 0 ||
        memcmp(t + 56, k_end, 8) != 0) {
        say(err, en, "the file is cut short or damaged (no trailer)");
        hem_file_close(f);
        return NULL;
    }
    const uint64_t moff = get64(t), mstored = get64(t + 8), msize = get64(t + 16);
    const uint64_t mend = size - HEM_FILE_TRAILER_BYTES;
    if (moff < HEM_FILE_HEADER_BYTES || moff > mend || mstored != mend - moff || mstored == 0) {
        say(err, en, "trailer points outside the file");
        hem_file_close(f);
        return NULL;
    }
    if (msize > HEM_FILE_MAX_MANIFEST || mstored > ZSTD_compressBound((size_t)msize) + 64u) {
        say(err, en, "manifest is larger than %llu bytes",
            (unsigned long long)HEM_FILE_MAX_MANIFEST);
        hem_file_close(f);
        return NULL;
    }
    char *text = (char *)malloc((size_t)msize + 1);
    if (!text) {
        say(err, en, "out of memory");
        hem_file_close(f);
        return NULL;
    }
    if (unzstd(f, moff, mstored, (unsigned char *)text, msize, "manifest", err, en) != 0) {
        free(text);
        hem_file_close(f);
        return NULL;
    }
    unsigned char d[HEM_SHA256_BYTES];
    hem_sha256(text, (size_t)msize, d);
    if (memcmp(d, t + 24, HEM_SHA256_BYTES) != 0) {
        free(text);
        say(err, en, "manifest is damaged (checksum)");
        hem_file_close(f);
        return NULL;
    }
    text[msize] = '\0';
    if (strlen(text) != (size_t)msize) {
        free(text);
        say(err, en, "manifest holds a NUL byte");
        hem_file_close(f);
        return NULL;
    }
    f->manifest = cJSON_ParseWithLength(text, (size_t)msize);
    free(text);
    if (!f->manifest) {
        say(err, en, "manifest is not valid JSON");
        hem_file_close(f);
        return NULL;
    }
    if (parse_manifest(f, moff, err, en) != 0) {
        hem_file_close(f);
        return NULL;
    }
    return f;
}

HemFile *hem_file_open(const char *path, char *err, size_t err_size) {
    if (!path) {
        say(err, err_size, "no path");
        return NULL;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        say(err, err_size, "cannot open '%s'", path);
        return NULL;
    }
    uint64_t size = 0;
    if (file_length(fp, &size) != 0) {
        (void)fclose(fp); /* read only */
        say(err, err_size, "cannot read '%s'", path);
        return NULL;
    }
    return open_impl(fp, NULL, size, err, err_size);
}

HemFile *hem_file_open_memory(const void *data, size_t size, char *err, size_t err_size) {
    if (!data && size) {
        say(err, err_size, "no data");
        return NULL;
    }
    static const unsigned char k_none = 0;
    return open_impl(NULL, data ? (const unsigned char *)data : &k_none, (uint64_t)size, err,
                     err_size);
}

void hem_file_version(const HemFile *f, int version[3]) {
    version[0] = f->version[0];
    version[1] = f->version[1];
    version[2] = f->version[2];
}

const char *hem_file_writer_name(const HemFile *f) {
    return f->writer;
}

const cJSON *hem_file_meta(const HemFile *f) {
    return f->meta;
}

const char *hem_file_created(const HemFile *f) {
    return f->created;
}

const char *hem_file_modified(const HemFile *f) {
    return f->modified;
}

uint64_t hem_file_size(const HemFile *f) {
    return f->size;
}

int hem_file_chunk_count(const HemFile *f) {
    return f ? f->n : 0;
}

const HemFileChunk *hem_file_chunk(const HemFile *f, int i) {
    return f && i >= 0 && i < f->n ? &f->chunk[i] : NULL;
}

int hem_file_find(const HemFile *f, const char *name) {
    if (!f || !name) {
        return -1;
    }
    int lo = 0, hi = f->n - 1;
    while (lo <= hi) {
        const int mid = lo + (hi - lo) / 2;
        const int c = strcmp(f->chunk[f->by_name[mid]].name, name);
        if (c == 0) {
            return f->by_name[mid];
        }
        if (c < 0) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return -1;
}

int hem_file_read(HemFile *f, int i, void *out, uint64_t cap, char *err, size_t en) {
    const HemFileChunk *c = hem_file_chunk(f, i);
    if (!c || (!out && c->size)) {
        say(err, en, "no such chunk");
        return -1;
    }
    if (!c->usable) {
        say(err, en, "chunk '%s' needs a newer HEM to read", c->name);
        return -1;
    }
    if (cap < c->size || c->size > (uint64_t)SIZE_MAX) {
        say(err, en, "chunk '%s' does not fit (%llu bytes)", c->name, (unsigned long long)c->size);
        return -1;
    }
    unsigned char *dst = (unsigned char *)out;
    unsigned char *tmp = NULL;
    const size_t size = (size_t)c->size;
    if (c->filter != HEM_FILE_FILTER_NONE && size) {
        tmp = (unsigned char *)malloc(size);
        if (!tmp) {
            say(err, en, "out of memory reading chunk '%s'", c->name);
            return -1;
        }
    }
    unsigned char *raw = tmp ? tmp : dst;
    int rc = 0;
    if (c->codec == HEM_FILE_CODEC_NONE) {
        rc = size ? src_read(f, c->offset, raw, size) : 0;
        if (rc != 0) {
            say(err, en, "chunk '%s': reading failed", c->name);
        }
    } else {
        char what[HEM_FILE_MAX_NAME + 16];
        snprintf(what, sizeof what, "chunk '%s'", c->name);
        rc = unzstd(f, c->offset, c->stored, raw, c->size, what, err, en);
    }
    if (rc == 0 && tmp) {
        unshuffle4(tmp, dst, size / 4);
    }
    free(tmp);
    if (rc == 0 && c->filter == HEM_FILE_FILTER_QUANT) {
        /* 32-bit little-endian step counts to the binary32 values they stand for */
        for (size_t k = 0; k < size / 4; ++k) {
            unsigned char *p = dst + 4 * k;
            const uint32_t u = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
                               ((uint32_t)p[3] << 24);
            int32_t q;
            memcpy(&q, &u, 4);
            const float v = dequant(q, c->error_bound);
            uint32_t b;
            memcpy(&b, &v, 4);
            p[0] = (unsigned char)b;
            p[1] = (unsigned char)(b >> 8);
            p[2] = (unsigned char)(b >> 16);
            p[3] = (unsigned char)(b >> 24);
        }
    }
    if (rc != 0) {
        return -1;
    }
    unsigned char d[HEM_SHA256_BYTES];
    hem_sha256(dst, size, d);
    if (memcmp(d, c->sha256, HEM_SHA256_BYTES) != 0) {
        say(err, en, "chunk '%s' is damaged (checksum)", c->name);
        return -1;
    }
    if (c->dtype == HEM_FILE_F32) {
        if (!f32_finite_le(dst, size / 4)) {
            say(err, en, "chunk '%s' holds a value that is not finite (NaN or infinity)", c->name);
            return -1;
        }
        if (!host_le()) {
            swap4(dst, size / 4);
        }
    }
    return 0;
}

void *hem_file_read_alloc(HemFile *f, int i, uint64_t max_bytes, size_t *size, char *err,
                          size_t en) {
    const HemFileChunk *c = hem_file_chunk(f, i);
    if (size) {
        *size = 0;
    }
    if (!c) {
        say(err, en, "no such chunk");
        return NULL;
    }
    if (c->size > max_bytes || c->size >= (uint64_t)SIZE_MAX) {
        say(err, en, "chunk '%s' is larger than %llu bytes", c->name,
            (unsigned long long)max_bytes);
        return NULL;
    }
    unsigned char *p = (unsigned char *)malloc((size_t)c->size + 1);
    if (!p) {
        say(err, en, "out of memory reading chunk '%s'", c->name);
        return NULL;
    }
    if (hem_file_read(f, i, p, c->size, err, en) != 0) {
        free(p);
        return NULL;
    }
    p[c->size] = 0;
    if (size) {
        *size = (size_t)c->size;
    }
    return p;
}

cJSON *hem_file_read_json(HemFile *f, const char *name, char *err, size_t en) {
    const int i = hem_file_find(f, name);
    if (i < 0) {
        say(err, en, "the file has no '%s'", name ? name : "");
        return NULL;
    }
    if (f->chunk[i].dtype != HEM_FILE_JSON) {
        say(err, en, "chunk '%s' is not JSON", name);
        return NULL;
    }
    size_t n = 0;
    char *text = (char *)hem_file_read_alloc(f, i, HEM_FILE_MAX_JSON_CHUNK, &n, err, en);
    if (!text) {
        return NULL;
    }
    cJSON *j = strlen(text) == n ? cJSON_ParseWithLength(text, n) : NULL;
    free(text);
    if (!j) {
        say(err, en, "chunk '%s' is not valid JSON", name);
    }
    return j;
}

int hem_file_verify(HemFile *f, char *err, size_t en) {
    for (int i = 0; i < hem_file_chunk_count(f); ++i) {
        const HemFileChunk *c = &f->chunk[i];
        if (!c->usable) {
            continue;
        }
        /* checked in pieces no larger than the chunk itself */
        void *p = hem_file_read_alloc(f, i, HEM_FILE_MAX_CHUNK, NULL, err, en);
        if (!p) {
            return -1;
        }
        free(p);
    }
    return 0;
}

/* ------------------------------------------------------------------ writing */

typedef struct NameSet {
    char **slot;
    size_t cap, n;
} NameSet;

static uint64_t fnv1a(const char *s) {
    uint64_t h = 1469598103934665603ull;
    while (*s) {
        h = (h ^ (unsigned char)*s++) * 1099511628211ull;
    }
    return h;
}

/* 1 added, 0 already there, -1 out of memory */
static int nameset_add(NameSet *s, const char *name) {
    if ((s->n + 1) * 2 > s->cap) {
        const size_t cap = s->cap ? s->cap * 2 : 64;
        char **slot = (char **)calloc(cap, sizeof *slot);
        if (!slot) {
            return -1;
        }
        for (size_t i = 0; i < s->cap; ++i) {
            if (s->slot[i]) {
                size_t k = (size_t)(fnv1a(s->slot[i]) & (cap - 1));
                while (slot[k]) {
                    k = (k + 1) & (cap - 1);
                }
                slot[k] = s->slot[i];
            }
        }
        free(s->slot);
        s->slot = slot;
        s->cap = cap;
    }
    size_t k = (size_t)(fnv1a(name) & (s->cap - 1));
    while (s->slot[k]) {
        if (strcmp(s->slot[k], name) == 0) {
            return 0;
        }
        k = (k + 1) & (s->cap - 1);
    }
    const size_t len = strlen(name) + 1;
    s->slot[k] = (char *)malloc(len);
    if (!s->slot[k]) {
        return -1;
    }
    memcpy(s->slot[k], name, len);
    ++s->n;
    return 1;
}

static void nameset_free(NameSet *s) {
    for (size_t i = 0; i < s->cap; ++i) {
        free(s->slot[i]);
    }
    free(s->slot);
}

struct HemFileWriter {
    FILE *fp;
    char *path, *part;
    unsigned char *mem;
    size_t mem_n, mem_cap;
    uint64_t at;
    int failed;
    char why[256];
    int level;
    char created[32];
    cJSON *chunks;
    NameSet names;
    ZSTD_CCtx *cctx;
    unsigned char *out; /* IO_BLOCK bytes of compressed output */
};

static int sink(HemFileWriter *w, const void *p, size_t n) {
    if (w->failed) {
        return -1;
    }
    if (w->fp) {
        if (n && fwrite(p, 1, n, w->fp) != n) {
            w->failed = 1;
            snprintf(w->why, sizeof w->why, "writing '%s' failed (is the disk full?)", w->path);
            return -1;
        }
    } else {
        if (w->mem_n + n > w->mem_cap) {
            size_t cap = w->mem_cap ? w->mem_cap : 4096;
            while (cap < w->mem_n + n) {
                cap *= 2;
            }
            unsigned char *q = (unsigned char *)realloc(w->mem, cap);
            if (!q) {
                w->failed = 1;
                snprintf(w->why, sizeof w->why, "out of memory");
                return -1;
            }
            w->mem = q;
            w->mem_cap = cap;
        }
        if (n) {
            memcpy(w->mem + w->mem_n, p, n);
        }
        w->mem_n += n;
    }
    w->at += (uint64_t)n;
    return 0;
}

static HemFileWriter *writer_new(void) {
    HemFileWriter *w = (HemFileWriter *)calloc(1, sizeof *w);
    if (!w) {
        return NULL;
    }
    w->level = 3;
    w->chunks = cJSON_CreateArray();
    w->cctx = ZSTD_createCCtx();
    w->out = (unsigned char *)malloc(IO_BLOCK);
    if (!w->chunks || !w->cctx || !w->out) {
        cJSON_Delete(w->chunks);
        ZSTD_freeCCtx(w->cctx);
        free(w->out);
        free(w);
        return NULL;
    }
    hem_file_time_now(w->created);
    unsigned char h[HEM_FILE_HEADER_BYTES];
    memcpy(h, k_sig, 8);
    put16(h + 8, HEM_FILE_MAJOR);
    put16(h + 10, HEM_FILE_MINOR);
    put16(h + 12, HEM_FILE_PATCH);
    put16(h + 14, 0);
    (void)sink(w, h, sizeof h);
    return w;
}

static void writer_free(HemFileWriter *w) {
    if (!w) {
        return;
    }
    if (w->fp) {
        (void)fclose(w->fp); /* abandoned: the partial file is removed below */
        w->fp = NULL;
    }
    if (w->part) {
        (void)remove(w->part);
    }
    free(w->path);
    free(w->part);
    free(w->mem);
    cJSON_Delete(w->chunks);
    nameset_free(&w->names);
    ZSTD_freeCCtx(w->cctx);
    free(w->out);
    free(w);
}

HemFileWriter *hem_file_writer_create(const char *path, char *err, size_t en) {
    if (!path || !path[0]) {
        say(err, en, "no path");
        return NULL;
    }
    HemFileWriter *w = writer_new();
    const size_t n = strlen(path);
    if (w) {
        w->path = (char *)malloc(n + 1);
        w->part = (char *)malloc(n + 6);
    }
    if (!w || !w->path || !w->part) {
        writer_free(w);
        say(err, en, "out of memory");
        return NULL;
    }
    memcpy(w->path, path, n + 1);
    memcpy(w->part, path, n);
    memcpy(w->part + n, ".part", 6);
    w->fp = fopen(w->part, "wb");
    if (!w->fp) {
        say(err, en, "cannot write '%s'", w->part);
        free(w->part);
        w->part = NULL; /* nothing to remove */
        writer_free(w);
        return NULL;
    }
    /* the header went to memory before the file was open: move it */
    const size_t hn = w->mem_n;
    w->at = 0;
    w->mem_n = 0;
    if (sink(w, w->mem, hn) != 0) {
        say(err, en, "%s", w->why);
        writer_free(w);
        return NULL;
    }
    return w;
}

HemFileWriter *hem_file_writer_memory(void) {
    return writer_new();
}

void hem_file_writer_level(HemFileWriter *w, int level) {
    if (w) {
        w->level = level < 1 ? 1 : level > 19 ? 19 : level;
    }
}

void hem_file_writer_created(HemFileWriter *w, const char *created) {
    if (w && hem_file_time_ok(created)) {
        memcpy(w->created, created, strlen(created) + 1);
    }
}

static int wfail(HemFileWriter *w, char *err, size_t en, const char *fmt, ...) {
    w->failed = 1;
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(w->why, sizeof w->why, fmt, ap);
    va_end(ap);
    say(err, en, "%s", w->why);
    return -1;
}

/* Compress `n` bytes as one frame (or store them) to the sink; returns bytes written or
 * UINT64_MAX. */
static uint64_t put_frame(HemFileWriter *w, const unsigned char *p, size_t n, HemFileCodec codec) {
    const uint64_t start = w->at;
    if (codec == HEM_FILE_CODEC_NONE) {
        return sink(w, p, n) == 0 ? w->at - start : UINT64_MAX;
    }
    (void)ZSTD_CCtx_reset(w->cctx, ZSTD_reset_session_and_parameters);
    if (ZSTD_isError(ZSTD_CCtx_setParameter(w->cctx, ZSTD_c_compressionLevel, w->level)) ||
        ZSTD_isError(ZSTD_CCtx_setPledgedSrcSize(w->cctx, (unsigned long long)n))) {
        w->failed = 1;
        snprintf(w->why, sizeof w->why, "zstd: bad parameters");
        return UINT64_MAX;
    }
    ZSTD_inBuffer in = {p, n, 0};
    for (;;) {
        ZSTD_outBuffer ob = {w->out, IO_BLOCK, 0};
        const size_t r = ZSTD_compressStream2(w->cctx, &ob, &in, ZSTD_e_end);
        if (ZSTD_isError(r)) {
            w->failed = 1;
            snprintf(w->why, sizeof w->why, "zstd: %s", ZSTD_getErrorName(r));
            return UINT64_MAX;
        }
        if (sink(w, w->out, ob.pos) != 0) {
            return UINT64_MAX;
        }
        if (r == 0) {
            break;
        }
    }
    return w->at - start;
}

/* Everything about a chunk that does not depend on the writer. 0, or -1 with the reason. */
static int check_spec(const HemFileSpec *spec, const void *data, size_t size, char *why,
                      size_t wn) {
    if (!hem_file_name_ok(spec->name)) {
        say(why, wn, "'%s' is not a valid chunk name", spec->name ? spec->name : "");
        return -1;
    }
    if (!hem_file_dtype_name(spec->dtype) || !hem_file_filter_name(spec->filter) ||
        !hem_file_codec_name(spec->codec)) {
        say(why, wn, "chunk '%s': unknown dtype, filter or codec", spec->name);
        return -1;
    }
    if (!data && size) {
        say(why, wn, "chunk '%s': no data", spec->name);
        return -1;
    }
    if ((uint64_t)size > HEM_FILE_MAX_CHUNK) {
        say(why, wn, "chunk '%s' is larger than %llu bytes", spec->name,
            (unsigned long long)HEM_FILE_MAX_CHUNK);
        return -1;
    }
    if ((spec->dtype == HEM_FILE_F32 || spec->filter != HEM_FILE_FILTER_NONE) && size % 4u) {
        say(why, wn, "chunk '%s' is not a whole number of 4-byte values", spec->name);
        return -1;
    }
    if (spec->filter == HEM_FILE_FILTER_QUANT &&
        (spec->dtype != HEM_FILE_F32 ||
         !(spec->error_bound >= QUANT_MIN && spec->error_bound <= QUANT_MAX))) {
        say(why, wn, "chunk '%s': a quantised chunk needs binary32 data and a bound", spec->name);
        return -1;
    }
    if (spec->attrs && !cJSON_IsObject(spec->attrs)) {
        say(why, wn, "chunk '%s': attrs is not an object", spec->name);
        return -1;
    }
    return 0;
}

/* A chunk's bytes as stored (before compression) and the digest of what reads back. */
typedef struct Prep {
    unsigned char *le, *quant, *shuf; /* owned buffers (may be NULL) */
    const unsigned char *stored;
    unsigned char digest[HEM_SHA256_BYTES];
} Prep;

static void prep_free(Prep *p) {
    free(p->le);
    free(p->quant);
    free(p->shuf);
    memset(p, 0, sizeof *p);
}

static int prepare(const HemFileSpec *spec, const void *data, size_t size, Prep *pp, char *why,
                   size_t wn) {
    memset(pp, 0, sizeof *pp);
    const unsigned char *payload = (const unsigned char *)data;
    if (spec->dtype == HEM_FILE_F32) {
        if (!host_le() && size) {
            pp->le = (unsigned char *)malloc(size);
            if (!pp->le) {
                say(why, wn, "out of memory");
                return -1;
            }
            memcpy(pp->le, data, size);
            swap4(pp->le, size / 4);
            payload = pp->le;
        }
        if (!f32_finite_le(payload, size / 4)) {
            prep_free(pp);
            say(why, wn, "chunk '%s' holds a value that is not finite", spec->name);
            return -1;
        }
    } else if (spec->dtype == HEM_FILE_JSON) {
        cJSON *j = cJSON_ParseWithLength((const char *)data, size);
        const int ok = j != NULL && memchr(data, 0, size) == NULL;
        cJSON_Delete(j);
        if (!ok) {
            say(why, wn, "chunk '%s' is not valid JSON", spec->name);
            return -1;
        }
    }
    if (spec->filter == HEM_FILE_FILTER_QUANT && size) {
        /* each value as a whole number of steps of twice the bound (so it is within the bound),
         * and the digest of the values a reader gets back */
        pp->quant = (unsigned char *)malloc(size);
        unsigned char *back = (unsigned char *)malloc(size);
        if (!pp->quant || !back) {
            free(back);
            prep_free(pp);
            say(why, wn, "out of memory");
            return -1;
        }
        const double step = 2.0 * spec->error_bound;
        for (size_t i = 0; i < size / 4; ++i) {
            const unsigned char *p = payload + 4 * i;
            const uint32_t b = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
                               ((uint32_t)p[3] << 24);
            float v;
            memcpy(&v, &b, 4);
            const double sv = floor((double)v / step + 0.5);
            if (!(sv >= -2147483647.0 && sv <= 2147483647.0)) {
                free(back);
                prep_free(pp);
                say(why, wn,
                    "chunk '%s': the error bound %g is too small for values as large as %g",
                    spec->name, spec->error_bound, (double)v);
                return -1;
            }
            const int32_t q = (int32_t)sv;
            uint32_t u;
            memcpy(&u, &q, 4);
            const float r = dequant(q, spec->error_bound);
            uint32_t rb;
            memcpy(&rb, &r, 4);
            for (int k = 0; k < 4; ++k) {
                pp->quant[4 * i + (size_t)k] = (unsigned char)(u >> (8 * k));
                back[4 * i + (size_t)k] = (unsigned char)(rb >> (8 * k));
            }
        }
        free(pp->le);
        pp->le = back; /* what is hashed: the values as they will read back */
        payload = back;
    }
    hem_sha256(payload, size, pp->digest);
    pp->stored = pp->quant ? pp->quant : payload;
    if (spec->filter != HEM_FILE_FILTER_NONE && size) {
        pp->shuf = (unsigned char *)malloc(size);
        if (!pp->shuf) {
            prep_free(pp);
            say(why, wn, "out of memory");
            return -1;
        }
        shuffle4(pp->stored, pp->shuf, size / 4);
        pp->stored = pp->shuf;
    }
    return 0;
}

/* The manifest entry of a chunk just written. */
static int add_entry(HemFileWriter *w, const HemFileSpec *spec, uint64_t offset, uint64_t nstored,
                     uint64_t size, const unsigned char digest[HEM_SHA256_BYTES], char *err,
                     size_t en) {
    char hex[2 * HEM_SHA256_BYTES + 1];
    hem_sha256_hex(digest, hex);
    cJSON *e = cJSON_CreateObject();
    if (!e || !cJSON_AddStringToObject(e, "name", spec->name) ||
        !cJSON_AddStringToObject(e, "dtype", hem_file_dtype_name(spec->dtype)) ||
        !cJSON_AddStringToObject(e, "filter", hem_file_filter_name(spec->filter)) ||
        !cJSON_AddStringToObject(e, "codec", hem_file_codec_name(spec->codec)) ||
        !cJSON_AddNumberToObject(e, "offset", (double)offset) ||
        !cJSON_AddNumberToObject(e, "stored", (double)nstored) ||
        !cJSON_AddNumberToObject(e, "size", (double)size) ||
        !cJSON_AddStringToObject(e, "sha256", hex) ||
        (spec->required && !cJSON_AddBoolToObject(e, "required", 1))) {
        cJSON_Delete(e);
        return wfail(w, err, en, "out of memory");
    }
    if (spec->attrs || spec->filter == HEM_FILE_FILTER_QUANT) {
        cJSON *a = spec->attrs ? cJSON_Duplicate(spec->attrs, 1) : cJSON_CreateObject();
        if (a && spec->filter == HEM_FILE_FILTER_QUANT) {
            cJSON_DeleteItemFromObjectCaseSensitive(a, "error_bound");
            cJSON_AddNumberToObject(a, "error_bound", spec->error_bound);
        }
        if (!a || !cJSON_AddItemToObject(e, "attrs", a)) {
            cJSON_Delete(a);
            cJSON_Delete(e);
            return wfail(w, err, en, "out of memory");
        }
    }
    if (!cJSON_AddItemToArray(w->chunks, e)) {
        cJSON_Delete(e);
        return wfail(w, err, en, "out of memory");
    }
    return 0;
}

/* The writer can take one more chunk called `name`. */
static int writer_takes(HemFileWriter *w, const char *name, char *err, size_t en) {
    if (cJSON_GetArraySize(w->chunks) >= HEM_FILE_MAX_CHUNKS) {
        return wfail(w, err, en, "more than %d chunks", HEM_FILE_MAX_CHUNKS);
    }
    const int added = nameset_add(&w->names, name);
    if (added <= 0) {
        return wfail(w, err, en, added < 0 ? "out of memory" : "two chunks are called '%s'", name);
    }
    return 0;
}

int hem_file_add(HemFileWriter *w, const HemFileSpec *spec, const void *data, size_t size,
                 char *err, size_t en) {
    if (!w || !spec) {
        say(err, en, "no writer");
        return -1;
    }
    if (w->failed) {
        say(err, en, "%s", w->why);
        return -1;
    }
    char why[256];
    if (check_spec(spec, data, size, why, sizeof why) != 0) {
        return wfail(w, err, en, "%s", why);
    }
    if (writer_takes(w, spec->name, err, en) != 0) {
        return -1;
    }
    Prep pp;
    if (prepare(spec, data, size, &pp, why, sizeof why) != 0) {
        return wfail(w, err, en, "%s", why);
    }
    const uint64_t offset = w->at;
    const uint64_t nstored = put_frame(w, pp.stored, size, spec->codec);
    unsigned char digest[HEM_SHA256_BYTES];
    memcpy(digest, pp.digest, sizeof digest);
    prep_free(&pp);
    if (nstored == UINT64_MAX) {
        say(err, en, "%s", w->why);
        return -1;
    }
    return add_entry(w, spec, offset, nstored, size, digest, err, en);
}

int hem_file_encode(const HemFileSpec *spec, const void *data, size_t size, int level,
                    HemFileBlob *out, char *err, size_t en) {
    memset(out, 0, sizeof *out);
    if (!spec || check_spec(spec, data, size, err, en) != 0) {
        return -1;
    }
    Prep pp;
    if (prepare(spec, data, size, &pp, err, en) != 0) {
        return -1;
    }
    size_t cap = spec->codec == HEM_FILE_CODEC_NONE ? size : ZSTD_compressBound(size);
    out->data = (unsigned char *)malloc(cap ? cap : 1);
    if (!out->data) {
        prep_free(&pp);
        say(err, en, "out of memory");
        return -1;
    }
    if (spec->codec == HEM_FILE_CODEC_NONE) {
        if (size) {
            memcpy(out->data, pp.stored, size);
        }
        out->stored = size;
    } else {
        /* the same frame the writer makes: one frame with its content size */
        const size_t z = ZSTD_compress(out->data, cap, pp.stored, size,
                                       level < 1    ? 1
                                       : level > 19 ? 19
                                                    : level);
        if (ZSTD_isError(z)) {
            prep_free(&pp);
            hem_file_blob_free(out);
            say(err, en, "zstd: %s", ZSTD_getErrorName(z));
            return -1;
        }
        out->stored = z;
    }
    memcpy(out->sha256, pp.digest, sizeof out->sha256);
    out->size = (uint64_t)size;
    out->dtype = spec->dtype;
    out->filter = spec->filter;
    out->codec = spec->codec;
    out->error_bound = spec->error_bound;
    prep_free(&pp);
    return 0;
}

void hem_file_blob_free(HemFileBlob *b) {
    if (b) {
        free(b->data);
        memset(b, 0, sizeof *b);
    }
}

int hem_file_add_encoded(HemFileWriter *w, const char *name, int required, const cJSON *attrs,
                         const HemFileBlob *b, char *err, size_t en) {
    if (!w || !b) {
        say(err, en, "no writer");
        return -1;
    }
    if (w->failed) {
        say(err, en, "%s", w->why);
        return -1;
    }
    const HemFileSpec spec = {name, b->dtype, b->filter, b->codec, required, attrs, b->error_bound};
    char why[256];
    if (check_spec(&spec, b->data, (size_t)b->size, why, sizeof why) != 0) {
        return wfail(w, err, en, "%s", why);
    }
    if (writer_takes(w, name, err, en) != 0) {
        return -1;
    }
    const uint64_t offset = w->at;
    if (sink(w, b->data, b->stored) != 0) {
        say(err, en, "%s", w->why);
        return -1;
    }
    return add_entry(w, &spec, offset, (uint64_t)b->stored, b->size, b->sha256, err, en);
}

int hem_file_add_json(HemFileWriter *w, const char *name, const char *json, int required, char *err,
                      size_t en) {
    const HemFileSpec s = {
        name, HEM_FILE_JSON, HEM_FILE_FILTER_NONE, HEM_FILE_CODEC_ZSTD, required, NULL, 0.0};
    return hem_file_add(w, &s, json, json ? strlen(json) : 0, err, en);
}

int hem_file_add_f32_bounded(HemFileWriter *w, const char *name, const float *v, size_t count,
                             double bound, const cJSON *attrs, int required, char *err, size_t en) {
    if (!(bound > 0.0)) {
        return hem_file_add_f32(w, name, v, count, attrs, required, err, en);
    }
    if (count > (size_t)HEM_FILE_MAX_CHUNK / 4u) {
        say(err, en, "chunk '%s' is too large", name ? name : "");
        return -1;
    }
    const HemFileSpec s = {
        name, HEM_FILE_F32, HEM_FILE_FILTER_QUANT, HEM_FILE_CODEC_ZSTD, required, attrs, bound};
    return hem_file_add(w, &s, v, count * sizeof(float), err, en);
}

int hem_file_add_f32(HemFileWriter *w, const char *name, const float *v, size_t count,
                     const cJSON *attrs, int required, char *err, size_t en) {
    if (count > (size_t)HEM_FILE_MAX_CHUNK / 4u) {
        say(err, en, "chunk '%s' is too large", name ? name : "");
        return -1;
    }
    const HemFileSpec s = {
        name, HEM_FILE_F32, HEM_FILE_FILTER_SHUFFLE4, HEM_FILE_CODEC_ZSTD, required, attrs, 0.0};
    return hem_file_add(w, &s, v, count * sizeof(float), err, en);
}

/* manifest + trailer */
static int write_tail(HemFileWriter *w, const cJSON *meta, char *err, size_t en) {
    if (w->failed) {
        say(err, en, "%s", w->why);
        return -1;
    }
    if (meta && !cJSON_IsObject(meta)) {
        return wfail(w, err, en, "meta is not an object");
    }
    char ver[32], writer[64], now[32];
    snprintf(ver, sizeof ver, "%d.%d.%d", HEM_FILE_MAJOR, HEM_FILE_MINOR, HEM_FILE_PATCH);
    snprintf(writer, sizeof writer, "HEM %s", HEM_VERSION_STRING);
    hem_file_time_now(now);
    cJSON *m = cJSON_CreateObject();
    int ok = m && cJSON_AddStringToObject(m, "media_type", HEM_FILE_MEDIA_TYPE) &&
             cJSON_AddStringToObject(m, "version", ver) &&
             cJSON_AddStringToObject(m, "requires", "1.0.0") &&
             cJSON_AddStringToObject(m, "writer", writer) &&
             cJSON_AddStringToObject(m, "created", w->created) &&
             cJSON_AddStringToObject(m, "modified", now);
    if (ok) {
        ok = cJSON_AddItemReferenceToObject(m, "chunks", w->chunks) ? 1 : 0;
    }
    if (ok && meta) {
        cJSON *mc = cJSON_Duplicate(meta, 1);
        ok = mc && cJSON_AddItemToObject(m, "meta", mc);
        if (!ok) {
            cJSON_Delete(mc);
        }
    }
    char *text = ok ? cJSON_PrintUnformatted(m) : NULL;
    cJSON_Delete(m); /* the chunk list is only referenced */
    if (!text) {
        return wfail(w, err, en, "out of memory");
    }
    const size_t tn = strlen(text);
    if ((uint64_t)tn > HEM_FILE_MAX_MANIFEST) {
        cJSON_free(text);
        return wfail(w, err, en, "manifest is larger than %llu bytes",
                     (unsigned long long)HEM_FILE_MAX_MANIFEST);
    }
    unsigned char t[HEM_FILE_TRAILER_BYTES];
    hem_sha256(text, tn, t + 24);
    const uint64_t moff = w->at;
    const uint64_t mstored = put_frame(w, (const unsigned char *)text, tn, HEM_FILE_CODEC_ZSTD);
    cJSON_free(text);
    if (mstored == UINT64_MAX) {
        say(err, en, "%s", w->why);
        return -1;
    }
    put64(t, moff);
    put64(t + 8, mstored);
    put64(t + 16, (uint64_t)tn);
    memcpy(t + 56, k_end, 8);
    if (sink(w, t, sizeof t) != 0) {
        say(err, en, "%s", w->why);
        return -1;
    }
    return 0;
}

static int flush_to_disk(FILE *fp) {
    if (fflush(fp) != 0) {
        return -1;
    }
#ifdef _WIN32
    return _commit(_fileno(fp)) == 0 ? 0 : -1;
#else
    return fsync(fileno(fp)) == 0 ? 0 : -1;
#endif
}

/* After the rename: make the directory entry durable too (best effort; POSIX only). */
static void sync_dir(const char *path) {
#ifndef _WIN32
    const char *slash = strrchr(path, '/');
    char dir[4096];
    if (!slash) {
        snprintf(dir, sizeof dir, ".");
    } else if ((size_t)(slash - path) < sizeof dir) {
        memcpy(dir, path, (size_t)(slash - path));
        dir[slash - path] = '\0';
        if (!dir[0]) {
            snprintf(dir, sizeof dir, "/");
        }
    } else {
        return;
    }
    const int fd = open(dir, O_RDONLY);
    if (fd >= 0) {
        (void)fsync(fd);
        (void)close(fd);
    }
#else
    (void)path;
#endif
}

static int replace_file(const char *from, const char *to) {
#ifdef _WIN32
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? 0 : -1;
#else
    return rename(from, to);
#endif
}

int hem_file_writer_finish(HemFileWriter *w, const cJSON *meta, char *err, size_t en) {
    if (!w) {
        say(err, en, "no writer");
        return -1;
    }
    if (!w->fp) {
        say(err, en, "not a file writer");
        writer_free(w);
        return -1;
    }
    if (write_tail(w, meta, err, en) != 0) {
        writer_free(w);
        return -1;
    }
    const int synced = flush_to_disk(w->fp) == 0;
    const int closed = fclose(w->fp) == 0;
    w->fp = NULL;
    if (!synced || !closed) {
        say(err, en, "writing '%s' failed (is the disk full?)", w->part);
        writer_free(w);
        return -1;
    }
    /* read it back before it replaces anything */
    char why[256] = "";
    HemFile *f = hem_file_open(w->part, why, sizeof why);
    const int good = f && hem_file_verify(f, why, sizeof why) == 0;
    hem_file_close(f);
    if (!good) {
        say(err, en, "the written file did not read back (%s); '%s' is unchanged", why, w->path);
        writer_free(w);
        return -1;
    }
    if (replace_file(w->part, w->path) != 0) {
        say(err, en, "cannot replace '%s'", w->path);
        writer_free(w);
        return -1;
    }
    sync_dir(w->path);
    free(w->part);
    w->part = NULL; /* renamed: nothing to remove */
    writer_free(w);
    return 0;
}

int hem_file_writer_take(HemFileWriter *w, const cJSON *meta, void **data, size_t *size, char *err,
                         size_t en) {
    if (data) {
        *data = NULL;
    }
    if (size) {
        *size = 0;
    }
    if (!w || w->fp || !data || !size) {
        say(err, en, "not a memory writer");
        writer_free(w);
        return -1;
    }
    if (write_tail(w, meta, err, en) != 0) {
        writer_free(w);
        return -1;
    }
    char why[256] = "";
    HemFile *f = hem_file_open_memory(w->mem, w->mem_n, why, sizeof why);
    const int good = f && hem_file_verify(f, why, sizeof why) == 0;
    hem_file_close(f);
    if (!good) {
        say(err, en, "the written file did not read back (%s)", why);
        writer_free(w);
        return -1;
    }
    *data = w->mem;
    *size = w->mem_n;
    w->mem = NULL;
    writer_free(w);
    return 0;
}

void hem_file_writer_abort(HemFileWriter *w) {
    writer_free(w);
}
