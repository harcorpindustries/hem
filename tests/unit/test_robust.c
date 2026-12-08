/*
 * Robustness checks on the CPU path: stability limits, scene counts the C API can set past the
 * solver's tables, port placement on periodic faces, argument checks of the solver API, and
 * file formats (Touchstone line length, CSV quoting).
 *
 * usage: test_robust OUT_DIR
 */
#include "hem/hem.h"
#include "hem_test.h"

#include "fdtd/fdtd.h"
#include "fdtd/sparams.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *g_out = ".";

static int parse(const char *txt, HemScene *s) {
    char err[256] = "";
    const int rc = hem_scene_parse_json(txt, s, err, sizeof err);
    if (rc != 0) {
        fprintf(stderr, "parse: %s\n", err);
    }
    return rc;
}

/* A Lorentz pole faster than the time step allows is refused instead of blowing up. */
#define POLE_SCENE                                                                                 \
    "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.006,\"cell\":0.001},"                   \
    "\"time\":{\"steps\":10},\"materials\":[{\"name\":\"m\",\"eps_r\":2,\"poles\":["               \
    "{\"type\":\"%s\",\"delta_eps\":1,\"%s\":%g,\"gamma\":1e9}]}],"                                \
    "\"objects\":[{\"name\":\"b\",\"type\":\"box\",\"material\":\"m\","                            \
    "\"min\":[0.002,0.002,0.002],\"max\":[0.004,0.004,0.004]}]}"

static void test_pole_stability(void) {
    char txt[1024];
    HemScene s;
    HemFdtdSetup g;
    char err[256] = "";
    /* 1 mm cells: dt ~ 1.9 ps, so 2 pi f dt = 2 near 167 GHz */
    snprintf(txt, sizeof txt, POLE_SCENE, "lorentz", "f0", 200e9);
    CHECK(parse(txt, &s) == 0);
    CHECK(hem_fdtd_setup_build(&s, &g, err, sizeof err) == -1);
    CHECK(strstr(err, "too fast") != NULL);
    hem_scene_free(&s);

    snprintf(txt, sizeof txt, POLE_SCENE, "drude", "fp", 400e9);
    CHECK(parse(txt, &s) == 0);
    CHECK(hem_fdtd_setup_build(&s, &g, err, sizeof err) == -1);
    hem_scene_free(&s);

    snprintf(txt, sizeof txt, POLE_SCENE, "lorentz", "f0", 20e9); /* well inside */
    CHECK(parse(txt, &s) == 0);
    const int rc = hem_fdtd_setup_build(&s, &g, err, sizeof err);
    CHECK(rc == 0);
    if (rc == 0) {
        hem_fdtd_setup_free(&g);
    }
    hem_scene_free(&s);
}

/* Counts in the public struct beyond the solver's fixed tables are refused. */
static void test_scene_counts(void) {
    HemScene s;
    hem_scene_init(&s);
    char err[256] = "";
    const int nm = s.n_materials;
    s.n_materials = HEM_MAX_MATERIALS + 1;
    CHECK(hem_scene_validate(&s, err, sizeof err) == -1);
    s.n_materials = nm;
    s.n_ports = HEM_MAX_PORTS + 1;
    CHECK(hem_scene_validate(&s, err, sizeof err) == -1);
    s.n_ports = 0;
    hem_scene_free(&s);

    CHECK(
        parse(
            "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.006,\"cell\":0.001},"
            "\"time\":{\"steps\":10},"
            "\"probes\":[{\"name\":\"p\",\"component\":\"Ex\",\"position\":[0.003,0.003,0.003]}]}",
            &s) == 0);
    s.probes[0].component = (HemComponent)9;
    err[0] = '\0';
    CHECK(hem_scene_validate(&s, err, sizeof err) == -1 && strstr(err, "component") != NULL);
    hem_scene_free(&s);

    err[0] = '\0';
    CHECK(hem_sparams_run(NULL, NULL, NULL, NULL, err, sizeof err) == NULL && err[0] != '\0');
}

/* A port lying on the high face of a periodic axis uses its twin on the low face. */
static void test_port_on_periodic_face(void) {
    HemScene s;
    const char *txt = "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":[0.01,0.004,0.008],"
                      "\"cell\":0.001},\"time\":{\"steps\":20},"
                      "\"boundaries\":{\"y-\":\"periodic\",\"y+\":\"periodic\"},"
                      "\"ports\":[{\"name\":\"A\",\"direction\":\"z\",\"min\":[0.005,0.004,0],"
                      "\"max\":[0.005,0.004,0.008],\"impedance\":50,\"excite\":true,"
                      "\"waveform\":{\"type\":\"gaussian\",\"f_max\":1e10}}],"
                      "\"sparams\":{\"start\":1e9,\"stop\":2e9,\"points\":3}}";
    CHECK(parse(txt, &s) == 0);
    HemFdtdSetup g;
    char err[256] = "";
    const int rc = hem_fdtd_setup_build(&s, &g, err, sizeof err);
    CHECK(rc == 0);
    if (rc == 0) {
        CHECK(g.nport == 1 && g.port_cnt[0] == 8); /* one column, 8 edges */
        CHECK(isfinite(g.port_scale[0]) && g.port_scale[0] > 0.0f);
        hem_fdtd_setup_free(&g);
    } else {
        fprintf(stderr, "setup: %s\n", err);
    }
    hem_scene_free(&s);
}

/* Touchstone 1.1: no line carries more than 4 complex pairs (5 ports: 4 + 1 per row). */
static void test_touchstone_lines(void) {
    HemSParams sp;
    memset(&sp, 0, sizeof sp);
    sp.nports = 5;
    sp.nfreq = 2;
    sp.freq = (double *)calloc(2, sizeof(double));
    sp.s = calloc(2, sizeof *sp.s);
    CHECK(sp.freq && sp.s);
    if (!sp.freq || !sp.s) {
        hem_sp_free(&sp);
        return;
    }
    for (int p = 0; p < 5; ++p) {
        sp.z0[p] = 50.0;
        snprintf(sp.name[p], sizeof sp.name[p], "P%d", p + 1);
    }
    sp.freq[0] = 1e9;
    sp.freq[1] = 2e9;
    for (int f = 0; f < 2; ++f) {
        for (int i = 0; i < 5; ++i) {
            for (int j = 0; j < 5; ++j) {
                sp.s[f][i][j][0] = 0.01 * (i + 1) + 0.001 * j;
                sp.s[f][i][j][1] = -0.5;
            }
        }
    }
    char path[1024];
    snprintf(path, sizeof path, "%s/robust.s5p", g_out);
    CHECK(hem_sp_write_touchstone(path, &sp) == 0);
    FILE *f = fopen(path, "r");
    CHECK(f != NULL);
    int numbers = 0, max_on_line = 0, data_lines = 0;
    char line[2048];
    while (f && fgets(line, sizeof line, f)) {
        if (line[0] == '!' || line[0] == '#') {
            continue;
        }
        int n = 0;
        for (char *t = strtok(line, " \t\r\n"); t; t = strtok(NULL, " \t\r\n")) {
            ++n;
        }
        if (n == 0) {
            continue;
        }
        ++data_lines;
        numbers += n;
        /* the first line of a frequency carries the frequency as well */
        const int pairs_numbers = n % 2 ? n - 1 : n;
        if (pairs_numbers > max_on_line) {
            max_on_line = pairs_numbers;
        }
    }
    if (f) {
        fclose(f);
    }
    CHECK(numbers == 2 * (1 + 2 * 25));
    CHECK(max_on_line <= 8);
    CHECK(data_lines == 2 * 10); /* 5 rows of 4 + 1 pairs */
    hem_sp_free(&sp);
}

/* Probe names holding a comma are quoted in the CSV header. */
static void test_csv_quoting(void) {
    HemScene s;
    CHECK(
        parse("{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.006,\"cell\":0.001},"
              "\"time\":{\"steps\":5},"
              "\"sources\":[{\"name\":\"s\",\"component\":\"Ez\",\"position\":[0.003,0.003,0.003],"
              "\"waveform\":{\"type\":\"gaussian\",\"f_max\":1e10}}],"
              "\"probes\":[{\"name\":\"a,b\",\"component\":\"Ez\",\"position\":[0.003,0.003,0.004]}"
              "]}",
              &s) == 0);
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_CPU;
    char err[256] = "";
    HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
    CHECK(sv != NULL);
    if (sv) {
        CHECK(hem_solver_step(sv, 5) == 5);
        char path[1024];
        snprintf(path, sizeof path, "%s/robust_probes.csv", g_out);
        CHECK(hem_solver_write_probes_csv(sv, path) == 0);
        FILE *f = fopen(path, "r");
        char head[256] = "";
        CHECK(f && fgets(head, sizeof head, f));
        if (f) {
            fclose(f);
        }
        CHECK(strstr(head, ",\"a,b[Ez]\"") != NULL);
        hem_solver_destroy(sv);
    }
    hem_scene_free(&s);
}

/* Bad arguments are refused rather than read out of bounds; RCS outside the incident
 * spectrum is an error, not infinity. */
static void test_api_arguments(void) {
    float buf[4];
    double pos[3] = {0, 0, 0};
    HemSolverInfo info;
    HemMonitorInfo mi;
    CHECK(hem_solver_step(NULL, 1) == -1);
    CHECK(hem_solver_steps_done(NULL) == -1);
    CHECK(hem_solver_read_probes(NULL, buf, 4) == -1);
    CHECK(hem_solver_read_field(NULL, HEM_EX, buf, 4) == -1);
    CHECK(hem_solver_monitor_info(NULL, 0, &mi) == -1);
    CHECK(strcmp(hem_solver_error(NULL), "") != 0);
    hem_solver_get_info(NULL, &info);
    CHECK(info.steps == 0);
    hem_solver_node_position(NULL, HEM_EX, 0, 0, 0, pos);
    CHECK(isnan(pos[0]));

    HemScene s;
    CHECK(parse("{\"schema_version\":1,\"domain\":{\"min\":-0.008,\"max\":0.008,\"cell\":0.001},"
                "\"time\":{\"steps\":400},\"boundaries\":\"cpml\",\"pml\":{\"cells\":6},"
                "\"plane_wave\":{\"direction\":\"+z\",\"polarization\":\"x\","
                "\"box\":{\"min\":-0.004,\"max\":0.004},"
                "\"waveform\":{\"type\":\"modulated_gaussian\",\"f0\":10e9,\"bandwidth\":10e9}},"
                "\"far_field\":{\"box\":{\"min\":-0.006,\"max\":0.006},"
                "\"frequencies\":[10e9,120e9]}}",
                &s) == 0);
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_CPU;
    char err[256] = "";
    HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
    CHECK(sv != NULL);
    if (!sv) {
        fprintf(stderr, "create: %s\n", err);
        hem_scene_free(&s);
        return;
    }
    hem_solver_node_position(sv, (HemComponent)7, 0, 0, 0, pos);
    CHECK(isnan(pos[0]));
    hem_solver_node_position(sv, HEM_EX, -1, 0, 0, pos);
    CHECK(isnan(pos[0]));
    hem_solver_node_position(sv, HEM_EX, 0, 0, 0, pos);
    CHECK(isfinite(pos[0]));
    CHECK(hem_solver_monitor_info(sv, 3, &mi) == -1 && hem_solver_error(sv)[0] != '\0');
    CHECK(hem_solver_read_probes(sv, NULL, 0) == 0); /* nothing to read */
    double out[3];
    CHECK(hem_solver_rcs(sv, 0, 3.14159265358979323846, 0.0, out) == 0);
    CHECK(hem_solver_rcs(sv, 1, 3.14159265358979323846, 0.0, out) == -1);
    CHECK(strstr(hem_solver_error(sv), "no energy") != NULL);
    hem_solver_destroy(sv);
    hem_scene_free(&s);
}

int main(int argc, char **argv) {
    g_out = argc > 1 ? argv[1] : ".";
    RUN_TEST(test_pole_stability);
    RUN_TEST(test_scene_counts);
    RUN_TEST(test_port_on_periodic_face);
    RUN_TEST(test_touchstone_lines);
    RUN_TEST(test_csv_quoting);
    RUN_TEST(test_api_arguments);
    return TEST_EXIT();
}
