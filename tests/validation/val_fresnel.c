/*
 * Validation: plane wave at normal incidence on a dielectric half-space.
 *
 * x and y are periodic (an exact infinite plane wave), z is terminated by CPML.
 * A one-sided TFSF box (single face at z = 0.10 m) injects a +z, x-polarised
 * Ricker pulse. The half-space eps_r = 4 starts at z = 0.25 m and runs into the
 * far PML. Compared with the Fresnel coefficients
 *     r = (1 - n) / (1 + n) = -1/3,   t = 2 / (1 + n) = 2/3,   n = sqrt(eps_r):
 *   |R(f)| = |Er(z_r, f)| / |Einc(f)|  from the scattered-field probe (reflected wave only)
 *   |T(f)| = |Et(z_t, f)| / |Einc(f)|  inside the dielectric
 * with Einc from a reference run without the dielectric. Also checked:
 *   - TFSF leakage: scattered-field probe of the reference run < -60 dB of the incident peak
 *   - DFT plane monitor equals the host DFT of a probe at the same node (< 1e-3 relative)
 *
 * usage: val_fresnel [--gpu]
 */
#include "hem/scene.h"
#include "scene_util.h"
#include "spectrum.h"
#include "val_common.h"

#include <math.h>

#define CELL   1.0e-3
#define LEN_Z  0.6
#define STEPS  2000
#define EPS_R  4.0
#define Z_FACE 0.10
#define Z_INT  0.25
#define Z_R    0.05
#define Z_I    0.20
#define Z_T    0.30
#define F_MON  6.0e9

static void make_scene(HemScene *s, int with_slab) {
    hem_scene_init(s);
    tu_set_domain(s, 0, 0, 0, 4 * CELL, 4 * CELL, LEN_Z, CELL);
    s->steps = STEPS;
    s->courant = 0.99;
    s->boundary[HEM_FACE_XMIN] = s->boundary[HEM_FACE_XMAX] = HEM_BC_PERIODIC;
    s->boundary[HEM_FACE_YMIN] = s->boundary[HEM_FACE_YMAX] = HEM_BC_PERIODIC;
    s->boundary[HEM_FACE_ZMIN] = s->boundary[HEM_FACE_ZMAX] = HEM_BC_CPML;
    s->pml.cells = 12;
    HemPlaneWave *pw = &s->plane_wave;
    memset(pw, 0, sizeof *pw);
    pw->enabled = 1;
    pw->axis = 2;
    pw->direction = 1;
    pw->polarization = 0;
    pw->has_box = 1;
    pw->box_min[0] = pw->box_min[1] = 0.0;
    pw->box_max[0] = pw->box_max[1] = 4 * CELL;
    pw->box_min[2] = Z_FACE;
    pw->box_max[2] = 10.0; /* beyond the domain: one-sided injection */
    pw->wave.type = HEM_WAVE_RICKER;
    pw->wave.f0 = 6.0e9;
    pw->wave.amplitude = 1.0;
    if (with_slab) {
        HemMaterial m;
        memset(&m, 0, sizeof m);
        snprintf(m.name, sizeof m.name, "dielectric");
        m.eps_r = EPS_R;
        m.mu_r = 1.0;
        HemShape b;
        memset(&b, 0, sizeof b);
        b.type = HEM_SHAPE_BOX;
        b.material = hem_scene_add_material(s, &m);
        b.min[0] = b.min[1] = -1.0;
        b.max[0] = b.max[1] = 1.0;
        b.min[2] = Z_INT;
        b.max[2] = 10.0;
        hem_scene_add_shape(s, &b);
    }
    tu_add_probe(s, HEM_EX, 2 * CELL, 2 * CELL, Z_R); /* 0: scattered-field region */
    tu_add_probe(s, HEM_EX, 2 * CELL, 2 * CELL, Z_I); /* 1: incident (reference run) */
    tu_add_probe(s, HEM_EX, 2 * CELL, 2 * CELL, Z_T); /* 2: transmitted */
    HemMonitor mon;
    memset(&mon, 0, sizeof mon);
    snprintf(mon.name, sizeof mon.name, "t-plane");
    mon.axis = 2;
    mon.position = Z_T;
    mon.nfreq = 1;
    mon.freq[0] = F_MON;
    hem_scene_add_monitor(s, &mon);
}

static double amp(const float *x, size_t nchan, size_t chan, size_t count, double dt, double f) {
    /* rectangular-window DFT magnitude (signals are complete transients) */
    double re = 0.0, im = 0.0;
    for (size_t i = 0; i < count; ++i) {
        double t = (double)(i + 1) * dt;
        double v = x[i * nchan + chan];
        re += v * cos(2.0 * SPEC_PI * f * t);
        im -= v * sin(2.0 * SPEC_PI * f * t);
    }
    return sqrt(re * re + im * im) * dt;
}

int main(int argc, char **argv) {
    const int use_gpu = val_parse_gpu(argc, argv);
    char err[256];
    HemScene sr, st;
    make_scene(&sr, 0);
    make_scene(&st, 1);
    HemFdtdSetup gr, gt;
    if (hem_fdtd_setup_build(&sr, &gr, err, sizeof err) != 0 ||
        hem_fdtd_setup_build(&st, &gt, err, sizeof err) != 0) {
        fprintf(stderr, "setup: %s\n", err);
        return 1;
    }
    hem_scene_free(&sr);
    hem_scene_free(&st);
    printf("grid %ux%ux%u (x,y periodic), %u steps, 1-D incident grid %u cells, %s\n", gt.nx,
           gt.ny, gt.nz, gt.steps, gt.inc_len, use_gpu ? "gpu" : "cpu");

    double t_ref, t_test;
    float *pr = val_run(&gr, use_gpu, &t_ref);
    float *pt = val_run(&gt, use_gpu, &t_test);
    float *dft = (float *)calloc((size_t)gt.dft_count, sizeof(float));
    if (!pr || !pt || !dft) {
        fprintf(stderr, "solver run failed\n");
        return 1;
    }
    /* DFT monitor of the test run (separate run so val_run stays generic) */
    if (use_gpu) {
        HemGpu gpu;
        HemGpuOptions opt;
        hem_gpu_options_from_env(&opt);
        if (hem_gpu_create_instance(&gpu, &opt) == 0 &&
            hem_gpu_create_device(&gpu, &opt, NULL) == 0) {
            HemFdtdGpu g;
            if (hem_fdtd_gpu_init(&g, &gpu, &gt) == 0) {
                hem_fdtd_gpu_run(&g, gt.steps);
                hem_fdtd_gpu_read_dft(&g, dft);
                hem_fdtd_gpu_destroy(&g);
            }
        }
        hem_gpu_destroy(&gpu);
    } else {
        HemFdtdCpu cpu;
        if (hem_fdtd_cpu_init(&cpu, &gt) == 0) {
            hem_fdtd_cpu_run(&cpu, gt.steps);
            memcpy(dft, cpu.dft, (size_t)gt.dft_count * sizeof(float));
            hem_fdtd_cpu_free(&cpu);
        }
    }
    printf("solver time: reference %.2f s, test %.2f s\n", t_ref, t_test);

    const double n = sqrt(EPS_R);
    const double r_th = fabs((1.0 - n) / (1.0 + n)), t_th = 2.0 / (1.0 + n);
    const size_t np = gr.nprobe, N = gr.steps;
    int failures = 0;
    char md[2048];
    int len = snprintf(md, sizeof md,
                       "### Fresnel half-space eps_r=%.0f (%s)\n\n| f GHz | abs(R) | abs(T) | err R "
                       "| err T | result |\n|---|---|---|---|---|---|\n",
                       EPS_R, use_gpu ? "GPU" : "CPU");
    for (int fi = 0; fi < 7; ++fi) {
        const double f = (3.0 + fi) * 1e9;
        const double inc = amp(pr, np, 1, N, gr.dt, f);
        const double R = amp(pt, np, 0, N, gt.dt, f) / inc;
        const double T = amp(pt, np, 2, N, gt.dt, f) / inc;
        const double er = fabs(R - r_th) / r_th, et = fabs(T - t_th) / t_th;
        const int pass = isfinite(R) && isfinite(T) && er < 0.02 && et < 0.02;
        failures += !pass;
        printf("f = %.1f GHz  |R| = %.5f (%.5f)  |T| = %.5f (%.5f)  err %.3f %% / %.3f %%  %s\n",
               f * 1e-9, R, r_th, T, t_th, er * 100, et * 100, pass ? "PASS" : "FAIL");
        len += snprintf(md + len, sizeof md - (size_t)len,
                        "| %.1f | %.5f | %.5f | %.3f %% | %.3f %% | %s |\n", f * 1e-9, R, T,
                        er * 100, et * 100, pass ? "PASS" : "FAIL");
    }

    /* TFSF leakage in the reference run */
    double peak_inc = 0.0, peak_leak = 0.0;
    for (size_t i = 0; i < N; ++i) {
        peak_inc = fmax(peak_inc, fabs((double)pr[i * np + 1]));
        peak_leak = fmax(peak_leak, fabs((double)pr[i * np + 0]));
    }
    const double leak_db = 20.0 * log10(peak_leak / peak_inc + 1e-30);
    const int leak_pass = leak_db < -60.0;
    failures += !leak_pass;
    printf("TFSF leakage into scattered-field region: %.1f dB  %s\n", leak_db,
           leak_pass ? "PASS" : "FAIL");
    len += snprintf(md + len, sizeof md - (size_t)len, "| TFSF leakage | %.1f dB | | | | %s |\n",
                    leak_db, leak_pass ? "PASS" : "FAIL");

    /* DFT monitor vs host DFT of probe 2 (same Ex node) */
    {
        const HemFdtdMonitor *m = &gt.mon[0];
        uint32_t ijk[3];
        const double pos[3] = {2 * CELL, 2 * CELL, Z_T};
        hem_fdtd_node_for(&gt, HEM_EX, pos, ijk);
        const size_t cells = (size_t)m->w * m->h, cell = ijk[0] + (size_t)m->w * ijk[1];
        const double re = dft[m->offset + cell], im = dft[m->offset + cells + cell];
        const double mon = sqrt(re * re + im * im) * gt.dt;
        const double host = amp(pt, np, 2, N, gt.dt, F_MON);
        const double rel = fabs(mon - host) / host;
        const int mon_pass = isfinite(mon) && rel < 1e-3;
        failures += !mon_pass;
        printf("DFT monitor vs probe DFT at %.1f GHz: %.6e vs %.6e (rel %.2e)  %s\n", F_MON * 1e-9,
               mon, host, rel, mon_pass ? "PASS" : "FAIL");
        len += snprintf(md + len, sizeof md - (size_t)len,
                        "| DFT monitor | rel %.2e | | | | %s |\n", rel, mon_pass ? "PASS" : "FAIL");
    }
    val_summary(md);
    free(pr);
    free(pt);
    free(dft);
    hem_fdtd_setup_free(&gr);
    hem_fdtd_setup_free(&gt);
    printf("%s\n", failures ? "VALIDATION FAILED" : "VALIDATION PASSED");
    return failures ? 1 : 0;
}
