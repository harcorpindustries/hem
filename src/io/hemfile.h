/*
 * The .hem container (docs/hem-format.md): a fixed header with the format version, chunks
 * compressed with Zstandard (RFC 8878), a JSON (RFC 8259) manifest that lists every chunk with
 * its SHA-256 digest (FIPS 180-4), and a fixed trailer that points at the manifest.
 *
 * This layer knows nothing about projects: it stores named chunks (bytes, JSON text, or
 * little-endian IEEE 754 binary32 arrays) and a free-form "meta" object, and reads them back.
 * The project layer (src/project) decides which chunks a project has.
 *
 * Reading treats the file as untrusted: every size, count, offset, name and digest is checked
 * against the limits below before anything is used, chunks are decoded into buffers of the
 * size the manifest states and no larger, binary32 data must be finite, and a damaged file is
 * refused with a message that says what is wrong. A file opens without reading its chunks;
 * each chunk is read (and checked) when it is asked for, so a large file opens at once.
 *
 * Writing goes to "<path>.part" next to the target. hem_file_writer_finish() writes the
 * manifest and trailer, flushes the file to the disk, reads it back and checks every chunk,
 * and only then renames it over the target. A full disk or a crash never leaves a damaged
 * file at the target path: the old file stays as it was.
 *
 * Neither object is thread-safe; use one per thread.
 */
#ifndef HEM_IO_HEMFILE_H
#define HEM_IO_HEMFILE_H

#include <stddef.h>
#include <stdint.h>

struct cJSON;

/* The format version this code writes and the newest it reads (Semantic Versioning 2.0.0:
 * a newer minor version only adds what older readers may ignore). */
#define HEM_FILE_MAJOR 1
#define HEM_FILE_MINOR 0
#define HEM_FILE_PATCH 0

#define HEM_FILE_MEDIA_TYPE "application/vnd.harcorp.hem"
#define HEM_FILE_EXTENSION  ".hem"

/* Limits every reader applies (docs/hem-format.md, "Limits"). */
#define HEM_FILE_HEADER_BYTES   16u
#define HEM_FILE_TRAILER_BYTES  64u
#define HEM_FILE_MAX_BYTES      ((uint64_t)1 << 40) /* 1 TiB */
#define HEM_FILE_MAX_CHUNK      ((uint64_t)1 << 36) /* 64 GiB decoded */
#define HEM_FILE_MAX_CHUNKS     65536
#define HEM_FILE_MAX_MANIFEST   ((uint64_t)16 << 20) /* 16 MiB of JSON */
#define HEM_FILE_MAX_NAME       128                  /* bytes in a chunk name */
#define HEM_FILE_MAX_JSON_CHUNK ((uint64_t)64 << 20) /* JSON chunks are parsed whole */

/** What a chunk holds. */
typedef enum HemFileDtype {
    HEM_FILE_BYTES = 0, /* opaque bytes */
    HEM_FILE_JSON,      /* UTF-8 JSON text */
    HEM_FILE_F32,       /* little-endian IEEE 754 binary32 values, all finite */
    HEM_FILE_DTYPE_UNKNOWN
} HemFileDtype;

/** How a chunk is transformed before compression. */
typedef enum HemFileFilter {
    HEM_FILE_FILTER_NONE = 0,
    HEM_FILE_FILTER_SHUFFLE4, /* bytes grouped by significance (lossless, binary32 arrays) */
    HEM_FILE_FILTER_QUANT,    /* binary32 kept within an absolute error bound: whole multiples
                                 of twice the bound as 32-bit integers, then shuffled (lossy;
                                 recordings only) */
    HEM_FILE_FILTER_UNKNOWN
} HemFileFilter;

typedef enum HemFileCodec {
    HEM_FILE_CODEC_ZSTD = 0,
    HEM_FILE_CODEC_NONE, /* stored as is (data that is already compressed) */
    HEM_FILE_CODEC_UNKNOWN
} HemFileCodec;

/** A chunk as the manifest lists it. */
typedef struct HemFileChunk {
    char name[HEM_FILE_MAX_NAME + 1];
    HemFileDtype dtype;
    HemFileFilter filter;
    HemFileCodec codec;
    uint64_t offset; /* first byte in the file */
    uint64_t stored; /* bytes in the file */
    uint64_t size;   /* bytes once decoded */
    unsigned char sha256[32];
    int required;              /* a reader that cannot decode it must refuse the file */
    int usable;                /* this reader knows its dtype, filter and codec */
    const struct cJSON *attrs; /* the entry's "attrs" object, or NULL (owned by the file) */
    double error_bound;        /* quant: every value is within this of what was written */
} HemFileChunk;

/* ------------------------------------------------------------------ reading */

typedef struct HemFile HemFile;

/** Open a file and check its header, trailer and manifest (not its chunks). NULL with the
 *  reason in `err` on failure. */
HemFile *hem_file_open(const char *path, char *err, size_t err_size);
/** The same over `size` bytes in memory; they are borrowed and must outlive the HemFile. */
HemFile *hem_file_open_memory(const void *data, size_t size, char *err, size_t err_size);
void hem_file_close(HemFile *f);

/** The file's format version (major, minor, patch) and the HEM that wrote it ("HEM 1.10.0"). */
void hem_file_version(const HemFile *f, int version[3]);
const char *hem_file_writer_name(const HemFile *f);
/** The manifest's "meta" object (never NULL: an empty object when the file has none) and its
 *  "created" and "modified" times (RFC 3339, UTC). Owned by the file. */
const struct cJSON *hem_file_meta(const HemFile *f);
const char *hem_file_created(const HemFile *f);
const char *hem_file_modified(const HemFile *f);
/** Size of the whole file in bytes. */
uint64_t hem_file_size(const HemFile *f);

int hem_file_chunk_count(const HemFile *f);
const HemFileChunk *hem_file_chunk(const HemFile *f, int i);
/** Index of the chunk called `name`, or -1. */
int hem_file_find(const HemFile *f, const char *name);

/** Decode chunk `i` into `out` (exactly chunk->size bytes; `cap` must be at least that):
 *  checks its digest and, for binary32 data, that every value is finite. A binary32 chunk is
 *  returned as host floats. 0, or -1 with the reason. */
int hem_file_read(HemFile *f, int i, void *out, uint64_t cap, char *err, size_t err_size);
/** The same into a new buffer (free with free()), refusing chunks larger than `max_bytes`.
 *  A JSON chunk gets a terminating NUL after its `size` bytes. NULL with the reason. */
void *hem_file_read_alloc(HemFile *f, int i, uint64_t max_bytes, size_t *size, char *err,
                          size_t err_size);
/** Read chunk `name` as JSON (parsed; free with cJSON_Delete). NULL with the reason. */
struct cJSON *hem_file_read_json(HemFile *f, const char *name, char *err, size_t err_size);
/** Read and check every usable chunk. 0, or -1 with the first problem. */
int hem_file_verify(HemFile *f, char *err, size_t err_size);

/* ------------------------------------------------------------------ writing */

typedef struct HemFileWriter HemFileWriter;

/** What hem_file_add() stores. */
typedef struct HemFileSpec {
    const char *name;     /* unique; letters, digits and . _ - / (docs/hem-format.md) */
    HemFileDtype dtype;   /* HEM_FILE_F32: `data` is host floats, `size` a multiple of 4 */
    HemFileFilter filter; /* HEM_FILE_FILTER_SHUFFLE4 needs size a multiple of 4 */
    HemFileCodec codec;
    int required;
    const struct cJSON *attrs; /* optional object stored with the entry (copied), or NULL */
    double error_bound;        /* HEM_FILE_FILTER_QUANT: the absolute bound (> 0) */
} HemFileSpec;

/** Start writing `path` (through "<path>.part"). NULL with the reason. */
HemFileWriter *hem_file_writer_create(const char *path, char *err, size_t err_size);
/** Start writing to memory (hem_file_writer_take() hands the bytes over). */
HemFileWriter *hem_file_writer_memory(void);
/** Zstandard level for the chunks added from now on (1..19; 3 unless set). */
void hem_file_writer_level(HemFileWriter *w, int level);
/** Keep the "created" time of the file being replaced (RFC 3339 UTC; ignored otherwise). */
void hem_file_writer_created(HemFileWriter *w, const char *created);
/** Add one chunk. 0, or -1 with the reason (the writer then refuses everything but abort). */
int hem_file_add(HemFileWriter *w, const HemFileSpec *spec, const void *data, size_t size,
                 char *err, size_t err_size);
/** Shorthands: JSON text (compressed), binary32 values (shuffled, compressed). */
int hem_file_add_json(HemFileWriter *w, const char *name, const char *json, int required, char *err,
                      size_t err_size);
int hem_file_add_f32(HemFileWriter *w, const char *name, const float *v, size_t count,
                     const struct cJSON *attrs, int required, char *err, size_t err_size);
/** Binary32 values kept within `bound` (absolute; 0: losslessly, as hem_file_add_f32). The
 *  bound goes into the entry's attrs as "error_bound", so every reader can show it. */
int hem_file_add_f32_bounded(HemFileWriter *w, const char *name, const float *v, size_t count,
                             double bound, const struct cJSON *attrs, int required, char *err,
                             size_t err_size);
/** A chunk encoded apart from any writer (filtered, compressed, its digest taken), so the
 *  work can run on another thread while a run goes on; hem_file_add_encoded then writes it. */
typedef struct HemFileBlob {
    unsigned char *data; /* `stored` bytes as they go into the file (malloc'd) */
    size_t stored;
    uint64_t size; /* bytes once decoded */
    unsigned char sha256[32];
    HemFileDtype dtype;
    HemFileFilter filter;
    HemFileCodec codec;
    double error_bound;
} HemFileBlob;

/** Encode a chunk as hem_file_add would (its name is checked, not used) at Zstandard
 *  `level`. Thread-safe: no writer involved. 0, or -1 with the reason. */
int hem_file_encode(const HemFileSpec *spec, const void *data, size_t size, int level,
                    HemFileBlob *out, char *err, size_t err_size);
void hem_file_blob_free(HemFileBlob *b);
/** Add an encoded chunk under `name`. 0, or -1 with the reason. */
int hem_file_add_encoded(HemFileWriter *w, const char *name, int required,
                         const struct cJSON *attrs, const HemFileBlob *b, char *err,
                         size_t err_size);
/** Write the manifest (with a copy of `meta`, an object or NULL) and trailer, then, for a
 *  file, flush it to the disk, check it and rename it over the target. The writer is freed
 *  either way. 0, or -1 with the reason (the target is left as it was). */
int hem_file_writer_finish(HemFileWriter *w, const struct cJSON *meta, char *err, size_t err_size);
/** hem_file_writer_finish() for a memory writer, handing over the bytes (free with free()). */
int hem_file_writer_take(HemFileWriter *w, const struct cJSON *meta, void **data, size_t *size,
                         char *err, size_t err_size);
/** Give up: the partial file is removed, the target is untouched. */
void hem_file_writer_abort(HemFileWriter *w);

/* ------------------------------------------------------------------ helpers */

/** "zstd", "none"... the names the manifest uses; NULL past the end. */
const char *hem_file_dtype_name(HemFileDtype d);
const char *hem_file_filter_name(HemFileFilter f);
const char *hem_file_codec_name(HemFileCodec c);
/** 1 when `name` is a valid chunk name. */
int hem_file_name_ok(const char *name);
/** Compare "a.b.c" version strings: <0, 0, >0; -2 when either is not a version. */
int hem_file_version_cmp(const char *a, const char *b);
/** The time now as RFC 3339 in UTC ("2026-12-16T09:30:00Z"). */
void hem_file_time_now(char out[32]);
/** 1 when `s` is an RFC 3339 UTC time as hem_file_time_now writes. */
int hem_file_time_ok(const char *s);

#endif
