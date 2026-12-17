/*
 * A run's state as named parts (run_state.h).
 */
#include "io/run_state.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void say(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

void hem_state_init(HemState *st) {
    memset(st, 0, sizeof *st);
}

void hem_state_free(HemState *st) {
    if (!st) {
        return;
    }
    for (int i = 0; i < st->n; ++i) {
        free(st->part[i].data);
    }
    free(st->part);
    hem_state_init(st);
}

static int full_name(char out[HEM_STATE_NAME], const char *prefix, const char *name) {
    const int n = snprintf(out, HEM_STATE_NAME, "%s%s", prefix ? prefix : "", name ? name : "");
    return n > 0 && n < HEM_STATE_NAME ? 0 : -1;
}

const HemStatePart *hem_state_find(const HemState *st, const char *prefix, const char *name) {
    char full[HEM_STATE_NAME];
    if (!st || full_name(full, prefix, name) != 0) {
        return NULL;
    }
    for (int i = 0; i < st->n; ++i) {
        if (strcmp(st->part[i].name, full) == 0) {
            return &st->part[i];
        }
    }
    return NULL;
}

int hem_state_put(HemState *st, const char *prefix, const char *name, int f32, const void *data,
                  size_t bytes) {
    char full[HEM_STATE_NAME];
    if (st->oom || full_name(full, prefix, name) != 0 || hem_state_find(st, "", full)) {
        st->oom = 1;
        return -1;
    }
    if (st->n == st->cap) {
        const int cap = st->cap ? 2 * st->cap : 32;
        HemStatePart *p = (HemStatePart *)realloc(st->part, (size_t)cap * sizeof *p);
        if (!p) {
            st->oom = 1;
            return -1;
        }
        st->part = p;
        st->cap = cap;
    }
    void *copy = malloc(bytes ? bytes : 1);
    if (!copy) {
        st->oom = 1;
        return -1;
    }
    if (bytes) {
        if (data) {
            memcpy(copy, data, bytes);
        } else {
            memset(copy, 0, bytes);
        }
    }
    HemStatePart *p = &st->part[st->n++];
    memcpy(p->name, full, sizeof full);
    p->f32 = f32 != 0;
    p->data = copy;
    p->bytes = bytes;
    return 0;
}

int hem_state_put_f32(HemState *st, const char *prefix, const char *name, const float *v,
                      size_t count) {
    return hem_state_put(st, prefix, name, 1, v, count * sizeof(float));
}

/* 64-bit values as little-endian bytes */
static int put64(HemState *st, const char *prefix, const char *name, const void *v, size_t count) {
    unsigned char *b = (unsigned char *)malloc(count ? 8 * count : 1);
    if (!b) {
        st->oom = 1;
        return -1;
    }
    for (size_t i = 0; i < count; ++i) {
        uint64_t x;
        memcpy(&x, (const unsigned char *)v + 8 * i, 8);
        for (int k = 0; k < 8; ++k) {
            b[8 * i + (size_t)k] = (unsigned char)(x >> (8 * k));
        }
    }
    const int rc = hem_state_put(st, prefix, name, 0, b, 8 * count);
    free(b);
    return rc;
}

int hem_state_put_u64(HemState *st, const char *prefix, const char *name, const uint64_t *v,
                      size_t count) {
    return put64(st, prefix, name, v, count);
}

int hem_state_put_f64(HemState *st, const char *prefix, const char *name, const double *v,
                      size_t count) {
    return put64(st, prefix, name, v, count);
}

int hem_state_check(const HemState *st, const char *prefix, const char *name, int f32, size_t bytes,
                    char *err, size_t n) {
    const HemStatePart *p = hem_state_find(st, prefix, name);
    if (!p) {
        say(err, n, "the saved run has no '%s%s'", prefix ? prefix : "", name);
        return -1;
    }
    if ((p->f32 != 0) != (f32 != 0) || p->bytes != bytes) {
        say(err, n, "the saved run's '%s' does not fit this run (%zu bytes, %zu wanted)", p->name,
            p->bytes, bytes);
        return -1;
    }
    return 0;
}

int hem_state_get(const HemState *st, const char *prefix, const char *name, int f32, void *out,
                  size_t bytes, char *err, size_t n) {
    if (hem_state_check(st, prefix, name, f32, bytes, err, n) != 0) {
        return -1;
    }
    if (bytes) {
        memcpy(out, hem_state_find(st, prefix, name)->data, bytes);
    }
    return 0;
}

int hem_state_get_f32(const HemState *st, const char *prefix, const char *name, float *out,
                      size_t count, char *err, size_t n) {
    return hem_state_get(st, prefix, name, 1, out, count * sizeof(float), err, n);
}

static int get64(const HemState *st, const char *prefix, const char *name, void *out, size_t count,
                 char *err, size_t n) {
    if (hem_state_check(st, prefix, name, 0, 8 * count, err, n) != 0) {
        return -1;
    }
    const unsigned char *b = (const unsigned char *)hem_state_find(st, prefix, name)->data;
    for (size_t i = 0; i < count; ++i) {
        uint64_t x = 0;
        for (int k = 7; k >= 0; --k) {
            x = (x << 8) | b[8 * i + (size_t)k];
        }
        memcpy((unsigned char *)out + 8 * i, &x, 8);
    }
    return 0;
}

int hem_state_get_u64(const HemState *st, const char *prefix, const char *name, uint64_t *out,
                      size_t count, char *err, size_t n) {
    return get64(st, prefix, name, out, count, err, n);
}

int hem_state_get_f64(const HemState *st, const char *prefix, const char *name, double *out,
                      size_t count, char *err, size_t n) {
    return get64(st, prefix, name, out, count, err, n);
}

int hem_state_finite(const HemState *st) {
    for (int i = 0; st && i < st->n; ++i) {
        const HemStatePart *p = &st->part[i];
        if (!p->f32) {
            continue;
        }
        const unsigned char *b = (const unsigned char *)p->data;
        for (size_t k = 0; k + 4 <= p->bytes; k += 4) {
            uint32_t u;
            memcpy(&u, b + k, 4);
            if ((u & 0x7F800000u) == 0x7F800000u) {
                return 0;
            }
        }
    }
    return 1;
}

uint64_t hem_state_bytes(const HemState *st) {
    uint64_t total = 0;
    for (int i = 0; st && i < st->n; ++i) {
        total += st->part[i].bytes;
    }
    return total;
}
