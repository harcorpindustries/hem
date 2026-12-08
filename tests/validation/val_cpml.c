/*
 * Validation: CPML reflection.
 *
 * A Ricker-pulsed current element radiates in a small domain terminated by
 * CPML on all faces. Probes sit 2 cells from the PML interface (face centre,
 * edge and corner directions). The same probes are recorded in a reference
 * domain large enough that its PEC walls cannot reflect back within the run.
 * The difference between the two is the PML reflection:
 *   R = max_t |E_test - E_ref| / max_t |E_ref|   (dB), required < -60 dB.
 *
 * usage: val_cpml [--gpu]
 */
#include "hem/scene.h"
#include "scene_util.h"
#include "val_common.h"

#include <math.h>

#define CELL     1.0e-3
#define INTERIOR 24 /* interior cells per axis in the test domain */
#define NPML     10
#define STEPS    240
#define REF_HALF 75 /* reference half-width in cells */

static void make_scene(HemScene *s, int half_cells, int cpml) {
    hem_scene_init(s);
    double h = half_cells * CELL;
    tu_set_domain(s, -h, -h, -h, h, h, h, CELL);
    s->steps = STEPS;
    s->courant = 0.99;
    for (int f = 0; f < 6; ++f) {
        s->boundary[f] = cpml ? HEM_BC_CPML : HEM_BC_PEC;
    }
    s->pml.cells = NPML;
    HemWaveform w;
    memset(&w, 0, sizeof w);
    w.type = HEM_WAVE_RICKER;
    w.f0 = HEM_C0 / (30.0 * CELL); /* 30 cells per wavelength at the peak */
    w.amplitude = 1.0;
    tu_add_source(s, HEM_EZ, 0.0, 0.0, 0.0, &w);
    const double e = (INTERIOR / 2 - 2) * CELL; /* 2 cells inside the PML interface */
    tu_add_probe(s, HEM_EZ, e, 0.0, 0.0);       /* face */
    tu_add_probe(s, HEM_EZ, e, e, 0.0);         /* edge */
    tu_add_probe(s, HEM_EX, e, e, e);           /* corner */
    tu_add_probe(s, HEM_EZ, e, e, e);           /* corner */
}

int main(int argc, char **argv) {
    const int use_gpu = val_parse_gpu(argc, argv);
    char err[256];
    HemScene st, sr;
    make_scene(&st, INTERIOR / 2, 1);
    make_scene(&sr, REF_HALF, 0);
    HemFdtdSetup gt, gr;
    if (hem_fdtd_setup_build(&st, &gt, err, sizeof err) != 0 ||
        hem_fdtd_setup_build(&sr, &gr, err, sizeof err) != 0) {
        fprintf(stderr, "setup: %s\n", err);
        return 1;
    }
    hem_scene_free(&st);
    hem_scene_free(&sr);
    printf("test grid %ux%ux%u (cpml %u), reference grid %ux%ux%u, %u steps, %s\n", gt.nx, gt.ny,
           gt.nz, (unsigned)NPML, gr.nx, gr.ny, gr.nz, gt.steps, use_gpu ? "gpu" : "cpu");

    double t_test, t_ref;
    float *pt = val_run(&gt, use_gpu, &t_test);
    float *pr = val_run(&gr, use_gpu, &t_ref);
    if (!pt || !pr) {
        fprintf(stderr, "solver run failed\n");
        return 1;
    }
    printf("solver time: test %.2f s, reference %.2f s\n", t_test, t_ref);

    static const char *const names[4] = {"face (Ez)", "edge (Ez)", "corner (Ex)", "corner (Ez)"};
    int failures = 0;
    char md[1024];
    int len = snprintf(md, sizeof md,
                       "### CPML reflection (%s, %d cells, %d steps)\n\n| probe | reflection "
                       "dB | result |\n|---|---|---|\n",
                       use_gpu ? "GPU" : "CPU", NPML, STEPS);
    for (uint32_t p = 0; p < gt.nprobe; ++p) {
        double ref = 0.0, diff = 0.0;
        uint32_t n_ref = 0, n_diff = 0;
        int finite = 1;
        for (uint32_t n = 0; n < gt.steps; ++n) {
            double a = pt[(size_t)n * gt.nprobe + p], b = pr[(size_t)n * gr.nprobe + p];
            finite &= isfinite(a) && isfinite(b);
            if (fabs(b) > ref) {
                ref = fabs(b);
                n_ref = n;
            }
            if (fabs(a - b) > diff) {
                diff = fabs(a - b);
                n_diff = n;
            }
        }
        double db = 20.0 * log10(diff / ref + 1e-30);
        int pass = finite && ref > 0.0 && db < -60.0;
        failures += !pass;
        printf("%-12s reflection %7.2f dB  (peak |E| %.3e at step %u, max diff at step %u)  %s\n",
               names[p], db, ref, n_ref, n_diff, pass ? "PASS" : "FAIL");
        len += snprintf(md + len, sizeof md - (size_t)len, "| %s | %.2f | %s |\n", names[p], db,
                        pass ? "PASS" : "FAIL");
    }
    val_summary(md);
    free(pt);
    free(pr);
    hem_fdtd_setup_free(&gt);
    hem_fdtd_setup_free(&gr);
    printf("%s\n", failures ? "VALIDATION FAILED" : "VALIDATION PASSED");
    return failures ? 1 : 0;
}
