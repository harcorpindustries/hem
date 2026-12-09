/*
 * World checkpoints: the whole state of a set-up world in one versioned, checksummed file, so a
 * long run can stop and resume (bit for bit) or branch into what-if runs.
 *
 * Layout (all integers little-endian, floats as IEEE-754 bits):
 *   header  "HEMWORLD" | u32 version | u32 chunk count | u32 flags (0) | u32 CRC-32 of the 20
 *           bytes before it
 *   chunk   u32 tag | u32 reserved (0) | u64 payload length | payload | u32 CRC-32 of everything
 *           in the chunk before it
 * Chunks, in order:
 *   TIME  f64 world time
 *   MODL  per module: u32 name length, name, u64 blob length, the module's checkpoint blob
 *   FELD  per field: u32 name length, name, u64 value count, f32 values
 *   CPLG  per coupling: u32 index, f64 energy sent, f64 energy received, i64 exchanges,
 *         i64 iterations, f64 last change, f64 averaging time, u32 has average,
 *         u64 accumulator count, f32 accumulator
 *   END   empty
 * Loading reads and checks everything (sizes, checksums, names, counts against this world)
 * before changing anything, so a damaged or mismatched file leaves the world as it was.
 */
#include "hem/world.h"

#include "world/world_internal.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CKPT_VERSION    1u
#define CKPT_MAX_BYTES  ((uint64_t)1 << 36) /* 64 GiB */
#define CKPT_MAX_CHUNKS (4u + HEM_WORLD_MAX_MODULES + HEM_WORLD_MAX_FIELDS + HEM_WORLD_MAX_COUPLES)

#define TAG(a, b, c, d)                                                                            \
    ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))
#define TAG_TIME TAG('T', 'I', 'M', 'E')
#define TAG_MODL TAG('M', 'O', 'D', 'L')
#define TAG_FELD TAG('F', 'E', 'L', 'D')
#define TAG_CPLG TAG('C', 'P', 'L', 'G')
#define TAG_END  TAG('E', 'N', 'D', ' ')

/* ------------------------------------------------------------------ CRC-32 (IEEE) */

uint32_t hem_crc32(uint32_t crc, const void *data, size_t n) {
    static uint32_t table[256];
    static int ready = 0;
    if (!ready) { /* the same table every time: a benign race at worst */
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            }
            table[i] = c;
        }
        ready = 1;
    }
    const unsigned char *p = (const unsigned char *)data;
    crc = ~crc;
    for (size_t i = 0; i < n; ++i) {
        crc = table[(crc ^ p[i]) & 0xFFu] ^ (crc >> 8);
    }
    return ~crc;
}

/* ------------------------------------------------------------------ writing */

typedef struct Buf {
    unsigned char *p;
    size_t n, cap;
    int oom;
} Buf;

static void put(Buf *b, const void *src, size_t n) {
    if (b->oom) {
        return;
    }
    if (b->n + n > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        while (cap < b->n + n) {
            cap *= 2;
        }
        unsigned char *q = (unsigned char *)realloc(b->p, cap);
        if (!q) {
            b->oom = 1;
            return;
        }
        b->p = q;
        b->cap = cap;
    }
    memcpy(b->p + b->n, src, n);
    b->n += n;
}

static void put_u32(Buf *b, uint32_t v) {
    unsigned char x[4] = {(unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16),
                          (unsigned char)(v >> 24)};
    put(b, x, 4);
}

static void put_u64(Buf *b, uint64_t v) {
    put_u32(b, (uint32_t)v);
    put_u32(b, (uint32_t)(v >> 32));
}

static void put_f64(Buf *b, double d) {
    uint64_t v;
    memcpy(&v, &d, 8);
    put_u64(b, v);
}

static void put_f32s(Buf *b, const float *f, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        uint32_t v;
        memcpy(&v, &f[i], 4);
        put_u32(b, v);
    }
}

static void put_name(Buf *b, const char *s) {
    const size_t n = strlen(s);
    put_u32(b, (uint32_t)n);
    put(b, s, n);
}

/* A chunk is opened with its tag, filled, then closed (length patched, CRC added). */
static size_t chunk_open(Buf *b, uint32_t tag) {
    const size_t at = b->n;
    put_u32(b, tag);
    put_u32(b, 0);
    put_u64(b, 0);
    return at;
}

static void chunk_close(Buf *b, size_t at) {
    if (b->oom) {
        return;
    }
    const uint64_t len = (uint64_t)(b->n - at - 16);
    for (int i = 0; i < 8; ++i) {
        b->p[at + 8 + (size_t)i] = (unsigned char)(len >> (8 * i));
    }
    put_u32(b, hem_crc32(0, b->p + at, b->n - at));
}

int hem_world_save_memory(HemWorld *w, void **data, size_t *size) {
    if (!w || !data || !size) {
        return -1;
    }
    *data = NULL;
    *size = 0;
    if (!w->ready) {
        return hem_world_fail(w, "set the world up before saving it");
    }
    for (int m = 0; m < w->nmodules; ++m) {
        if (w->module[m].cls->advance &&
            (!w->module[m].cls->checkpoint || !w->module[m].cls->restore)) {
            return hem_world_fail(w, "module '%s' cannot checkpoint", w->module[m].name);
        }
    }
    Buf b = {NULL, 0, 0, 0};
    put(&b, "HEMWORLD", 8);
    put_u32(&b, CKPT_VERSION);
    const uint32_t chunks =
        2u + (uint32_t)w->nmodules + (uint32_t)w->nfields + (uint32_t)w->ncouples;
    put_u32(&b, chunks);
    put_u32(&b, 0);
    if (!b.oom) {
        put_u32(&b, hem_crc32(0, b.p, 20));
    }
    size_t at = chunk_open(&b, TAG_TIME);
    put_f64(&b, w->t);
    chunk_close(&b, at);
    int rc = 0;
    for (int m = 0; m < w->nmodules && rc == 0; ++m) {
        void *blob = NULL;
        size_t bytes = 0;
        if (w->module[m].cls->checkpoint &&
            w->module[m].cls->checkpoint(w->module[m].state, &blob, &bytes) != 0) {
            rc = hem_world_fail(w, "module '%s' could not checkpoint", w->module[m].name);
            break;
        }
        at = chunk_open(&b, TAG_MODL);
        put_name(&b, w->module[m].name);
        put_u64(&b, (uint64_t)bytes);
        if (bytes) {
            put(&b, blob, bytes);
        }
        chunk_close(&b, at);
        free(blob);
    }
    for (int f = 0; f < w->nfields && rc == 0; ++f) {
        at = chunk_open(&b, TAG_FELD);
        put_name(&b, w->field[f].info.name);
        put_u64(&b, (uint64_t)w->field[f].info.values);
        put_f32s(&b, w->field[f].data, w->field[f].info.values);
        chunk_close(&b, at);
    }
    for (int ci = 0; ci < w->ncouples && rc == 0; ++ci) {
        const Couple *c = &w->couple[ci];
        at = chunk_open(&b, TAG_CPLG);
        put_u32(&b, (uint32_t)ci);
        put_f64(&b, c->st.energy_sent);
        put_f64(&b, c->st.energy_received);
        put_u64(&b, (uint64_t)c->st.exchanges);
        put_u64(&b, (uint64_t)c->st.iterations);
        put_f64(&b, c->st.last_change);
        put_f64(&b, c->acc_t);
        put_u32(&b, (uint32_t)c->have_avg);
        const size_t na = c->acc ? w->field[c->src].info.values : 0;
        put_u64(&b, (uint64_t)na);
        put_f32s(&b, c->acc, na);
        chunk_close(&b, at);
    }
    at = chunk_open(&b, TAG_END);
    chunk_close(&b, at);
    if (rc != 0 || b.oom) {
        free(b.p);
        return rc != 0 ? rc : hem_world_fail(w, "out of memory writing the checkpoint");
    }
    *data = b.p;
    *size = b.n;
    return 0;
}

void hem_world_free(void *p) {
    free(p);
}

/* ------------------------------------------------------------------ reading */

typedef struct Rd {
    const unsigned char *p;
    size_t n, at;
    int bad;
} Rd;

static int take(Rd *r, void *dst, size_t n) {
    if (r->bad || n > r->n - r->at) {
        r->bad = 1;
        return -1;
    }
    if (dst) {
        memcpy(dst, r->p + r->at, n);
    }
    r->at += n;
    return 0;
}

static uint32_t get_u32(Rd *r) {
    unsigned char x[4] = {0, 0, 0, 0};
    take(r, x, 4);
    return (uint32_t)x[0] | ((uint32_t)x[1] << 8) | ((uint32_t)x[2] << 16) | ((uint32_t)x[3] << 24);
}

static uint64_t get_u64(Rd *r) {
    const uint64_t lo = get_u32(r);
    const uint64_t hi = get_u32(r);
    return lo | (hi << 32);
}

static double get_f64(Rd *r) {
    const uint64_t v = get_u64(r);
    double d;
    memcpy(&d, &v, 8);
    return d;
}

typedef struct Chunk {
    uint32_t tag;
    const unsigned char *payload;
    size_t len;
} Chunk;

/* Name of `len` bytes into dst (NUL-terminated); -1 if too long or broken. */
static int get_name(Rd *r, char *dst, size_t cap) {
    const uint32_t n = get_u32(r);
    if (r->bad || n == 0 || n >= cap) {
        r->bad = 1;
        return -1;
    }
    if (take(r, dst, n) != 0) {
        return -1;
    }
    dst[n] = 0;
    return 0;
}

typedef struct Plan {
    double t;
    const unsigned char *blob[HEM_WORLD_MAX_MODULES];
    size_t blob_len[HEM_WORLD_MAX_MODULES];
    const unsigned char *values[HEM_WORLD_MAX_FIELDS]; /* raw f32 bytes */
    struct {
        HemCouplingStats st;
        double acc_t;
        int have_avg;
        const unsigned char *acc;
        int seen;
    } cpl[HEM_WORLD_MAX_COUPLES];
    int seen_mod[HEM_WORLD_MAX_MODULES], seen_field[HEM_WORLD_MAX_FIELDS];
} Plan;

static void f32s_from(float *dst, const unsigned char *src, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        const uint32_t v = (uint32_t)src[4 * i] | ((uint32_t)src[4 * i + 1] << 8) |
                           ((uint32_t)src[4 * i + 2] << 16) | ((uint32_t)src[4 * i + 3] << 24);
        memcpy(&dst[i], &v, 4);
    }
}

static int find_module(const HemWorld *w, const char *name) {
    for (int m = 0; m < w->nmodules; ++m) {
        if (strcmp(w->module[m].name, name) == 0) {
            return m;
        }
    }
    return -1;
}

/* Check one chunk's payload against the world and note what to apply. */
static int plan_chunk(HemWorld *w, Plan *pl, const Chunk *ch, int *have_time) {
    Rd r = {ch->payload, ch->len, 0, 0};
    char name[HEM_WORLD_NAME_MAX];
    if (ch->tag == TAG_TIME) {
        pl->t = get_f64(&r);
        if (r.bad || !(pl->t >= 0.0) || pl->t > 1e300 || *have_time) {
            return hem_world_fail(w, "checkpoint: bad time chunk");
        }
        *have_time = 1;
    } else if (ch->tag == TAG_MODL) {
        if (get_name(&r, name, sizeof name) != 0) {
            return hem_world_fail(w, "checkpoint: bad module chunk");
        }
        const int m = find_module(w, name);
        if (m < 0 || pl->seen_mod[m]) {
            return hem_world_fail(w, "checkpoint: module '%s' %s", name,
                                  m < 0 ? "is not in this world" : "appears twice");
        }
        const uint64_t len = get_u64(&r);
        if (r.bad || len != (uint64_t)(r.n - r.at)) {
            return hem_world_fail(w, "checkpoint: module '%s' state is cut short", name);
        }
        pl->blob[m] = r.p + r.at;
        pl->blob_len[m] = (size_t)len;
        pl->seen_mod[m] = 1;
        return 0;
    } else if (ch->tag == TAG_FELD) {
        if (get_name(&r, name, sizeof name) != 0) {
            return hem_world_fail(w, "checkpoint: bad field chunk");
        }
        const int f = hem_world_find_field(w, name);
        if (f < 0 || pl->seen_field[f]) {
            return hem_world_fail(w, "checkpoint: field '%s' %s", name,
                                  f < 0 ? "is not in this world" : "appears twice");
        }
        const uint64_t count = get_u64(&r);
        if (r.bad || count != (uint64_t)w->field[f].info.values ||
            count * 4u != (uint64_t)(r.n - r.at)) {
            return hem_world_fail(w, "checkpoint: field '%s' has the wrong size", name);
        }
        pl->values[f] = r.p + r.at;
        pl->seen_field[f] = 1;
        return 0;
    } else if (ch->tag == TAG_CPLG) {
        const uint32_t ci = get_u32(&r);
        if (r.bad || ci >= (uint32_t)w->ncouples || pl->cpl[ci].seen) {
            return hem_world_fail(w, "checkpoint: bad or repeated coupling chunk");
        }
        HemCouplingStats st;
        memset(&st, 0, sizeof st);
        st.energy_sent = get_f64(&r);
        st.energy_received = get_f64(&r);
        st.exchanges = (long)get_u64(&r);
        st.iterations = (long)get_u64(&r);
        st.last_change = get_f64(&r);
        const double acc_t = get_f64(&r);
        const uint32_t have = get_u32(&r);
        const uint64_t na = get_u64(&r);
        const Couple *c = &w->couple[ci];
        const uint64_t want = c->acc ? (uint64_t)w->field[c->src].info.values : 0;
        if (r.bad || have > 1u || na != want || na * 4u != (uint64_t)(r.n - r.at)) {
            return hem_world_fail(w, "checkpoint: coupling %u does not match this world", ci);
        }
        pl->cpl[ci].st = st;
        pl->cpl[ci].acc_t = acc_t;
        pl->cpl[ci].have_avg = (int)have;
        pl->cpl[ci].acc = r.p + r.at;
        pl->cpl[ci].seen = 1;
        return 0;
    } else {
        return hem_world_fail(w, "checkpoint: unknown chunk");
    }
    if (r.at != r.n) {
        return hem_world_fail(w, "checkpoint: chunk has trailing bytes");
    }
    return 0;
}

int hem_world_load_memory(HemWorld *w, const void *data, size_t size) {
    if (!w || (!data && size)) {
        return -1;
    }
    if (!w->ready) {
        return hem_world_fail(w, "set the world up before loading a checkpoint into it");
    }
    if ((uint64_t)size > CKPT_MAX_BYTES) {
        return hem_world_fail(w, "checkpoint: larger than %llu bytes",
                              (unsigned long long)CKPT_MAX_BYTES);
    }
    Rd r = {(const unsigned char *)data, size, 0, 0};
    char magic[8];
    if (take(&r, magic, 8) != 0 || memcmp(magic, "HEMWORLD", 8) != 0) {
        return hem_world_fail(w, "checkpoint: not a world checkpoint");
    }
    const uint32_t version = get_u32(&r);
    const uint32_t chunks = get_u32(&r);
    const uint32_t flags = get_u32(&r);
    const uint32_t hcrc = get_u32(&r);
    if (r.bad || hcrc != hem_crc32(0, r.p, 20)) {
        return hem_world_fail(w, "checkpoint: header is damaged");
    }
    if (version != CKPT_VERSION) {
        return hem_world_fail(w, "checkpoint: version %u is not supported (expected %u)", version,
                              CKPT_VERSION);
    }
    if (flags != 0 || chunks > CKPT_MAX_CHUNKS) {
        return hem_world_fail(w, "checkpoint: unsupported flags or too many chunks");
    }
    Plan *pl = (Plan *)calloc(1, sizeof *pl);
    if (!pl) {
        return hem_world_fail(w, "out of memory");
    }
    int rc = 0, have_time = 0, ended = 0;
    for (uint32_t k = 0; k < chunks && rc == 0; ++k) {
        const size_t start = r.at;
        const uint32_t tag = get_u32(&r);
        const uint32_t reserved = get_u32(&r);
        const uint64_t len = get_u64(&r);
        if (r.bad || reserved != 0 || len > (uint64_t)(r.n - r.at) ||
            (uint64_t)(r.n - r.at) - len < 4u) {
            rc = hem_world_fail(w, "checkpoint: chunk %u is cut short", k);
            break;
        }
        Chunk ch = {tag, r.p + r.at, (size_t)len};
        take(&r, NULL, (size_t)len);
        const uint32_t crc = get_u32(&r);
        if (r.bad || crc != hem_crc32(0, r.p + start, r.at - 4 - start)) {
            rc = hem_world_fail(w, "checkpoint: chunk %u is damaged (checksum)", k);
            break;
        }
        if (ended) {
            rc = hem_world_fail(w, "checkpoint: chunks after the end");
        } else if (tag == TAG_END) {
            ended = len == 0 ? 1 : 0;
            if (!ended) {
                rc = hem_world_fail(w, "checkpoint: bad end chunk");
            }
        } else {
            rc = plan_chunk(w, pl, &ch, &have_time);
        }
    }
    if (rc == 0 && (!ended || r.at != r.n)) {
        rc = hem_world_fail(w, "checkpoint: %s", ended ? "bytes after the end" : "no end chunk");
    }
    if (rc == 0 && !have_time) {
        rc = hem_world_fail(w, "checkpoint: no time");
    }
    for (int m = 0; m < w->nmodules && rc == 0; ++m) {
        if (w->module[m].cls->restore && !pl->seen_mod[m]) {
            rc = hem_world_fail(w, "checkpoint: module '%s' is missing", w->module[m].name);
        }
    }
    for (int f = 0; f < w->nfields && rc == 0; ++f) {
        if (!pl->seen_field[f]) {
            rc = hem_world_fail(w, "checkpoint: field '%s' is missing", w->field[f].info.name);
        }
    }
    for (int ci = 0; ci < w->ncouples && rc == 0; ++ci) {
        if (!pl->cpl[ci].seen) {
            rc = hem_world_fail(w, "checkpoint: coupling %d is missing", ci);
        }
    }
    /* everything checks: apply */
    for (int m = 0; m < w->nmodules && rc == 0; ++m) {
        if (pl->seen_mod[m] && w->module[m].cls->restore &&
            w->module[m].cls->restore(w->module[m].state, pl->blob[m], pl->blob_len[m]) != 0) {
            rc = hem_world_fail(w,
                                "checkpoint: module '%s' refused its state (the world is now "
                                "partly restored)",
                                w->module[m].name);
        }
    }
    if (rc == 0) {
        w->t = pl->t;
        for (int f = 0; f < w->nfields; ++f) {
            f32s_from(w->field[f].data, pl->values[f], w->field[f].info.values);
        }
        for (int ci = 0; ci < w->ncouples; ++ci) {
            Couple *c = &w->couple[ci];
            c->st = pl->cpl[ci].st;
            c->acc_t = pl->cpl[ci].acc_t;
            c->have_avg = pl->cpl[ci].have_avg;
            if (c->acc) {
                f32s_from(c->acc, pl->cpl[ci].acc, w->field[c->src].info.values);
            }
        }
    }
    free(pl);
    return rc;
}

/* ------------------------------------------------------------------ files */

int hem_world_save(HemWorld *w, const char *path) {
    if (!w || !path) {
        return -1;
    }
    void *data = NULL;
    size_t size = 0;
    if (hem_world_save_memory(w, &data, &size) != 0) {
        return -1;
    }
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        free(data);
        return hem_world_fail(w, "cannot write '%s'", path);
    }
    const int ok = fwrite(data, 1, size, fp) == size;
    const int closed = fclose(fp) == 0;
    free(data);
    if (!ok || !closed) {
        return hem_world_fail(w, "writing '%s' failed", path);
    }
    return 0;
}

int hem_world_load(HemWorld *w, const char *path) {
    if (!w || !path) {
        return -1;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        return hem_world_fail(w, "cannot open '%s'", path);
    }
    unsigned char *data = NULL;
    size_t n = 0, cap = 0;
    int rc = 0;
    for (;;) {
        if (n == cap) {
            const size_t ncap = cap ? cap * 2 : (size_t)1 << 16;
            if ((uint64_t)ncap > CKPT_MAX_BYTES + 1u) {
                rc = hem_world_fail(w, "checkpoint '%s' is too large", path);
                break;
            }
            unsigned char *q = (unsigned char *)realloc(data, ncap);
            if (!q) {
                rc = hem_world_fail(w, "out of memory reading '%s'", path);
                break;
            }
            data = q;
            cap = ncap;
        }
        const size_t got = fread(data + n, 1, cap - n, fp);
        n += got;
        if (got == 0) {
            if (ferror(fp)) {
                rc = hem_world_fail(w, "reading '%s' failed", path);
            }
            break;
        }
    }
    fclose(fp);
    if (rc == 0) {
        rc = hem_world_load_memory(w, data, n);
    }
    free(data);
    return rc;
}
