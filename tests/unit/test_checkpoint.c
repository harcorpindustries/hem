/*
 * World checkpoints (src/world/checkpoint.c): a restored world continues bit for bit like the
 * original; damaged, truncated, mutated or mismatched files are refused and leave the world as
 * it was.
 *
 * usage: test_checkpoint [OUTPUT_DIR]
 */
#include "hem_test.h"

#include "hem/world.h"
#include "numerics/philox.h"
#include "world/world_internal.h"
#include "world_modules.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A world with every kind of state: a time-averaged coupling between two regions (running
 * averages), a decaying store (module arrays) and a Picard pair (iteration statistics). */
static HemWorld *build(unsigned coarse_n, const char *lin_name) {
    static const SourceCfg sc = {4.0, 0.5, 3.0, 0.01};
    static const DecayCfg dc = {0.8, 0.02};
    static const LinCfg cx = {1.0, 0.5, 1.0}, cy = {2.0, 0.8, 0.0};
    HemWorld *w = hem_world_create();
    const HemGridSpec fine = grid(0.23, 0.05, 8), coarse = grid(0.0, 0.1, coarse_n),
                      one = grid(0.0, 1.0, 1);
    hem_world_add_region(w, "fine", &fine);
    hem_world_add_region(w, "coarse", &coarse);
    hem_world_add_region(w, "one", &one);
    hem_world_add_module(w, &k_source, "src", 0, &sc);
    hem_world_add_module(w, &k_decay, "dec", 1, &dc);
    hem_world_add_module(w, &k_lin, lin_name, 2, &cx);
    hem_world_add_module(w, &k_lin, "y", 2, &cy);
    HemCouplingDesc d =
        couple("src.q", "dec.q", HEM_COUPLE_TIME_AVERAGED, HEM_TRANSFER_CONSERVATIVE);
    hem_world_couple(w, &d);
    char from[80], to[80];
    snprintf(from, sizeof from, "%s.v", lin_name);
    d = couple(from, "y.other", HEM_COUPLE_PICARD, HEM_TRANSFER_TRILINEAR);
    hem_world_couple(w, &d);
    snprintf(to, sizeof to, "%s.other", lin_name);
    d = couple("y.v", to, HEM_COUPLE_PICARD, HEM_TRANSFER_TRILINEAR);
    hem_world_couple(w, &d);
    if (hem_world_setup(w) != 0) {
        printf("setup: %s\n", hem_world_error(w));
        hem_world_destroy(w);
        return NULL;
    }
    return w;
}

static int steps(HemWorld *w, int n) {
    for (int i = 0; i < n; ++i) {
        if (hem_world_step(w, 0.1) != 0) {
            printf("step: %s\n", hem_world_error(w));
            return -1;
        }
    }
    return 0;
}

/* The serialised state: equal bytes mean equal worlds. */
static unsigned char *snapshot(HemWorld *w, size_t *n) {
    void *p = NULL;
    if (hem_world_save_memory(w, &p, n) != 0) {
        return NULL;
    }
    return (unsigned char *)p;
}

static void test_crc(void) {
    CHECK(hem_crc32(0, "123456789", 9) == 0xCBF43926u);
    CHECK(hem_crc32(0, "", 0) == 0u);
    /* incremental */
    CHECK(hem_crc32(hem_crc32(0, "1234", 4), "56789", 5) == 0xCBF43926u);
}

static void test_bit_identical(const char *dir) {
    HemWorld *a = build(10, "x");
    HemWorld *b = build(10, "x");
    CHECK(a && b);
    if (!a || !b) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        return;
    }
    CHECK(steps(a, 5) == 0);
    size_t n = 0;
    unsigned char *mid = snapshot(a, &n);
    CHECK(mid != NULL && n > 100);
    CHECK(steps(a, 5) == 0);
    /* in memory */
    CHECK(hem_world_load_memory(b, mid, n) == 0);
    CHECK(fabs(hem_world_time(b) - 0.5) < 1e-12);
    CHECK(steps(b, 5) == 0);
    size_t na = 0, nb = 0;
    unsigned char *sa = snapshot(a, &na), *sb = snapshot(b, &nb);
    CHECK(sa && sb && na == nb && memcmp(sa, sb, na) == 0);
    HemModuleStats ma, mb;
    hem_world_module_stats(a, 1, &ma);
    hem_world_module_stats(b, 1, &mb);
    CHECK(ma.energy_stored == mb.energy_stored && ma.energy_in == mb.energy_in);
    HemCouplingStats ca, cb;
    hem_world_coupling_stats(a, 1, &ca);
    hem_world_coupling_stats(b, 1, &cb);
    CHECK(ca.iterations == cb.iterations && ca.exchanges == cb.exchanges);
    free(sb);
    /* through a file */
    char path[1024];
    snprintf(path, sizeof path, "%s/world_checkpoint.hwc", dir);
    HemWorld *c = build(10, "x");
    CHECK(c != NULL);
    if (c) {
        void *p = NULL;
        size_t np = 0;
        CHECK(hem_world_load_memory(c, mid, n) == 0);
        CHECK(hem_world_save(c, path) == 0);
        HemWorld *d2 = build(10, "x");
        CHECK(d2 && hem_world_load(d2, path) == 0);
        if (d2) {
            CHECK(steps(d2, 5) == 0);
            CHECK(hem_world_save_memory(d2, &p, &np) == 0);
            CHECK(np == na && p && memcmp(p, sa, na) == 0);
            hem_world_free(p);
            hem_world_destroy(d2);
        }
        hem_world_destroy(c);
    }
    CHECK(hem_world_load(b, "/nonexistent/dir/none.hwc") != 0);
    free(sa);
    free(mid);
    hem_world_destroy(a);
    hem_world_destroy(b);
}

/* Every failed load must leave the world exactly as it was. */
static int load_fails_cleanly(HemWorld *w, const unsigned char *before, size_t nbefore,
                              const unsigned char *data, size_t n) {
    if (hem_world_load_memory(w, data, n) == 0) {
        return 0;
    }
    size_t nn = 0;
    unsigned char *now = snapshot(w, &nn);
    const int same = now && nn == nbefore && memcmp(now, before, nn) == 0;
    free(now);
    return same;
}

static void test_damage(void) {
    HemWorld *src = build(10, "x");
    HemWorld *w = build(10, "x");
    CHECK(src && w);
    if (!src || !w) {
        hem_world_destroy(src);
        hem_world_destroy(w);
        return;
    }
    CHECK(steps(src, 3) == 0);
    CHECK(steps(w, 1) == 0);
    size_t n = 0, nbefore = 0;
    unsigned char *good = snapshot(src, &n);
    unsigned char *before = snapshot(w, &nbefore);
    unsigned char *bad = (unsigned char *)malloc(n);
    CHECK(good && before && bad);
    if (good && before && bad) {
        /* truncated anywhere */
        const size_t stride = n / 3000 + 1;
        int trunc_ok = 1;
        for (size_t len = 0; len < n; len += stride) {
            trunc_ok &= load_fails_cleanly(w, before, nbefore, good, len);
        }
        trunc_ok &= load_fails_cleanly(w, before, nbefore, good, n - 1);
        CHECK(trunc_ok);
        /* any byte changed */
        int flip_ok = 1;
        for (size_t at = 0; at < n; at += stride) {
            memcpy(bad, good, n);
            bad[at] ^= 0x5A;
            flip_ok &= load_fails_cleanly(w, before, nbefore, bad, n);
        }
        CHECK(flip_ok);
        /* random mutations and lengths */
        int fuzz_ok = 1;
        for (uint32_t trial = 0; trial < 2000; ++trial) {
            uint32_t r[8];
            hem_philox_fill(99u, trial, 0u, 8, r);
            memcpy(bad, good, n);
            const int edits = 1 + (int)(r[0] % 8u);
            for (int e = 0; e < edits; ++e) {
                bad[r[1 + e % 6] % n] = (unsigned char)(r[7] >> (e * 4));
                r[1 + e % 6] = r[1 + e % 6] * 2654435761u + 1u;
            }
            const size_t len = (r[0] >> 8) % 4u == 0 ? (size_t)(r[7] % n) : n;
            if (len == n && memcmp(bad, good, n) == 0) {
                continue; /* every edit wrote the byte that was there */
            }
            fuzz_ok &= load_fails_cleanly(w, before, nbefore, bad, len);
        }
        CHECK(fuzz_ok);
        /* trailing bytes */
        unsigned char *longer = (unsigned char *)malloc(n + 1);
        if (longer) {
            memcpy(longer, good, n);
            longer[n] = 0;
            CHECK(load_fails_cleanly(w, before, nbefore, longer, n + 1));
            free(longer);
        }
        /* a newer version, with a valid header checksum: refused by name */
        memcpy(bad, good, n);
        bad[8] = 2;
        const uint32_t crc = hem_crc32(0, bad, 20);
        for (int i = 0; i < 4; ++i) {
            bad[20 + i] = (unsigned char)(crc >> (8 * i));
        }
        CHECK(load_fails_cleanly(w, before, nbefore, bad, n));
        CHECK(strstr(hem_world_error(w), "version 2") != NULL);
        /* the original still loads */
        CHECK(hem_world_load_memory(w, good, n) == 0);
    }
    CHECK(hem_world_load_memory(w, NULL, 0) != 0);
    free(good);
    free(before);
    free(bad);
    hem_world_destroy(src);
    hem_world_destroy(w);
}

static void test_mismatch(void) {
    HemWorld *a = build(10, "x");
    HemWorld *other_grid = build(12, "x");
    HemWorld *other_name = build(10, "z");
    CHECK(a && other_grid && other_name);
    if (a && other_grid && other_name) {
        size_t n = 0;
        unsigned char *s = snapshot(a, &n);
        CHECK(s != NULL);
        CHECK(hem_world_load_memory(other_grid, s, n) != 0);
        CHECK(strstr(hem_world_error(other_grid), "wrong size") != NULL);
        CHECK(hem_world_load_memory(other_name, s, n) != 0);
        CHECK(strstr(hem_world_error(other_name), "not in this world") != NULL);
        free(s);
    }
    hem_world_destroy(a);
    hem_world_destroy(other_grid);
    hem_world_destroy(other_name);
    /* not set up / no checkpoint support */
    HemWorld *w = hem_world_create();
    void *p = NULL;
    size_t n = 0;
    CHECK(hem_world_save_memory(w, &p, &n) != 0);
    hem_world_destroy(w);
    w = hem_world_create();
    const HemGridSpec one = grid(0.0, 1.0, 1);
    static const LinCfg c = {1.0, 1.0, 0.0};
    hem_world_add_region(w, "one", &one);
    hem_world_add_module(w, &k_lin_nockpt, "x", 0, &c);
    hem_world_add_module(w, &k_lin, "y", 0, &c);
    HemCouplingDesc d = couple("x.v", "y.other", HEM_COUPLE_DIRECT, HEM_TRANSFER_TRILINEAR);
    hem_world_couple(w, &d);
    d = couple("y.v", "x.other", HEM_COUPLE_DIRECT, HEM_TRANSFER_TRILINEAR);
    hem_world_couple(w, &d);
    CHECK(hem_world_setup(w) == 0);
    CHECK(hem_world_save_memory(w, &p, &n) != 0);
    CHECK(strstr(hem_world_error(w), "cannot checkpoint") != NULL);
    hem_world_destroy(w);
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : ".";
    RUN_TEST(test_crc);
    RUN_TEST(test_mismatch);
    {
        int before = hem_test_failures;
        test_bit_identical(dir);
        printf("[%s] test_bit_identical\n", hem_test_failures == before ? " OK " : "FAIL");
    }
    RUN_TEST(test_damage);
    return TEST_EXIT();
}
