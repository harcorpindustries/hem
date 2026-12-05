/*
 * GPU kernels vs CPU reference on a heterogeneous scene: dielectric sphere,
 * lossy magnetic box, PEC block, several sources and E/H probes.
 */
#include "hem/hem.h"
#include "hem/scene.h"
#include "hem_test.h"

#include "fdtd/fdtd.h"
#include "fdtd/fdtd_gpu.h"
#include "gpu/gpu_context.h"
#include "scene_util.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static double max_abs(const float *a, size_t n) {
    double m = 0.0;
    for (size_t i = 0; i < n; ++i) {
        double v = fabs((double)a[i]);
        if (v > m) {
            m = v;
        }
    }
    return m;
}

static double max_diff(const float *a, const float *b, size_t n) {
    double m = 0.0;
    for (size_t i = 0; i < n; ++i) {
        double v = fabs((double)a[i] - (double)b[i]);
        if (v > m) {
            m = v;
        }
    }
    return m;
}

static void build_scene(HemScene *s, int with_cpml) {
    hem_scene_init(s);
    tu_set_domain(s, 0, 0, 0, 0.096, 0.08, 0.064, 0.002);
    s->steps = 220;
    if (with_cpml) {
        for (int f = 0; f < 6; ++f) {
            s->boundary[f] = (f == HEM_FACE_YMIN) ? HEM_BC_PEC : HEM_BC_CPML;
        }
        s->pml.cells = 6;
        s->pml.kappa_max = 3.0;
    }
    HemMaterial diel;
    memset(&diel, 0, sizeof diel);
    snprintf(diel.name, sizeof diel.name, "diel");
    diel.eps_r = 4.0;
    diel.mu_r = 1.0;
    diel.sigma = 0.05;
    int m_diel = hem_scene_add_material(s, &diel);
    HemMaterial mag = diel;
    snprintf(mag.name, sizeof mag.name, "mag");
    mag.eps_r = 2.0;
    mag.mu_r = 3.0;
    mag.sigma = 0.0;
    mag.sigma_m = 200.0;
    int m_mag = hem_scene_add_material(s, &mag);

    HemShape sph;
    memset(&sph, 0, sizeof sph);
    sph.type = HEM_SHAPE_SPHERE;
    sph.material = m_diel;
    sph.center[0] = 0.05;
    sph.center[1] = 0.04;
    sph.center[2] = 0.03;
    sph.radius = 0.015;
    hem_scene_add_shape(s, &sph);
    HemShape box;
    memset(&box, 0, sizeof box);
    box.type = HEM_SHAPE_BOX;
    box.material = m_mag;
    box.min[0] = 0.07;
    box.min[1] = 0.01;
    box.min[2] = 0.01;
    box.max[0] = 0.09;
    box.max[1] = 0.03;
    box.max[2] = 0.05;
    hem_scene_add_shape(s, &box);
    HemShape pec = box;
    pec.material = HEM_MATERIAL_PEC;
    pec.min[0] = 0.01;
    pec.max[0] = 0.02;
    pec.min[1] = 0.05;
    pec.max[1] = 0.07;
    hem_scene_add_shape(s, &pec);

    HemWaveform w;
    memset(&w, 0, sizeof w);
    w.type = HEM_WAVE_MOD_GAUSSIAN;
    w.f0 = 6e9;
    w.bandwidth = 6e9;
    w.amplitude = 0.01;
    tu_add_source(s, HEM_EZ, 0.03, 0.03, 0.03, &w);
    w.type = HEM_WAVE_GAUSSIAN;
    w.f_max = 10e9;
    tu_add_source(s, HEM_EX, 0.06, 0.06, 0.02, &w);
    tu_add_probe(s, HEM_EZ, 0.05, 0.04, 0.03);
    tu_add_probe(s, HEM_HY, 0.08, 0.02, 0.03);
    tu_add_probe(s, HEM_EY, 0.02, 0.02, 0.05);
}

static void run_compare(int with_cpml) {
    HemScene scene;
    build_scene(&scene, with_cpml);
    char err[256];
    HemFdtdSetup setup;
    int built = hem_fdtd_setup_build(&scene, &setup, err, sizeof err);
    hem_scene_free(&scene);
    CHECK(built == 0);
    if (built != 0) {
        fprintf(stderr, "setup: %s\n", err);
        return;
    }

    HemFdtdCpu cpu;
    CHECK(hem_fdtd_cpu_init(&cpu, &setup) == 0);
    hem_fdtd_cpu_run(&cpu, setup.steps);

    HemGpu gpu;
    HemGpuOptions opt;
    hem_gpu_options_from_env(&opt);
    int gpu_ok =
        hem_gpu_create_instance(&gpu, &opt) == 0 && hem_gpu_create_device(&gpu, &opt, NULL) == 0;
    CHECK(gpu_ok);
    if (gpu_ok) {
        HemFdtdGpu g;
        CHECK(hem_fdtd_gpu_init(&g, &gpu, &setup) == 0);
        /* uneven chunks exercise batching */
        hem_fdtd_gpu_run(&g, 37);
        hem_fdtd_gpu_run(&g, 100);
        hem_fdtd_gpu_run(&g, setup.steps);
        CHECK(g.step == setup.steps);

        const size_t nf = (size_t)(3 * setup.n);
        const size_t np = (size_t)setup.steps * setup.nprobe;
        float *E = (float *)malloc(nf * sizeof(float));
        float *H = (float *)malloc(nf * sizeof(float));
        float *P = (float *)malloc(np * sizeof(float));
        CHECK(hem_fdtd_gpu_read_fields(&g, E, H) == 0);
        CHECK(hem_fdtd_gpu_read_probes(&g, P) == 0);

        double ref_e = max_abs(cpu.E, nf), ref_h = max_abs(cpu.H, nf);
        double de = max_diff(E, cpu.E, nf) / ref_e;
        double dh = max_diff(H, cpu.H, nf) / ref_h;
        double dp = 0.0;
        for (uint32_t p = 0; p < setup.nprobe; ++p) {
            double ref = 0.0, d = 0.0;
            for (uint32_t n = 0; n < setup.steps; ++n) {
                size_t i = (size_t)n * setup.nprobe + p;
                ref = fmax(ref, fabs((double)cpu.probe_out[i]));
                d = fmax(d, fabs((double)cpu.probe_out[i] - (double)P[i]));
            }
            dp = fmax(dp, d / ref);
        }
        printf("[%s] max |E| %.4e  max |H| %.4e\n", with_cpml ? "cpml" : "pec", ref_e, ref_h);
        printf("relative max diff: E %.3e  H %.3e  probes %.3e\n", de, dh, dp);
        CHECK(ref_e > 0.0 && ref_h > 0.0);
        CHECK(de < 1e-4);
        CHECK(dh < 1e-4);
        CHECK(dp < 1e-4);
        free(E);
        free(H);
        free(P);
        hem_fdtd_gpu_destroy(&g);
    }
    hem_gpu_destroy(&gpu);
    hem_fdtd_cpu_free(&cpu);
    hem_fdtd_setup_free(&setup);
}

static void test_gpu_matches_cpu_pec(void) {
    run_compare(0);
}

static void test_gpu_matches_cpu_cpml(void) {
    run_compare(1);
}

int main(void) {
    RUN_TEST(test_gpu_matches_cpu_pec);
    RUN_TEST(test_gpu_matches_cpu_cpml);
    return TEST_EXIT();
}
