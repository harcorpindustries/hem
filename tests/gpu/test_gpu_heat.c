/*
 * Heat conduction on the GPU against the CPU reference (tests/heat_cases.h has the cases):
 *
 *   - the variable-coefficient stencil solver (numerics/gpu_num.h) against numerics/stencil.c
 *   - the same board (two materials, a contact resistance, own and coupled sources,
 *     convection, radiation, fixed temperature, flux) on both devices: explicit, backward
 *     Euler, Crank-Nicolson and steady
 *   - the erfc slab, the energy budget, checkpoint / restore and repeated runs bit for bit
 *   - device "auto" picks the GPU for a large region
 *   - temperatures left on the GPU between steps (read back only when read) give the same
 *     bits as reading them after every step
 *
 * usage: test_gpu_heat [--fast]   (--fast: one case of each kind, for every pull request; the
 * full set is the nightly gpu.heat_full)
 */
#include "heat_cases.h"

#include "gpu/gpu_context.h"
#include "numerics/gpu_num.h"
#include "numerics/stencil.h"

static void test_stencil(void) {
    HemGpu gpu;
    memset(&gpu, 0, sizeof gpu);
    HemGpuOptions opt;
    hem_gpu_options_from_env(&opt);
    if (hem_gpu_create_instance(&gpu, &opt) != 0 || hem_gpu_create_device(&gpu, &opt, NULL) != 0) {
        CHECK(0);
        hem_gpu_destroy(&gpu);
        return;
    }
    char err[256] = "";
    HemGpuNum *num = hem_gpu_num_create(&gpu, 0, err, sizeof err);
    CHECK(num != NULL);
    HemStencil7 op;
    op.n[0] = 17;
    op.n[1] = 9;
    op.n[2] = 6;
    op.periodic = 1u | 4u; /* x and z wrap */
    op.offdiag = 0.5;
    const size_t n = hem_stencil7_count(&op);
    double *coef = (double *)calloc(4 * n, sizeof(double));
    double *x = (double *)calloc(n, sizeof(double)), *b = (double *)calloc(n, sizeof(double));
    float *cf = (float *)calloc(4 * n, sizeof(float)), *bf = (float *)calloc(n, sizeof(float));
    float *xf = (float *)calloc(n, sizeof(float));
    if (!num || !coef || !x || !b || !cf || !bf || !xf) {
        CHECK(0);
    } else {
        unsigned seed = 777u;
        for (size_t q = 0; q < n; ++q) {
            for (int a = 1; a < 4; ++a) {
                seed = seed * 1103515245u + 12345u;
                coef[4 * q + (size_t)a] = 0.2 + 2.0 * (double)(seed >> 16) / 65536.0;
            }
        }
        /* diagonally dominant: the weights around each cell (scaled), plus a capacity term */
        size_t q = 0;
        for (uint32_t k = 0; k < op.n[2]; ++k) {
            for (uint32_t j = 0; j < op.n[1]; ++j) {
                for (uint32_t i = 0; i < op.n[0]; ++i, ++q) {
                    double s = 0.3;
                    for (int a = 0; a < 3; ++a) {
                        const long up = hem_stencil7_neighbour(&op, i, j, k, a, 1);
                        const long dn = hem_stencil7_neighbour(&op, i, j, k, a, -1);
                        s += up >= 0 ? op.offdiag * coef[4 * q + 1 + (size_t)a] : 0.0;
                        s += dn >= 0 ? op.offdiag * coef[4 * (size_t)dn + 1 + (size_t)a] : 0.0;
                    }
                    coef[4 * q] = s;
                    b[q] = sin(0.1 * (double)i) * cos(0.3 * (double)j) + 0.01 * (double)k;
                }
            }
        }
        for (q = 0; q < 4 * n; ++q) {
            cf[q] = (float)coef[q];
        }
        for (q = 0; q < n; ++q) {
            bf[q] = (float)b[q];
        }
        op.coef = coef;
        HemSolveStats cs, gs;
        CHECK(hem_stencil7_pcg(&op, b, x, 1e-12, 2000, &cs) == 0);
        WGPUBuffer gc = hem_gpu_num_buffer(num, "coef", (uint64_t)n * 16u);
        const uint32_t dims[3] = {op.n[0], op.n[1], op.n[2]};
        HemGpuStencil *st = hem_gpu_stencil_create(num, dims, op.periodic, gc, err, sizeof err);
        CHECK(st != NULL);
        if (st) {
            CHECK(hem_gpu_num_upload(num, gc, 0, cf, (uint64_t)n * 16u) == 0);
            CHECK(hem_gpu_num_upload(num, hem_gpu_stencil_b(st), 0, bf, (uint64_t)n * 4u) == 0);
            CHECK(hem_gpu_stencil_solve(st, op.offdiag, 1, 1e-6, 2000, &gs) == 0);
            CHECK(hem_gpu_num_download(num, hem_gpu_stencil_x(st), 0, xf, (uint64_t)n * 4u) == 0);
            double err_max = 0.0, xmax = 0.0;
            for (q = 0; q < n; ++q) {
                err_max = fmax(err_max, fabs(xf[q] - x[q]));
                xmax = fmax(xmax, fabs(x[q]));
            }
            printf("  stencil: CPU %d iterations, GPU %d (relative residual %.2e); largest "
                   "difference %.2e of %.3g\n",
                   cs.iterations, gs.iterations, gs.rel_residual, err_max, xmax);
            CHECK(err_max < 1e-4 * xmax);
            hem_gpu_stencil_destroy(st);
        }
        hem_gpu_num_forget(num, gc);
        wgpuBufferRelease(gc);
    }
    free(coef);
    free(x);
    free(b);
    free(cf);
    free(bf);
    free(xf);
    hem_gpu_num_destroy(num);
    hem_gpu_destroy(&gpu);
}

/* Largest |T_gpu - T_cpu| over the board as a fraction of the temperature range. */
static double board_difference(const char *scheme, double dt, int windows) {
    char json[8192];
    float *t[2] = {NULL, NULL};
    size_t count = 0;
    static const char *const devs[2] = {"cpu", "gpu"};
    for (int d = 0; d < 2; ++d) {
        heat_board_scene(json, sizeof json, scheme, devs[d], 0.005);
        HemWorld *w = heat_must_build(json);
        if (w && heat_steps(w, dt, windows) == 0) {
            t[d] = heat_snapshot(w, &count);
        }
        hem_world_destroy(w);
    }
    double diff = INFINITY, lo = 1e9, hi = -1e9;
    if (t[0] && t[1]) {
        diff = 0.0;
        for (size_t q = 0; q < count; ++q) {
            diff = fmax(diff, fabs((double)t[0][q] - t[1][q]));
            lo = fmin(lo, t[0][q]);
            hi = fmax(hi, t[0][q]);
        }
    }
    const double rel = diff / (hi > lo ? hi - lo : 1.0);
    printf("  board, %s: T %.3f .. %.3f K, GPU - CPU at most %.2e K (%.2e of the range)\n", scheme,
           lo, hi, diff, rel);
    free(t[0]);
    free(t[1]);
    return rel;
}

/* --fast (every pull request): one case of each kind; the full set runs nightly. */
static int g_fast;

static void test_board(void) {
    CHECK(board_difference("crank_nicolson", 2.0, 20) < 1e-3);
    CHECK(board_difference("steady", 1.0, 1) < 1e-3);
    if (!g_fast) {
        CHECK(board_difference("backward_euler", 2.0, 20) < 1e-3);
        CHECK(board_difference("explicit", 2.0, 10) < 1e-3);
    }
}

static void test_erfc(void) {
    if (g_fast) {
        return; /* nightly: 1000 implicit steps and 3000 explicit sub-steps */
    }
    const double cn = heat_erfc_error(200, "crank_nicolson", "gpu", 0.02, 20.0);
    const double ex = heat_erfc_error(200, "explicit", "gpu", 0.05, 20.0);
    printf("  erfc slab on the GPU, 20 s: max error CN %.2e K, explicit %.2e K\n", cn, ex);
    CHECK(cn < 0.01);
    CHECK(ex < 0.005);
}

static void test_energy(void) {
    static const char *const schemes[] = {"crank_nicolson", "explicit"};
    for (int s = 0; s < (g_fast ? 1 : 2); ++s) {
        double scale = 1.0;
        const double bal = heat_board_balance(schemes[s], "gpu", 2.0, 30, &scale);
        CHECK(fabs(bal) < 1e-4 * scale);
    }
}

static void test_stefan(void) {
    /* phase change on the GPU: the same Stefan problem and tolerances as on the CPU */
    CHECK(fabs(heat_stefan_case("backward_euler", 10.0, "gpu")) < 0.03);
    if (!g_fast) {
        CHECK(fabs(heat_stefan_case("explicit", 60.0, "gpu")) < 0.02); /* 21600 sub-steps */
    }
}

static void test_radiation_exchange(void) {
    /* the view factors' rays cast on the GPU: the CPU's checks and tolerances */
    heat_plates_case("gpu");
    if (g_fast) {
        return;
    }
    const double gpu = heat_sphere_case(0.005, "gpu"), cpu = heat_sphere_case(0.005, "cpu");
    CHECK(fabs(gpu) < 0.05);
    CHECK(fabs(gpu - cpu) < 0.01); /* the same rays; float marching may split a few */
}

static void test_surface_source(void) {
    /* the CPU's checks; the source is the same per-cell power, the solve in float */
    double cont = 0.0;
    CHECK(fabs(heat_surface_bar_case("gpu", &cont)) < 1e-4);
    CHECK(fabs(cont) < 0.03);
    CHECK(fabs(heat_surface_sphere_case("gpu")) < 0.02);
}

static void test_checkpoint(void) {
    CHECK(heat_checkpoint_case("gpu") == 0);
}

/* The board on the GPU, `windows` windows of dt; T read after every window (as every step used
 * to) or only at the end. Both must give the same bits: the readback only moves the copy. */
static float *board_run(const char *scheme, int radiation, double dt, int windows, int read_each,
                        size_t *count) {
    char json[8192];
    heat_board_scene(json, sizeof json, scheme, "gpu", 0.005);
    if (!radiation) {
        /* convection only, no radiating surface: the explicit stable step is worked out once */
        snprintf(json, sizeof json,
                 "{\"schema_version\":2,\"name\":\"block\",\"domain\":{\"min\":0,"
                 "\"max\":0.06,\"cell\":0.01},\"time\":{\"steps\":1},"
                 "\"materials\":[{\"name\":\"al\",\"eps_r\":1,\"thermal\":{\"density\":2700,"
                 "\"conductivity\":200,\"heat_capacity\":900}}],"
                 "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":[0.06,0.05,0.04],"
                 "\"cell\":0.005}],"
                 "\"physics\":[{\"name\":\"q\",\"kind\":\"source\",\"region\":\"r\","
                 "\"power_density\":2e4},"
                 "{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\",\"background\":\"al\","
                 "\"scheme\":\"%s\",\"device\":\"gpu\",\"initial_temperature\":300,"
                 "\"boundaries\":[{\"where\":\"all\",\"type\":\"convection\",\"h\":15,"
                 "\"ambient\":290},{\"where\":\"zmin\",\"type\":\"temperature\","
                 "\"temperature\":310}]}],"
                 "\"couplings\":[{\"from\":\"q.q\",\"to\":\"heat.source\","
                 "\"transfer\":\"conservative\"}]}",
                 scheme);
    }
    HemWorld *w = heat_must_build(json);
    float *t = NULL;
    for (int i = 0; w && i < windows; ++i) {
        if (heat_steps(w, dt, 1) != 0) {
            hem_world_destroy(w);
            return NULL;
        }
        if (read_each) {
            CHECK(heat_temperature(w, "heat.T") != NULL);
        }
    }
    if (w) {
        t = heat_snapshot(w, count);
        HemModuleStats st;
        memset(&st, 0, sizeof st);
        CHECK(hem_world_module_stats(w, 1, &st) == 0);
        CHECK(st.steps == windows);
    }
    hem_world_destroy(w);
    return t;
}

static void test_lazy_readback(void) {
    static const char *const schemes[3] = {"explicit", "explicit", "backward_euler"};
    static const int rad[3] = {0, 1, 1};
    for (int c = 0; c < (g_fast ? 2 : 3); ++c) {
        size_t na = 0, nb = 0;
        float *a = board_run(schemes[c], rad[c], 2.0, 12, 1, &na);
        float *b = board_run(schemes[c], rad[c], 2.0, 12, 0, &nb);
        CHECK(a && b && na == nb && na > 0);
        const int same = a && b && na == nb && memcmp(a, b, na * sizeof(float)) == 0;
        printf("  %s%s: T read every window and only at the end %s\n", schemes[c],
               rad[c] ? " with radiation" : "", same ? "agree bit for bit" : "DIFFER");
        CHECK(same);
        free(a);
        free(b);
    }
}

static void test_auto(void) {
    char json[2048];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"big\",\"domain\":{\"min\":0,\"max\":0.1,"
             "\"cell\":0.01},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"al\",\"library\":\"aluminium\"}],"
             "\"regions\":[{\"name\":\"r\",\"min\":0,\"max\":[0.4,0.4,0.24],\"cell\":0.01}],"
             "\"physics\":[{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"r\","
             "\"background\":\"al\",\"phase_change\":false,\"sources\":[{\"power\":100}],"
             "\"boundaries\":[{\"where\":\"all\",\"type\":\"convection\",\"h\":20}]}]}");
    HemWorld *w = heat_must_build(json);
    HeatReport rep;
    memset(&rep, 0, sizeof rep);
    if (w && heat_steps(w, 10.0, 3) == 0) {
        heat_module_report(hem_world_module_state(w, 0), &rep);
    }
    printf("  device auto, %d cells: on the %s, T %.4f .. %.4f K\n", rep.active,
           rep.on_gpu ? "GPU" : "CPU", rep.t_min, rep.t_max);
    CHECK(rep.on_gpu);
    CHECK(rep.t_max > rep.t_min);
    hem_world_destroy(w);
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0); /* progress survives a timeout */
    hem_log_set_level(HEM_LOG_WARN);
    g_fast = argc > 1 && strcmp(argv[1], "--fast") == 0;
    RUN_TEST(test_stencil);
    RUN_TEST(test_board);
    RUN_TEST(test_erfc);
    RUN_TEST(test_energy);
    RUN_TEST(test_stefan);
    RUN_TEST(test_radiation_exchange);
    RUN_TEST(test_checkpoint);
    RUN_TEST(test_surface_source);
    RUN_TEST(test_auto);
    RUN_TEST(test_lazy_readback);
    return TEST_EXIT();
}
