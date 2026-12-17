/*
 * A run's state as named parts (run_state.c): what a solver hands over to be saved in a
 * project (src/project) and takes back to resume, bit for bit. Each part is binary32 values
 * (field data, saved as little-endian IEEE 754 binary32 and checked to be finite) or bytes
 * (counters, positions in binary64, random-number state), copied in and owned by the state.
 *
 * Solvers write their parts with hem_state_put_* and read them with hem_state_get_*, which
 * refuse a part that is missing or of another size, so a state from another scene, grid or
 * build never lands in a solver half way: a solver checks every part before it changes
 * anything.
 */
#ifndef HEM_IO_RUN_STATE_H
#define HEM_IO_RUN_STATE_H

#include <stddef.h>
#include <stdint.h>

#define HEM_STATE_NAME 96

typedef struct HemStatePart {
    char name[HEM_STATE_NAME];
    int f32;    /* binary32 values (else bytes) */
    void *data; /* owned */
    size_t bytes;
} HemStatePart;

typedef struct HemState {
    HemStatePart *part;
    int n, cap;
    int oom; /* a put ran out of memory: the state is incomplete */
} HemState;

void hem_state_init(HemState *st);
void hem_state_free(HemState *st);

/** Add a part (copied); `name` is prefixed with `prefix` (may be ""). A NULL `data` with
 *  `bytes` > 0 adds zeros. Returns 0, or -1 (and st->oom) when out of memory or the name is too
 *  long or taken. */
int hem_state_put(HemState *st, const char *prefix, const char *name, int f32, const void *data,
                  size_t bytes);
int hem_state_put_f32(HemState *st, const char *prefix, const char *name, const float *v,
                      size_t count);
/** Small values packed as bytes: unsigned and signed 64-bit integers and binary64 numbers. */
int hem_state_put_u64(HemState *st, const char *prefix, const char *name, const uint64_t *v,
                      size_t count);
int hem_state_put_f64(HemState *st, const char *prefix, const char *name, const double *v,
                      size_t count);

/** The part called prefix+name, or NULL. */
const HemStatePart *hem_state_find(const HemState *st, const char *prefix, const char *name);
/** Copy part prefix+name into `out`, which must be exactly `bytes` long (and of the same kind,
 *  binary32 or not). 0, or -1 with a message. */
int hem_state_get(const HemState *st, const char *prefix, const char *name, int f32, void *out,
                  size_t bytes, char *err, size_t err_size);
int hem_state_get_f32(const HemState *st, const char *prefix, const char *name, float *out,
                      size_t count, char *err, size_t err_size);
int hem_state_get_u64(const HemState *st, const char *prefix, const char *name, uint64_t *out,
                      size_t count, char *err, size_t err_size);
int hem_state_get_f64(const HemState *st, const char *prefix, const char *name, double *out,
                      size_t count, char *err, size_t err_size);
/** Check part prefix+name exists with exactly `bytes` bytes of the kind. 0, or -1 with a
 *  message. */
int hem_state_check(const HemState *st, const char *prefix, const char *name, int f32, size_t bytes,
                    char *err, size_t err_size);

/** 1 when every binary32 part holds finite values only (a run that has gone unstable holds
 *  NaN or infinity and cannot be saved). */
int hem_state_finite(const HemState *st);

/** Total bytes of all parts. */
uint64_t hem_state_bytes(const HemState *st);

#endif
