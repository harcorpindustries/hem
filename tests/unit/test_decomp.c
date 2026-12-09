/*
 * Domain decomposition (decomp.h) on the CPU solver: a grid cut into 2 or 3 parts with ghost
 * layers, run in steps of `halo` with the halo exchange between them, must give the single
 * grid's fields, probes, port voltages and DFT monitors bit for bit.
 *
 * usage: test_decomp <examples dir>
 */
#include "hem_test.h"

#include "fdtd/decomp.h"
#include "fdtd/fdtd.h"
#include "hem/scene.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char *g_dir;

/* DFT planes through the middle on all three axes (one is cut, the others are not) */
static void add_monitors(HemScene *s) {
    const double f = 299792458.0 / (20.0 * s->cell[0]);
    for (int a = 0; a < 3; ++a) {
        HemMonitor m;
        memset(&m, 0, sizeof m);
        snprintf(m.name, sizeof m.name, "m%d", a);
        m.axis = a;
        m.position = 0.5 * (s->domain_min[a] + s->domain_max[a]) + 0.37 * s->cell[a];
        m.nfreq = 2;
        m.freq[0] = f;
        m.freq[1] = 0.6 * f;
        hem_scene_add_monitor(s, &m);
    }
}

static int load(const char *file, long steps, HemScene *s) {
    char path[1024], err[256];
    snprintf(path, sizeof path, "%s/%s", g_dir, file);
    if (hem_scene_load_json(path, s, err, sizeof err) != 0) {
        printf("%s: %s\n", file, err);
        return -1;
    }
    s->steps = steps;
    s->duration = 0.0;
    return 0;
}

static int same(const float *a, const float *b, size_t n, const char *what) {
    if (n == 0 || memcmp(a, b, n * sizeof(float)) == 0) {
        return 1;
    }
    size_t bad = 0, first = n;
    for (size_t i = 0; i < n; ++i) {
        if (memcmp(&a[i], &b[i], sizeof(float)) != 0) {
            first = first == n ? i : first;
            ++bad;
        }
    }
    printf("  %s: %zu of %zu differ (first at %zu: %.9g vs %.9g)\n", what, bad, n, first,
           (double)a[first], (double)b[first]);
    return 0;
}

/* Run `scene` whole and cut into `parts` with `halo` ghost layers; compare. */
static void check(const char *label, HemScene *scene, int parts, uint32_t halo) {
    HemFdtdSetup g;
    char err[256];
    if (hem_fdtd_setup_build(scene, &g, err, sizeof err) != 0) {
        printf("%s: setup: %s\n", label, err);
        CHECK(0);
        return;
    }
    HemDecomp d;
    if (hem_decomp_build(&g, parts, halo, &d, err, sizeof err) != 0) {
        printf("%s: decomp: %s\n", label, err);
        CHECK(0);
        hem_fdtd_setup_free(&g);
        return;
    }
    printf("%s: grid %ux%ux%u, %u steps, cut along %c into %d (halo %u):", label, g.nx, g.ny, g.nz,
           g.steps, (char)('x' + d.axis), parts, halo);
    for (int p = 0; p < parts; ++p) {
        printf(" [%u,%u)", d.part[p].own_lo, d.part[p].own_hi);
    }
    printf(", %u halo words per exchange\n", d.part[0].send.count);

    HemFdtdCpu whole;
    CHECK(hem_fdtd_cpu_init(&whole, &g) == 0);
    hem_fdtd_cpu_run(&whole, g.steps);

    HemFdtdCpu cpu[HEM_DECOMP_MAX_PARTS];
    float *send[HEM_DECOMP_MAX_PARTS], *recv[HEM_DECOMP_MAX_PARTS];
    for (int p = 0; p < parts; ++p) {
        CHECK(hem_fdtd_cpu_init(&cpu[p], &d.part[p].setup) == 0);
        send[p] = (float *)malloc((d.part[p].send.count + 1u) * sizeof(float));
        recv[p] = (float *)malloc((d.part[p].recv.count + 1u) * sizeof(float));
    }
    for (uint32_t done = 0; done < g.steps;) {
        const uint32_t chunk = g.steps - done < halo ? g.steps - done : halo;
        for (int p = 0; p < parts; ++p) {
            hem_fdtd_cpu_run(&cpu[p], chunk);
        }
        done += chunk;
        for (int p = 0; p < parts; ++p) {
            float *const arr[HEM_HALO_KINDS] = {cpu[p].E, cpu[p].H, cpu[p].psiE, cpu[p].psiH,
                                                cpu[p].disp_p};
            hem_decomp_gather(&d.part[p].send, arr, send[p]);
        }
        hem_decomp_route(&d, send, recv);
        for (int p = 0; p < parts; ++p) {
            float *const arr[HEM_HALO_KINDS] = {cpu[p].E, cpu[p].H, cpu[p].psiE, cpu[p].psiH,
                                                cpu[p].disp_p};
            hem_decomp_scatter(&d.part[p].recv, arr, recv[p]);
        }
    }

    const size_t n3 = 3u * (size_t)g.n;
    float *E = (float *)calloc(n3, sizeof(float)), *H = (float *)calloc(n3, sizeof(float));
    const float *pe[HEM_DECOMP_MAX_PARTS], *ph[HEM_DECOMP_MAX_PARTS], *pp[HEM_DECOMP_MAX_PARTS];
    const float *pv[HEM_DECOMP_MAX_PARTS], *pd[HEM_DECOMP_MAX_PARTS];
    for (int p = 0; p < parts; ++p) {
        pe[p] = cpu[p].E;
        ph[p] = cpu[p].H;
        pp[p] = cpu[p].probe_out;
        pv[p] = cpu[p].port_v;
        pd[p] = cpu[p].dft;
    }
    hem_decomp_merge_field(&d, &g, pe, E);
    hem_decomp_merge_field(&d, &g, ph, H);
    int ok = same(whole.E, E, n3, "E") & same(whole.H, H, n3, "H");
    const size_t np = (size_t)g.steps * g.nprobe;
    if (np) {
        float *P = (float *)calloc(np, sizeof(float));
        hem_decomp_merge_probes(&d, &g, g.steps, pp, P);
        ok &= same(whole.probe_out, P, np, "probes");
        free(P);
    }
    const size_t nv = (size_t)g.steps * g.nport;
    if (nv) {
        float *V = (float *)calloc(nv, sizeof(float));
        hem_decomp_merge_ports(&d, &g, g.steps, pv, V);
        ok &= same(whole.port_v, V, nv, "ports");
        free(V);
    }
    if (g.dft_count) {
        float *D = (float *)calloc((size_t)g.dft_count, sizeof(float));
        hem_decomp_merge_dft(&d, &g, pd, D);
        ok &= same(whole.dft, D, (size_t)g.dft_count, "dft");
        free(D);
    }
    double peak = 0.0;
    for (size_t i = 0; i < n3; ++i) {
        peak = fmax(peak, fabs((double)whole.E[i]));
    }
    printf("  max |E| %.3e, %u probes, %u ports, %u monitors, %u dispersive, %u conformal: %s\n",
           peak, g.nprobe, g.nport, g.nmon, g.ndisp, g.nconf, ok ? "bit-identical" : "DIFFERENT");
    CHECK(peak > 0.0);
    CHECK(ok);
    free(E);
    free(H);
    for (int p = 0; p < parts; ++p) {
        hem_fdtd_cpu_free(&cpu[p]);
        free(send[p]);
        free(recv[p]);
    }
    hem_fdtd_cpu_free(&whole);
    hem_decomp_free(&d);
    hem_fdtd_setup_free(&g);
}

static void run_example(const char *file, long steps, int monitors, int parts, uint32_t halo) {
    if (!g_dir) {
        return;
    }
    HemScene s;
    if (load(file, steps, &s) != 0) {
        CHECK(0);
        return;
    }
    if (monitors) {
        add_monitors(&s);
    }
    check(file, &s, parts, halo);
    hem_scene_free(&s);
}

static void test_dipole(void) {
    run_example("dipole_freespace.json", 120, 1, 2, 1);
    run_example("dipole_freespace.json", 120, 1, 3, 4);
}

static void test_plane_wave_far_field(void) {
    run_example("plane_wave_sphere.json", 160, 0, 2, 3);
}

static void test_conformal(void) {
    run_example("pec_sphere_conformal.json", 100, 0, 3, 2);
}

static void test_periodic_plane_wave(void) {
    /* periodic x and y: cut along z, the plane wave's own axis, both directions */
    run_example("fresnel_halfspace.json", 300, 1, 3, 5);
    if (!g_dir) {
        return;
    }
    /* a wave travelling down the cut axis (plane_wave_sphere is cut along x, its axis) */
    HemScene s;
    if (load("plane_wave_sphere.json", 160, &s) == 0) {
        s.plane_wave.direction = -s.plane_wave.direction;
        check("plane_wave_sphere.json (reversed)", &s, 3, 3);
        hem_scene_free(&s);
    }
}

static void test_dispersive(void) {
    run_example("nano_gold_sphere.json", 80, 0, 2, 2);
}

static void test_ports_thin_wire(void) {
    run_example("parallel_plate_ports.json", 200, 0, 3, 2);
    run_example("thin_wire_dipole.json", 120, 0, 2, 2);
}

static void test_refusals(void) {
    if (!g_dir) {
        return;
    }
    char err[256] = "";
    HemScene s;
    HemFdtdSetup g;
    HemDecomp d;
    if (load("plasma_slab.json", 20, &s) == 0) {
        if (hem_fdtd_setup_build(&s, &g, err, sizeof err) == 0) {
            CHECK(hem_decomp_build(&g, 2, 2, &d, err, sizeof err) != 0);
            printf("particles: %s\n", err);
            CHECK(strstr(err, "single GPU") != NULL);
            hem_fdtd_setup_free(&g);
        }
        hem_scene_free(&s);
    }
    if (load("dipole_freespace.json", 20, &s) == 0) {
        if (hem_fdtd_setup_build(&s, &g, err, sizeof err) == 0) {
            CHECK(hem_decomp_build(&g, 1, 2, &d, err, sizeof err) != 0);
            CHECK(hem_decomp_build(&g, 2, 0, &d, err, sizeof err) != 0);
            CHECK(hem_decomp_build(&g, 16, 30, &d, err, sizeof err) != 0); /* too thin */
            printf("too thin: %s\n", err);
            hem_fdtd_setup_free(&g);
        }
        hem_scene_free(&s);
    }
}

int main(int argc, char **argv) {
    g_dir = argc > 1 ? argv[1] : NULL;
    if (!g_dir) {
        printf("usage: test_decomp <examples dir>\n");
        return 1;
    }
    RUN_TEST(test_dipole);
    RUN_TEST(test_plane_wave_far_field);
    RUN_TEST(test_conformal);
    RUN_TEST(test_periodic_plane_wave);
    RUN_TEST(test_dispersive);
    RUN_TEST(test_ports_thin_wire);
    RUN_TEST(test_refusals);
    return TEST_EXIT();
}
