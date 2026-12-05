/*
 * Validation: Hertzian dipole in free space (CPML on all faces).
 *
 * A z-directed current element I(t) of length dz radiates; Ez is sampled on the
 * equatorial plane at r = 8, 14 and 20 cells and compared with the exact
 * time-domain dipole field (near, intermediate and far terms):
 *
 *   E_theta = dz / (4 pi eps0) [ I'(tr) / (c^2 r) + I(tr) / (c r^2) + Q(tr) / r^3 ],
 *   Ez = -E_theta at theta = 90 deg,   tr = t - r/c,   Q = integral of I.
 *
 * Source: Ricker wavelet (zero net charge).
 * Metric: relative L2 error over the record, required < 3 % (6 % at r = 8 cells). Also checks the
 * peak amplitude decay between radii against the analytic decay.
 *
 * usage: val_dipole [--gpu]
 */
#include "hem/scene.h"
#include "scene_util.h"
#include "val_common.h"

#include <math.h>

#define CELL  1.0e-3
#define HALF  30 /* interior half-width in cells */
#define STEPS 400

static const int k_radii[3] = {8, 14, 20};
/* r = 8 cells is ~lambda0 / (2 pi): the 1/r^3 near field of a one-cell element carries an
 * O((d/r)^2) discretisation error there, so the tolerance is looser than in the far zone. */
static const double k_tol[3] = {0.06, 0.03, 0.03};

int main(int argc, char **argv) {
    const int use_gpu = val_parse_gpu(argc, argv);
    HemScene s;
    hem_scene_init(&s);
    const double h = HALF * CELL;
    tu_set_domain(&s, -h, -h, -h, h, h, h, CELL);
    s.steps = STEPS;
    s.courant = 0.99;
    for (int f = 0; f < 6; ++f) {
        s.boundary[f] = HEM_BC_CPML;
    }
    s.pml.cells = 10;
    HemWaveform w;
    memset(&w, 0, sizeof w);
    /* Ricker: zero net charge, so no static near field is left behind. Peak frequency gives
     * 50 cells per wavelength; >= 16 cells per wavelength up to 3 f0. */
    w.type = HEM_WAVE_RICKER;
    w.f0 = HEM_C0 / (50.0 * CELL);
    w.amplitude = 1.0e-3; /* 1 mA */
    /* Ez node (i, j, k+1/2): put the source exactly on a node so r is an integer number of cells */
    tu_add_source(&s, HEM_EZ, 0.0, 0.0, 0.5 * CELL, &w);
    for (int r = 0; r < 3; ++r) {
        tu_add_probe(&s, HEM_EZ, k_radii[r] * CELL, 0.0, 0.5 * CELL);
    }
    char err[256];
    HemFdtdSetup g;
    if (hem_fdtd_setup_build(&s, &g, err, sizeof err) != 0) {
        fprintf(stderr, "setup: %s\n", err);
        return 1;
    }
    hem_scene_free(&s);
    printf("grid %ux%ux%u, dt=%.4e s, %u steps, %s\n", g.nx, g.ny, g.nz, g.dt, g.steps,
           use_gpu ? "gpu" : "cpu");

    double elapsed;
    float *pv = val_run(&g, use_gpu, &elapsed);
    if (!pv) {
        fprintf(stderr, "solver run failed\n");
        return 1;
    }
    printf("solver time %.2f s\n", elapsed);

    const double pi = 3.14159265358979323846;
    const double t0 = hem_waveform_delay(&w);
    const double dz = CELL;
    int failures = 0;
    double peak_num[3], peak_ref[3];
    char md[1024];
    int len = snprintf(md, sizeof md,
                       "### Hertzian dipole vs analytic (%s, %u steps)\n\n| r (cells) | rel. L2 "
                       "error | result |\n|---|---|---|\n",
                       use_gpu ? "GPU" : "CPU", g.steps);
    for (int ri = 0; ri < 3; ++ri) {
        const double r = k_radii[ri] * CELL;
        double num = 0.0, den = 0.0;
        peak_num[ri] = peak_ref[ri] = 0.0;
        int finite = 1;
        for (uint32_t n = 0; n < g.steps; ++n) {
            const double t = (double)(n + 1) * g.dt; /* E sample time */
            const double tr = t - r / HEM_C0;
            /* Ricker: I = A (1 - 2x^2) e^{-x^2}, x = pi f0 (t - t0) */
            const double x = pi * w.f0 * (tr - t0);
            const double ex = exp(-x * x);
            const double I = w.amplitude * (1.0 - 2.0 * x * x) * ex;
            const double dI = w.amplitude * pi * w.f0 * x * (4.0 * x * x - 6.0) * ex;
            const double Q = w.amplitude * (tr - t0) * ex;
            const double e_theta =
                dz / (4.0 * pi * HEM_EPS0) *
                (dI / (HEM_C0 * HEM_C0 * r) + I / (HEM_C0 * r * r) + Q / (r * r * r));
            const double ref = -e_theta;
            const double v = pv[(size_t)n * g.nprobe + (size_t)ri];
            finite &= isfinite(v);
            num += (v - ref) * (v - ref);
            den += ref * ref;
            peak_num[ri] = fmax(peak_num[ri], fabs(v));
            peak_ref[ri] = fmax(peak_ref[ri], fabs(ref));
        }
        const double rel = sqrt(num / den);
        const int pass = finite && rel < k_tol[ri];
        failures += !pass;
        printf("r = %2d cells: relative L2 error %.3f %%  peak num %.4e ref %.4e  %s\n",
               k_radii[ri], rel * 100.0, peak_num[ri], peak_ref[ri], pass ? "PASS" : "FAIL");
        len += snprintf(md + len, sizeof md - (size_t)len, "| %d | %.3f %% | %s |\n", k_radii[ri],
                        rel * 100.0, pass ? "PASS" : "FAIL");
    }
    /* amplitude decay between the outer radii vs analytic */
    const double dec_num = peak_num[1] / peak_num[2], dec_ref = peak_ref[1] / peak_ref[2];
    const double dec_err = fabs(dec_num / dec_ref - 1.0);
    const int dec_pass = dec_err < 0.02;
    failures += !dec_pass;
    printf("peak decay r=%d -> r=%d: numeric %.4f analytic %.4f (err %.2f %%) %s\n", k_radii[1],
           k_radii[2], dec_num, dec_ref, dec_err * 100.0, dec_pass ? "PASS" : "FAIL");
    len += snprintf(md + len, sizeof md - (size_t)len, "| decay %d→%d | %.2f %% | %s |\n",
                    k_radii[1], k_radii[2], dec_err * 100.0, dec_pass ? "PASS" : "FAIL");
    val_summary(md);
    free(pv);
    hem_fdtd_setup_free(&g);
    printf("%s\n", failures ? "VALIDATION FAILED" : "VALIDATION PASSED");
    return failures ? 1 : 0;
}
