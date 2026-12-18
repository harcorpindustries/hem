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

/* mode 0: PEC walls; 1: CPML; 2: periodic x/y + one-sided plane wave + monitor;
 * 3: CPML + closed TFSF box around the scatterers + monitor; 4: mode 0 with a conformal PEC
 * sphere */
static void build_scene(HemScene *s, int mode) {
    const int conformal = mode == 4;
    if (conformal) {
        mode = 0;
    }
    const int with_cpml = mode == 1;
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
    if (mode >= 2) {
        diel.npoles = 2;
        diel.poles[0].type = HEM_POLE_LORENTZ;
        diel.poles[0].delta_eps = 1.5;
        diel.poles[0].f0 = 9e9;
        diel.poles[0].gamma = 1e9;
        diel.poles[1].type = HEM_POLE_DEBYE;
        diel.poles[1].delta_eps = 2.0;
        diel.poles[1].tau = 20e-12;
    }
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
    if (conformal) {
        sph.material = HEM_MATERIAL_PEC;
        s->conformal = 1;
        s->courant = 0.7;
    }
    hem_scene_add_shape(s, &sph);
    if (conformal) { /* thin wires with a junction, a resistive and a PEC sheet */
        HemShape w;
        memset(&w, 0, sizeof w);
        w.type = HEM_SHAPE_WIRE;
        w.material = HEM_MATERIAL_PEC;
        w.radius = 0.0002;
        w.min[0] = 0.02;
        w.max[0] = 0.08;
        w.min[1] = w.max[1] = 0.03;
        w.min[2] = w.max[2] = 0.05;
        hem_scene_add_shape(s, &w);
        w.min[0] = w.max[0] = 0.05;
        w.min[2] = 0.05;
        w.max[2] = 0.06;
        hem_scene_add_shape(s, &w);
        HemShape sh;
        memset(&sh, 0, sizeof sh);
        sh.type = HEM_SHAPE_SHEET;
        sh.material = HEM_MATERIAL_VACUUM;
        sh.sheet_resistance = 100.0;
        sh.min[0] = 0.06;
        sh.max[0] = 0.09;
        sh.min[1] = 0.05;
        sh.max[1] = 0.07;
        sh.min[2] = sh.max[2] = 0.012;
        hem_scene_add_shape(s, &sh);
        sh.material = HEM_MATERIAL_PEC;
        sh.sheet_resistance = 0.0;
        sh.min[0] = 0.01;
        sh.max[0] = 0.04;
        sh.min[1] = sh.max[1] = 0.074;
        sh.min[2] = 0.01;
        sh.max[2] = 0.03;
        hem_scene_add_shape(s, &sh);
    }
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
    if (mode >= 2) {
        HemPlaneWave *pw = &s->plane_wave;
        memset(pw, 0, sizeof *pw);
        pw->enabled = 1;
        pw->axis = mode == 2 ? 2 : 0;
        pw->direction = mode == 2 ? 1 : -1;
        pw->polarization = 1;
        pw->wave.type = HEM_WAVE_MOD_GAUSSIAN;
        pw->wave.f0 = 8e9;
        pw->wave.bandwidth = 8e9;
        pw->wave.amplitude = 1.0;
        pw->has_box = 1;
        if (mode == 2) {
            for (int f = 0; f < 4; ++f) {
                s->boundary[f] = HEM_BC_PERIODIC;
            }
            s->boundary[HEM_FACE_ZMIN] = s->boundary[HEM_FACE_ZMAX] = HEM_BC_CPML;
            s->pml.cells = 6;
            pw->box_max[0] = pw->box_max[1] = 1.0; /* periodic axes span the full period */
            pw->box_min[2] = 0.006;
            pw->box_max[2] = 1.0;
        } else {
            for (int f = 0; f < 6; ++f) {
                s->boundary[f] = HEM_BC_CPML;
            }
            s->pml.cells = 6;
            pw->box_min[0] = 0.006;
            pw->box_min[1] = 0.006;
            pw->box_min[2] = 0.006;
            pw->box_max[0] = 0.09;
            pw->box_max[1] = 0.074;
            pw->box_max[2] = 0.058;
        }
        HemMonitor mon;
        memset(&mon, 0, sizeof mon);
        snprintf(mon.name, sizeof mon.name, "m");
        mon.axis = 1;
        mon.position = 0.04;
        mon.nfreq = 3;
        mon.freq[0] = 5e9;
        mon.freq[1] = 8e9;
        mon.freq[2] = 11e9;
        hem_scene_add_monitor(s, &mon);
    }
    if (mode == 1) {
        HemPort port;
        memset(&port, 0, sizeof port);
        snprintf(port.name, sizeof port.name, "P");
        port.axis = 2;
        port.min[0] = 0.03;
        port.max[0] = 0.034;
        port.min[1] = 0.05;
        port.max[1] = 0.052;
        port.min[2] = 0.02;
        port.max[2] = 0.026;
        port.impedance = 50.0;
        port.excite = 1;
        port.wave.type = HEM_WAVE_GAUSSIAN;
        port.wave.f_max = 10e9;
        port.wave.amplitude = 1.0;
        hem_scene_add_port(s, &port);
    }
    tu_add_probe(s, HEM_EZ, 0.05, 0.04, 0.03);
    tu_add_probe(s, HEM_HY, 0.08, 0.02, 0.03);
    tu_add_probe(s, HEM_EY, 0.02, 0.02, 0.05);
}

static void run_compare(int mode) {
    static const char *const names[5] = {"pec", "cpml", "periodic+pw", "tfsf-box", "conformal"};
    HemScene scene;
    build_scene(&scene, mode);
    char err[256];
    HemFdtdSetup setup;
    int built = hem_fdtd_setup_build(&scene, &setup, err, sizeof err);
    hem_scene_free(&scene);
    CHECK(built == 0);
    if (built != 0) {
        fprintf(stderr, "setup: %s\n", err);
        return;
    }
    if (mode == 4) {
        printf("[conformal] %u face corrections, %u reopened edges, %u wires\n", setup.nconf,
               setup.conf_edges, setup.nwire);
        CHECK(setup.nconf > 0 && setup.nwire == 2);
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
        {
            /* one dispatch per kernel and step: every monitor shares one, probes and ports
             * share one, and the step counter needs none */
            const int periodic = setup.periodic[0] || setup.periodic[1] || setup.periodic[2];
            const uint32_t want = 2u + (setup.nconf ? 1u : 0u) + (setup.tfsf ? 4u : 0u) +
                                  (periodic ? 2u : 0u) + (setup.ndisp ? 2u : 0u) +
                                  (setup.nsrc ? 1u : 0u) + (setup.nmon ? 1u : 0u) +
                                  (setup.nprobe || setup.nport ? 1u : 0u);
            printf("[%s] %u dispatches per step (%u monitors, %u probes, %u ports)\n", names[mode],
                   g.dispatches_per_step, setup.nmon, setup.nprobe, setup.nport);
            CHECK(g.dispatches_per_step == want);
        }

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
        printf("[%s] max |E| %.4e  max |H| %.4e\n", names[mode], ref_e, ref_h);
        printf("relative max diff: E %.3e  H %.3e  probes %.3e\n", de, dh, dp);
        CHECK(ref_e > 0.0 && ref_h > 0.0);
        CHECK(de < 1e-4);
        CHECK(dh < 1e-4);
        CHECK(dp < 1e-4);
        if (setup.nport) {
            float *V = (float *)malloc((size_t)setup.steps * setup.nport * sizeof(float));
            CHECK(hem_fdtd_gpu_read_ports(&g, V) == 0);
            const size_t nv = (size_t)setup.steps * setup.nport;
            double ref_v = max_abs(cpu.port_v, nv);
            double dv = max_diff(V, cpu.port_v, nv) / ref_v;
            printf("[%s] port voltage max %.4e  relative max diff %.3e\n", names[mode], ref_v, dv);
            CHECK(ref_v > 0.0);
            CHECK(dv < 1e-4);
            free(V);
        }
        if (setup.dft_count) {
            float *D = (float *)malloc((size_t)setup.dft_count * sizeof(float));
            CHECK(hem_fdtd_gpu_read_dft(&g, D) == 0);
            double ref_d = max_abs(cpu.dft, (size_t)setup.dft_count);
            double dd = max_diff(D, cpu.dft, (size_t)setup.dft_count) / ref_d;
            printf("[%s] dft max %.4e  relative max diff %.3e\n", names[mode], ref_d, dd);
            CHECK(ref_d > 0.0);
            CHECK(dd < 1e-3);
            free(D);
        }
        {
            /* the tiled field updates (HEM_GPU_TILING) give bit-identical results */
            gpu.tiling = !gpu.tiling;
            HemFdtdGpu t;
            CHECK(hem_fdtd_gpu_init(&t, &gpu, &setup) == 0);
            gpu.tiling = !gpu.tiling;
            hem_fdtd_gpu_run(&t, 50);
            hem_fdtd_gpu_run(&t, setup.steps);
            float *E2 = (float *)malloc(nf * sizeof(float));
            float *H2 = (float *)malloc(nf * sizeof(float));
            float *P2 = (float *)malloc((np ? np : 1) * sizeof(float));
            CHECK(hem_fdtd_gpu_read_fields(&t, E2, H2) == 0);
            CHECK(hem_fdtd_gpu_read_probes(&t, P2) == 0);
            const int same = memcmp(E, E2, nf * sizeof(float)) == 0 &&
                             memcmp(H, H2, nf * sizeof(float)) == 0 &&
                             (np == 0 || memcmp(P, P2, np * sizeof(float)) == 0);
            printf("[%s] tiled %s vs plain: %s\n", names[mode], t.tiling ? "on" : "off",
                   same ? "bit-identical" : "DIFFERENT");
            CHECK(t.tiling != g.tiling);
            CHECK(same);
            free(E2);
            free(H2);
            free(P2);
            hem_fdtd_gpu_destroy(&t);
        }
        if (!g.tiling) {
            /* every workgroup shape the tuner may pick (fdtd_tune.c) gives bit-identical
             * results, also shapes that do not divide the grid */
            static const uint32_t shapes[][3] = {{32, 8, 1}, {16, 4, 4}, {64, 2, 2}, {5, 3, 2}};
            for (int k = 0; k < 4; ++k) {
                memcpy(gpu.field_wg, shapes[k], sizeof gpu.field_wg);
                HemFdtdGpu t;
                CHECK(hem_fdtd_gpu_init(&t, &gpu, &setup) == 0);
                memset(gpu.field_wg, 0, sizeof gpu.field_wg);
                CHECK(t.wg[0] == shapes[k][0] && t.wg[1] == shapes[k][1] &&
                      t.wg[2] == shapes[k][2]);
                hem_fdtd_gpu_run(&t, 50);
                hem_fdtd_gpu_run(&t, setup.steps);
                float *E2 = (float *)malloc(nf * sizeof(float));
                float *H2 = (float *)malloc(nf * sizeof(float));
                float *P2 = (float *)malloc((np ? np : 1) * sizeof(float));
                CHECK(hem_fdtd_gpu_read_fields(&t, E2, H2) == 0);
                CHECK(hem_fdtd_gpu_read_probes(&t, P2) == 0);
                const int same = memcmp(E, E2, nf * sizeof(float)) == 0 &&
                                 memcmp(H, H2, nf * sizeof(float)) == 0 &&
                                 (np == 0 || memcmp(P, P2, np * sizeof(float)) == 0);
                printf("[%s] workgroup %ux%ux%u vs %ux%ux%u: %s\n", names[mode], shapes[k][0],
                       shapes[k][1], shapes[k][2], g.wg[0], g.wg[1], g.wg[2],
                       same ? "bit-identical" : "DIFFERENT");
                CHECK(same);
                free(E2);
                free(H2);
                free(P2);
                hem_fdtd_gpu_destroy(&t);
            }
        }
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

static void test_gpu_matches_cpu_periodic_plane_wave(void) {
    run_compare(2);
}

static void test_gpu_matches_cpu_tfsf_box(void) {
    run_compare(3);
}

static void test_gpu_matches_cpu_conformal(void) {
    run_compare(4);
}

int main(void) {
    RUN_TEST(test_gpu_matches_cpu_pec);
    RUN_TEST(test_gpu_matches_cpu_cpml);
    RUN_TEST(test_gpu_matches_cpu_periodic_plane_wave);
    RUN_TEST(test_gpu_matches_cpu_tfsf_box);
    RUN_TEST(test_gpu_matches_cpu_conformal);
    return TEST_EXIT();
}
