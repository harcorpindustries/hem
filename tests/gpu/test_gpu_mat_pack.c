/*
 * Packed material indices on the GPU (src/fdtd/mat_pack.c).
 *
 *   test_gpu_mat_pack --unit          (unit) the layout chosen for each entry count, pack and
 *                                     unpack round trips for every layout (node counts that
 *                                     do not fill the last word included), indices that do
 *                                     not fit refused, the GPU memory estimate, and the WGSL
 *                                     edits present in fdtd.wgsl and reduce.wgsl
 *   test_gpu_mat_pack --gpu DIR       (gpu) each scene run with every layout that holds its
 *                                     entries, with and without the tiled kernels, against
 *                                     the unpacked layout (8 bits, one word per node): E, H,
 *                                     probes, port voltages, DFT monitors and the field
 *                                     energy summed on the GPU are equal bit for bit. Scenes
 *                                     from DIR (the examples) cover plane waves, conformal
 *                                     PEC, thin wires, ports, Drude media and particles;
 *                                     generated scenes have 20 materials (5 bits) and 255
 *                                     materials plus a port, 256 entries, the most the setup
 *                                     allows (8 bits).
 */
#include "embed/fdtd_wgsl.h"
#include "embed/reduce_wgsl.h"
#include "fdtd/fdtd.h"
#include "fdtd/fdtd_gpu.h"
#include "gpu/gpu_context.h"
#include "hem/hem.h"
#include "hem_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* a small deterministic generator (xorshift32) */
static uint32_t rng(uint32_t *s) {
    *s ^= *s << 13;
    *s ^= *s >> 17;
    *s ^= *s << 5;
    return *s;
}

static void test_unit(void) {
    /* the narrowest layout that holds the entries */
    static const struct {
        uint32_t n, bits, log2;
    } want[] = {{0, 1, 3}, {1, 1, 3},  {2, 1, 3},  {3, 2, 2},   {4, 2, 2},
                {5, 5, 1}, {32, 5, 1}, {33, 8, 0}, {256, 8, 0}, {1000, 8, 0}};
    for (size_t i = 0; i < sizeof want / sizeof want[0]; ++i) {
        const HemMatPack f = hem_mat_pack_for(want[i].n, 0);
        CHECK(f.bits == want[i].bits && f.log2 == want[i].log2);
    }
    /* forced widths: used where they hold the entries, else the widest */
    CHECK(hem_mat_pack_for(3, 8).bits == 8);
    CHECK(hem_mat_pack_for(3, 5).bits == 5 && hem_mat_pack_for(3, 5).log2 == 1);
    CHECK(hem_mat_pack_for(3, 1).bits == 8);
    CHECK(hem_mat_pack_for(40, 5).bits == 8);
    CHECK(hem_mat_pack_for(3, 7).bits == 2); /* not a width: chosen */
    /* every layout: random indices round trip; the word count; unused bits stay zero */
    static const uint32_t widths[4] = {1, 2, 5, 8};
    uint32_t seed = 12345u;
    for (int k = 0; k < 4; ++k) {
        const HemMatPack f = hem_mat_pack_for(1u << widths[k], widths[k]);
        CHECK(f.bits == widths[k]);
        CHECK(3u * f.bits * (1u << f.log2) <= 32u);
        for (uint64_t n = 1; n <= 37; n += 3) {
            uint32_t ids[37], back = 0;
            const uint64_t words = hem_mat_pack_words(f, n);
            CHECK(words == (n + ((uint64_t)1 << f.log2) - 1u) >> f.log2);
            uint32_t packed[40];
            memset(packed, 0xA5, sizeof packed);
            for (uint64_t c = 0; c < n; ++c) {
                const uint32_t m = (1u << f.bits) - 1u;
                ids[c] = (rng(&seed) & m) | (rng(&seed) & m) << 8 | (rng(&seed) & m) << 16;
            }
            ids[0] = ((1u << f.bits) - 1u) * 0x010101u; /* the largest index everywhere */
            CHECK(hem_mat_pack(f, ids, n, packed) == 0);
            for (uint64_t c = 0; c < n; ++c) {
                back |= hem_mat_unpack(f, packed, c) ^ ids[c];
            }
            CHECK(back == 0);
            CHECK(packed[words] == 0xA5A5A5A5u); /* nothing written past the words */
            if (f.bits != 8u && (n & (((uint64_t)1 << f.log2) - 1u))) {
                /* the unused slots of the last word are zero */
                const uint32_t used = 3u * f.bits * (uint32_t)(n & (((uint64_t)1 << f.log2) - 1u));
                CHECK((packed[words - 1] >> used) == 0u);
            }
        }
        if (f.bits != 8u) {
            /* an index that does not fit is refused */
            uint32_t big[2], out[2];
            big[0] = 0u;
            big[1] = (1u << f.bits) << 8;
            CHECK(hem_mat_pack(f, big, 2, out) == -1);
            big[1] = 1u << 24; /* byte 3 is not an index */
            CHECK(hem_mat_pack(f, big, 2, out) == -1);
        }
    }
    /* the unpacked layout is the setup's words, byte 3 included */
    {
        const HemMatPack f = {8u, 0u};
        const uint32_t ids[3] = {0x00010203u, 0xFF000000u, 0x00FFFFFFu};
        uint32_t out[3];
        CHECK(hem_mat_pack(f, ids, 3, out) == 0 && memcmp(out, ids, sizeof ids) == 0);
        CHECK(hem_mat_unpack(f, out, 1) == 0xFF000000u);
    }
    /* the memory estimate counts the packed words */
    {
        HemFdtdSetup s;
        memset(&s, 0, sizeof s);
        s.n = 1000;
        s.n_coef = 3; /* 2 bits, 4 nodes per word */
        const uint64_t packed = hem_fdtd_setup_gpu_bytes(&s);
        s.mat_bits = 8;
        const uint64_t full = hem_fdtd_setup_gpu_bytes(&s);
        CHECK(full - packed == 2u * 1000u * 4u - 2u * 250u * 4u);
    }
    /* the shaders carry the lines the variants edit, and each variant changes them */
    const char *const src[2] = {hem_embed_fdtd_wgsl, hem_embed_reduce_wgsl};
    for (int i = 0; i < 2; ++i) {
        CHECK(strstr(src[i], "const MAT_BITS: u32 = 8u; // @mat-bits") != NULL);
        CHECK(strstr(src[i], "const MAT_LOG2: u32 = 0u; // @mat-log2") != NULL);
        const HemMatPack f = {5u, 1u};
        char *v = hem_fdtd_mat_variant(src[i], f);
        CHECK(v && strstr(v, "const MAT_BITS: u32 = 5u; // @mat-bits") != NULL);
        CHECK(v && strstr(v, "const MAT_LOG2: u32 = 1u; // @mat-log2") != NULL);
        CHECK(v && strstr(v, "= 8u; // @mat-bits") == NULL);
        free(v);
    }
}

/* ------------------------------------------------------------------ GPU */

#define STEPS 30u

typedef struct Out {
    float *E, *H, *P, *V, *D;
    size_t nf, np, nv, nd;
    double energy;
    HemMatPack mat;
} Out;

static void out_free(Out *o) {
    free(o->E);
    free(o->H);
    free(o->P);
    free(o->V);
    free(o->D);
    memset(o, 0, sizeof *o);
}

static int run(HemGpu *gpu, const HemFdtdSetup *s, Out *o) {
    memset(o, 0, sizeof *o);
    HemFdtdGpu g;
    if (hem_fdtd_gpu_init(&g, gpu, s) != 0) {
        fprintf(stderr, "init: %s\n", g.error);
        return -1;
    }
    o->mat = g.mat;
    o->nf = 3u * (size_t)s->n;
    o->np = (size_t)s->steps * s->nprobe;
    o->nv = (size_t)s->steps * s->nport;
    o->nd = (size_t)s->dft_count;
    o->E = (float *)malloc(o->nf * sizeof(float));
    o->H = (float *)malloc(o->nf * sizeof(float));
    o->P = (float *)calloc(o->np ? o->np : 1u, sizeof(float));
    o->V = (float *)calloc(o->nv ? o->nv : 1u, sizeof(float));
    o->D = (float *)calloc(o->nd ? o->nd : 1u, sizeof(float));
    int rc = !o->E || !o->H || !o->P || !o->V || !o->D;
    if (!rc) {
        /* start from fields that are not zero anywhere, so every node's coefficients count
         * from the first step on (the scenes' own sources start later) */
        uint32_t seed = 2463534242u;
        for (size_t i = 0; i < o->nf; ++i) {
            o->E[i] = (float)((int32_t)rng(&seed) >> 8) * (1.0f / 8388608.0f);
            o->H[i] = (float)((int32_t)rng(&seed) >> 8) * (1.0f / 67108864.0f);
        }
        wgpuQueueWriteBuffer(gpu->queue, g.E, 0, o->E, o->nf * sizeof(float));
        wgpuQueueWriteBuffer(gpu->queue, g.H, 0, o->H, o->nf * sizeof(float));
    }
    rc = rc || hem_fdtd_gpu_run(&g, STEPS) != 0 || hem_fdtd_gpu_read_fields(&g, o->E, o->H) != 0;
    rc = rc || (o->np && hem_fdtd_gpu_read_probes(&g, o->P) != 0);
    rc = rc || (o->nv && hem_fdtd_gpu_read_ports(&g, o->V) != 0);
    rc = rc || (o->nd && hem_fdtd_gpu_read_dft(&g, o->D) != 0);
    rc = rc || hem_fdtd_gpu_field_energy(&g, &o->energy) != 0;
    if (rc) {
        fprintf(stderr, "run: %s\n", g.error);
    }
    hem_fdtd_gpu_destroy(&g);
    return rc ? -1 : 0;
}

static int same(const Out *a, const Out *b) {
    return memcmp(a->E, b->E, a->nf * sizeof(float)) == 0 &&
           memcmp(a->H, b->H, a->nf * sizeof(float)) == 0 &&
           memcmp(a->P, b->P, a->np * sizeof(float)) == 0 &&
           memcmp(a->V, b->V, a->nv * sizeof(float)) == 0 &&
           memcmp(a->D, b->D, a->nd * sizeof(float)) == 0 &&
           memcmp(&a->energy, &b->energy, sizeof a->energy) == 0;
}

/* Every layout that holds the scene's entries, tiled and not, against the unpacked layout. */
static void check_scene(HemGpu *gpu, const char *name, HemScene *sc) {
    HemFdtdSetup s;
    char err[256];
    if (hem_fdtd_setup_build(sc, &s, err, sizeof err) != 0) {
        fprintf(stderr, "[%s] setup: %s\n", name, err);
        CHECK(0);
        return;
    }
    const int tiling = gpu->tiling;
    gpu->tiling = 0;
    const HemMatPack chosen = hem_fdtd_mat_pack(&s);
    s.mat_bits = 8u;
    Out ref;
    CHECK(run(gpu, &s, &ref) == 0);
    printf("[%s] %llu nodes, %u entries: chosen %u bits, %u nodes per word\n", name,
           (unsigned long long)s.n, s.n_coef, chosen.bits, 1u << chosen.log2);
    size_t nonzero = 0;
    for (size_t i = 0; ref.E && i < ref.nf; ++i) {
        nonzero += ref.E[i] != 0.0f;
    }
    CHECK(nonzero > ref.nf / 4u); /* the comparison sees fields */
    static const uint32_t widths[4] = {1, 2, 5, 8};
    for (int tiled = 0; tiled < 2; ++tiled) {
        gpu->tiling = tiled;
        for (int k = 0; k < 4; ++k) {
            if (s.n_coef > (1u << widths[k]) || (!tiled && widths[k] == 8u)) {
                continue;
            }
            s.mat_bits = widths[k];
            Out o;
            const int ok = run(gpu, &s, &o) == 0;
            CHECK(ok);
            CHECK(o.mat.bits == widths[k]);
            const int eq = ok && ref.E && same(&o, &ref);
            printf("[%s] %u bits%s: %s\n", name, widths[k], tiled ? ", tiled" : "",
                   eq ? "bit-identical" : "DIFFERENT");
            CHECK(eq);
            out_free(&o);
        }
    }
    gpu->tiling = tiling;
    out_free(&ref);
    hem_fdtd_setup_free(&s);
}

static void check_file(HemGpu *gpu, const char *dir, const char *file) {
    char path[1024], err[256];
    snprintf(path, sizeof path, "%s/%s", dir, file);
    HemScene sc;
    if (hem_scene_load_json(path, &sc, err, sizeof err) != 0) {
        fprintf(stderr, "%s: %s\n", path, err);
        CHECK(0);
        return;
    }
    check_scene(gpu, file, &sc);
    hem_scene_free(&sc);
}

/* `count` materials in slabs along z (every 4th with a Lorentz pole), a dipole, a port and a
 * probe, in a 24 x 24 x (count + 16) cell box. */
static char *many_materials(int count) {
    const size_t cap = 4096u + (size_t)count * 320u;
    char *t = (char *)malloc(cap);
    if (!t) {
        return NULL;
    }
    const double d = 0.001, z1 = (double)(count + 16) * d;
    size_t o = (size_t)snprintf(
        t, cap,
        "{\"schema_version\":1,\"domain\":{\"min\":[0,0,0],\"max\":[0.024,0.024,%.6f],"
        "\"cell\":0.001},\"time\":{\"steps\":200},\"boundaries\":\"cpml\","
        "\"pml\":{\"cells\":6},\"materials\":[",
        z1);
    for (int m = 0; m < count; ++m) {
        o +=
            (size_t)snprintf(t + o, cap - o, "%s{\"name\":\"m%d\",\"eps_r\":%.3f,\"sigma\":%.4f%s}",
                             m ? "," : "", m, 1.5 + 0.05 * m, 0.001 * (m % 7),
                             m % 4 == 3 ? ",\"poles\":[{\"type\":\"lorentz\",\"f0\":2e10,"
                                          "\"delta_eps\":0.5,\"gamma\":1e9}]"
                                        : "");
    }
    o += (size_t)snprintf(t + o, cap - o, "],\"objects\":[");
    for (int m = 0; m < count; ++m) {
        o += (size_t)snprintf(t + o, cap - o,
                              "%s{\"name\":\"s%d\",\"type\":\"box\",\"material\":\"m%d\","
                              "\"min\":[0.004,0.004,%.6f],\"max\":[0.020,0.020,%.6f]}",
                              m ? "," : "", m, m, (8.0 + m) * d, (9.0 + m) * d);
    }
    snprintf(t + o, cap - o,
             "],\"sources\":[{\"name\":\"d\",\"component\":\"Ez\",\"position\":[0.012,0.012,"
             "0.004],\"waveform\":{\"type\":\"gaussian\",\"f_max\":3e10}}],"
             "\"ports\":[{\"name\":\"P1\",\"direction\":\"z\",\"min\":[0.006,0.006,0.002],"
             "\"max\":[0.006,0.006,0.004],\"impedance\":50,\"excite\":true,"
             "\"waveform\":{\"type\":\"gaussian\",\"f_max\":3e10,\"amplitude\":1.0}}],"
             "\"probes\":[{\"name\":\"p\",\"component\":\"Ez\",\"position\":[0.012,0.012,%.6f]}]}",
             z1 - 0.006);
    return t;
}

static void check_many(HemGpu *gpu, int count, uint32_t want_bits) {
    char *txt = many_materials(count), err[256];
    HemScene sc;
    char name[64];
    snprintf(name, sizeof name, "%d materials", count);
    if (!txt || hem_scene_parse_json(txt, &sc, err, sizeof err) != 0) {
        fprintf(stderr, "[%s] scene: %s\n", name, txt ? err : "out of memory");
        CHECK(0);
        free(txt);
        return;
    }
    free(txt);
    HemFdtdSetup s;
    if (hem_fdtd_setup_build(&sc, &s, err, sizeof err) == 0) {
        CHECK(hem_fdtd_mat_pack(&s).bits == want_bits);
        hem_fdtd_setup_free(&s);
    } else {
        fprintf(stderr, "[%s] setup: %s\n", name, err);
        CHECK(0);
    }
    check_scene(gpu, name, &sc);
    hem_scene_free(&sc);
}

static const char *g_dir = ".";

static void test_gpu(void) {
    const char *dir = g_dir;
    HemGpuOptions opt;
    hem_gpu_options_from_env(&opt);
    HemGpu gpu;
    if (hem_gpu_create_instance(&gpu, &opt) != 0 || hem_gpu_create_device(&gpu, &opt, NULL) != 0) {
        fprintf(stderr, "no GPU adapter\n");
        CHECK(0);
        return;
    }
    printf("%s [%s]\n", gpu.adapter_name, hem_gpu_backend_name(gpu.backend_type));
    static const char *const files[] = {
        "plane_wave_sphere.json",     /* plane wave (TFSF), a dielectric, DFT monitor */
        "pec_sphere_conformal.json",  /* conformal PEC */
        "thin_wire_dipole.json",      /* thin wires (extra entries) */
        "parallel_plate_ports.json",  /* lumped ports, periodic boundaries */
        "nano_gold_sphere.json",      /* Drude medium (dispersive kernels) */
        "electron_beam_cavity.json"}; /* charged particles (update_e_pic) */
    for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i) {
        check_file(&gpu, dir, files[i]);
    }
    check_many(&gpu, 20, 5u);
    /* the most entries the setup takes: 255 materials (HEM_MAX_MATERIALS) and a port */
    check_many(&gpu, HEM_MAX_MATERIALS - 2, 8u); /* plus vacuum and PEC: 255, and the port */
    hem_gpu_destroy(&gpu);
}

int main(int argc, char **argv) {
    if (argc > 2 && strcmp(argv[1], "--gpu") == 0) {
        g_dir = argv[2];
        RUN_TEST(test_gpu);
    } else {
        RUN_TEST(test_unit);
    }
    return TEST_EXIT();
}
