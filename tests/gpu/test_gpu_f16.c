/*
 * The FDTD preview precision (solver.precision "preview": E and H stored as 16-bit floats on
 * the GPU, H as 256 H).
 *
 *   test_gpu_f16 --convert   (unit) binary16 <-> binary32: every half survives the round trip,
 *                            floats round to nearest even, overflow gives infinity
 *   test_gpu_f16 --gpu       (gpu) against the same run at full precision:
 *     - accuracy on a plane wave and a dielectric sphere: the fields' relative L2 difference
 *       half way, the probe's largest difference over its peak and the DFT monitor's relative
 *       L2 difference stay within the bounds below (docs/numerics.md "Preview precision");
 *     - a scene with a current source runs at full precision (the preview is not used there);
 *     - every slice read (x, y and z planes, E and H) equals the matching part of the fields;
 *     - a run saved and loaded part way continues bit for bit;
 *     - full precision is untouched: the run reports full precision.
 *   On a GPU without 16-bit floats the preview runs at full precision; the test checks that it
 *   says so and gives the full-precision results.
 */
#include "fdtd/fdtd.h"
#include "fdtd/fdtd_gpu.h"
#include "gpu/gpu_context.h"
#include "hem/hem.h"
#include "hem_test.h"
#include "io/run_state.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Accuracy bounds of the preview precision on the two scenes below (the measured values are
 * well inside; see docs/numerics.md). */
#define TOL_FIELD_L2 5e-3 /* relative L2 difference of E and of H over the grid, half way */
#define TOL_PROBE    1e-2 /* largest probe difference over the probe's peak */
#define TOL_DFT_L2   1e-3 /* relative L2 difference of the DFT monitor */

static void test_convert(void) {
    int bad = 0;
    for (uint32_t h = 0; h < 65536u; ++h) {
        const float f = hem_half_to_float((uint16_t)h);
        const uint16_t back = hem_float_to_half(f);
        const int nan = ((h >> 10) & 0x1Fu) == 0x1Fu && (h & 0x3FFu) != 0u;
        if (nan ? !isnan(f) : back != h) {
            ++bad;
        }
    }
    CHECK(bad == 0);
    CHECK(hem_half_to_float(0x3C00u) == 1.0f);
    CHECK(hem_half_to_float(0x7BFFu) == 65504.0f);
    CHECK(hem_half_to_float(0x0001u) == 5.9604644775390625e-8f);
    CHECK(hem_float_to_half(1.0f + 1.0f / 4096.0f) == 0x3C00u); /* below the half-way point */
    CHECK(hem_float_to_half(1.0f + 1.0f / 2048.0f) == 0x3C00u); /* tie: to even */
    CHECK(hem_float_to_half(1.0f + 3.0f / 2048.0f) == 0x3C02u); /* tie: to even (up) */
    CHECK(hem_float_to_half(65520.0f) == 0x7C00u);              /* rounds past 65504 */
    CHECK(hem_float_to_half(65519.0f) == 0x7BFFu);
    CHECK(hem_float_to_half(-0.0f) == 0x8000u);
    CHECK(hem_float_to_half(1e-9f) == 0x0000u);
    CHECK(hem_float_to_half(3e-8f) == 0x0001u); /* above half the smallest subnormal */
}

static const char k_dipole[] =
    "{\"schema_version\":1,\"domain\":{\"min\":-0.024,\"max\":0.024,\"cell\":0.001},"
    "\"time\":{\"steps\":400},\"boundaries\":\"cpml\",\"pml\":{\"cells\":8},"
    "\"sources\":[{\"name\":\"d\",\"type\":\"current\",\"component\":\"Ez\","
    "\"position\":[0,0,0.0005],\"waveform\":{\"type\":\"ricker\",\"f0\":8e9,"
    "\"amplitude\":0.001}}],"
    "\"probes\":[{\"name\":\"p1\",\"component\":\"Ez\",\"position\":[0.01,0.004,0]},"
    "{\"name\":\"p2\",\"component\":\"Hy\",\"position\":[0.012,0,0.002]}]}";

static const char k_sphere[] =
    "{\"schema_version\":1,\"domain\":{\"min\":-0.03,\"max\":0.03,\"cell\":0.001},"
    "\"time\":{\"steps\":500},\"boundaries\":\"cpml\",\"pml\":{\"cells\":8},"
    "\"materials\":[{\"name\":\"ceramic\",\"eps_r\":6.0}],"
    "\"objects\":[{\"name\":\"sphere\",\"type\":\"sphere\",\"material\":\"ceramic\","
    "\"center\":[0,0,0],\"radius\":0.01}],"
    "\"plane_wave\":{\"direction\":\"+x\",\"polarization\":\"z\","
    "\"box\":{\"min\":-0.02,\"max\":0.02},\"waveform\":{\"type\":\"modulated_gaussian\","
    "\"f0\":8e9,\"bandwidth\":8e9,\"amplitude\":1.0}},"
    "\"probes\":[{\"name\":\"p\",\"component\":\"Ez\",\"position\":[0.015,0,0]}],"
    "\"monitors\":[{\"name\":\"xy\",\"type\":\"dft_plane\",\"normal\":\"z\",\"position\":0.0,"
    "\"frequencies\":[6e9,8e9,10e9]}]}";

typedef struct Run {
    float *E, *H, *P, *D;
    size_t nf, np, nd, nprobe;
    int half;
} Run;

static void run_free(Run *r) {
    free(r->E);
    free(r->H);
    free(r->P);
    free(r->D);
    memset(r, 0, sizeof *r);
}

static double rel_l2(const float *a, const float *b, size_t n) {
    double num = 0.0, den = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double d = (double)a[i] - (double)b[i];
        num += d * d;
        den += (double)b[i] * (double)b[i];
    }
    return den > 0.0 ? sqrt(num / den) : (num > 0.0 ? 1e30 : 0.0);
}

/* Run the scene to its end at full or preview precision; the results in r. */
static int run_scene(HemGpu *gpu, const char *txt, int preview, Run *r, HemFdtdSetup *keep) {
    memset(r, 0, sizeof *r);
    HemScene sc;
    char err[256];
    if (hem_scene_parse_json(txt, &sc, err, sizeof err) != 0) {
        fprintf(stderr, "scene: %s\n", err);
        return -1;
    }
    sc.field_precision = preview ? HEM_PRECISION_PREVIEW : HEM_PRECISION_FULL;
    HemFdtdSetup s;
    if (hem_fdtd_setup_build(&sc, &s, err, sizeof err) != 0) {
        fprintf(stderr, "setup: %s\n", err);
        hem_scene_free(&sc);
        return -1;
    }
    HemFdtdGpu g;
    int rc = hem_fdtd_gpu_init(&g, gpu, &s);
    if (rc == 0) {
        r->half = g.half;
        r->nf = 3u * (size_t)s.n;
        r->np = (size_t)s.steps * s.nprobe;
        r->nprobe = s.nprobe;
        r->nd = (size_t)s.dft_count;
        r->E = (float *)malloc(r->nf * sizeof(float));
        r->H = (float *)malloc(r->nf * sizeof(float));
        r->P = (float *)malloc((r->np ? r->np : 1u) * sizeof(float));
        r->D = (float *)malloc((r->nd ? r->nd : 1u) * sizeof(float));
        /* the fields half way, while the wave is in the grid (at the end it has left
         * through the CPML and the fields are near zero) */
        rc = hem_fdtd_gpu_run(&g, s.steps / 2u) || hem_fdtd_gpu_read_fields(&g, r->E, r->H) ||
             hem_fdtd_gpu_run(&g, s.steps) || hem_fdtd_gpu_read_probes(&g, r->P) ||
             (r->nd && hem_fdtd_gpu_read_dft(&g, r->D));
        hem_fdtd_gpu_destroy(&g);
    }
    if (keep) {
        *keep = s;
    } else {
        hem_fdtd_setup_free(&s);
    }
    hem_scene_free(&sc);
    return rc ? -1 : 0;
}

/* waves: the preview must hold the bounds above; refused: it must run at full precision */
static void compare(HemGpu *gpu, const char *name, const char *txt, int refused) {
    Run full, prev;
    CHECK(run_scene(gpu, txt, 0, &full, NULL) == 0);
    CHECK(run_scene(gpu, txt, 1, &prev, NULL) == 0);
    CHECK(full.half == 0);
    CHECK(prev.half == (gpu->shader_f16 && !refused ? 1 : 0));
    if (!full.E || !prev.E) {
        run_free(&full);
        run_free(&prev);
        return;
    }
    const double de = rel_l2(prev.E, full.E, full.nf), dh = rel_l2(prev.H, full.H, full.nf);
    double dp = 0.0;
    for (size_t p = 0; p < full.nprobe; ++p) { /* each probe against its own peak */
        double peak = 0.0, d = 0.0;
        for (size_t i = p; i < full.np; i += full.nprobe) {
            peak = fmax(peak, fabs((double)full.P[i]));
            d = fmax(d, fabs((double)prev.P[i] - (double)full.P[i]));
        }
        dp = fmax(dp, peak > 0.0 ? d / peak : d);
    }
    const double dd = full.nd ? rel_l2(prev.D, full.D, full.nd) : 0.0;
    printf("[%s] preview (%s) vs full: E %.3e  H %.3e  probes %.3e  dft %.3e (relative)\n", name,
           prev.half ? "16-bit" : (refused ? "not used: full" : "not available: full"), de, dh, dp,
           dd);
    if (!prev.half) {
        /* no 16-bit floats: the preview ran at full precision */
        CHECK(memcmp(prev.E, full.E, full.nf * sizeof(float)) == 0);
    }
    CHECK(de <= TOL_FIELD_L2);
    CHECK(dh <= TOL_FIELD_L2);
    CHECK(dp <= TOL_PROBE);
    CHECK(dd <= TOL_DFT_L2);
    for (size_t i = 0; i < full.nf; ++i) {
        if (!isfinite(prev.E[i]) || !isfinite(prev.H[i])) {
            fprintf(stderr, "the preview's fields are not finite\n");
            CHECK(0);
            break;
        }
    }
    run_free(&full);
    run_free(&prev);
}

/* Slices equal the fields; a saved and loaded run continues bit for bit. */
static void slices_and_state(HemGpu *gpu) {
    HemScene sc;
    char err[256];
    CHECK(hem_scene_parse_json(k_sphere, &sc, err, sizeof err) == 0);
    sc.field_precision = HEM_PRECISION_PREVIEW;
    HemFdtdSetup s;
    CHECK(hem_fdtd_setup_build(&sc, &s, err, sizeof err) == 0);
    HemFdtdGpu g, g2;
    CHECK(hem_fdtd_gpu_init(&g, gpu, &s) == 0);
    CHECK(g.half == (gpu->shader_f16 ? 1 : 0));
    CHECK(hem_fdtd_gpu_run(&g, 150) == 0);
    const size_t n = s.n, nf = 3u * n;
    float *E = (float *)malloc(nf * sizeof(float)), *H = (float *)malloc(nf * sizeof(float));
    const size_t most = (size_t)(s.nx > s.ny ? s.nx : s.ny) * (s.ny > s.nz ? s.ny : s.nz) * 2u;
    float *pl = (float *)malloc(most * sizeof(float));
    CHECK(hem_fdtd_gpu_read_fields(&g, E, H) == 0);
    int same = 1;
    const uint32_t dims[3] = {s.nx, s.ny, s.nz};
    for (int comp = 0; comp < 6; comp += 2) {
        for (int axis = 0; axis < 3; ++axis) {
            const uint32_t at = dims[axis] / 2u + 1u;
            CHECK(hem_fdtd_gpu_read_slice(&g, comp, axis, at, pl) == 0);
            const float *f = (comp < 3 ? E : H) + (size_t)(comp % 3) * n;
            const uint32_t w = axis == 0 ? s.ny : s.nx, h = axis == 2 ? s.ny : s.nz;
            for (uint32_t v = 0; v < h; ++v) {
                for (uint32_t u = 0; u < w; ++u) {
                    uint32_t i = u, j = v, k = at;
                    if (axis == 0) {
                        i = at;
                        j = u;
                        k = v;
                    } else if (axis == 1) {
                        j = at;
                        k = v;
                    }
                    same &= pl[u + (size_t)w * v] == f[i + (size_t)s.nx * (j + (size_t)s.ny * k)];
                }
            }
        }
    }
    printf("[slices] x, y and z planes of E and H equal the fields: %s\n", same ? "yes" : "NO");
    CHECK(same);

    /* save at step 150, load into a new run, go on to the end: the same as going on */
    HemState st;
    hem_state_init(&st);
    CHECK(hem_fdtd_gpu_state_get(&g, &st, "") == 0);
    CHECK(hem_fdtd_gpu_init(&g2, gpu, &s) == 0);
    CHECK(hem_fdtd_gpu_state_set(&g2, &st, "", err, sizeof err) == 0);
    CHECK(hem_fdtd_gpu_run(&g, s.steps) == 0);
    CHECK(hem_fdtd_gpu_run(&g2, s.steps) == 0);
    float *E2 = (float *)malloc(nf * sizeof(float)), *H2 = (float *)malloc(nf * sizeof(float));
    CHECK(hem_fdtd_gpu_read_fields(&g, E, H) == 0);
    CHECK(hem_fdtd_gpu_read_fields(&g2, E2, H2) == 0);
    const int resumed =
        memcmp(E, E2, nf * sizeof(float)) == 0 && memcmp(H, H2, nf * sizeof(float)) == 0;
    printf("[state] saved and loaded run continues bit for bit: %s\n", resumed ? "yes" : "NO");
    CHECK(resumed);
    hem_state_free(&st);
    free(E);
    free(H);
    free(E2);
    free(H2);
    free(pl);
    hem_fdtd_gpu_destroy(&g);
    hem_fdtd_gpu_destroy(&g2);
    hem_fdtd_setup_free(&s);
    hem_scene_free(&sc);
}

static void test_gpu(void) {
    HemGpuOptions opt;
    hem_gpu_options_from_env(&opt);
    HemGpu gpu;
    if (hem_gpu_create_instance(&gpu, &opt) != 0 || hem_gpu_create_device(&gpu, &opt, NULL) != 0) {
        fprintf(stderr, "no GPU adapter\n");
        CHECK(0);
        return;
    }
    printf("%s [%s]: 16-bit floats %s\n", gpu.adapter_name, hem_gpu_backend_name(gpu.backend_type),
           gpu.shader_f16 ? "yes" : "no");
    /* a current source: the preview is not used (its near field loses its slowly varying
     * part in 16-bit rounding: 19 % of the fields half way, 2 % at a probe 10 cells away) */
    compare(&gpu, "dipole", k_dipole, 1);
    compare(&gpu, "sphere", k_sphere, 0);
    slices_and_state(&gpu);
    hem_gpu_destroy(&gpu);
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "--convert") == 0) {
        RUN_TEST(test_convert);
    } else {
        RUN_TEST(test_gpu);
    }
    return TEST_EXIT();
}
