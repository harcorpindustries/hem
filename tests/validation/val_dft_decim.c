/*
 * Validation: DFT decimation. The same scenes run with the monitors accumulated every step
 * (time.dft_decimation = 1) and every N steps (auto); the results must agree far inside the
 * other validations' tolerances:
 *   - a dielectric sphere under a TF/SF plane wave: bistatic RCS from the NF2FF box, E- and
 *     H-plane, 3 frequencies, points within 20 dB of each cut's peak: |difference| < 0.05 dB
 *     (val_rcs allows 1 dB against Mie);
 *   - a dipole (current source) with a DFT plane monitor: relative L2 difference of the
 *     complex amplitudes < 2e-3 per frequency.
 *
 * usage: val_dft_decim [--gpu]
 */
#include "hem/scene.h"
#include "fdtd/nf2ff.h"
#include "scene_util.h"
#include "val_common.h"

#include <math.h>

static float *run_dft(const HemFdtdSetup *g, int use_gpu) {
    float *dft = (float *)calloc((size_t)g->dft_count, sizeof(float));
    int ok = 0;
    if (!dft) {
        return NULL;
    }
    if (use_gpu) {
        HemGpu gpu;
        HemGpuOptions opt;
        hem_gpu_options_from_env(&opt);
        if (hem_gpu_create_instance(&gpu, &opt) == 0 &&
            hem_gpu_create_device(&gpu, &opt, NULL) == 0) {
            HemFdtdGpu gg;
            if (hem_fdtd_gpu_init(&gg, &gpu, g) == 0) {
                hem_fdtd_gpu_run(&gg, g->steps);
                ok = hem_fdtd_gpu_read_dft(&gg, dft) == 0;
                hem_fdtd_gpu_destroy(&gg);
            }
        }
        hem_gpu_destroy(&gpu);
    } else {
        HemFdtdCpu cpu;
        if (hem_fdtd_cpu_init(&cpu, g) == 0) {
            hem_fdtd_cpu_run(&cpu, g->steps);
            memcpy(dft, cpu.dft, (size_t)g->dft_count * sizeof(float));
            hem_fdtd_cpu_free(&cpu);
            ok = 1;
        }
    }
    if (!ok) {
        free(dft);
        return NULL;
    }
    return dft;
}

static void sphere_scene(HemScene *s, int decimation) {
    hem_scene_init(s);
    tu_set_domain(s, -0.024, -0.024, -0.024, 0.024, 0.024, 0.024, 1.0e-3);
    s->steps = 1600;
    s->dft_decimation = decimation;
    for (int f = 0; f < 6; ++f) {
        s->boundary[f] = HEM_BC_CPML;
    }
    s->pml.cells = 8;
    HemMaterial m;
    memset(&m, 0, sizeof m);
    snprintf(m.name, sizeof m.name, "sphere");
    m.eps_r = 4.0;
    m.mu_r = 1.0;
    HemShape sp;
    memset(&sp, 0, sizeof sp);
    sp.type = HEM_SHAPE_SPHERE;
    sp.material = hem_scene_add_material(s, &m);
    sp.radius = 0.009;
    hem_scene_add_shape(s, &sp);
    HemPlaneWave *pw = &s->plane_wave;
    pw->enabled = 1;
    pw->axis = 2;
    pw->direction = 1;
    pw->polarization = 0;
    pw->has_box = 1;
    for (int a = 0; a < 3; ++a) {
        pw->box_min[a] = -0.014;
        pw->box_max[a] = 0.014;
        s->far_field.box_min[a] = -0.018;
        s->far_field.box_max[a] = 0.018;
    }
    pw->wave.type = HEM_WAVE_MOD_GAUSSIAN;
    pw->wave.f0 = 6.0e9;
    pw->wave.bandwidth = 8.0e9;
    pw->wave.amplitude = 1.0;
    s->far_field.enabled = 1;
    s->far_field.nfreq = 3;
    s->far_field.freq[0] = 4.0e9;
    s->far_field.freq[1] = 6.0e9;
    s->far_field.freq[2] = 8.0e9;
}

static void dipole_scene(HemScene *s, int decimation) {
    hem_scene_init(s);
    tu_set_domain(s, -0.02, -0.02, -0.02, 0.02, 0.02, 0.02, 1.0e-3);
    s->steps = 1200;
    s->dft_decimation = decimation;
    for (int f = 0; f < 6; ++f) {
        s->boundary[f] = HEM_BC_CPML;
    }
    s->pml.cells = 8;
    HemWaveform w;
    memset(&w, 0, sizeof w);
    w.type = HEM_WAVE_GAUSSIAN;
    w.f_max = 12.0e9;
    w.amplitude = 1e-3;
    tu_add_source(s, HEM_EZ, 0.0, 0.0, 0.0005, &w);
    HemMonitor mo;
    memset(&mo, 0, sizeof mo);
    snprintf(mo.name, sizeof mo.name, "plane");
    mo.axis = 0;
    mo.position = 0.006;
    mo.nfreq = 3;
    mo.freq[0] = 3.0e9;
    mo.freq[1] = 7.0e9;
    mo.freq[2] = 11.0e9;
    hem_scene_add_monitor(s, &mo);
}

/* Builds both setups; 0 on success. */
static int build_pair(void (*make)(HemScene *, int), HemFdtdSetup *one, HemFdtdSetup *dec) {
    char err[256];
    HemScene s;
    make(&s, 1);
    int rc = hem_fdtd_setup_build(&s, one, err, sizeof err);
    hem_scene_free(&s);
    if (rc != 0) {
        fprintf(stderr, "setup: %s\n", err);
        return -1;
    }
    make(&s, 0);
    rc = hem_fdtd_setup_build(&s, dec, err, sizeof err);
    hem_scene_free(&s);
    if (rc != 0) {
        fprintf(stderr, "setup: %s\n", err);
        hem_fdtd_setup_free(one);
        return -1;
    }
    return 0;
}

int main(int argc, char **argv) {
    const int use_gpu = val_parse_gpu(argc, argv);
    int failures = 0;
    char md[2048];
    int len =
        snprintf(md, sizeof md,
                 "### DFT decimation: every step vs auto (%s)\n\n| case | N | worst | limit | "
                 "result |\n|---|---|---|---|---|\n",
                 use_gpu ? "GPU" : "CPU");

    /* sphere RCS */
    HemFdtdSetup a, b;
    if (build_pair(sphere_scene, &a, &b) != 0) {
        return 1;
    }
    printf("sphere: grid %ux%ux%u, %u steps, decimation auto = %u\n", a.nx, a.ny, a.nz, a.steps,
           b.dft_every);
    double t0 = hem_clock_seconds();
    float *da = run_dft(&a, use_gpu);
    const double ta = hem_clock_seconds() - t0;
    t0 = hem_clock_seconds();
    float *db = run_dft(&b, use_gpu);
    const double tb = hem_clock_seconds() - t0;
    if (!da || !db) {
        fprintf(stderr, "solver run failed\n");
        return 1;
    }
    printf("solver time: every step %.2f s, every %u steps %.2f s\n", ta, b.dft_every, tb);
    double worst = 0.0;
    for (uint32_t fi = 0; fi < 3; ++fi) {
        for (int plane = 0; plane < 2; ++plane) {
            double ra[37], rb[37], peak = 0.0;
            for (int i = 0; i <= 36; ++i) {
                const double th = i * 5.0 * 3.14159265358979323846 / 180.0;
                const double ph = plane ? 3.14159265358979323846 / 2 : 0.0;
                double o[3];
                hem_nf2ff_rcs(&a, da, fi, th, ph, o);
                ra[i] = o[0];
                hem_nf2ff_rcs(&b, db, fi, th, ph, o);
                rb[i] = o[0];
                peak = fmax(peak, ra[i]);
            }
            for (int i = 0; i <= 36; ++i) {
                if (ra[i] > peak * 0.01) {
                    worst = fmax(worst, fabs(10.0 * log10(rb[i] / ra[i])));
                }
            }
        }
    }
    const int pass_rcs = b.dft_every > 1u && isfinite(worst) && worst < 0.05;
    failures += !pass_rcs;
    printf("sphere RCS: max |difference| %.4f dB (limit 0.05)  %s\n", worst,
           pass_rcs ? "PASS" : "FAIL");
    len += snprintf(md + len, sizeof md - (size_t)len,
                    "| sphere RCS | %u | %.4f dB | 0.05 dB | %s |\n", b.dft_every, worst,
                    pass_rcs ? "PASS" : "FAIL");
    free(da);
    free(db);
    hem_fdtd_setup_free(&a);
    hem_fdtd_setup_free(&b);

    /* dipole plane monitor */
    if (build_pair(dipole_scene, &a, &b) != 0) {
        return 1;
    }
    printf("dipole: grid %ux%ux%u, %u steps, decimation auto = %u\n", a.nx, a.ny, a.nz, a.steps,
           b.dft_every);
    da = run_dft(&a, use_gpu);
    db = run_dft(&b, use_gpu);
    if (!da || !db) {
        fprintf(stderr, "solver run failed\n");
        return 1;
    }
    const HemFdtdMonitor *m = &a.mon[0];
    const size_t per_f = (size_t)m->ncomp * 2u * m->w * m->h;
    double worst_l2 = 0.0;
    for (uint32_t f = 0; f < m->nfreq; ++f) {
        double num = 0.0, den = 0.0;
        for (size_t i = 0; i < per_f; ++i) {
            const double x = da[m->offset + f * per_f + i], y = db[m->offset + f * per_f + i];
            num += (y - x) * (y - x);
            den += x * x;
        }
        const double rel = den > 0.0 ? sqrt(num / den) : INFINITY;
        printf("  %.1f GHz: relative L2 difference %.3e\n", m->freq[f] * 1e-9, rel);
        worst_l2 = fmax(worst_l2, rel);
    }
    const int pass_mon = b.dft_every > 1u && isfinite(worst_l2) && worst_l2 < 2e-3;
    failures += !pass_mon;
    printf("dipole monitor: worst relative L2 %.3e (limit 2e-3)  %s\n", worst_l2,
           pass_mon ? "PASS" : "FAIL");
    len +=
        snprintf(md + len, sizeof md - (size_t)len, "| dipole monitor | %u | %.2e | 2e-3 | %s |\n",
                 b.dft_every, worst_l2, pass_mon ? "PASS" : "FAIL");
    free(da);
    free(db);
    hem_fdtd_setup_free(&a);
    hem_fdtd_setup_free(&b);
    val_summary(md);
    return failures ? 1 : 0;
}
