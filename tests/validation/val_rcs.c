/*
 * Validation: bistatic RCS of a dielectric sphere vs the Mie series.
 *
 * Sphere eps_r = 4, radius 12 mm (ka = 1.0 / 1.5 / 2.0 at 4 / 6 / 8 GHz), 1 mm cells,
 * CPML on all faces. A +z travelling, x-polarised plane wave is injected through
 * a closed TF/SF box; the NF2FF box sits in the scattered-field region. The RCS in
 * the E-plane (phi = 0) and H-plane (phi = 90 deg) is compared with Mie at theta =
 * 0..180 deg in 10 deg steps; points more than 20 dB below the cut maximum are
 * reported but not scored. Tolerance 1.0 dB (19 cells per wavelength inside the
 * sphere at 8 GHz).
 *
 * The voxelised sphere differs from the nominal one by up to half a cell; the
 * dielectric-sphere backscatter (front/back-face interference) is very sensitive to
 * that. As is standard for staircased FDTD, Mie is evaluated at the volume-equivalent
 * radius of the voxelised sphere (counted from the E-component material map); the
 * nominal-radius comparison is printed for reference.
 *
 * usage: val_rcs [--gpu]
 */
#include "hem/scene.h"
#include "fdtd/nf2ff.h"
#include "mie.h"
#include "scene_util.h"
#include "val_common.h"

#include <math.h>

#define CELL   1.0e-3
#define RADIUS 0.012
#define EPS_R  4.0

int main(int argc, char **argv) {
    const int use_gpu = val_parse_gpu(argc, argv);
    HemScene s;
    hem_scene_init(&s);
    tu_set_domain(&s, -0.028, -0.028, -0.028, 0.028, 0.028, 0.028, CELL);
    s.steps = 2200;
    s.courant = 0.99;
    for (int f = 0; f < 6; ++f) {
        s.boundary[f] = HEM_BC_CPML;
    }
    s.pml.cells = 10;
    HemMaterial m;
    memset(&m, 0, sizeof m);
    snprintf(m.name, sizeof m.name, "sphere");
    m.eps_r = EPS_R;
    m.mu_r = 1.0;
    HemShape sp;
    memset(&sp, 0, sizeof sp);
    sp.type = HEM_SHAPE_SPHERE;
    sp.material = hem_scene_add_material(&s, &m);
    sp.radius = RADIUS;
    hem_scene_add_shape(&s, &sp);
    HemPlaneWave *pw = &s.plane_wave;
    pw->enabled = 1;
    pw->axis = 2;
    pw->direction = 1;
    pw->polarization = 0;
    pw->has_box = 1;
    for (int a = 0; a < 3; ++a) {
        pw->box_min[a] = -0.018;
        pw->box_max[a] = 0.018;
        s.far_field.box_min[a] = -0.023;
        s.far_field.box_max[a] = 0.023;
    }
    pw->wave.type = HEM_WAVE_MOD_GAUSSIAN;
    pw->wave.f0 = 6.0e9;
    pw->wave.bandwidth = 8.0e9;
    pw->wave.amplitude = 1.0;
    s.far_field.enabled = 1;
    s.far_field.nfreq = 3;
    s.far_field.freq[0] = 4.0e9;
    s.far_field.freq[1] = 6.0e9;
    s.far_field.freq[2] = 8.0e9;

    char err[256];
    HemFdtdSetup g;
    if (hem_fdtd_setup_build(&s, &g, err, sizeof err) != 0) {
        fprintf(stderr, "setup: %s\n", err);
        return 1;
    }
    hem_scene_free(&s);
    printf("grid %ux%ux%u, %u steps, NF2FF faces %u, %s\n", g.nx, g.ny, g.nz, g.steps, g.nmon,
           use_gpu ? "gpu" : "cpu");

    /* volume-equivalent radius from the three E-component material maps */
    uint64_t inside = 0;
    for (uint64_t c = 0; c < g.n; ++c) {
        for (int comp = 0; comp < 3; ++comp) {
            inside += ((g.mat_e[c] >> (8 * comp)) & 0xFFu) == 2u;
        }
    }
    const double vol = (double)inside / 3.0 * g.dx * g.dy * g.dz;
    const double a_eff = cbrt(3.0 * vol / (4.0 * 3.14159265358979323846));
    printf("nominal radius %.3f mm, volume-equivalent radius %.3f mm\n", RADIUS * 1e3,
           a_eff * 1e3);

    float *dft = (float *)calloc((size_t)g.dft_count, sizeof(float));
    int ok = 0;
    const double t0 = hem_clock_seconds();
    if (use_gpu) {
        HemGpu gpu;
        HemGpuOptions opt;
        hem_gpu_options_from_env(&opt);
        if (hem_gpu_create_instance(&gpu, &opt) == 0 &&
            hem_gpu_create_device(&gpu, &opt, NULL) == 0) {
            HemFdtdGpu gg;
            if (hem_fdtd_gpu_init(&gg, &gpu, &g) == 0) {
                hem_fdtd_gpu_run(&gg, g.steps);
                ok = hem_fdtd_gpu_read_dft(&gg, dft) == 0;
                hem_fdtd_gpu_destroy(&gg);
            }
        }
        hem_gpu_destroy(&gpu);
    } else {
        HemFdtdCpu cpu;
        if (hem_fdtd_cpu_init(&cpu, &g) == 0) {
            hem_fdtd_cpu_run(&cpu, g.steps);
            memcpy(dft, cpu.dft, (size_t)g.dft_count * sizeof(float));
            hem_fdtd_cpu_free(&cpu);
            ok = 1;
        }
    }
    if (!ok) {
        fprintf(stderr, "solver run failed\n");
        return 1;
    }
    printf("solver time %.2f s\n", hem_clock_seconds() - t0);

    int failures = 0, scored = 0;
    double worst = 0.0;
    char md[2048];
    int len = snprintf(md, sizeof md,
                       "### Dielectric sphere bistatic RCS vs Mie (%s, a_eff = %.3f mm)\n\n| f "
                       "GHz | cut | max abs dB err | backscatter FDTD / Mie dBsm | result "
                       "|\n|---|---|---|---|---|\n",
                       use_gpu ? "GPU" : "CPU", a_eff * 1e3);
    for (uint32_t fi = 0; fi < 3; ++fi) {
        const double f = g.mon[g.ff_mon[0]].freq[fi];
        for (int plane = 0; plane < 2; ++plane) {
            double mie[19], fd[19], mie_nom[19], peak = 0.0;
            for (int i = 0; i <= 18; ++i) {
                const double th = i * 10.0 * 3.14159265358979323846 / 180.0;
                double out[3];
                hem_nf2ff_rcs(&g, dft, fi, th, plane ? 3.14159265358979323846 / 2 : 0.0, out);
                fd[i] = out[0];
                mie[i] = mie_rcs(a_eff, EPS_R, f, th, plane);
                mie_nom[i] = mie_rcs(RADIUS, EPS_R, f, th, plane);
                peak = fmax(peak, mie[i]);
            }
            double cut_worst = 0.0;
            printf("f = %.0f GHz %s-plane:", f * 1e-9, plane ? "H" : "E");
            for (int i = 0; i <= 18; ++i) {
                const double e = 10.0 * log10(fd[i] / mie[i]);
                printf(" %+.2f", e);
                if (mie[i] > peak * 0.01) {
                    cut_worst = fmax(cut_worst, fabs(e));
                    ++scored;
                }
            }
            printf("  (dB vs Mie at a_eff, theta 0..180)\n");
            double nom_worst = 0.0;
            for (int i = 0; i <= 18; ++i) {
                if (mie_nom[i] > peak * 0.01) {
                    nom_worst = fmax(nom_worst, fabs(10.0 * log10(fd[i] / mie_nom[i])));
                }
            }
            printf("   (vs Mie at the nominal radius: max |err| %.2f dB)\n", nom_worst);
            const int pass = isfinite(cut_worst) && cut_worst < 1.0;
            failures += !pass;
            worst = fmax(worst, cut_worst);
            printf("   max |err| %.2f dB, backscatter %.2f dBsm (Mie %.2f)  %s\n", cut_worst,
                   10 * log10(fd[18]), 10 * log10(mie[18]), pass ? "PASS" : "FAIL");
            len += snprintf(md + len, sizeof md - (size_t)len,
                            "| %.0f | %s | %.2f | %.2f / %.2f | %s |\n", f * 1e-9,
                            plane ? "H" : "E", cut_worst, 10 * log10(fd[18]), 10 * log10(mie[18]),
                            pass ? "PASS" : "FAIL");
        }
    }
    printf("scored %d points, worst %.2f dB\n", scored, worst);
    val_summary(md);
    free(dft);
    hem_fdtd_setup_free(&g);
    printf("%s\n", failures ? "VALIDATION FAILED" : "VALIDATION PASSED");
    return failures ? 1 : 0;
}
