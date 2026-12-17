/* The complex FFT (src/numerics/fft.c): the portable transform against a direct DFT and against
 * the transform HEM used before it (bit for bit), and hem_fft (vDSP on macOS) against the
 * portable one. "unit.fft bench" prints timings instead (the bench label). */
#include "hem_test.h"
#include "numerics/fft.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

static const double k_pi = 3.14159265358979323846;

static void fill(double *x, size_t n, unsigned seed) {
    unsigned s = seed;
    for (size_t i = 0; i < n; ++i) {
        s = s * 1664525u + 1013904223u;
        x[i] = (double)(s >> 8) / 16777216.0 * 2.0 - 1.0;
    }
}

/* ac_fft as it was before src/numerics/fft.c (twiddles inside the butterfly loop) */
static void old_fft(double *re, double *im, size_t n, int sign) {
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            double t = re[i];
            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = sign * 2.0 * k_pi / (double)len;
        for (size_t i = 0; i < n; i += len) {
            for (size_t k = 0; k < len / 2; ++k) {
                const double wr = cos(ang * (double)k), wi = sin(ang * (double)k);
                const size_t a = i + k, b = i + k + len / 2;
                const double xr = re[b] * wr - im[b] * wi, xi = re[b] * wi + im[b] * wr;
                re[b] = re[a] - xr;
                im[b] = im[a] - xi;
                re[a] += xr;
                im[a] += xi;
            }
        }
    }
}

static double max_abs(const double *x, size_t n) {
    double m = 0.0;
    for (size_t i = 0; i < n; ++i) {
        m = fabs(x[i]) > m ? fabs(x[i]) : m;
    }
    return m;
}

static void test_direct_dft(void) {
    const size_t n = 64;
    double re[64], im[64], x[64], y[64];
    fill(x, n, 1u);
    fill(y, n, 2u);
    for (int sign = -1; sign <= 1; sign += 2) {
        memcpy(re, x, sizeof re);
        memcpy(im, y, sizeof im);
        CHECK(hem_fft_portable(re, im, n, sign) == 0);
        for (size_t k = 0; k < n; ++k) {
            double sr = 0.0, si = 0.0;
            for (size_t j = 0; j < n; ++j) {
                const double a = sign * 2.0 * k_pi * (double)(j * k % n) / (double)n;
                sr += x[j] * cos(a) - y[j] * sin(a);
                si += x[j] * sin(a) + y[j] * cos(a);
            }
            CHECK_NEAR(re[k], sr, 1e-12);
            CHECK_NEAR(im[k], si, 1e-12);
        }
    }
}

static void test_same_as_before(void) {
    /* the portable transform hoists the twiddles out of the butterfly loop: same values, same
     * operations, so the same bits as before on every platform without Accelerate */
    for (size_t n = 1; n <= ((size_t)1 << 14); n <<= 1) {
        double *a = (double *)malloc(4 * n * sizeof(double));
        if (!a) {
            CHECK(0);
            return;
        }
        double *ar = a, *ai = a + n, *br = a + 2 * n, *bi = a + 3 * n;
        for (int sign = -1; sign <= 1; sign += 2) {
            fill(ar, n, 3u);
            fill(ai, n, 4u);
            memcpy(br, ar, 2 * n * sizeof(double));
            old_fft(ar, ai, n, sign);
            CHECK(hem_fft_portable(br, bi, n, sign) == 0);
            CHECK(memcmp(ar, br, 2 * n * sizeof(double)) == 0);
        }
        free(a);
    }
}

static void test_backend_matches_portable(void) {
    printf("hem_fft backend: %s\n", hem_fft_backend());
#if defined(__APPLE__) && defined(HEM_EXPECT_ACCELERATE)
    CHECK(strcmp(hem_fft_backend(), "accelerate") == 0);
#endif
    for (size_t n = 1; n <= ((size_t)1 << 20); n <<= 1) {
        double *a = (double *)malloc(4 * n * sizeof(double));
        if (!a) {
            CHECK(0);
            return;
        }
        double *ar = a, *ai = a + n, *br = a + 2 * n, *bi = a + 3 * n;
        for (int sign = -1; sign <= 1; sign += 2) {
            fill(ar, n, 5u);
            fill(ai, n, 6u);
            memcpy(br, ar, 2 * n * sizeof(double));
            CHECK(hem_fft(ar, ai, n, sign) == 0);
            CHECK(hem_fft_portable(br, bi, n, sign) == 0);
            const double scale = max_abs(br, 2 * n);
            double worst = 0.0;
            for (size_t i = 0; i < 2 * n; ++i) {
                worst = fmax(worst, fabs(ar[i] - br[i]));
            }
            if (!(worst <= 1e-12 * scale)) {
                fprintf(stderr, "n %zu sign %d: worst %g of %g\n", n, sign, worst, scale);
            }
            CHECK(worst <= 1e-12 * scale);
        }
        free(a);
    }
}

static void test_round_trip_and_errors(void) {
    const size_t n = 4096;
    double *a = (double *)malloc(2 * n * sizeof(double));
    double *ref = (double *)malloc(2 * n * sizeof(double));
    if (!a || !ref) {
        free(a);
        free(ref);
        CHECK(0);
        return;
    }
    fill(a, 2 * n, 7u);
    memcpy(ref, a, 2 * n * sizeof(double));
    CHECK(hem_fft(a, a + n, n, -1) == 0 && hem_fft(a, a + n, n, 1) == 0);
    double worst = 0.0;
    for (size_t i = 0; i < 2 * n; ++i) {
        worst = fmax(worst, fabs(a[i] / (double)n - ref[i]));
    }
    CHECK(worst < 1e-14);
    CHECK(hem_fft(a, a + n, 0, -1) != 0);
    CHECK(hem_fft(a, a + n, 1000, -1) != 0);
    CHECK(hem_fft_portable(a, a + n, 1000, -1) != 0);
    free(a);
    free(ref);
}

static double now_s(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
}

/* Best of five: ms per transform of each size, portable and hem_fft; hem_fft's first call of
 * a size also makes its vDSP plan. */
static int bench(void) {
    printf("FFT backend %s\n", hem_fft_backend());
    for (int lg = 10; lg <= 22; lg += 2) {
        const size_t n = (size_t)1 << lg;
        double *a = (double *)malloc(2 * n * sizeof(double));
        if (!a) {
            return 1;
        }
        double best[2] = {1e30, 1e30}, first = 0.0;
        for (int rep = 0; rep < 5; ++rep) {
            for (int v = 0; v < 2; ++v) {
                fill(a, 2 * n, 8u);
                const double t0 = now_s();
                if (v) {
                    hem_fft(a, a + n, n, -1);
                } else {
                    hem_fft_portable(a, a + n, n, -1);
                }
                const double t = now_s() - t0;
                best[v] = fmin(best[v], t);
                first = rep == 0 && v ? t : first;
            }
        }
        printf("BENCH fft 2^%d  portable %9.3f ms  %s %9.3f ms  (%.1fx; first call %.3f ms)\n", lg,
               1e3 * best[0], hem_fft_backend(), 1e3 * best[1], best[0] / best[1], 1e3 * first);
        free(a);
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "bench") == 0) {
        return bench();
    }
    RUN_TEST(test_direct_dft);
    RUN_TEST(test_same_as_before);
    RUN_TEST(test_backend_matches_portable);
    RUN_TEST(test_round_trip_and_errors);
    return TEST_EXIT();
}
