/*
 * Robustness checks on the CPU path: stability limits, scene counts the C API can set past the
 * solver's tables, port placement on periodic faces, argument checks of the solver API, and
 * file formats (Touchstone version 2 keywords and layout, CSV quoting).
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

/* A small Touchstone version 2 reader (IBIS Open Forum Touchstone 2.0 / 2.1 keyword rules):
 * the keywords in the order they appear, the option line, [Reference] and the network data. */
#define TS_MAX_NUM 4096
typedef struct TsFile {
    char keys[16][40]; /* keywords in file order, without brackets */
    int nkeys;
    char option[64];  /* the option line, as written */
    int option_at;    /* keywords seen before the option line */
    char version[16]; /* [Version] value */
    int ports, nfreq; /* [Number of Ports], [Number of Frequencies] */
    char order[16];   /* [Two-Port Data Order] value */
    double ref[HEM_MAX_PORTS];
    int nref;
    double num[TS_MAX_NUM]; /* every number under [Network Data] */
    int nnum;
    int max_numbers_line; /* most numbers on one network-data line, the frequency left out */
    int after_end;        /* non-comment lines after [End] */
    int stray;            /* lines outside [Reference] and [Network Data] that are neither a
                           * keyword nor the option line */
} TsFile;

static int ts_read(const char *path, TsFile *t) {
    memset(t, 0, sizeof *t);
    t->option_at = -1;
    FILE *f = fopen(path, "r");
    if (!f) {
        return -1;
    }
    char line[2048];
    int in_data = 0, in_ref = 0, ended = 0;
    while (fgets(line, sizeof line, f)) {
        char *bang = strchr(line, '!');
        if (bang) {
            *bang = '\0'; /* a comment runs to the end of the line */
        }
        char *p = line;
        while (*p == ' ' || *p == '\t') {
            ++p;
        }
        if (*p == '\0' || *p == '\r' || *p == '\n') {
            continue;
        }
        if (ended) {
            ++t->after_end;
            continue;
        }
        if (*p == '#') {
            snprintf(t->option, sizeof t->option, "%.*s", (int)strcspn(p, "\r\n"), p);
            t->option_at = t->nkeys;
            continue;
        }
        if (*p == '[') {
            char *close = strchr(p, ']');
            if (!close || t->nkeys >= 16) {
                fclose(f);
                return -1;
            }
            char *key = t->keys[t->nkeys++];
            snprintf(key, 40, "%.*s", (int)(close - p - 1), p + 1);
            p = close + 1;
            in_data = strcmp(key, "Network Data") == 0;
            in_ref = strcmp(key, "Reference") == 0;
            if (strcmp(key, "End") == 0) {
                ended = 1;
            } else if (strcmp(key, "Version") == 0) {
                sscanf(p, "%15s", t->version);
            } else if (strcmp(key, "Number of Ports") == 0) {
                t->ports = atoi(p);
            } else if (strcmp(key, "Number of Frequencies") == 0) {
                t->nfreq = atoi(p);
            } else if (strcmp(key, "Two-Port Data Order") == 0) {
                sscanf(p, "%15s", t->order);
            }
        } else if (!in_data && !in_ref) {
            ++t->stray;
            continue;
        }
        int n = 0;
        for (char *tok = strtok(p, " \t\r\n"); tok; tok = strtok(NULL, " \t\r\n")) {
            const double v = strtod(tok, NULL);
            if (in_ref && t->nref < HEM_MAX_PORTS) {
                t->ref[t->nref++] = v;
            } else if (in_data && t->nnum < TS_MAX_NUM) {
                t->num[t->nnum++] = v;
                ++n;
            }
        }
        if (in_data && n > 0) {
            const int pairs = n % 2 ? n - 1 : n; /* a frequency's first line starts with it */
            t->max_numbers_line = pairs > t->max_numbers_line ? pairs : t->max_numbers_line;
        }
    }
    fclose(f);
    return 0;
}

/* Position of keyword `key` in the file, -1 when it is missing. */
static int ts_key(const TsFile *t, const char *key) {
    for (int i = 0; i < t->nkeys; ++i) {
        if (strcmp(t->keys[i], key) == 0) {
            return i;
        }
    }
    return -1;
}

static int sp_make(HemSParams *sp, int nports, int nfreq) {
    memset(sp, 0, sizeof *sp);
    sp->nports = nports;
    sp->nfreq = nfreq;
    sp->freq = (double *)calloc((size_t)nfreq, sizeof(double));
    sp->s = calloc((size_t)nfreq, sizeof *sp->s);
    if (!sp->freq || !sp->s) {
        hem_sp_free(sp);
        return -1;
    }
    for (int p = 0; p < nports; ++p) {
        sp->z0[p] = 50.0;
        snprintf(sp->name[p], sizeof sp->name[p], "P%d", p + 1);
    }
    for (int f = 0; f < nfreq; ++f) {
        for (int i = 0; i < nports; ++i) {
            for (int j = 0; j < nports; ++j) {
                sp->s[f][i][j][0] = 0.01 * (i + 1) + 0.001 * j + 0.1 * f;
                sp->s[f][i][j][1] = -0.5 - 0.01 * j;
            }
        }
    }
    return 0;
}

/* Touchstone version 2 keywords in the required order; a 5-port keeps the version 1 layout
 * (one matrix row per line group, at most 4 pairs per line). */
static void test_touchstone_lines(void) {
    HemSParams sp;
    CHECK(sp_make(&sp, 5, 2) == 0);
    if (!sp.freq) {
        return;
    }
    sp.freq[0] = 1e9;
    sp.freq[1] = 2e9;
    snprintf(sp.name[2], sizeof sp.name[2], "two\nlines");
    char path[1024];
    snprintf(path, sizeof path, "%s/robust.s5p", g_out);
    CHECK(hem_sp_write_touchstone(path, &sp) == 0);
    TsFile *t = (TsFile *)malloc(sizeof *t);
    CHECK(t != NULL);
    if (t && ts_read(path, t) == 0) {
        CHECK(ts_key(t, "Version") == 0 && strcmp(t->version, "2.0") == 0);
        CHECK(t->option_at == 1 && strcmp(t->option, "# Hz S RI R 50") == 0);
        CHECK(ts_key(t, "Number of Ports") == 1 && t->ports == 5);
        CHECK(ts_key(t, "Two-Port Data Order") == -1); /* only for 2-port files */
        CHECK(ts_key(t, "Number of Frequencies") > 1 && t->nfreq == 2);
        CHECK(ts_key(t, "Reference") == -1); /* one impedance: the option line has it */
        CHECK(ts_key(t, "Network Data") > ts_key(t, "Number of Frequencies"));
        CHECK(ts_key(t, "End") == t->nkeys - 1 && t->after_end == 0 && t->stray == 0);
        CHECK(t->nnum == 2 * (1 + 2 * 25));
        CHECK(t->max_numbers_line <= 8);
        CHECK(t->num[0] == 1e9 && t->num[51] == 2e9);
        CHECK(fabs(t->num[1] - sp.s[0][0][0][0]) < 1e-9 &&
              fabs(t->num[2] - sp.s[0][0][0][1]) < 1e-9);
        /* row-major: S12 follows S11 */
        CHECK(fabs(t->num[3] - sp.s[0][0][1][0]) < 1e-9);
    } else {
        CHECK(0);
    }
    free(t);
    hem_sp_free(&sp);
}

/* A 2-port with different port impedances and a descending sweep: [Two-Port Data Order]
 * 21_12, [Reference] with both impedances, frequencies written in increasing order. */
static void test_touchstone_two_port(void) {
    HemSParams sp;
    CHECK(sp_make(&sp, 2, 3) == 0);
    if (!sp.freq) {
        return;
    }
    sp.freq[0] = 3e9;
    sp.freq[1] = 2e9;
    sp.freq[2] = 1e9;
    sp.z0[1] = 75.0;
    char path[1024];
    snprintf(path, sizeof path, "%s/robust.s2p", g_out);
    CHECK(hem_sp_write_touchstone(path, &sp) == 0);
    TsFile *t = (TsFile *)malloc(sizeof *t);
    CHECK(t != NULL);
    if (t && ts_read(path, t) == 0) {
        CHECK(strcmp(t->version, "2.0") == 0 && t->ports == 2 && t->nfreq == 3);
        CHECK(strcmp(t->order, "21_12") == 0);
        CHECK(t->nref == 2 && t->ref[0] == 50.0 && t->ref[1] == 75.0);
        CHECK(ts_key(t, "End") == t->nkeys - 1);
        CHECK(t->nnum == 3 * 9);
        if (t->nnum == 27) {
            for (int k = 0; k < 3; ++k) {
                const double *row = t->num + 9 * k;
                const int fi = 2 - k; /* ascending in the file */
                CHECK(row[0] == sp.freq[fi]);
                /* 21_12: S11 S21 S12 S22 */
                CHECK(fabs(row[1] - sp.s[fi][0][0][0]) < 1e-9);
                CHECK(fabs(row[3] - sp.s[fi][1][0][0]) < 1e-9);
                CHECK(fabs(row[5] - sp.s[fi][0][1][0]) < 1e-9);
                CHECK(fabs(row[8] - sp.s[fi][1][1][1]) < 1e-9);
            }
        }
    } else {
        CHECK(0);
    }
    /* a sweep with start == stop writes its one frequency once */
    sp.freq[0] = sp.freq[1] = sp.freq[2] = 1e9;
    CHECK(hem_sp_write_touchstone(path, &sp) == 0);
    if (t && ts_read(path, t) == 0) {
        CHECK(t->nfreq == 1 && t->nnum == 9);
    } else {
        CHECK(0);
    }
    free(t);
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
    RUN_TEST(test_touchstone_two_port);
    RUN_TEST(test_csv_quoting);
    RUN_TEST(test_api_arguments);
    return TEST_EXIT();
}
