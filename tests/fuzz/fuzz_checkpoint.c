/*
 * Fuzz target: world checkpoints (hem_world_load_memory, src/world/checkpoint.c) and the
 * module states inside them (the heat and acoustics restore functions). The world is the
 * heated duct of examples/world/acoustics_heated_duct.json on the CPU, set up once and
 * stepped once, and its own checkpoint is the starting point.
 *
 * The first byte picks how the rest of the input is used:
 *   even: the rest is a checkpoint file;
 *   odd:  the rest is a list of edits (4-byte little-endian offset, 1-byte value) applied to
 *         the world's own checkpoint (no edits: the checkpoint as saved).
 * Either way the header and chunk checksums are recomputed before loading, so the fuzzer
 * gets past them to the parts that read the data.
 */
#include "fuzz.h"

#include "hem/scene.h"
#include "hem/world.h"
#include "platform/thread.h"
#include "world/world_internal.h"

static const char k_scene[] =
    "{\"schema_version\":2,\"name\":\"Heated duct\","
    "\"domain\":{\"min\":0,\"max\":1,\"cell\":0.1},\"time\":{\"steps\":1},"
    "\"world\":{\"window\":0.01,\"end_time\":0.5},"
    "\"regions\":[{\"name\":\"duct\",\"min\":[0,0,0],\"max\":[0.5,0.2,0.02],\"cell\":0.02},"
    "{\"name\":\"hot\",\"min\":[0,0,0],\"max\":[0.5,0.1,0.02],\"cell\":0.02}],"
    "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"hot\",\"background\":\"air\","
    "\"device\":\"cpu\",\"initial_temperature\":330},"
    "{\"name\":\"ac\",\"kind\":\"acoustics\",\"region\":\"duct\",\"device\":\"cpu\","
    "\"speed_margin\":1.2,\"sources\":[{\"kind\":\"plane\",\"axis\":\"x\","
    "\"position\":[0.05,0.1,0.01],\"velocity\":1e-4,\"signal\":\"gaussian\",\"frequency\":1200}],"
    "\"probes\":[{\"name\":\"mic\",\"position\":[0.01,0.05,0.01]}]}],"
    "\"couplings\":[{\"from\":\"heat.T\",\"to\":\"ac.temperature\",\"fill\":293.15}]}";

static HemWorld *g_world;
static unsigned char *g_saved;
static size_t g_saved_size;

static void setup(void) {
    static HemScene scene; /* kept for the world's lifetime (the whole run) */
    char err[512];
    if (hem_scene_parse_json(k_scene, &scene, err, sizeof err) != 0) {
        fprintf(stderr, "scene: %s\n", err);
        abort();
    }
    g_world = hem_world_build(&scene, err, sizeof err);
    if (!g_world) {
        fprintf(stderr, "world: %s\n", err);
        abort();
    }
    if (hem_world_step(g_world, 0.01) != 0) {
        fprintf(stderr, "step: %s\n", hem_world_error(g_world));
        abort();
    }
    void *p = NULL;
    if (hem_world_save_memory(g_world, &p, &g_saved_size) != 0) {
        fprintf(stderr, "save: %s\n", hem_world_error(g_world));
        abort();
    }
    g_saved = (unsigned char *)p;
}

static uint32_t rd32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)(v & 0xFFu);
    p[1] = (unsigned char)((v >> 8) & 0xFFu);
    p[2] = (unsigned char)((v >> 16) & 0xFFu);
    p[3] = (unsigned char)((v >> 24) & 0xFFu);
}

/* Header: magic (8), version, chunks, flags, CRC of the 20 bytes before it. Chunk: tag,
 * reserved, length (8), payload, CRC of everything before it in the chunk. */
static void fix_checksums(unsigned char *b, size_t n) {
    if (n < 24) {
        return;
    }
    wr32(b + 20, hem_crc32(0, b, 20));
    const uint32_t chunks = rd32(b + 12);
    size_t at = 24;
    for (uint32_t k = 0; k < chunks && k < 4096; ++k) {
        if (n - at < 16) {
            return;
        }
        const uint64_t len = (uint64_t)rd32(b + at + 8) | ((uint64_t)rd32(b + at + 12) << 32);
        if (len > (uint64_t)(n - at - 16) || (uint64_t)(n - at - 16) - len < 4u) {
            return;
        }
        const size_t end = at + 16 + (size_t)len;
        wr32(b + end, hem_crc32(0, b + at, end - at));
        at = end + 4;
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static HemOnce once = HEM_ONCE_INIT;
    hem_once(&once, setup);
    const int edit = size == 0 || (data[0] & 1u);
    const uint8_t *rest = size ? data + 1 : data;
    const size_t nrest = size ? size - 1 : 0;
    const size_t n = edit ? g_saved_size : nrest;
    unsigned char *b = (unsigned char *)malloc(n ? n : 1);
    if (!b) {
        return 0;
    }
    if (edit) {
        memcpy(b, g_saved, n);
        for (size_t k = 0; k + 5 <= nrest; k += 5) {
            b[rd32(rest + k) % n] = rest[k + 4];
        }
    } else if (n) {
        memcpy(b, rest, n);
    }
    fix_checksums(b, n);
    (void)hem_world_load_memory(g_world, b, n);
    free(b);
    return 0;
}
