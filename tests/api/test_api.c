/*
 * Public API test. Built with only include/ on the include path, so it fails to compile if
 * the public headers are not self-contained or the API misses something a client needs.
 *
 * usage: test_api EXAMPLES_DIR OUT_DIR [--gpu]
 *   --gpu: also run the scene on the GPU and compare with the CPU reference solver
 */
#include <hem/hem.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                        \
            ++g_fail;                                                                              \
        }                                                                                          \
    } while (0)

/* Small free-space scene: dipole source, two probes, one DFT plane, a plane wave and a
 * far-field box. */
static const char *k_scene =
    "{ \"schema_version\": 1, \"name\": \"api\","
    "  \"domain\": { \"min\": [-0.012, -0.012, -0.012], \"max\": [0.012, 0.012, 0.012],"
    "               \"cell\": 0.001 },"
    "  \"time\": { \"steps\": 240, \"courant\": 0.99 },"
    "  \"boundaries\": \"cpml\", \"pml\": { \"cells\": 8 },"
    "  \"materials\": [ { \"name\": \"diel\", \"eps_r\": 4.0 } ],"
    "  \"objects\": [ { \"name\": \"ball\", \"type\": \"sphere\", \"material\": \"diel\","
    "                   \"center\": [0, 0, 0], \"radius\": 0.004 } ],"
    "  \"plane_wave\": { \"direction\": \"+z\", \"polarization\": \"x\","
    "    \"box\": { \"min\": [-0.007, -0.007, -0.007], \"max\": [0.007, 0.007, 0.007] },"
    "    \"waveform\": { \"type\": \"modulated_gaussian\", \"f0\": 10e9, \"bandwidth\": 10e9 } },"
    "  \"far_field\": { \"box\": { \"min\": [-0.009, -0.009, -0.009],"
    "                              \"max\": [0.009, 0.009, 0.009] },"
    "                   \"frequencies\": [8e9, 12e9] },"
    "  \"monitors\": [ { \"name\": \"mid\", \"type\": \"dft_plane\", \"normal\": \"z\","
    "                    \"position\": 0.0, \"frequencies\": [10e9] } ],"
    "  \"probes\": [ { \"name\": \"a\", \"component\": \"Ex\", \"position\": [0, 0, 0.006] },"
    "                { \"name\": \"b\", \"component\": \"Hy\", \"position\": [0, 0, -0.010] } ] }";

static int cancel_at_half(long done, long total, void *user) {
    int *calls = (int *)user;
    ++*calls;
    return done * 2 >= total;
}

/* Runs the scene; returns probe samples (caller frees) and fills rcs[2] (backscatter). */
static float *run_scene(const HemScene *scene, HemBackend backend, const char *out_dir,
                        long *nsamples, double rcs[2]) {
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = backend;
    char err[256];
    HemSolver *sv = hem_solver_create(scene, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "create: %s\n", err);
        ++g_fail;
        return NULL;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    printf("backend %s (%s): grid %dx%dx%d, dt %.4g s, %ld steps\n",
           info.backend == HEM_BACKEND_GPU ? "gpu" : "cpu", info.device, info.nodes[0],
           info.nodes[1], info.nodes[2], info.dt, info.steps);
    CHECK(info.backend == backend);
    CHECK(info.steps == 240);
    CHECK(info.n_probes == 2 && info.n_monitors == 1 && info.n_ports == 0);
    CHECK(info.far_field == 1 && info.far_field_nfreq == 2);
    CHECK(info.nodes[0] == 24 + 1 + 16);
    CHECK(fabs(hem_solver_far_field_freq(sv, 1) - 12e9) < 1.0);
    CHECK(strcmp(hem_solver_probe_name(sv, 1), "b") == 0);

    /* stepping */
    CHECK(hem_solver_steps_done(sv) == 0);
    CHECK(hem_solver_step(sv, 30) == 30);
    CHECK(hem_solver_step(sv, 0) == 30);
    CHECK(hem_solver_step(sv, -1) == -1 && hem_solver_error(sv)[0] != '\0');

    /* buffers that are too small are rejected */
    float tiny[4];
    CHECK(hem_solver_read_probes(sv, tiny, 4) == -1);

    /* a progress callback can stop the run */
    int calls = 0;
    CHECK(hem_solver_run(sv, cancel_at_half, &calls) == 0);
    CHECK(calls > 0);
    CHECK(hem_solver_steps_done(sv) * 2 >= info.steps && hem_solver_steps_done(sv) < info.steps);
    CHECK(hem_solver_run(sv, NULL, NULL) == 0);
    CHECK(hem_solver_steps_done(sv) == info.steps);
    CHECK(hem_solver_step(sv, 10) == info.steps); /* clamped */

    /* probes */
    const size_t np = (size_t)info.steps * 2u;
    float *probes = (float *)calloc(np, sizeof(float));
    CHECK(probes && hem_solver_read_probes(sv, probes, np) == 0);
    double peak = 0.0;
    for (size_t i = 0; probes && i < np; ++i) {
        CHECK(isfinite(probes[i]));
        peak = fmax(peak, fabs((double)probes[i]));
    }
    CHECK(peak > 0.0);

    /* fields */
    const size_t n = (size_t)info.nodes[0] * info.nodes[1] * info.nodes[2];
    float *field = (float *)malloc(n * sizeof(float));
    CHECK(field && hem_solver_read_field(sv, HEM_EX, field, n) == 0);
    CHECK(hem_solver_read_field(sv, HEM_EX, field, n - 1) == -1);

    /* slices match the full field on every axis */
    const int nn[3] = {info.nodes[0], info.nodes[1], info.nodes[2]};
    const size_t pmax = (size_t)nn[0] * nn[1] + (size_t)nn[1] * nn[2] + (size_t)nn[0] * nn[2];
    float *plane = (float *)malloc(pmax * sizeof(float));
    for (int axis = 0; plane && field && axis < 3; ++axis) {
        const int ua = axis == 0 ? 1 : 0, va = axis == 2 ? 1 : 2;
        const int index = nn[axis] / 2 + 1;
        const size_t cnt = (size_t)nn[ua] * (size_t)nn[va];
        CHECK(hem_solver_read_slice(sv, HEM_EX, axis, index, plane, cnt) == 0);
        CHECK(hem_solver_read_slice(sv, HEM_EX, axis, index, plane, cnt - 1) == -1);
        int same = 1;
        double peak_s = 0.0;
        for (int v = 0; v < nn[va]; ++v) {
            for (int u = 0; u < nn[ua]; ++u) {
                int p[3];
                p[axis] = index;
                p[ua] = u;
                p[va] = v;
                const float want =
                    field[(size_t)p[0] + (size_t)nn[0] * ((size_t)p[1] + (size_t)nn[1] * p[2])];
                const float got = plane[(size_t)u + (size_t)nn[ua] * (size_t)v];
                same &= got == want;
                peak_s = fmax(peak_s, fabs((double)got));
            }
        }
        CHECK(same);
        CHECK(peak_s > 0.0);
    }
    CHECK(hem_solver_read_slice(sv, HEM_EX, 3, 0, plane, pmax) == -1);
    CHECK(hem_solver_read_slice(sv, HEM_EX, 2, nn[2], plane, pmax) == -1);
    free(plane);

    /* material map: the dielectric sphere (material 2) at the centre, vacuum at the corner */
    {
        const size_t mc = (size_t)nn[0] * nn[1];
        int *mat = (int *)malloc(mc * sizeof(int));
        const int kc = nn[2] / 2;
        CHECK(mat && hem_solver_read_material_slice(sv, HEM_EX, 2, kc, mat, mc) == 0);
        if (mat) {
            CHECK(mat[(size_t)(nn[0] / 2) + (size_t)nn[0] * (size_t)(nn[1] / 2)] == 2);
            CHECK(mat[0] == 0);
        }
        CHECK(hem_solver_read_material_slice(sv, HEM_HX, 2, kc, mat, mc) == -1);
        free(mat);
    }
    double pos[3];
    hem_solver_node_position(sv, HEM_EX, 0, 0, 0, pos);
    CHECK(fabs(pos[0] - (info.origin[0] + 0.5 * info.cell[0])) < 1e-12);
    CHECK(fabs(pos[1] - info.origin[1]) < 1e-12);

    /* DFT monitor */
    HemMonitorInfo mi;
    CHECK(hem_solver_monitor_info(sv, 0, &mi) == 0);
    CHECK(hem_solver_monitor_info(sv, 1, &mi) == -1); /* far-field faces are not listed */
    hem_solver_monitor_info(sv, 0, &mi);
    CHECK(strcmp(mi.name, "mid") == 0 && mi.axis == 2 && mi.nfreq == 1);
    CHECK(mi.width == info.nodes[0] && mi.height == info.nodes[1]);
    const size_t mc = 6u * (size_t)mi.width * (size_t)mi.height;
    float *mon = (float *)malloc(mc * sizeof(float));
    CHECK(mon && hem_solver_read_monitor(sv, 0, 0, mon, mc) == 0);
    CHECK(hem_solver_read_monitor(sv, 0, 1, mon, mc) == -1);
    double mpeak = 0.0;
    for (size_t i = 0; mon && i < mc; ++i) {
        mpeak = fmax(mpeak, fabs((double)mon[i]));
    }
    CHECK(mpeak > 0.0 && isfinite(mpeak));

    /* far field */
    double out[3];
    for (int f = 0; f < 2; ++f) {
        CHECK(hem_solver_rcs(sv, f, 3.14159265358979323846, 0.0, out) == 0);
        CHECK(isfinite(out[0]) && out[0] > 0.0);
        CHECK(fabs(out[0] - out[1] - out[2]) <= 1e-6 * out[0]);
        rcs[f] = out[0];
    }
    CHECK(hem_solver_rcs(sv, 2, 0.0, 0.0, out) == -1);
    /* the batch: the same values as one direction at a time, to rounding */
    {
        enum { ND = 7 };
        double th[ND], ph[ND], many[3 * ND];
        for (int q = 0; q < ND; ++q) {
            th[q] = 3.14159265358979323846 * q / (ND - 1);
            ph[q] = 0.5 * q;
        }
        CHECK(hem_solver_rcs_many(sv, 1, ND, th, ph, many) == 0);
        for (int q = 0; q < ND; ++q) {
            CHECK(hem_solver_rcs(sv, 1, th[q], ph[q], out) == 0);
            for (int c = 0; c < 3; ++c) {
                /* to rounding of the total: a polarisation can be ~0 in a symmetry plane */
                CHECK(fabs(many[3 * q + c] - out[c]) <= 1e-9 * out[0]);
            }
        }
        CHECK(hem_solver_rcs_many(sv, 1, 0, NULL, NULL, many) == 0);
        CHECK(hem_solver_rcs_many(sv, 2, ND, th, ph, many) == -1);
        CHECK(hem_solver_rcs_many(sv, 1, ND, th, ph, NULL) == -1);
        CHECK(hem_solver_rcs_many(sv, 1, ND, NULL, ph, many) == -1);
    }

    /* files */
    char path[1024];
    snprintf(path, sizeof path, "%s/api_probes_%d.csv", out_dir, (int)backend);
    CHECK(hem_solver_write_probes_csv(sv, path) == 0);
    snprintf(path, sizeof path, "%s/api_farfield_%d.csv", out_dir, (int)backend);
    CHECK(hem_solver_write_far_field_csv(sv, path) == 0);
    snprintf(path, sizeof path, "%s/api_mid_%d.vti", out_dir, (int)backend);
    CHECK(hem_solver_write_monitor_vti(sv, 0, path) == 0);
    snprintf(path, sizeof path, "%s/api_fields_%d.vti", out_dir, (int)backend);
    CHECK(hem_solver_write_fields_vti(sv, path) == 0);
    CHECK(hem_solver_write_probes_csv(sv, "/nonexistent-dir/x.csv") == -1);
    float pv[1];
    CHECK(hem_solver_read_port_voltages(sv, pv, 0) == 0); /* no ports: nothing to read */

    free(field);
    free(mon);
    hem_solver_destroy(sv);
    *nsamples = (long)np;
    return probes;
}

static int test_sparams(const char *examples, HemBackend backend) {
    char path[1024], err[256];
    snprintf(path, sizeof path, "%s/parallel_plate_ports.json", examples);
    HemScene scene;
    if (hem_scene_load_json(path, &scene, err, sizeof err) != 0) {
        fprintf(stderr, "scene: %s\n", err);
        return -1;
    }
    scene.steps = 1500;
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = backend;
    HemSParamResult *r = hem_sparams_run(&scene, &opt, NULL, NULL, err, sizeof err);
    hem_scene_free(&scene);
    if (!r) {
        fprintf(stderr, "sparams: %s\n", err);
        return -1;
    }
    CHECK(hem_sparams_port_count(r) == 2);
    CHECK(hem_sparams_freq_count(r) == 36);
    CHECK(fabs(hem_sparams_freq(r, 0) - 1e9) < 1.0);
    CHECK(fabs(hem_sparams_port_impedance(r, 1) - 300.0) < 1e-9);
    /* the line runs on into the PML beyond both ports, so the two-port is lossy; it is
     * reciprocal and symmetric: S21 = S12, S11 = S22, and passive */
    double worst = 0.0, worst_p = 0.0;
    for (int f = 0; f < hem_sparams_freq_count(r); ++f) {
        double s11[2], s21[2], s12[2], s22[2];
        CHECK(hem_sparams_get(r, f, 0, 0, s11) == 0);
        CHECK(hem_sparams_get(r, f, 1, 0, s21) == 0);
        CHECK(hem_sparams_get(r, f, 0, 1, s12) == 0);
        CHECK(hem_sparams_get(r, f, 1, 1, s22) == 0);
        worst = fmax(worst, hypot(s21[0] - s12[0], s21[1] - s12[1]));
        worst = fmax(worst, hypot(s11[0] - s22[0], s11[1] - s22[1]));
        worst_p =
            fmax(worst_p, s11[0] * s11[0] + s11[1] * s11[1] + s21[0] * s21[0] + s21[1] * s21[1]);
    }
    printf("sparams (%s): max |S21 - S12|, |S11 - S22| = %.2e, max |S11|^2 + |S21|^2 = %.4f\n",
           backend == HEM_BACKEND_GPU ? "gpu" : "cpu", worst, worst_p);
    CHECK(worst < 0.01);
    CHECK(worst_p < 1.0);
    double s[2];
    CHECK(hem_sparams_get(r, 0, 2, 0, s) == -1);
    hem_sparams_destroy(r);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: test_api EXAMPLES_DIR OUT_DIR [--gpu]\n");
        return 2;
    }
    const char *examples = argv[1], *out_dir = argv[2];
    const int gpu = argc > 3 && strcmp(argv[3], "--gpu") == 0;
    printf("HEM %s (%d.%d.%d)\n", hem_version_string(), HEM_VERSION_MAJOR, HEM_VERSION_MINOR,
           HEM_VERSION_PATCH);

    char err[256];
    HemScene scene;
    CHECK(hem_scene_parse_json(k_scene, &scene, err, sizeof err) == 0);
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    CHECK(opt.backend == HEM_BACKEND_AUTO);

    /* invalid scene: creation fails with a message */
    {
        HemScene bad;
        hem_scene_init(&bad);
        err[0] = '\0';
        opt.backend = HEM_BACKEND_CPU;
        CHECK(hem_solver_create(&bad, &opt, err, sizeof err) == NULL);
        CHECK(err[0] != '\0');
        hem_scene_free(&bad);
    }

    long n_cpu = 0, n_gpu = 0;
    double rcs_cpu[2] = {0, 0}, rcs_gpu[2] = {0, 0};
    float *cpu = run_scene(&scene, HEM_BACKEND_CPU, out_dir, &n_cpu, rcs_cpu);
    if (gpu) {
        float *gp = run_scene(&scene, HEM_BACKEND_GPU, out_dir, &n_gpu, rcs_gpu);
        if (cpu && gp && n_cpu == n_gpu) {
            double peak = 0.0, diff = 0.0;
            for (long i = 0; i < n_cpu; ++i) {
                peak = fmax(peak, fabs((double)cpu[i]));
                diff = fmax(diff, fabs((double)cpu[i] - (double)gp[i]));
            }
            printf("gpu vs cpu probes: max diff %.3e of peak %.3e\n", diff, peak);
            CHECK(diff <= 1e-3 * peak);
            for (int f = 0; f < 2; ++f) {
                const double db = 10.0 * log10(rcs_gpu[f] / rcs_cpu[f]);
                printf("gpu vs cpu backscatter RCS, freq %d: %+.4f dB\n", f, db);
                CHECK(fabs(db) < 0.05);
            }
        } else {
            ++g_fail;
        }
        free(gp);
    }
    free(cpu);
    hem_scene_free(&scene);

    CHECK(test_sparams(examples, gpu ? HEM_BACKEND_GPU : HEM_BACKEND_CPU) == 0);

    if (gpu) {
        HemDeviceInfo d;
        hem_solver_options_init(&opt);
        CHECK(hem_device_query(&opt, &d, err, sizeof err) == 0);
        printf("device: %s (%s, %s)\n", d.name, d.backend, d.adapter_type);
        CHECK(d.max_buffer_bytes > 0);
        CHECK(hem_device_selftest(&opt, err, sizeof err) == 0);
    }
    printf("%s (%d failures)\n", g_fail ? "API TEST FAILED" : "API TEST PASSED", g_fail);
    return g_fail ? 1 : 0;
}
