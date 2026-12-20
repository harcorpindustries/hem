/*
 * Projects (.hem; src/project, docs/hem-format.md "Project contents"): a project round-trips
 * its scene, settings, layout, thumbnail and info; settings and layout that do not pass their
 * option sets are dropped with a warning while the project still opens; a project without a
 * scene is refused; the MCP tools project_save, project_open and project_info do the same
 * through the server (their input schemas come from the option sets op.project.save and
 * op.project.open, the ones the app's File menu uses), and scene_open opens a project too.
 *
 * usage: test_project OUT_DIR
 */
#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* setenv */
#endif
#include "hem_test.h"

#include "io/hemfile.h"
#include "mcp/mcp.h"
#include "platform/thread.h"
#include "doc/doc.h"
#include "project/project.h"
#include "project/recorder.h"
#include "schema/options.h"

#include <cJSON.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *g_dir = ".", *g_examples = "examples";

static const char k_scene[] =
    "{\"schema_version\":1,\"name\":\"Plate\",\"domain\":{\"min\":[0,0,0],\"max\":[0.02,0.02,"
    "0.02],\"cell\":0.002},\"time\":{\"steps\":40},\"boundaries\":\"cpml\","
    "\"sources\":[{\"name\":\"s\",\"type\":\"current\",\"position\":[0.01,0.01,0.01],"
    "\"component\":\"Ez\",\"waveform\":{\"type\":\"ricker\",\"f0\":3e9,\"amplitude\":1}}],"
    "\"probes\":[{\"name\":\"p\",\"position\":[0.012,0.01,0.01],\"component\":\"Ez\"}]}";

static const char k_settings[] =
    "{\"view\":\"3d\",\"slice\":{\"axis\":\"x\",\"index\":4,\"component\":\"Hy\",\"colormap\":"
    "\"cividis\",\"auto_range\":false,\"range\":0.5,\"log_scale\":true,\"log_db\":50,"
    "\"materials\":true,\"pml\":false,\"effects\":false,\"smooth\":true,\"zoom\":2,"
    "\"pan_x\":0.1,\"pan_y\":-0.2},\"camera\":{\"target\":[0.01,0.01,0.01],\"yaw\":0.5,"
    "\"pitch\":0.3,\"distance\":0.1},\"volume\":{\"mode\":\"iso\",\"threshold\":0.3,\"opacity\":"
    "0.4,\"iso_level_db\":6,\"iso_level2_db\":12,\"quality\":\"high\"},\"run\":{\"auto_speed\":"
    "false,\"steps_per_frame\":8},\"particles\":{\"show\":true,\"color\":\"species\",\"slab\":2},"
    "\"flow\":{\"quantity\":\"speed\",\"axis\":\"z\",\"position\":0.01,\"arrows\":true,"
    "\"range\":[0,1]},\"sound\":{\"probe\":0,\"show\":\"spectrum\",\"log_time\":true},"
    "\"selection\":{\"kind\":2,\"index\":0},\"hidden_objects\":[\"plate\"]}";

static const char k_layout[] =
    "{\"left_width\":300,\"right_width\":320,\"log_height\":120,\"split_left\":0.5,"
    "\"split_right\":0.6,\"left\":\"open\",\"right\":\"collapsed\",\"log\":\"hidden\","
    "\"focus\":false,\"windows\":[{\"kind\":\"view\",\"mode\":\"3d\",\"x\":40,\"y\":50,"
    "\"width\":800,\"height\":600}]}";

static void path_in(char *out, size_t n, const char *name) {
    snprintf(out, n, "%s/%s", g_dir, name);
}

static void fill(HemProject *p) {
    hem_project_init(p);
    p->scene = (char *)malloc(sizeof k_scene);
    memcpy(p->scene, k_scene, sizeof k_scene);
    p->settings = cJSON_Parse(k_settings);
    p->layout = cJSON_Parse(k_layout);
    p->thumbnail = (unsigned char *)malloc(8);
    memcpy(p->thumbnail, "\x89PNG\r\n\x1a\n", 8);
    p->thumbnail_size = 8;
    snprintf(p->info.title, sizeof p->info.title, "Plate");
    p->info.state = HEM_PROJECT_PAUSED;
    p->info.step = 12;
    p->info.steps = 40;
    snprintf(p->info.saved_by, sizeof p->info.saved_by, "app");
}

static void test_states(void) {
    for (int s = 0; s < HEM_PROJECT_STATE_COUNT; ++s) {
        CHECK(hem_project_state_from_name(hem_project_state_name((HemProjectState)s)) == s);
    }
    CHECK(hem_project_state_from_name("sleeping") == -1);
    CHECK(strcmp(hem_project_state_name(HEM_PROJECT_FAILED), "failed") == 0);
}

static void test_settings_sets(void) {
    char err[256];
    cJSON *s = cJSON_Parse(k_settings);
    CHECK(hem_project_check_settings(s, err, sizeof err) == 0);
    cJSON_Delete(s);
    cJSON *l = cJSON_Parse(k_layout);
    CHECK(hem_project_check_layout(l, err, sizeof err) == 0);
    cJSON_Delete(l);
    const char *bad_settings[] = {
        "{\"view\":\"cinema\"}",           "{\"slice\":{\"axis\":\"w\"}}",
        "{\"slice\":{\"zoom\":0}}",        "{\"slice\":{\"index\":-1}}",
        "{\"volume\":{\"opacity\":2}}",    "{\"run\":{\"steps_per_frame\":0}}",
        "{\"hidden_objects\":\"plate\"}",  "{\"hidden_objects\":[\"a b\"]}",
        "{\"hidden_objects\":[1]}",        "{\"flow\":{\"range\":[1]}}",
        "{\"camera\":{\"target\":[0,0]}}", "[]",
    };
    for (size_t i = 0; i < sizeof bad_settings / sizeof bad_settings[0]; ++i) {
        cJSON *j = cJSON_Parse(bad_settings[i]);
        err[0] = '\0';
        CHECK(hem_project_check_settings(j, err, sizeof err) == -1 && err[0]);
        cJSON_Delete(j);
    }
    const char *bad_layout[] = {
        "{\"left\":\"floating\"}",
        "{\"split_left\":2}",
        "{\"windows\":[{\"mode\":\"3d\"}]}",
        ("{\"windows\":[{\"kind\":\"view\"},{\"kind\":\"view\"},{\"kind\":\"view\"},{\"kind\":"
         "\"view\"},{\"kind\":\"view\"},{\"kind\":\"view\"},{\"kind\":\"view\"}]}"),
    };
    for (size_t i = 0; i < sizeof bad_layout / sizeof bad_layout[0]; ++i) {
        cJSON *j = cJSON_Parse(bad_layout[i]);
        CHECK(hem_project_check_layout(j, err, sizeof err) == -1);
        cJSON_Delete(j);
    }
    /* unknown keys are ignored (a newer HEM may add settings) */
    cJSON *j = cJSON_Parse("{\"view\":\"field\",\"from_the_future\":1}");
    CHECK(hem_project_check_settings(j, err, sizeof err) == 0);
    cJSON_Delete(j);
}

static void test_roundtrip(void) {
    char path[1024], err[512] = "", warn[512] = "";
    path_in(path, sizeof path, "test_project.hem");
    (void)remove(path);
    HemProject p;
    fill(&p);
    CHECK(hem_project_save(path, &p, err, sizeof err) == 0);
    CHECK(hem_project_is_file(path));
    HemProject q;
    hem_project_init(&q);
    HemFile *f = NULL;
    CHECK(hem_project_load(path, &q, &f, warn, sizeof warn, err, sizeof err) == 0);
    CHECK(f != NULL && !warn[0]);
    CHECK(q.scene && strcmp(q.scene, k_scene) == 0);
    CHECK(cJSON_Compare(q.settings, p.settings, 1));
    CHECK(cJSON_Compare(q.layout, p.layout, 1));
    CHECK(q.thumbnail_size == 8 && memcmp(q.thumbnail, p.thumbnail, 8) == 0);
    CHECK(strcmp(q.info.title, "Plate") == 0 && q.info.state == HEM_PROJECT_PAUSED &&
          q.info.step == 12 && q.info.steps == 40 && strcmp(q.info.saved_by, "app") == 0);
    CHECK(q.info.version[0] == HEM_FILE_MAJOR && strncmp(q.info.writer, "HEM ", 4) == 0);
    CHECK(hem_file_verify(f, err, sizeof err) == 0);
    hem_file_close(f);
    HemProjectInfo info;
    CHECK(hem_project_peek(path, &info, err, sizeof err) == 0 && info.state == HEM_PROJECT_PAUSED);
    cJSON *ij = hem_project_info_json(&info);
    CHECK(ij && strcmp(cJSON_GetObjectItem(ij, "state")->valuestring, "paused") == 0);
    cJSON_Delete(ij);
    /* saving again keeps the creation time it is given */
    HemFileWriter *w = hem_project_begin(path, &p, "2021-05-06T07:08:09Z", err, sizeof err);
    CHECK(w && hem_project_finish(w, &p.info, err, sizeof err) == 0);
    CHECK(hem_project_peek(path, &info, err, sizeof err) == 0 &&
          strcmp(info.created, "2021-05-06T07:08:09Z") == 0);
    hem_project_free(&q);
    hem_project_free(&p);
    /* a scene file is not a project */
    char scene[1024];
    path_in(scene, sizeof scene, "test_project_scene.json");
    FILE *fp = fopen(scene, "wb");
    if (fp) {
        fputs(k_scene, fp);
        CHECK(fclose(fp) == 0);
    }
    CHECK(!hem_project_is_file(scene));
    hem_project_init(&q);
    CHECK(hem_project_load(scene, &q, NULL, NULL, 0, err, sizeof err) == -1);
    (void)remove(scene);
    (void)remove(path);
}

static void test_bad_parts(void) {
    char err[512] = "", warn[512] = "";
    /* settings and layout that fail their sets are dropped, the project still opens */
    HemProject p;
    fill(&p);
    cJSON_Delete(p.settings);
    p.settings = cJSON_Parse("{\"view\":\"cinema\"}");
    cJSON_Delete(p.layout);
    p.layout = cJSON_Parse("{\"left\":1}");
    HemFileWriter *w = hem_project_begin_memory(&p, err, sizeof err);
    void *data = NULL;
    size_t size = 0;
    cJSON *meta = cJSON_CreateObject();
    CHECK(w && hem_file_writer_take(w, meta, &data, &size, err, sizeof err) == 0);
    cJSON_Delete(meta);
    HemFile *f = hem_file_open_memory(data, size, err, sizeof err);
    HemProject q;
    hem_project_init(&q);
    CHECK(f && hem_project_read(f, &q, warn, sizeof warn, err, sizeof err) == 0);
    CHECK(!q.settings && !q.layout && q.scene);
    CHECK(strstr(warn, "settings.json ignored") && strstr(warn, "layout.json ignored"));
    hem_project_free(&q);
    hem_file_close(f);
    free(data);
    hem_project_free(&p);
    /* no scene: not a project */
    w = hem_file_writer_memory();
    CHECK(hem_file_add_json(w, "settings.json", "{}", 0, err, sizeof err) == 0);
    CHECK(hem_file_writer_take(w, NULL, &data, &size, err, sizeof err) == 0);
    f = hem_file_open_memory(data, size, err, sizeof err);
    CHECK(f && hem_project_read(f, &q, warn, sizeof warn, err, sizeof err) == -1);
    CHECK(strstr(err, "no scene") != NULL);
    hem_file_close(f);
    free(data);
    /* nothing to save */
    hem_project_init(&p);
    CHECK(hem_project_begin_memory(&p, err, sizeof err) == NULL);
    /* hostile meta: values out of range or of the wrong type read as nothing */
    w = hem_file_writer_memory();
    CHECK(hem_file_add_json(w, "scene.json", k_scene, 1, err, sizeof err) == 0);
    meta = cJSON_Parse("{\"title\":7,\"state\":\"sleeping\",\"step\":-5,\"steps\":1e300,"
                       "\"time\":\"soon\",\"has_run\":1}");
    CHECK(hem_file_writer_take(w, meta, &data, &size, err, sizeof err) == 0);
    cJSON_Delete(meta);
    f = hem_file_open_memory(data, size, err, sizeof err);
    HemProjectInfo info;
    CHECK(f && hem_project_info(f, &info, err, sizeof err) == 0);
    CHECK(info.title[0] == '\0' && info.state == HEM_PROJECT_NEW && info.step == 0 &&
          info.steps == 0 && info.time == 0.0 && !info.has_run);
    hem_file_close(f);
    free(data);
}

/* ------------------------------------------------------------------ the recording */

/* A project with a recording of 5 frames on a 7 x 4 plane (E exact or within `be`, H within
 * `bh`) and 2 probes over 30 steps; left at OUT/<name> for unit.cli_export_recording. */
static void write_recording(const char *name, double be, double bh, float *frames_e,
                            float *frames_h, float *probes) {
    char path[1024], err[512] = "";
    path_in(path, sizeof path, name);
    HemProject p;
    fill(&p);
    HemFileWriter *w = hem_project_begin(path, &p, NULL, err, sizeof err);
    CHECK(w != NULL);
    const size_t plane = 28;
    uint32_t steps[5] = {0, 7, 14, 21, 28};
    for (int i = 0; w && i < 5; ++i) {
        for (size_t k = 0; k < 3 * plane; ++k) {
            frames_e[(size_t)i * 3 * plane + k] =
                (float)(sin(0.1 * (double)(k + 31u * (size_t)i)) * 120.0);
            frames_h[(size_t)i * 3 * plane + k] =
                (float)(cos(0.07 * (double)(k + 17u * (size_t)i)) * 0.3);
        }
        CHECK(hem_project_put_frame(w, i, frames_e + (size_t)i * 3 * plane,
                                    frames_h + (size_t)i * 3 * plane, plane, be, bh, err,
                                    sizeof err) == 0);
    }
    for (int k = 0; k < 60; ++k) {
        probes[k] = (float)k * 0.25f - 3.0f;
    }
    uint32_t mat[28];
    for (int k = 0; k < 28; ++k) {
        mat[k] = (uint32_t)(k % 3);
    }
    HemRecordingInfo ri;
    memset(&ri, 0, sizeof ri);
    memset(&ri, 0, sizeof ri);
    ri.axis = 2;
    ri.index = 3;
    ri.width = 7;
    ri.height = 4;
    ri.count = 5;
    ri.steps = steps;
    ri.interval = 7;
    ri.dt = 1e-12;
    ri.bound_e = be;
    ri.bound_h = bh;
    ri.nprobe = 2;
    ri.probe_steps = 30;
    CHECK(w && hem_project_put_recording(w, &ri, mat, probes, err, sizeof err) == 0);
    p.info.has_recording = 1;
    CHECK(w && hem_project_finish(w, &p.info, err, sizeof err) == 0);
    if (err[0]) {
        fprintf(stderr, "  recording: %s\n", err);
    }
    hem_project_free(&p);
}

static void test_recording(void) {
    static float fe[5 * 84], fh[5 * 84], pr[60];
    write_recording("test_project_rec.hem", 0.0, 1e-4, fe, fh, pr);
    char path[1024], err[512] = "";
    path_in(path, sizeof path, "test_project_rec.hem");
    HemFile *f = hem_file_open(path, err, sizeof err);
    HemRecordingInfo ri;
    memset(&ri, 0, sizeof ri);
    CHECK(f && hem_project_recording(f, &ri, err, sizeof err) == 0);
    CHECK(ri.count == 5 && ri.width == 7 && ri.height == 4 && ri.axis == 2 && ri.index == 3 &&
          ri.steps[4] == 28 && ri.bound_e == 0.0 && ri.bound_h == 1e-4 && ri.nprobe == 2 &&
          ri.probe_steps == 30 && ri.has_materials);
    CHECK(hem_recording_frame_at(&ri, 15) == 2 && hem_recording_frame_at(&ri, 0) == 0);
    float e[84], h[84];
    double worst_h = 0.0;
    for (int i = 0; i < 5; ++i) {
        CHECK(hem_project_read_frame(f, &ri, i, e, h, err, sizeof err) == 0);
        CHECK(memcmp(e, fe + (size_t)i * 84, sizeof e) == 0); /* exact: bit for bit */
        for (int k = 0; k < 84; ++k) {
            const double d = fabs((double)h[k] - (double)fh[(size_t)i * 84 + (size_t)k]);
            worst_h = d > worst_h ? d : worst_h;
        }
    }
    CHECK(worst_h <= 1e-4 + 1e-7);
    float pb[60];
    CHECK(hem_project_read_rec_probes(f, &ri, pb, err, sizeof err) == 0 &&
          memcmp(pb, pr, sizeof pb) == 0);
    uint32_t mat[28];
    CHECK(hem_project_read_rec_materials(f, &ri, mat, err, sizeof err) == 0 && mat[5] == 2);
    float mag[28];
    hem_recording_component(e, h, 28, 6, mag);
    CHECK(mag[0] >= 0.0f && hem_recording_component_from_name("Hy") == 4 &&
          hem_recording_component_from_name("B") == -1);
    hem_recording_info_free(&ri);
    hem_file_close(f);
    /* a frame the index names but the file lacks is refused */
    HemFileWriter *w = hem_file_writer_memory();
    CHECK(hem_file_add_json(w, "scene.json", k_scene, 1, err, sizeof err) == 0);
    CHECK(hem_file_add_json(w, HEM_PROJECT_REC_INDEX,
                            "{\"axis\":\"z\",\"index\":0,\"width\":2,\"height\":2,"
                            "\"interval\":1,\"dt\":1,\"error_bound_e\":0,\"error_bound_h\":0,"
                            "\"steps\":[0,1]}",
                            0, err, sizeof err) == 0);
    void *data = NULL;
    size_t size = 0;
    CHECK(hem_file_writer_take(w, NULL, &data, &size, err, sizeof err) == 0);
    f = hem_file_open_memory(data, size, err, sizeof err);
    CHECK(f && hem_project_recording(f, &ri, err, sizeof err) == -1 && strstr(err, "frame 0"));
    hem_file_close(f);
    free(data);
    /* steps that go back are refused */
    w = hem_file_writer_memory();
    CHECK(hem_file_add_json(w, HEM_PROJECT_REC_INDEX,
                            "{\"axis\":\"z\",\"index\":0,\"width\":2,\"height\":2,"
                            "\"interval\":1,\"dt\":1,\"error_bound_e\":0,\"error_bound_h\":0,"
                            "\"steps\":[3,1]}",
                            0, err, sizeof err) == 0);
    CHECK(hem_file_writer_take(w, NULL, &data, &size, err, sizeof err) == 0);
    f = hem_file_open_memory(data, size, err, sizeof err);
    CHECK(f && hem_project_recording(f, &ri, err, sizeof err) == -1);
    hem_file_close(f);
    free(data);
}

/* ------------------------------------------------------------------ recorder */

/* Frames handed to a recorder are compressed on its worker while the caller goes on; written
 * into a project they read back as hem_project_put_frame would have written them: exact, or
 * within the bound. The plan's budget is shown before a run. */
static void test_recorder(void) {
    enum { W = 9, H = 5, N = 7 };
    static float e[N][3 * W * H], h[N][3 * W * H];
    for (int i = 0; i < N; ++i) {
        for (int k = 0; k < 3 * W * H; ++k) {
            e[i][k] = sinf(0.37f * (float)k + (float)i) * 3.0f;
            h[i][k] = cosf(0.11f * (float)k - (float)i) * 0.01f;
        }
    }
    HemRecorder *r =
        hem_recorder_create(1, 2, W, H, 10, 1e-12, 0.0, 1e-5, N - 2, (uint64_t)1 << 30);
    CHECK(r != NULL);
    int full = 0;
    for (int i = 0; r && i < N; ++i) {
        const int rc = hem_recorder_push(r, (uint32_t)(10 * i), e[i], h[i]);
        CHECK(rc >= 0);
        full += rc == 1;
    }
    CHECK(full == 2 && hem_recorder_count(r) == N - 2); /* the plan's frames, then full */
    CHECK(r && hem_recorder_push(r, 5, e[0], h[0]) == 1);
    char path[1024], err[512] = "";
    path_in(path, sizeof path, "test_project_recorder.hem");
    HemProject p;
    hem_project_init(&p);
    p.scene = (char *)malloc(sizeof k_scene);
    memcpy(p.scene, k_scene, sizeof k_scene);
    p.info.has_recording = 1;
    HemFileWriter *w = hem_project_begin(path, &p, NULL, err, sizeof err);
    CHECK(w && hem_recorder_write(r, w, NULL, NULL, 0, 0, err, sizeof err) == 0 &&
          hem_project_finish(w, &p.info, err, sizeof err) == 0);
    CHECK(hem_recorder_bytes(r) > 0);
    hem_recorder_free(r);
    hem_project_free(&p);
    HemFile *f = hem_file_open(path, err, sizeof err);
    HemRecordingInfo ri;
    memset(&ri, 0, sizeof ri);
    CHECK(f && hem_project_recording(f, &ri, err, sizeof err) == 0 && ri.count == N - 2 &&
          ri.width == W && ri.height == H && ri.axis == 1 && ri.index == 2 &&
          ri.steps[N - 3] == 10u * (N - 3) && ri.bound_h == 1e-5);
    float re[3 * W * H], rh[3 * W * H];
    double worst = 0.0;
    for (int i = 0; f && i < ri.count; ++i) {
        CHECK(hem_project_read_frame(f, &ri, i, re, rh, err, sizeof err) == 0);
        CHECK(memcmp(re, e[i], sizeof re) == 0);
        for (int k = 0; k < 3 * W * H; ++k) {
            const double d = fabs((double)rh[k] - (double)h[i][k]);
            worst = d > worst ? d : worst;
        }
    }
    CHECK(worst <= 1e-5);
    hem_recording_info_free(&ri);
    hem_file_close(f);
    (void)remove(path);
    /* a chunk encoded apart reads back as one added the usual way */
    HemFileBlob b;
    const HemFileSpec s = {"x/y", HEM_FILE_F32, HEM_FILE_FILTER_SHUFFLE4, HEM_FILE_CODEC_ZSTD, 1,
                           NULL,  0.0};
    CHECK(hem_file_encode(&s, e[0], sizeof e[0], 3, &b, err, sizeof err) == 0 && b.stored > 0);
    const HemFileSpec bad = {"x/y", HEM_FILE_F32, HEM_FILE_FILTER_NONE, HEM_FILE_CODEC_ZSTD, 0,
                             NULL,  0.0};
    float nan_v[2] = {1.0f, NAN};
    HemFileBlob nb;
    CHECK(hem_file_encode(&bad, nan_v, sizeof nan_v, 3, &nb, err, sizeof err) == -1);
    hem_file_blob_free(&b);
    /* the budget before a run */
    HemRecordingBudget bud;
    hem_recording_budget(100, 50, 10, &bud);
    CHECK(bud.raw == 24ull * 100 * 50 * 10 && bud.lossless < bud.raw && bud.bounded < bud.lossless);
}

/* ------------------------------------------------------------------ meshes */

static int copy_file(const char *from, const char *to) {
    FILE *a = fopen(from, "rb"), *b = a ? fopen(to, "wb") : NULL;
    int ok = a && b;
    char buf[8192];
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof buf, a)) > 0) {
        ok = fwrite(buf, 1, n, b) == n;
    }
    if (a) {
        (void)fclose(a);
    }
    if (b) {
        ok = fclose(b) == 0 && ok;
    }
    return ok ? 0 : -1;
}

/* A project embeds its mesh files by default: moved where the file is gone, it still opens,
 * and its scene has the same digest (a run in it can resume); referred to by path, it does not
 * open without the file. */
static void test_meshes(void) {
    char stl[1024], src[1024], path[1024], ref[1024], cache[1024], err[512] = "";
    snprintf(src, sizeof src, "%s/meshes/corner_reflector.stl", g_examples);
    snprintf(stl, sizeof stl, "%s/test_project_mesh.stl", g_dir);
    snprintf(cache, sizeof cache, "%s/test_project_mesh_cache", g_dir);
    path_in(path, sizeof path, "test_project_mesh.hem");
    path_in(ref, sizeof ref, "test_project_mesh_ref.hem");
    CHECK(copy_file(src, stl) == 0);
    char scene[4096];
    snprintf(scene, sizeof scene,
             "{\"schema_version\":1,\"name\":\"Mesh\",\"domain\":{\"min\":[-0.1,-0.1,-0.1],"
             "\"max\":[0.1,0.1,0.1],\"cell\":0.01},\"time\":{\"steps\":10},"
             "\"objects\":[{\"name\":\"m\",\"type\":\"mesh\",\"material\":\"pec\","
             "\"file\":\"%s\",\"scale\":0.001},{\"name\":\"m2\",\"type\":\"mesh\","
             "\"material\":\"pec\",\"file\":\"%s\",\"scale\":0.002}]}",
             stl, stl);
    HemScene s;
    memset(&s, 0, sizeof s); /* the parser initialises it */
    CHECK(hem_scene_parse_json(scene, &s, err, sizeof err) == 0);
    if (err[0]) {
        fprintf(stderr, "  mesh scene: %s\n", err);
    }
    char d0[65];
    CHECK(hem_project_scene_digest(&s, d0) == 0);
    HemProject p;
    hem_project_init(&p);
    p.scene = hem_scene_to_json(&s);
    CHECK(hem_project_save(path, &p, err, sizeof err) == 0);
    p.reference_meshes = 1;
    CHECK(hem_project_save(ref, &p, err, sizeof err) == 0);
    hem_project_free(&p);
    hem_scene_free(&s);
    HemFile *f = hem_file_open(path, err, sizeof err);
    CHECK(f && hem_file_find(f, HEM_PROJECT_MESHES) >= 0 && hem_file_find(f, "meshes/0") >= 0 &&
          hem_file_find(f, "meshes/1") < 0); /* one file, embedded once */
    hem_file_close(f);
    /* the mesh file is gone: the embedded copy is used */
    CHECK(remove(stl) == 0);
#ifdef _WIN32
    _putenv_s("HEM_MESH_CACHE", cache);
#else
    setenv("HEM_MESH_CACHE", cache, 1);
#endif
    HemProject q;
    hem_project_init(&q);
    CHECK(hem_project_load(path, &q, NULL, NULL, 0, err, sizeof err) == 0);
    if (err[0]) {
        fprintf(stderr, "  mesh load: %s\n", err);
    }
    HemScene s2;
    memset(&s2, 0, sizeof s2); /* the parser initialises it */
    CHECK(q.scene && hem_scene_parse_json(q.scene, &s2, err, sizeof err) == 0);
    char d1[65];
    CHECK(hem_project_scene_digest(&s2, d1) == 0 && strcmp(d0, d1) == 0);
    hem_scene_free(&s2);
    hem_project_free(&q);
    /* referred to by path: the file is needed */
    HemProject r;
    hem_project_init(&r);
    CHECK(hem_project_load(ref, &r, NULL, NULL, 0, err, sizeof err) == 0); /* the text loads */
    HemScene s3;
    memset(&s3, 0, sizeof s3); /* the parser initialises it */
    CHECK(r.scene && hem_scene_parse_json(r.scene, &s3, err, sizeof err) == -1); /* no file */
    hem_scene_free(&s3);
    hem_project_free(&r);
    /* an embedded mesh whose cached copy was changed is written again from the project */
    (void)remove(path);
    (void)remove(ref);
}

/* ------------------------------------------------------------------ MCP */

typedef struct Cap {
    McpChannel ch;
    HemMutex lock;
    HemCond cond;
    cJSON *msgs;
} Cap;

static void cap_send(McpChannel *ch, const char *json) {
    Cap *c = (Cap *)ch;
    cJSON *m = cJSON_Parse(json);
    hem_mutex_lock(&c->lock);
    if (m) {
        cJSON_AddItemToArray(c->msgs, m);
    }
    hem_cond_broadcast(&c->cond);
    hem_mutex_unlock(&c->lock);
}

static int g_id = 1;

static cJSON *request(McpServer *srv, Cap *c, const char *method, cJSON *params) {
    cJSON *msg = cJSON_CreateObject();
    const int id = ++g_id;
    cJSON_AddStringToObject(msg, "jsonrpc", "2.0");
    cJSON_AddNumberToObject(msg, "id", id);
    cJSON_AddStringToObject(msg, "method", method);
    cJSON_AddItemToObject(msg, "params", params ? params : cJSON_CreateObject());
    char *text = cJSON_PrintUnformatted(msg);
    cJSON_Delete(msg);
    mcp_server_handle(srv, text, &c->ch);
    free(text);
    const double end = hem_clock_seconds() + 120.0;
    cJSON *found = NULL;
    hem_mutex_lock(&c->lock);
    while (!found && hem_clock_seconds() < end) {
        for (cJSON *m = c->msgs->child; m; m = m->next) {
            const cJSON *mid = cJSON_GetObjectItemCaseSensitive(m, "id");
            if (cJSON_IsNumber(mid) && mid->valueint == id) {
                found = cJSON_DetachItemViaPointer(c->msgs, m);
                break;
            }
        }
        if (!found) {
            hem_cond_wait(&c->cond, &c->lock, 200);
        }
    }
    hem_mutex_unlock(&c->lock);
    return found;
}

/* tools/call; returns the response (caller deletes) and its structured content in *data */
static cJSON *call(McpServer *srv, Cap *c, const char *tool, const char *args, int expect_ok,
                   const cJSON **data) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "name", tool);
    cJSON_AddItemToObject(p, "arguments", cJSON_Parse(args));
    cJSON *r = request(srv, c, "tools/call", p);
    const cJSON *res = cJSON_GetObjectItemCaseSensitive(r, "result");
    const int failed = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(res, "isError"));
    if (failed == expect_ok) {
        char *s = cJSON_PrintUnformatted(r);
        fprintf(stderr, "%s %s: %.600s\n", tool, expect_ok ? "failed" : "did not fail", s);
        free(s);
    }
    CHECK(res && failed != expect_ok);
    *data = cJSON_GetObjectItemCaseSensitive(res, "structuredContent");
    return r;
}

static void test_mcp(void) {
    Cap c;
    memset(&c, 0, sizeof c);
    c.ch.send = cap_send;
    hem_mutex_init(&c.lock);
    hem_cond_init(&c.cond);
    c.msgs = cJSON_CreateArray();
    McpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.out_dir = g_dir;
    cfg.backend = HEM_BACKEND_CPU;
    cfg.max_jobs = 1;
    McpServer *srv = mcp_server_create(&cfg, &c.ch);
    CHECK(srv != NULL);
    if (!srv) {
        return;
    }
    /* the tools' input schemas are the option sets' */
    cJSON *list = request(srv, &c, "tools/list", NULL);
    const cJSON *tools =
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(list, "result"), "tools");
    int found = 0;
    const cJSON *t;
    cJSON_ArrayForEach(t, tools) {
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(t, "name"));
        const cJSON *props = cJSON_GetObjectItemCaseSensitive(
            cJSON_GetObjectItemCaseSensitive(t, "inputSchema"), "properties");
        const char *set = name && strcmp(name, "project_save") == 0   ? "op.project.save"
                          : name && strcmp(name, "project_open") == 0 ? "op.project.open"
                                                                      : NULL;
        if (!set) {
            continue;
        }
        ++found;
        const HemOptionSet *s = hem_option_set_find(set);
        for (int k = 0; s && k < s->count; ++k) {
            CHECK(cJSON_GetObjectItemCaseSensitive(props, s->options[k].key) != NULL);
        }
        CHECK(cJSON_GetObjectItemCaseSensitive(props, "scene") != NULL);
    }
    CHECK(found == 2);
    cJSON_Delete(list);

    char path[1024], args[2048];
    path_in(path, sizeof path, "test_project_mcp.hem");
    (void)remove(path);
    const cJSON *d = NULL;
    cJSON *r = NULL;
    /* a scene from JSON, saved as a project, opened again */
    cJSON *open = cJSON_CreateObject();
    cJSON_AddStringToObject(open, "id", "plate");
    cJSON_AddItemToObject(open, "json", cJSON_Parse(k_scene));
    char *open_args = cJSON_PrintUnformatted(open);
    cJSON_Delete(open);
    r = call(srv, &c, "scene_open", open_args, 1, &d);
    free(open_args);
    cJSON_Delete(r);
    snprintf(args, sizeof args, "{\"scene\":\"plate\",\"path\":\"%s\",\"level\":9}", path);
    r = call(srv, &c, "project_save", args, 1, &d);
    CHECK(d && strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(d, "file")), path) == 0);
    CHECK(d && strcmp(cJSON_GetStringValue(
                          cJSON_GetObjectItem(cJSON_GetObjectItem(d, "project"), "saved_by")),
                      "mcp") == 0);
    cJSON_Delete(r);
    snprintf(args, sizeof args, "{\"scene\":\"plate\",\"path\":\"%s\",\"level\":40}", path);
    r = call(srv, &c, "project_save", args, 0, &d); /* level out of its option's range */
    cJSON_Delete(r);
    snprintf(args, sizeof args, "{\"scene\":\"plate\",\"path\":\"%s/x.json\"}", g_dir);
    r = call(srv, &c, "project_save", args, 0, &d); /* a project is .hem */
    cJSON_Delete(r);
    snprintf(args, sizeof args, "{\"path\":\"%s\",\"id\":\"again\"}", path);
    r = call(srv, &c, "project_open", args, 1, &d);
    CHECK(d && strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(d, "scene")), "again") == 0);
    CHECK(d && strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(d, "name")), "Plate") == 0);
    cJSON_Delete(r);
    snprintf(args, sizeof args, "{\"path\":\"%s\",\"mode\":\"rewind\"}", path);
    r = call(srv, &c, "project_open", args, 0, &d); /* not one of the mode's choices */
    cJSON_Delete(r);
    snprintf(args, sizeof args, "{\"path\":\"%s\",\"id\":\"third\"}", path);
    r = call(srv, &c, "scene_open", args, 1, &d); /* scene_open takes a project too */
    CHECK(d && strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(d, "scene")), "third") == 0);
    cJSON_Delete(r);
    snprintf(args, sizeof args, "{\"path\":\"%s\",\"verify\":true,\"settings\":true}", path);
    r = call(srv, &c, "project_info", args, 1, &d);
    CHECK(d && cJSON_IsTrue(cJSON_GetObjectItem(d, "verified")));
    CHECK(d && cJSON_GetArraySize(cJSON_GetObjectItem(d, "chunks")) >= 1);
    cJSON_Delete(r);

    /* one history: steps named by their operators, a batch one step, kept in the project when
     * asked and taken back on opening */
    {
        const HemOperator *ps = hem_operator_find("property.set");
        r = call(srv, &c, "op_call",
                 "{\"scene\":\"plate\",\"op\":\"property.set\",\"params\":{\"path\":"
                 "\"time/steps\",\"value\":50}}",
                 1, &d);
        const cJSON *h = cJSON_GetObjectItem(d, "history");
        CHECK(h && ps &&
              strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(h, "undo_label")),
                     hem_operator_label(ps)) == 0);
        cJSON_Delete(r);
        r = call(srv, &c, "batch",
                 "{\"scene\":\"plate\",\"calls\":[{\"op\":\"property.set\",\"params\":{"
                 "\"path\":\"time/steps\",\"value\":60}},{\"op\":\"property.set\",\"params\":"
                 "{\"path\":\"name\",\"value\":\"Plate2\"}}]}",
                 1, &d);
        h = cJSON_GetObjectItem(d, "history");
        char want[128];
        snprintf(want, sizeof want, "%s and 1 more", ps ? hem_operator_label(ps) : "");
        CHECK(h && strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(h, "undo_label")), want) == 0);
        const cJSON *steps = cJSON_GetObjectItem(h, "steps");
        const cJSON *last = cJSON_GetArrayItem(steps, cJSON_GetArraySize(steps) - 1);
        CHECK(cJSON_GetArraySize(steps) == 2 &&
              cJSON_GetArraySize(cJSON_GetObjectItem(last, "ops")) == 2);
        cJSON_Delete(r);
        r = call(srv, &c, "item_add",
                 "{\"scene\":\"plate\",\"list\":\"probes\",\"item\":{\"name\":\"q2\","
                 "\"position\":[0.008,0.01,0.01],\"component\":\"Ez\"}}",
                 1, &d);
        cJSON_Delete(r);
        r = call(srv, &c, "history", "{\"scene\":\"plate\"}", 1, &d);
        h = cJSON_GetObjectItem(d, "history");
        CHECK(h && strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(h, "undo_label")),
                          "Add probe q2") == 0);
        CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(h, "steps")) == 3);
        CHECK(cJSON_GetObjectItem(h, "bytes")->valuedouble > 0 &&
              cJSON_GetObjectItem(h, "budget_bytes")->valuedouble == 256.0 * 1048576.0);
        cJSON_Delete(r);
        char hpath[1024];
        path_in(hpath, sizeof hpath, "test_project_history.hem");
        snprintf(args, sizeof args, "{\"scene\":\"plate\",\"path\":\"%s\",\"history\":true}",
                 hpath);
        r = call(srv, &c, "project_save", args, 1, &d);
        cJSON_Delete(r);
        snprintf(args, sizeof args, "{\"path\":\"%s\",\"id\":\"withhist\"}", hpath);
        r = call(srv, &c, "project_open", args, 1, &d);
        CHECK(d && cJSON_GetObjectItem(d, "history_steps") &&
              cJSON_GetObjectItem(d, "history_steps")->valueint == 3);
        cJSON_Delete(r);
        r = call(srv, &c, "undo", "{\"scene\":\"withhist\",\"steps\":2}", 1, &d);
        const cJSON *undone = cJSON_GetObjectItem(d, "undone");
        CHECK(cJSON_GetArraySize(undone) == 2 &&
              strcmp(cJSON_GetArrayItem(undone, 0)->valuestring, "Add probe q2") == 0 &&
              strcmp(cJSON_GetArrayItem(undone, 1)->valuestring, want) == 0);
        cJSON_Delete(r);
        r = call(srv, &c, "prop_get", "{\"scene\":\"withhist\",\"path\":\"time/steps\"}", 1, &d);
        CHECK(d && cJSON_GetObjectItem(d, "value")->valuedouble == 50.0); /* restored exactly */
        cJSON_Delete(r);
        /* without history (the default) the project holds none */
        snprintf(args, sizeof args, "{\"scene\":\"plate\",\"path\":\"%s\"}", hpath);
        r = call(srv, &c, "project_save", args, 1, &d);
        cJSON_Delete(r);
        snprintf(args, sizeof args, "{\"path\":\"%s\",\"id\":\"nohist\"}", hpath);
        r = call(srv, &c, "project_open", args, 1, &d);
        CHECK(d && !cJSON_GetObjectItem(d, "history_steps"));
        cJSON_Delete(r);
        r = call(srv, &c, "undo", "{\"scene\":\"nohist\"}", 0, &d);
        cJSON_Delete(r);
    }

    /* settings and layout of a project opened through MCP survive its project_save */
    char app_path[1024];
    path_in(app_path, sizeof app_path, "test_project_app.hem");
    HemProject p;
    fill(&p);
    char err[512];
    CHECK(hem_project_save(app_path, &p, err, sizeof err) == 0);
    hem_project_free(&p);
    snprintf(args, sizeof args, "{\"path\":\"%s\",\"id\":\"fromapp\"}", app_path);
    r = call(srv, &c, "project_open", args, 1, &d);
    CHECK(d && cJSON_IsTrue(cJSON_GetObjectItem(d, "has_settings")) &&
          cJSON_IsTrue(cJSON_GetObjectItem(d, "has_layout")));
    cJSON_Delete(r);
    r = call(srv, &c, "project_save", "{\"scene\":\"fromapp\"}", 1, &d); /* its own file */
    CHECK(d && strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(d, "file")), app_path) == 0);
    cJSON_Delete(r);
    HemProject q;
    hem_project_init(&q);
    char warn[256] = "";
    CHECK(hem_project_load(app_path, &q, NULL, warn, sizeof warn, err, sizeof err) == 0);
    cJSON *ks = cJSON_Parse(k_settings), *kl = cJSON_Parse(k_layout);
    CHECK(cJSON_Compare(q.settings, ks, 1) && cJSON_Compare(q.layout, kl, 1));
    cJSON_Delete(ks);
    cJSON_Delete(kl);
    hem_project_free(&q);
    /* a damaged file is refused with a message */
    FILE *fp = fopen(app_path, "r+b");
    if (fp) {
        CHECK(fseek(fp, 40, SEEK_SET) == 0);
        CHECK(fputc(0x5A, fp) != EOF);
        CHECK(fclose(fp) == 0);
    }
    snprintf(args, sizeof args, "{\"path\":\"%s\"}", app_path);
    r = call(srv, &c, "project_open", args, 0, &d);
    cJSON_Delete(r);

    /* a run job paused at step 15, saved with its state, resumed as a new paused job and run
     * to the end, gives the probes of a run that never stopped, bit for bit */
    char run_path[1024];
    path_in(run_path, sizeof run_path, "test_project_run.hem");
    r = call(srv, &c, "run", "{\"scene\":\"plate\",\"steps\":15}", 1, &d);
    const int job1 = d ? cJSON_GetObjectItem(d, "job")->valueint : 0;
    CHECK(d && strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(d, "state")), "paused") == 0);
    cJSON_Delete(r);
    snprintf(args, sizeof args, "{\"scene\":\"plate\",\"job\":%d,\"path\":\"%s\"}", job1, run_path);
    r = call(srv, &c, "project_save", args, 1, &d);
    const cJSON *pj = d ? cJSON_GetObjectItem(d, "project") : NULL;
    CHECK(pj && cJSON_IsTrue(cJSON_GetObjectItem(pj, "has_run")) &&
          strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(pj, "state")), "paused") == 0 &&
          cJSON_GetObjectItem(pj, "step")->valueint == 15);
    cJSON_Delete(r);
    snprintf(args, sizeof args, "{\"path\":\"%s\",\"mode\":\"resume\",\"id\":\"res\"}", run_path);
    r = call(srv, &c, "project_open", args, 1, &d);
    const cJSON *jr = d ? cJSON_GetObjectItem(d, "job") : NULL;
    const int job2 = cJSON_IsNumber(jr) ? jr->valueint : 0;
    CHECK(job2 > 0);
    cJSON_Delete(r);
    snprintf(args, sizeof args, "{\"job\":%d}", job2);
    r = call(srv, &c, "job_continue", args, 1, &d);
    CHECK(d && strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(d, "state")), "done") == 0);
    cJSON_Delete(r);
    r = call(srv, &c, "run", "{\"scene\":\"plate\"}", 1, &d);
    const int job3 = d ? cJSON_GetObjectItem(d, "job")->valueint : 0;
    cJSON_Delete(r);
    snprintf(args, sizeof args, "{\"job\":%d}", job2);
    cJSON *ra = call(srv, &c, "probes", args, 1, &d);
    const cJSON *pa = d ? cJSON_GetObjectItem(d, "probes") : NULL;
    snprintf(args, sizeof args, "{\"job\":%d}", job3);
    const cJSON *d3 = NULL;
    cJSON *rb = call(srv, &c, "probes", args, 1, &d3);
    const cJSON *pb = d3 ? cJSON_GetObjectItem(d3, "probes") : NULL;
    CHECK(pa && pb && cJSON_GetArraySize(pa) > 0 && cJSON_Compare(pa, pb, 1));
    printf("  MCP: job paused at 15, saved, resumed, run to 40: probes %s\n",
           pa && pb && cJSON_Compare(pa, pb, 1) ? "bit-identical" : "DIFFERENT");
    cJSON_Delete(ra);
    cJSON_Delete(rb);
    /* a project's recording through MCP: frames, a picture, the bound, the probes */
    char rec_path[1024];
    path_in(rec_path, sizeof rec_path, "test_project_rec.hem");
    snprintf(args, sizeof args,
             "{\"path\":\"%s\",\"step\":15,\"component\":\"Hy\",\"values\":true,"
             "\"probes\":true}",
             rec_path);
    r = call(srv, &c, "project_recording", args, 1, &d);
    const cJSON *fo = d ? cJSON_GetObjectItem(d, "frame") : NULL;
    CHECK(d && cJSON_GetObjectItem(d, "frames")->valueint == 5);
    CHECK(fo && cJSON_GetObjectItem(fo, "index")->valueint == 2 &&
          cJSON_GetObjectItem(fo, "error_bound")->valuedouble == 1e-4 &&
          cJSON_GetArraySize(cJSON_GetObjectItem(fo, "values")) == 28);
    CHECK(d && cJSON_GetArraySize(cJSON_GetObjectItem(d, "probes")) == 2);
    cJSON_Delete(r);
    snprintf(args, sizeof args, "{\"path\":\"%s\",\"frame\":0}", path);
    r = call(srv, &c, "project_recording", args, 0, &d); /* a project without one */
    cJSON_Delete(r);

    /* a standalone run records a plane while it runs; project_save with the job keeps it */
    char recd_path[1024];
    path_in(recd_path, sizeof recd_path, "test_project_recd.hem");
    r = call(srv, &c, "run",
             "{\"scene\":\"plate\",\"record\":{\"axis\":\"z\",\"position\":0.01,"
             "\"frames\":4,\"error_h\":1e-6}}",
             1, &d);
    const int job4 = d ? cJSON_GetObjectItem(d, "job")->valueint : 0;
    cJSON_Delete(r);
    snprintf(args, sizeof args, "{\"scene\":\"plate\",\"job\":%d,\"path\":\"%s\"}", job4,
             recd_path);
    r = call(srv, &c, "project_save", args, 1, &d);
    pj = d ? cJSON_GetObjectItem(d, "project") : NULL;
    CHECK(pj && cJSON_IsTrue(cJSON_GetObjectItem(pj, "has_recording")));
    cJSON_Delete(r);
    snprintf(args, sizeof args, "{\"path\":\"%s\",\"frame\":4,\"component\":\"Ez\"}", recd_path);
    r = call(srv, &c, "project_recording", args, 1, &d);
    CHECK(d && cJSON_GetObjectItem(d, "frames")->valueint == 5);
    cJSON_Delete(r);
    r = call(srv, &c, "run", "{\"scene\":\"plate\",\"record\":{\"axis\":\"w\"}}", 0, &d);
    cJSON_Delete(r);
    (void)remove(recd_path);

    /* resume refuses a project without a run */
    snprintf(args, sizeof args, "{\"path\":\"%s\",\"mode\":\"resume\"}", path);
    r = call(srv, &c, "project_open", args, 0, &d);
    cJSON_Delete(r);
    (void)remove(run_path);

    mcp_server_destroy(srv);
    cJSON_Delete(c.msgs);
    hem_cond_destroy(&c.cond);
    hem_mutex_destroy(&c.lock);
    (void)remove(path);
    (void)remove(app_path);
}

int main(int argc, char **argv) {
    if (argc > 1) {
        g_dir = argv[1];
    }
    if (argc > 2) {
        g_examples = argv[2];
    }
    RUN_TEST(test_states);
    RUN_TEST(test_settings_sets);
    RUN_TEST(test_roundtrip);
    RUN_TEST(test_bad_parts);
    RUN_TEST(test_recording);
    RUN_TEST(test_meshes);
    RUN_TEST(test_recorder);
    RUN_TEST(test_mcp);
    return TEST_EXIT();
}
