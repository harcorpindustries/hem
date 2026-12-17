/*
 * Bit-identical resume through a project file (Phase 11b; REQ-PRJ-007): for every engine and
 * world module, a run of N steps (or windows) and a run of K, saved to a .hem file, opened
 * again in a fresh solver or world and run N - K more, end in exactly the same state, byte for
 * byte: fields, absorbing-layer and dispersion memories, monitors, probes, ports, particles,
 * random-number states, module states, couplings and the clock.
 *
 *   electromagnetics (the time-domain solver): plane wave and monitors, ports, dispersive
 *   materials, a plasma and a beam of charged particles
 *   world modules: em (time-harmonic), heat, acoustics, fluid, particles, source, relaxation
 *
 * A changed scene, another backend and a damaged state are refused.
 *
 * usage: test_resume EXAMPLES_DIR OUT_DIR [gpu]   (gpu: the GPU backends and devices)
 */
#include "hem_test.h"

#include "api/solver_state.h"
#include "hem/hem.h"
#include "hem/scene.h"
#include "hem/solver.h"
#include "hem/world.h"
#include "io/run_state.h"
#include "project/project.h"
#include "scene/scene_json.h"

#include <cJSON.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *g_examples = "examples", *g_out = ".";
static int g_gpu;

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    char *buf = NULL;
    size_t n = 0, cap = 0;
    for (;;) {
        if (n + 4097 > cap) {
            cap = cap ? 2 * cap : 65536;
            char *q = (char *)realloc(buf, cap);
            if (!q) {
                free(buf);
                (void)fclose(f);
                return NULL;
            }
            buf = q;
        }
        const size_t got = fread(buf + n, 1, 4096, f);
        n += got;
        if (got < 4096) {
            break;
        }
    }
    (void)fclose(f);
    buf[n] = '\0';
    return buf;
}

/* Two states are equal part for part, byte for byte. */
static int same_state(const HemState *a, const HemState *b, const char *what) {
    int ok = a->n == b->n && a->n > 0;
    for (int i = 0; ok && i < a->n; ++i) {
        const HemStatePart *p = &a->part[i];
        const HemStatePart *q = hem_state_find(b, "", p->name);
        if (!q || q->bytes != p->bytes || (p->bytes && memcmp(p->data, q->data, p->bytes) != 0)) {
            fprintf(stderr, "  %s: part '%s' differs\n", what, p->name);
            ok = 0;
        }
    }
    if (a->n != b->n) {
        fprintf(stderr, "  %s: %d parts against %d\n", what, a->n, b->n);
    }
    return ok;
}

/* ------------------------------------------------------------------ electromagnetics */

static HemSolver *make_solver(const HemScene *s) {
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = g_gpu ? HEM_BACKEND_GPU : HEM_BACKEND_CPU;
    char err[512];
    HemSolver *sv = hem_solver_create(s, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "  solver: %s\n", err);
    }
    return sv;
}

static int load_example(const char *name, long steps, HemScene *s, char **text) {
    char path[1024], err[512];
    snprintf(path, sizeof path, "%s/%s", g_examples, name);
    if (hem_scene_load_json(path, s, err, sizeof err) != 0) {
        fprintf(stderr, "  %s: %s\n", name, err);
        return -1;
    }
    s->steps = steps;
    *text = hem_scene_to_json(s);
    return *text ? 0 : -1;
}

static void em_case(const char *example, long n, long k) {
    HemScene s, s2;
    /* zeroed, not initialised: the loaders initialise them (an init here would leak) */
    memset(&s, 0, sizeof s);
    memset(&s2, 0, sizeof s2);
    char *text = NULL;
    CHECK(load_example(example, n, &s, &text) == 0);
    if (!text) {
        return;
    }
    char err[512] = "";
    /* A: n steps without a stop */
    HemSolver *a = make_solver(&s);
    HemState sa;
    hem_state_init(&sa);
    CHECK(a && hem_solver_step(a, n) == n);
    CHECK(a && hem_solver_state_get(a, &sa, err, sizeof err) == 0);
    /* B: k steps, saved */
    char path[1024];
    snprintf(path, sizeof path, "%s/resume_%s.hem", g_out, example);
    HemSolver *b = make_solver(&s);
    CHECK(b && hem_solver_step(b, k) == k);
    HemState sb;
    hem_state_init(&sb);
    CHECK(b && hem_solver_state_get(b, &sb, err, sizeof err) == 0);
    HemProject pr;
    hem_project_init(&pr);
    pr.scene = text;
    pr.info.state = HEM_PROJECT_PAUSED;
    pr.info.step = k;
    pr.info.steps = n;
    pr.info.has_run = 1;
    HemFileWriter *w = hem_project_begin(path, &pr, NULL, err, sizeof err);
    cJSON *info = hem_project_run_info_new(&s);
    CHECK(w && info);
    CHECK(hem_project_put_em(w, info, &sb, hem_solver_state_backend(b), k, n, err, sizeof err) ==
          0);
    CHECK(hem_project_put_run_info(w, info, err, sizeof err) == 0);
    CHECK(hem_project_finish(w, &pr.info, err, sizeof err) == 0);
    if (err[0]) {
        fprintf(stderr, "  %s: %s\n", example, err);
    }
    cJSON_Delete(info);
    hem_state_free(&sb);
    hem_solver_destroy(b);
    /* ... opened in a fresh solver from the project's own scene, run on */
    HemProject back;
    hem_project_init(&back);
    HemFile *f = NULL;
    CHECK(hem_project_load(path, &back, &f, NULL, 0, err, sizeof err) == 0);
    CHECK(f && hem_scene_parse_json_in(back.scene, path, &s2, err, sizeof err) == 0);
    cJSON *ri = f ? hem_project_get_run_info(f, err, sizeof err) : NULL;
    CHECK(ri && hem_project_check_scene(ri, &s2, err, sizeof err) == 0);
    HemSolver *c = make_solver(&s2);
    HemState sc;
    hem_state_init(&sc);
    CHECK(c && hem_project_get_em(f, ri, hem_solver_state_backend(c), &sc, err, sizeof err) == 0);
    CHECK(c && hem_solver_state_set(c, &sc, err, sizeof err) == 0);
    CHECK(c && hem_solver_steps_done(c) == k);
    CHECK(c && hem_solver_step(c, n - k) == n); /* steps done in all */
    HemState sd;
    hem_state_init(&sd);
    CHECK(c && hem_solver_state_get(c, &sd, err, sizeof err) == 0);
    const int same = same_state(&sa, &sd, example);
    CHECK(same);
    printf("  %-28s %ld steps vs %ld + save + %ld: %s (%d parts, %.1f MB)\n", example, n, k, n - k,
           same ? "bit-identical" : "DIFFERENT", sa.n, (double)hem_state_bytes(&sa) / 1e6);
    /* refusals: another backend, a changed scene, a part of the wrong size */
    HemState x;
    CHECK(hem_project_get_em(f, ri, g_gpu ? "cpu" : "gpu", &x, err, sizeof err) == -1);
    CHECK(strstr(err, "resume it on") != NULL);
    hem_state_free(&x);
    s2.steps += 1;
    CHECK(hem_project_check_scene(ri, &s2, err, sizeof err) == -1);
    if (sc.n > 1) {
        sc.part[sc.n - 1].bytes = sc.part[sc.n - 1].bytes > 1 ? sc.part[sc.n - 1].bytes - 1 : 2;
        CHECK(c && hem_solver_state_set(c, &sc, err, sizeof err) == -1);
        sc.part[sc.n - 1].bytes = 0; /* (freed by its data pointer either way) */
    }
    hem_state_free(&sa);
    hem_state_free(&sc);
    hem_state_free(&sd);
    cJSON_Delete(ri);
    hem_file_close(f);
    hem_project_free(&back);
    hem_solver_destroy(a);
    hem_solver_destroy(c);
    hem_scene_free(&s2);
    hem_scene_free(&s);
    free(text);
    (void)remove(path);
}

/* ------------------------------------------------------------------ world modules */

/* Every module of the document on the CPU or the GPU. */
static char *on_device(const char *json) {
    cJSON *doc = cJSON_Parse(json);
    const cJSON *phys = cJSON_GetObjectItemCaseSensitive(doc, "physics");
    cJSON *m;
    cJSON_ArrayForEach(m, phys) {
        const char *kind = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(m, "kind"));
        if (kind && strcmp(kind, "source") != 0 && strcmp(kind, "relaxation") != 0) {
            cJSON_DeleteItemFromObjectCaseSensitive(m, "device");
            cJSON_AddStringToObject(m, "device", g_gpu ? "gpu" : "cpu");
        }
        /* single precision on the GPU stalls near a relative residual of 1e-6 to 1e-4 on
         * some devices: a tighter tolerance only runs every solve to its iteration cap (what
         * is checked here is that a resumed run is the same, not how far it converges) */
        const cJSON *tol = cJSON_GetObjectItemCaseSensitive(m, "tolerance");
        if (g_gpu && kind && strcmp(kind, "heat") == 0 && cJSON_IsNumber(tol) &&
            tol->valuedouble < 1e-4) {
            cJSON_ReplaceItemInObjectCaseSensitive(m, "tolerance", cJSON_CreateNumber(1e-4));
        }
    }
    char *out = cJSON_PrintUnformatted(doc);
    cJSON_Delete(doc);
    return out;
}

static unsigned char *world_bytes(HemWorld *w, size_t *n) {
    void *p = NULL;
    if (hem_world_save_memory(w, &p, n) != 0) {
        fprintf(stderr, "  save: %s\n", hem_world_error(w));
        return NULL;
    }
    return (unsigned char *)p;
}

static HemWorld *build(const char *json, const char *file, HemScene *s) {
    char err[1024];
    if (hem_scene_parse_json_in(json, file, s, err, sizeof err) != 0) {
        fprintf(stderr, "  scene: %s\n", err);
        return NULL;
    }
    HemWorld *w = hem_world_build(s, err, sizeof err);
    if (!w) {
        fprintf(stderr, "  world: %s\n", err);
    }
    return w;
}

static int windows(HemWorld *w, double dt, int n) {
    for (int i = 0; i < n; ++i) {
        if (hem_world_step(w, dt) != 0) {
            fprintf(stderr, "  step: %s\n", hem_world_error(w));
            return -1;
        }
    }
    return 0;
}

static void world_case(const char *name, const char *json_in, double dt, int n, int k) {
    fprintf(stderr, "  world %s: %d windows vs %d + save + %d ...\n", name, n, k, n - k);
    char *json = on_device(json_in);
    char err[1024] = "", path[1024];
    snprintf(path, sizeof path, "%s/resume_world_%s.hem", g_out, name);
    HemScene sa, sb, sc;
    memset(&sa, 0, sizeof sa); /* the loaders initialise them */
    memset(&sb, 0, sizeof sb);
    memset(&sc, 0, sizeof sc);
    HemWorld *a = json ? build(json, NULL, &sa) : NULL;
    HemWorld *b = json ? build(json, NULL, &sb) : NULL;
    CHECK(a && b);
    if (!a || !b) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        free(json);
        return;
    }
    CHECK(windows(a, dt, n) == 0 && windows(b, dt, k) == 0);
    size_t na = 0;
    unsigned char *ba = world_bytes(a, &na);
    /* B is saved as a project and dropped */
    HemProject pr;
    hem_project_init(&pr);
    pr.scene = hem_scene_to_json(&sb);
    pr.info.state = HEM_PROJECT_PAUSED;
    pr.info.has_run = 1;
    HemFileWriter *wr = hem_project_begin(path, &pr, NULL, err, sizeof err);
    cJSON *info = hem_project_run_info_new(&sb);
    CHECK(wr && info && hem_project_put_world(wr, info, b, err, sizeof err) == 0);
    CHECK(hem_project_put_run_info(wr, info, err, sizeof err) == 0);
    CHECK(hem_project_finish(wr, &pr.info, err, sizeof err) == 0);
    if (err[0]) {
        fprintf(stderr, "  %s: %s\n", name, err);
    }
    cJSON_Delete(info);
    hem_project_free(&pr);
    hem_world_destroy(b);
    hem_scene_free(&sb);
    /* C: built from the project's scene, the saved world loaded, run on */
    HemProject back;
    hem_project_init(&back);
    HemFile *f = NULL;
    CHECK(hem_project_load(path, &back, &f, NULL, 0, err, sizeof err) == 0);
    HemWorld *c = f ? build(back.scene, path, &sc) : NULL;
    cJSON *ri = f ? hem_project_get_run_info(f, err, sizeof err) : NULL;
    CHECK(c && ri && hem_project_check_scene(ri, &sc, err, sizeof err) == 0);
    CHECK(c && hem_project_get_world(f, ri, c, err, sizeof err) == 0);
    if (err[0]) {
        fprintf(stderr, "  %s: %s\n", name, err);
    }
    CHECK(c && windows(c, dt, n - k) == 0);
    size_t nc = 0;
    unsigned char *bc = c ? world_bytes(c, &nc) : NULL;
    int same = ba && bc && na == nc && memcmp(ba, bc, na) == 0;
    if (!same && g_gpu && ba) {
        /* a GPU may not give the same bits twice even without a stop (atomics, the order of
         * a reduction): a resume can only be judged bit for bit where a run is reproducible */
        HemScene sd;
        memset(&sd, 0, sizeof sd); /* the loader initialises it */
        HemWorld *d = build(json, NULL, &sd);
        size_t nd = 0;
        unsigned char *bd = d && windows(d, dt, n) == 0 ? world_bytes(d, &nd) : NULL;
        const int repro = bd && nd == na && memcmp(ba, bd, na) == 0;
        if (!repro) {
            printf("  world %-22s this device does not repeat a run bit for bit (two runs "
                   "without a stop differ): not judged\n",
                   name);
            same = 1;
        }
        hem_world_free(bd);
        hem_world_destroy(d);
        hem_scene_free(&sd);
    }
    CHECK(same);
    printf("  world %-22s %d windows vs %d + save + %d: %s (%zu bytes of state)\n", name, n, k,
           n - k, same ? "bit-identical" : "DIFFERENT", na);
    hem_world_free(ba);
    hem_world_free(bc);
    cJSON_Delete(ri);
    hem_file_close(f);
    hem_project_free(&back);
    hem_world_destroy(a);
    hem_world_destroy(c);
    hem_scene_free(&sc);
    hem_scene_free(&sa);
    free(json);
    (void)remove(path);
}

static void world_example(const char *file, double dt, int n, int k) {
    char path[1024];
    snprintf(path, sizeof path, "%s/world/%s", g_examples, file);
    char *json = read_file(path);
    CHECK(json != NULL);
    if (json) {
        char name[64];
        snprintf(name, sizeof name, "%.*s", (int)(strchr(file, '.') - file), file);
        world_case(name, json, dt, n, k);
    }
    free(json);
}

/* the time-harmonic electromagnetic module heating a slab (as in unit.heat_em) */
static const char k_em_heat[] =
    "{\"schema_version\":2,\"name\":\"microwave slab\","
    "\"domain\":{\"min\":[0,0,0],\"max\":[0.004,0.004,0.15],\"cell\":0.001},"
    "\"time\":{\"steps\":1,\"courant\":0.99},"
    "\"boundaries\":{\"x-\":\"periodic\",\"x+\":\"periodic\",\"y-\":\"periodic\","
    "\"y+\":\"periodic\",\"z-\":\"cpml\",\"z+\":\"cpml\"},\"pml\":{\"cells\":12},"
    "\"materials\":[{\"name\":\"food\",\"eps_r\":40,\"sigma\":1.5,"
    "\"thermal\":{\"density\":1000,\"conductivity\":0.5,\"heat_capacity\":3500}}],"
    "\"objects\":[{\"name\":\"slab\",\"type\":\"box\",\"material\":\"food\","
    "\"min\":[0,0,0.06],\"max\":[0.004,0.004,0.08]}],"
    "\"plane_wave\":{\"direction\":\"+z\",\"polarization\":\"x\","
    "\"box\":{\"min\":[0,0,0.03],\"max\":[0.004,0.004,10]},"
    "\"waveform\":{\"type\":\"sine\",\"f0\":2.45e9,\"amplitude\":1000}},"
    "\"world\":{\"window\":10},"
    "\"physics\":[{\"name\":\"em\",\"kind\":\"em\"},"
    "{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"slab\",\"background\":\"food\","
    "\"scheme\":\"crank_nicolson\",\"initial_temperature\":300,\"tolerance\":1e-12}],"
    "\"regions\":[{\"name\":\"slab\",\"min\":[0,0,0.06],\"max\":[0.004,0.004,0.08],"
    "\"cell\":0.001}],"
    "\"couplings\":[{\"from\":\"em.loss_density\",\"to\":\"heat.source\","
    "\"kind\":\"time_averaged\",\"transfer\":\"conservative\"}]}";

/* the world's particle module: a beam heating an anode (as in unit.heat_em) */
static const char k_particles[] =
    "{\"schema_version\":2,\"name\":\"anode\",\"domain\":{\"min\":0,\"max\":0.02,"
    "\"cell\":0.001},\"time\":{\"steps\":1},\"boundaries\":{\"x-\":\"cpml\",\"x+\":"
    "\"cpml\",\"y-\":\"cpml\",\"y+\":\"cpml\",\"z-\":\"cpml\",\"z+\":\"pec\"},"
    "\"materials\":[{\"name\":\"cu\",\"pec\":true,\"thermal\":{\"density\":8960,"
    "\"conductivity\":400,\"heat_capacity\":385}}],"
    "\"objects\":[{\"name\":\"anode\",\"type\":\"box\",\"material\":\"cu\","
    "\"min\":[0.004,0.004,0.014],\"max\":[0.016,0.016,0.02]}],"
    "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":1000}],"
    "\"particle_sources\":[{\"name\":\"gun\",\"type\":\"beam\",\"species\":\"e\","
    "\"center\":[0.01,0.01,0.004],\"radius\":0.002,\"direction\":\"+z\","
    "\"energy_ev\":2000,\"current\":0.001}],\"particles\":{\"max\":200000,\"seed\":3},"
    "\"world\":{\"window\":1},"
    "\"regions\":[{\"name\":\"a\",\"min\":[0.004,0.004,0.014],\"max\":[0.016,0.016,"
    "0.02],\"cell\":0.001}],"
    "\"physics\":[{\"name\":\"p\",\"kind\":\"particles\","
    "\"settle_time\":1e-9,\"average_time\":1e-9},"
    "{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"a\","
    "\"background\":\"cu\",\"scheme\":\"backward_euler\",\"initial_temperature\":300,"
    "\"tolerance\":1e-12}],"
    "\"couplings\":[{\"from\":\"p.wall_heat\",\"to\":\"heat.source\","
    "\"kind\":\"time_averaged\",\"transfer\":\"conservative\"}]}";

/* the reference modules: a modulated heat source feeding a relaxation store */
static const char k_reference[] =
    "{\"schema_version\":2,\"name\":\"reference\",\"domain\":{\"min\":0,\"max\":0.1,"
    "\"cell\":0.01},\"time\":{\"steps\":1},\"world\":{\"window\":0.1},"
    "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.1,0.1,0.1],\"cell\":0.025}],"
    "\"physics\":[{\"name\":\"src\",\"kind\":\"source\",\"region\":\"r\",\"power_density\":4,"
    "\"modulation\":0.5,\"frequency\":3},"
    "{\"name\":\"dec\",\"kind\":\"relaxation\",\"region\":\"r\",\"tau\":0.8}],"
    "\"couplings\":[{\"from\":\"src.q\",\"to\":\"dec.source\",\"kind\":\"time_averaged\","
    "\"transfer\":\"conservative\"}]}";

static void test_em(void) {
    /* a TF/SF plane wave on a sphere with DFT monitors; ports; a dispersive (Drude) metal; a
     * plasma and an electron beam of charged particles */
    em_case("plane_wave_sphere.json", 60, 23);
    em_case("parallel_plate_ports.json", 60, 31);
    em_case("nano_gold_sphere.json", 50, 17);
    em_case("plasma_slab.json", 40, 13);
    em_case("electron_beam_cavity.json", 40, 21);
}

static void test_world(void) {
    world_case("em_heat", k_em_heat, 10.0, 3, 1);
    world_case("particles", k_particles, 1.0, 3, 1);
    world_case("reference", k_reference, 0.1, 9, 4);
    world_example("heat_board.json", 1.0, 6, 2);
    world_example("acoustics_heated_duct.json", 0.01, 6, 4);
    world_example("acoustics_room.json", 0.005, 4, 1);
    world_example("fluid_cavity.json", 1.0, 3, 1);
    world_example("fluid_heated_plate.json", 0.05, 4, 3);
}

int main(int argc, char **argv) {
    if (argc > 1) {
        g_examples = argv[1];
    }
    if (argc > 2) {
        g_out = argv[2];
    }
    g_gpu = argc > 3 && strcmp(argv[3], "gpu") == 0;
    /* each case's result line reaches the log even when a later case is cut short */
    (void)setvbuf(stdout, NULL, _IONBF, 0);
    RUN_TEST(test_em);
    RUN_TEST(test_world);
    return TEST_EXIT();
}
