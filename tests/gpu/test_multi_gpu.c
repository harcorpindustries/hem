/*
 * Several GPUs (domain decomposition): the same scene on one GPU and cut over 2 or 3 devices
 * must give bit-identical fields, probes, port voltages, DFT monitors and far fields. CI has
 * one (software) GPU, so the devices are several devices on that one adapter
 * (HemSolverOptions.gpu_count = -N); the exchange path is the same as with separate GPUs.
 *
 * usage: test_multi_gpu <examples dir>
 */
#include "hem_test.h"

#include "hem/hem.h"

#include <stdlib.h>
#include <string.h>

static const char *g_dir;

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

/* FNV-1a over bytes */
static unsigned long long fnv(unsigned long long h, const void *p, size_t n) {
    const unsigned char *b = (const unsigned char *)p;
    for (size_t i = 0; i < n; ++i) {
        h = (h ^ b[i]) * 1099511628211ull;
    }
    return h;
}

typedef struct Result {
    unsigned long long fields, probes, ports, monitors, rcs;
    int gpus, halo;
    char device[256];
} Result;

static int run(const HemScene *scene, int gpus, int halo, Result *r) {
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_GPU;
    opt.gpu_count = gpus;
    opt.gpu_halo = halo;
    char err[512] = "";
    HemSolver *sv = hem_solver_create(scene, &opt, err, sizeof err);
    if (!sv) {
        printf("  solver (%d GPUs): %s\n", gpus, err);
        return -1;
    }
    HemSolverInfo in;
    hem_solver_get_info(sv, &in);
    r->gpus = in.gpu_count;
    r->halo = in.gpu_halo;
    snprintf(r->device, sizeof r->device, "%s", in.device);
    int rc = 0;
    /* uneven calls: the exchange must not depend on how the steps are asked for */
    if (hem_solver_step(sv, 7) < 0 || hem_solver_step(sv, 30) < 0 ||
        hem_solver_run(sv, NULL, NULL) != 0) {
        printf("  run: %s\n", hem_solver_error(sv));
        hem_solver_destroy(sv);
        return -1;
    }
    const size_t n = (size_t)in.nodes[0] * in.nodes[1] * in.nodes[2];
    const size_t np = (size_t)in.steps * (size_t)in.n_probes;
    const size_t nv = (size_t)in.steps * (size_t)in.n_ports;
    size_t big = n > np ? n : np;
    big = big > nv ? big : nv;
    for (int m = 0; m < in.n_monitors; ++m) {
        HemMonitorInfo mi;
        if (hem_solver_monitor_info(sv, m, &mi) == 0) {
            const size_t c = 6u * (size_t)mi.width * mi.height;
            big = c > big ? c : big;
        }
    }
    float *buf = (float *)malloc(big * sizeof(float));
    unsigned long long h = 1469598103934665603ull;
    for (int c = HEM_EX; c <= HEM_HZ && rc == 0; ++c) {
        rc |= hem_solver_read_field(sv, (HemComponent)c, buf, n);
        h = fnv(h, buf, n * sizeof(float));
    }
    r->fields = h;
    h = 1469598103934665603ull;
    if (np) {
        rc |= hem_solver_read_probes(sv, buf, np);
        h = fnv(h, buf, np * sizeof(float));
    }
    r->probes = h;
    h = 1469598103934665603ull;
    if (nv) {
        rc |= hem_solver_read_port_voltages(sv, buf, nv);
        h = fnv(h, buf, nv * sizeof(float));
    }
    r->ports = h;
    h = 1469598103934665603ull;
    for (int m = 0; m < in.n_monitors; ++m) {
        HemMonitorInfo mi;
        hem_solver_monitor_info(sv, m, &mi);
        const size_t c = 6u * (size_t)mi.width * mi.height;
        for (int f = 0; f < mi.nfreq; ++f) {
            rc |= hem_solver_read_monitor(sv, m, f, buf, c);
            h = fnv(h, buf, c * sizeof(float));
        }
    }
    /* a slice across the cut and one along it */
    for (int axis = 0; axis < 3; ++axis) {
        const int ua = axis == 0 ? 1 : 0, va = axis == 2 ? 1 : 2;
        const size_t c = (size_t)in.nodes[ua] * in.nodes[va];
        rc |= hem_solver_read_slice(sv, HEM_EZ, axis, in.nodes[axis] / 3, buf, c);
        h = fnv(h, buf, c * sizeof(float));
    }
    r->monitors = h;
    h = 1469598103934665603ull;
    for (int f = 0; in.far_field && f < in.far_field_nfreq; ++f) {
        double o[3];
        rc |= hem_solver_rcs(sv, f, 1.1, 0.4, o);
        h = fnv(h, o, sizeof o);
    }
    r->rcs = h;
    free(buf);
    if (rc) {
        printf("  readback: %s\n", hem_solver_error(sv));
    }
    hem_solver_destroy(sv);
    return rc ? -1 : 0;
}

static void compare(const char *label, HemScene *s, int gpus, int halo) {
    Result one, many;
    memset(&one, 0, sizeof one);
    memset(&many, 0, sizeof many);
    const int ok1 = run(s, 1, 0, &one) == 0;
    const int ok2 = run(s, -gpus, halo, &many) == 0;
    CHECK(ok1 && ok2);
    if (!ok1 || !ok2) {
        return;
    }
    const int same = one.fields == many.fields && one.probes == many.probes &&
                     one.ports == many.ports && one.monitors == many.monitors &&
                     one.rcs == many.rcs;
    printf("%s: %s, %d GPUs (%d ghost layers) vs 1: fields %s probes %s ports %s monitors %s "
           "rcs %s -> %s\n",
           label, many.device, many.gpus, many.halo, one.fields == many.fields ? "=" : "X",
           one.probes == many.probes ? "=" : "X", one.ports == many.ports ? "=" : "X",
           one.monitors == many.monitors ? "=" : "X", one.rcs == many.rcs ? "=" : "X",
           same ? "bit-identical" : "DIFFERENT");
    CHECK(many.gpus == gpus);
    CHECK(same);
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

static void example(const char *file, long steps, int monitors, int gpus, int halo) {
    HemScene s;
    if (load(file, steps, &s) != 0) {
        CHECK(0);
        return;
    }
    if (monitors) {
        add_monitors(&s);
    }
    compare(file, &s, gpus, halo);
    hem_scene_free(&s);
}

static void test_scenes(void) {
    example("dipole_freespace.json", 90, 1, 2, 0); /* automatic ghost layers */
    example("dipole_freespace.json", 90, 1, 3, 4);
    example("plane_wave_sphere.json", 120, 0, 2, 3);
    example("pec_sphere_conformal.json", 80, 0, 3, 2);
    example("fresnel_halfspace.json", 200, 1, 2, 5);
    example("nano_gold_sphere.json", 60, 0, 2, 2);
    example("parallel_plate_ports.json", 150, 0, 3, 2);
}

static void test_plane_wave_reversed(void) {
    HemScene s;
    if (load("fresnel_halfspace.json", 200, &s) == 0) {
        s.plane_wave.direction = -s.plane_wave.direction;
        compare("fresnel_halfspace.json (reversed)", &s, 3, 3);
        hem_scene_free(&s);
    }
}

static void test_particles_refused(void) {
    HemScene s;
    if (load("plasma_slab.json", 10, &s) != 0) {
        CHECK(0);
        return;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_GPU;
    opt.gpu_count = -2;
    char err[512] = "";
    HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
    printf("particles on 2 GPUs: %s\n", sv ? "accepted" : err);
    CHECK(sv == NULL);
    CHECK(strstr(err, "single GPU") != NULL);
    hem_solver_destroy(sv);
    hem_scene_free(&s);
}

int main(int argc, char **argv) {
    g_dir = argc > 1 ? argv[1] : NULL;
    if (!g_dir) {
        printf("usage: test_multi_gpu <examples dir>\n");
        return 1;
    }
    RUN_TEST(test_scenes);
    RUN_TEST(test_plane_wave_reversed);
    RUN_TEST(test_particles_refused);
    return TEST_EXIT();
}
