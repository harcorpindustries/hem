/*
 * MCP tools for projects (.hem; src/project, docs/hem-format.md): project_save, project_open
 * and project_info. Their parameters are the option sets op.project.save and op.project.open,
 * the same the app's File menu and hem-cli use. On the app's own scene ("app") they act through
 * the app, exactly as File > Save and File > Open do there.
 */
#include "io/image_png.h"
#include "io/run_state.h"
#include "io/slice_image.h"
#include "mcp/internal.h"
#include "project/project.h"
#include "scene/mesh_gate.h"
#include "scene/scene_json.h"
#include "schema/options.h"

#include <cJSON.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The app does it: the request goes to its control with the same arguments. */
static int via_app(McpServer *srv, const char *action, const cJSON *args, McpResult *r) {
    cJSON *req = cJSON_Duplicate(args, 1);
    if (!req) {
        return mcp_fail(r, "out of memory");
    }
    cJSON_DeleteItemFromObjectCaseSensitive(req, "action");
    cJSON_DeleteItemFromObjectCaseSensitive(req, "scene");
    cJSON_AddStringToObject(req, "action", action);
    char *text = cJSON_PrintUnformatted(req);
    cJSON_Delete(req);
    char err[1024] = "";
    char *out = text ? srv->host.control(srv->host.user, text, err, sizeof err) : NULL;
    free(text);
    if (!out) {
        return mcp_fail(r, "%s", err[0] ? err : "the app did not answer");
    }
    cJSON *ans = cJSON_Parse(out);
    free(out);
    if (!ans) {
        return mcp_fail(r, "the app's answer is not JSON");
    }
    cJSON_AddStringToObject(r->data, "scene", srv->host.id);
    for (cJSON *it = ans->child; it;) {
        cJSON *next = it->next;
        cJSON_AddItemToObject(r->data, it->string, cJSON_DetachItemViaPointer(ans, it));
        it = next;
    }
    cJSON_Delete(ans);
    return 0;
}

static int check_args(const char *set_id, const cJSON *args, McpResult *r) {
    const HemOptionSet *set = hem_option_set_find(set_id);
    char err[512];
    if (!set) {
        return mcp_fail(r, "no option set %s", set_id);
    }
    if (hem_option_check(set, args, "arguments", err, sizeof err) != 0) {
        return mcp_fail(r, "%s", err);
    }
    return 0;
}

static int ends_with_ci(const char *s, const char *tail) {
    const size_t n = strlen(s), t = strlen(tail);
    if (n < t) {
        return 0;
    }
    for (size_t i = 0; i < t; ++i) {
        char c = s[n - t + i];
        c = (char)(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        if (c != tail[i]) {
            return 0;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ project_save */

static int t_project_save(McpCall *c, const cJSON *args, McpResult *r) {
    McpServer *srv = c->srv;
    if (check_args("op.project.save", args, r) != 0) {
        return -1;
    }
    const char *sid = mcp_arg_str(args, "scene");
    if (mcp_scene_is_host(srv, sid)) {
        return via_app(srv, "project_save", args, r);
    }
    char id[64];
    char *json = mcp_scene_json(srv, sid, id, r);
    if (!json) {
        return -1;
    }
    /* a run to keep: a job's solver and / or an open world; the project's scene is then the
     * one they ran, so the run resumes on exactly that scene */
    const int with_job = cJSON_GetObjectItemCaseSensitive(args, "job") != NULL;
    const int with_world = cJSON_GetObjectItemCaseSensitive(args, "world") != NULL;
    HemState em_state;
    hem_state_init(&em_state);
    char backend[32] = "";
    long step = 0, steps = 0;
    double wtime = 0.0, wend = 0.0;
    if (with_job || with_world) {
        char *run_scene = NULL, *world_scene = NULL;
        if (with_job && mcp_job_save_state(c, args, &em_state, &run_scene, backend, sizeof backend,
                                           &step, &steps, r) != 0) {
            free(json);
            return -1;
        }
        if (with_world &&
            mcp_world_save_state(c, args, NULL, NULL, &world_scene, &wtime, &wend, r) != 0) {
            free(run_scene);
            free(json);
            hem_state_free(&em_state);
            return -1;
        }
        if (run_scene && world_scene && strcmp(run_scene, world_scene) != 0) {
            free(run_scene);
            free(world_scene);
            free(json);
            hem_state_free(&em_state);
            return mcp_fail(r, "the job and the world ran different scenes: save them apart");
        }
        free(json);
        json = run_scene ? run_scene : world_scene;
        if (run_scene) {
            free(world_scene);
        }
        if (!json) {
            hem_state_free(&em_state);
            return mcp_fail(r, "out of memory");
        }
    }
    char *settings = NULL, *layout = NULL, created[32], own[MCP_PATH_MAX];
    (void)mcp_scene_get_project(srv, id, &settings, &layout, created, own);
    const char *path = mcp_arg_str(args, "path");
    char abs[MCP_PATH_MAX] = "";
    int rc = 0;
    if (path && path[0]) {
        rc = mcp_out_path(srv, path, NULL, abs, sizeof abs, r);
    } else if (own[0] && !ends_with_ci(own, ".json")) {
        rc = mcp_path(srv, own, abs, sizeof abs, r);
    } else {
        char name[96];
        snprintf(name, sizeof name, "%s.hem", id);
        rc = mcp_out_path(srv, NULL, name, abs, sizeof abs, r);
    }
    if (rc == 0 && ends_with_ci(abs, ".json")) {
        rc = mcp_fail(r, "a project is a .hem file (scene_save writes the scene as .json)");
    }
    HemProject pr;
    hem_project_init(&pr);
    pr.scene = json;
    pr.settings = settings ? cJSON_Parse(settings) : NULL;
    pr.layout = layout ? cJSON_Parse(layout) : NULL;
    {
        const char *mm = mcp_arg_str(args, "meshes");
        pr.reference_meshes = mm && strcmp(mm, "reference") == 0;
    }
    if (mcp_arg_bool(args, "history", 0) && !with_job && !with_world) {
        /* the undo history leads to the stored scene, which is what is written */
        pr.history = mcp_scene_history_save(srv, id);
    }
    HemScene s;
    char err[1024] = "";
    cJSON *run_info = NULL;
    if (rc == 0 && hem_scene_parse_json(json, &s, err, sizeof err) == 0) {
        snprintf(pr.info.title, sizeof pr.info.title, "%s", s.name);
        if (with_job || with_world) {
            run_info = hem_project_run_info_new(&s);
        }
        hem_scene_free(&s);
    }
    snprintf(pr.info.saved_by, sizeof pr.info.saved_by, "mcp");
    if (with_job) {
        pr.info.step = step;
        pr.info.steps = steps;
    }
    if (with_world) {
        pr.info.time = wtime;
        pr.info.end_time = wend;
    }
    if (with_job || with_world) {
        const int done = (!with_job || step >= steps) &&
                         (!with_world || (wend > 0.0 && wtime >= wend * (1.0 - 1e-12)));
        pr.info.state = done ? HEM_PROJECT_DONE : HEM_PROJECT_PAUSED;
        pr.info.has_run = 1;
    }
    if (rc == 0) {
        HemFileWriter *w =
            hem_project_begin(abs, &pr, created[0] ? created : NULL, err, sizeof err);
        hem_file_writer_level(
            w, (int)hem_option_number(hem_option_set_find("op.project.save"), args, "level"));
        rc = w ? 0 : -1;
        if (rc == 0 && (with_job || with_world) && !run_info) {
            snprintf(err, sizeof err, "the run's scene does not load");
            rc = -1;
        }
        if (rc == 0 && with_job) {
            rc = hem_project_put_em(w, run_info, &em_state, backend, step, steps, err, sizeof err);
        }
        if (rc == 0 && with_job &&
            !cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(args, "recording"))) {
            /* the run's recording (run's record argument), unless recording is false */
            int wrote = 0;
            if (mcp_job_put_recording(c, args, w, &wrote, r) != 0) {
                rc = -1;
                snprintf(err, sizeof err, "%.900s", r->error);
            }
            pr.info.has_recording = wrote;
        }
        if (rc == 0 && with_world) {
            double t = 0.0, e = 0.0;
            McpResult rw = *r;
            rc = mcp_world_save_state(c, args, w, run_info, NULL, &t, &e, &rw);
            if (rc != 0) {
                snprintf(err, sizeof err, "%.900s", rw.error);
            }
        }
        if (rc == 0 && run_info) {
            rc = hem_project_put_run_info(w, run_info, err, sizeof err);
        }
        if (rc == 0) {
            rc = hem_project_finish(w, &pr.info, err, sizeof err);
        } else {
            hem_file_writer_abort(w);
        }
        if (rc != 0) {
            rc = mcp_fail(r, "%s", err[0] ? err : "not saved");
        }
    }
    cJSON_Delete(run_info);
    hem_state_free(&em_state);
    hem_project_free(&pr);
    if (rc != 0) {
        free(settings);
        free(layout);
        return -1;
    }
    HemProjectInfo info;
    if (hem_project_peek(abs, &info, err, sizeof err) == 0) {
        /* the settings and layout stay with the scene; the creation time is the file's now */
        mcp_scene_set_project(srv, id, settings, layout, info.created);
        cJSON_AddItemToObject(r->data, "project", hem_project_info_json(&info));
    }
    free(settings);
    free(layout);
    mcp_scene_saved(srv, id, abs);
    cJSON_AddStringToObject(r->data, "scene", id);
    cJSON_AddStringToObject(r->data, "file", abs);
    mcp_add_file_link(r, abs, HEM_FILE_MEDIA_TYPE, "HEM project");
    return 0;
}

/* ------------------------------------------------------------------ project_open */

int mcp_project_open_into(McpCall *c, const char *abs, const char *id, const cJSON *args,
                          McpResult *r) {
    McpServer *srv = c->srv;
    HemProject pr;
    char warning[512] = "", err[2048] = "";
    if (hem_project_load(abs, &pr, NULL, warning, sizeof warning, err, sizeof err) != 0) {
        return mcp_fail(r, "%s", err);
    }
    /* the project's mesh paths stay in its folder (or are its embedded copies) unless
     * allow_outside_meshes is given, for this open only (mesh_gate.h) */
    HemMeshGate gate;
    memset(&gate, 0, sizeof gate);
    gate.policy = mcp_arg_bool(args, "allow_outside_meshes", 0) ? HEM_MESH_ALLOW : HEM_MESH_REFUSE;
    HemScene checked;
    if (hem_scene_parse_json_in_gated(pr.scene, abs, &checked, &gate, err, sizeof err) != 0) {
        hem_project_free(&pr);
        return mcp_fail(r, "%s", err);
    }
    char *norm = hem_scene_to_json(&checked);
    hem_scene_free(&checked);
    cJSON *doc = norm ? cJSON_Parse(norm) : NULL;
    free(norm);
    if (!doc) {
        hem_project_free(&pr);
        return mcp_fail(r, "the project's scene is not valid JSON");
    }
    char resolved[64];
    cJSON *out = mcp_scene_add(srv, id, doc, abs, resolved, r);
    cJSON_Delete(doc);
    if (!out) {
        hem_project_free(&pr);
        return -1;
    }
    if (pr.history) {
        char why[256];
        if (mcp_scene_history_load(srv, resolved, pr.history, why, sizeof why) != 0) {
            snprintf(warning + strlen(warning), sizeof warning - strlen(warning), "%s%s",
                     warning[0] ? "; " : "", why);
        } else {
            cJSON_AddNumberToObject(
                r->data, "history_steps",
                cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(pr.history, "steps")));
        }
    }
    char *st = pr.settings ? cJSON_PrintUnformatted(pr.settings) : NULL;
    char *ly = pr.layout ? cJSON_PrintUnformatted(pr.layout) : NULL;
    mcp_scene_set_project(srv, resolved, st, ly, pr.info.created);
    cJSON_free(st);
    cJSON_free(ly);
    cJSON_AddStringToObject(r->data, "scene", resolved);
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(out, "name");
    if (cJSON_IsString(name)) {
        cJSON_AddStringToObject(r->data, "name", name->valuestring);
    }
    cJSON_AddStringToObject(r->data, "file", abs);
    cJSON_AddItemToObject(r->data, "project", hem_project_info_json(&pr.info));
    cJSON_AddBoolToObject(r->data, "has_settings", pr.settings != NULL);
    cJSON_AddBoolToObject(r->data, "has_layout", pr.layout != NULL);
    if (warning[0]) {
        cJSON_AddStringToObject(r->data, "warning", warning);
    }
    cJSON_Delete(out);
    hem_project_free(&pr);
    return 0;
}

static int t_project_open(McpCall *c, const cJSON *args, McpResult *r) {
    McpServer *srv = c->srv;
    if (check_args("op.project.open", args, r) != 0) {
        return -1;
    }
    const char *sid = mcp_arg_str(args, "scene");
    if (srv->has_host && sid && strcmp(sid, srv->host.id) == 0) {
        return via_app(srv, "project_open", args, r);
    }
    char abs[MCP_PATH_MAX];
    if (mcp_path(srv, mcp_arg_str(args, "path"), abs, sizeof abs, r) != 0) {
        return -1;
    }
    if (!hem_project_is_file(abs)) {
        return mcp_fail(r, "'%s' is not a HEM project (scene_open opens .json scenes)", abs);
    }
    if (mcp_project_open_into(c, abs, mcp_arg_str(args, "id"), args, r) != 0) {
        return -1;
    }
    const char *mode = mcp_arg_str(args, "mode");
    if (!mode || strcmp(mode, "resume") != 0) {
        return 0;
    }
    /* resume: the run comes back as a paused job (job_continue runs it on) and / or an open
     * world (world_run, world_step) */
    char opened[64];
    snprintf(opened, sizeof opened, "%s",
             cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(r->data, "scene")));
    char err[1024] = "";
    HemFile *f = hem_file_open(abs, err, sizeof err);
    cJSON *info = f ? hem_project_get_run_info(f, err, sizeof err) : NULL;
    int rc = 0;
    if (!info) {
        rc = mcp_fail(r, "the project holds no run to resume%s%s", err[0] ? ": " : "", err);
    }
    if (rc == 0 && cJSON_GetObjectItemCaseSensitive(info, "em")) {
        rc = mcp_job_resume(c, opened, args, f, info, r);
    }
    if (rc == 0 && cJSON_GetObjectItemCaseSensitive(info, "world")) {
        rc = mcp_world_resume(c, opened, f, info, r);
    }
    cJSON_Delete(info);
    hem_file_close(f);
    return rc;
}

/* ------------------------------------------------------------------ project_info */

static int t_project_info(McpCall *c, const cJSON *args, McpResult *r) {
    McpServer *srv = c->srv;
    char abs[MCP_PATH_MAX];
    if (mcp_path(srv, mcp_arg_str(args, "path"), abs, sizeof abs, r) != 0) {
        return -1;
    }
    char err[1024] = "";
    HemFile *f = hem_file_open(abs, err, sizeof err);
    if (!f) {
        return mcp_fail(r, "%s", err);
    }
    HemProjectInfo info;
    if (hem_project_info(f, &info, err, sizeof err) != 0) {
        hem_file_close(f);
        return mcp_fail(r, "%s", err);
    }
    cJSON_AddStringToObject(r->data, "file", abs);
    cJSON_AddNumberToObject(r->data, "bytes", (double)hem_file_size(f));
    cJSON_AddItemToObject(r->data, "project", hem_project_info_json(&info));
    cJSON *chunks = cJSON_AddArrayToObject(r->data, "chunks");
    for (int i = 0; i < hem_file_chunk_count(f); ++i) {
        const HemFileChunk *ch = hem_file_chunk(f, i);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", ch->name);
        cJSON_AddStringToObject(o, "dtype", ch->usable ? hem_file_dtype_name(ch->dtype) : "?");
        cJSON_AddNumberToObject(o, "size", (double)ch->size);
        cJSON_AddNumberToObject(o, "stored", (double)ch->stored);
        cJSON_AddBoolToObject(o, "required", ch->required != 0);
        if (ch->attrs) {
            cJSON_AddItemToObject(o, "attrs", cJSON_Duplicate(ch->attrs, 1));
        }
        cJSON_AddItemToArray(chunks, o);
    }
    if (mcp_arg_bool(args, "settings", 0)) {
        HemProject pr;
        char warning[512] = "";
        if (hem_project_read(f, &pr, warning, sizeof warning, err, sizeof err) == 0) {
            if (pr.settings) {
                cJSON_AddItemToObject(r->data, "settings", cJSON_Duplicate(pr.settings, 1));
            }
            if (pr.layout) {
                cJSON_AddItemToObject(r->data, "layout", cJSON_Duplicate(pr.layout, 1));
            }
            if (warning[0]) {
                cJSON_AddStringToObject(r->data, "warning", warning);
            }
            hem_project_free(&pr);
        }
    }
    int rc = 0;
    if (mcp_arg_bool(args, "verify", 0)) {
        const int ok = hem_file_verify(f, err, sizeof err) == 0;
        cJSON_AddBoolToObject(r->data, "verified", ok);
        if (!ok) {
            cJSON_AddStringToObject(r->data, "problem", err);
        }
    }
    hem_file_close(f);
    return rc;
}

/* ------------------------------------------------------------------ project_recording */

static int t_project_recording(McpCall *c, const cJSON *args, McpResult *r) {
    McpServer *srv = c->srv;
    char abs[MCP_PATH_MAX];
    if (mcp_path(srv, mcp_arg_str(args, "path"), abs, sizeof abs, r) != 0) {
        return -1;
    }
    char err[1024] = "";
    HemFile *f = hem_file_open(abs, err, sizeof err);
    if (!f) {
        return mcp_fail(r, "%s", err);
    }
    HemRecordingInfo ri;
    memset(&ri, 0, sizeof ri);
    const int got = hem_project_recording(f, &ri, err, sizeof err);
    if (got != 0) {
        hem_file_close(f);
        return mcp_fail(r, "%s", got == 1 ? "the project holds no recording" : err);
    }
    static const char *const axes[3] = {"x", "y", "z"};
    cJSON_AddStringToObject(r->data, "file", abs);
    cJSON_AddNumberToObject(r->data, "frames", ri.count);
    cJSON *pl = cJSON_AddObjectToObject(r->data, "plane");
    cJSON_AddStringToObject(pl, "axis", axes[ri.axis]);
    cJSON_AddNumberToObject(pl, "index", ri.index);
    cJSON_AddNumberToObject(pl, "width", ri.width);
    cJSON_AddNumberToObject(pl, "height", ri.height);
    cJSON_AddNumberToObject(r->data, "dt_s", ri.dt);
    cJSON_AddNumberToObject(r->data, "error_bound_e", ri.bound_e);
    cJSON_AddNumberToObject(r->data, "error_bound_h", ri.bound_h);
    {
        cJSON *steps = cJSON_AddArrayToObject(r->data, "steps");
        for (int i = 0; steps && i < ri.count; ++i) {
            cJSON_AddItemToArray(steps, cJSON_CreateNumber(ri.steps[i]));
        }
    }
    int rc = 0;
    double fi = -1.0, st = -1.0;
    if (mcp_arg_num(args, "frame", &fi, r) < 0 || mcp_arg_num(args, "step", &st, r) < 0) {
        rc = -1;
    }
    int frame = -1;
    if (rc == 0 && st >= 0.0) {
        frame = hem_recording_frame_at(&ri, st > 4e9 ? 4000000000u : (uint32_t)st);
    } else if (rc == 0 && fi >= 0.0) {
        frame = mcp_clamp_int(fi, 0, ri.count - 1);
    }
    const char *cname = mcp_arg_str(args, "component");
    const int comp = hem_recording_component_from_name(cname ? cname : "E");
    if (rc == 0 && frame >= 0 && comp < 0) {
        rc = mcp_fail(r, "component is Ex, Ey, Ez, Hx, Hy, Hz, E or H");
    }
    if (rc == 0 && frame >= 0) {
        const size_t plane = (size_t)ri.width * ri.height;
        float *e = (float *)malloc(3 * plane * sizeof(float));
        float *h = (float *)malloc(3 * plane * sizeof(float));
        float *v = (float *)malloc(plane * sizeof(float));
        if (!e || !h || !v || hem_project_read_frame(f, &ri, frame, e, h, err, sizeof err) != 0) {
            rc = mcp_fail(r, "%s", err[0] ? err : "out of memory");
        } else {
            hem_recording_component(e, h, plane, comp, v);
            const double bound = comp == 6 || comp < 3 ? ri.bound_e : ri.bound_h;
            cJSON *fo = cJSON_AddObjectToObject(r->data, "frame");
            cJSON_AddNumberToObject(fo, "index", frame);
            cJSON_AddNumberToObject(fo, "step", ri.steps[frame]);
            cJSON_AddNumberToObject(fo, "time_s", ri.steps[frame] * ri.dt);
            cJSON_AddStringToObject(fo, "component", cname ? cname : "E");
            cJSON_AddStringToObject(fo, "unit", comp == 6 || comp < 3 ? "V/m" : "A/m");
            cJSON_AddNumberToObject(fo, "error_bound", bound);
            float lo = v[0], hi = v[0];
            for (size_t k = 1; k < plane; ++k) {
                lo = v[k] < lo ? v[k] : lo;
                hi = v[k] > hi ? v[k] : hi;
            }
            cJSON_AddNumberToObject(fo, "min", lo);
            cJSON_AddNumberToObject(fo, "max", hi);
            if (mcp_arg_bool(args, "values", 0)) {
                mcp_add_series(fo, "values", v, plane, 1, 0);
            }
            if (mcp_arg_bool(args, "picture", 1)) {
                HemSliceStyle sty;
                memset(&sty, 0, sizeof sty);
                sty.cmap = HEM_IMAGE_CMAP_AUTO;
                sty.is_signed = comp < 6;
                sty.scale = 1;
                uint8_t *rgba = NULL;
                size_t png_size = 0;
                if (hem_slice_to_rgba(v, (int)ri.width, (int)ri.height, &sty, &rgba) >= 0.0f) {
                    uint8_t *png =
                        hem_encode_png_rgba8(ri.width, ri.height, rgba, ri.width * 4u, &png_size);
                    if (png) {
                        mcp_add_png(r, png, png_size);
                    }
                    free(png);
                }
                free(rgba);
            }
        }
        free(e);
        free(h);
        free(v);
    }
    if (rc == 0 && mcp_arg_bool(args, "probes", 0) && ri.nprobe && ri.probe_steps) {
        float *p = (float *)malloc((size_t)ri.nprobe * ri.probe_steps * sizeof(float));
        if (p && hem_project_read_rec_probes(f, &ri, p, err, sizeof err) == 0) {
            cJSON *arr = cJSON_AddArrayToObject(r->data, "probes");
            for (uint32_t k = 0; k < ri.nprobe; ++k) {
                cJSON *o = cJSON_CreateObject();
                cJSON_AddNumberToObject(o, "index", k);
                mcp_add_series(o, "values", p + k, ri.probe_steps, ri.nprobe, 2000);
                cJSON_AddItemToArray(arr, o);
            }
        }
        free(p);
    }
    hem_recording_info_free(&ri);
    hem_file_close(f);
    return rc;
}

/* ------------------------------------------------------------------ project_recovery */

static int t_project_recovery(McpCall *c, const cJSON *args, McpResult *r) {
    return via_app(c->srv, "recovery", args, r);
}

static int t_project_recent(McpCall *c, const cJSON *args, McpResult *r) {
    return via_app(c->srv, "recent", args, r);
}

static int t_project_autosave(McpCall *c, const cJSON *args, McpResult *r) {
    return via_app(c->srv, "autosave", args, r);
}

/* ------------------------------------------------------------------ the tools */

const McpTool mcp_tools_project[] = {
    {"project_save", "Save project",
     "Save a scene as a HEM project (.hem): the scene with its materials, and, for a project "
     "opened from a file or the app's own, its view settings and workspace layout; with job "
     "and / or world, the run's state too, so project_open with mode resume continues it bit "
     "for bit. Written safely: the old file is replaced only once the new one has been "
     "checked. Without path: the project's own file, else <scene id>.hem in the output "
     "folder. On the app's scene (scene 'app') this is the app's File > Save (as), its run "
     "kept unless run is false.",
     "@op.project.save|{'scene':{'type':'string','description':'Scene id (default: the most "
     "recent; app: the scene open in the app)'},'job':{'type':'integer','description':'Keep the "
     "state of this "
     "run job (paused, done or cancelled), so it resumes bit for bit; the scene saved is then "
     "the one the job ran'},'world':{'type':'integer','description':'Keep the state of "
     "this open world (every module), likewise'}}",
     MCP_FILES, t_project_save},
    {"project_open", "Open project",
     "Open a HEM project (.hem) as a new scene, with its settings and layout kept for the next "
     "project_save. mode resume also brings its run back where it stopped: a paused job "
     "(job_continue runs it on, bit for bit as if it had never stopped) and / or an open "
     "world (world_run). With scene 'app', the app opens it as File > Open does, its run "
     "paused where it stopped, or running on with resume (refused while the app has unsaved "
     "changes unless discard_unsaved is true).",
     "@op.project.open|{'scene':{'type':'string','description':'app: open it in the app'},"
     "'id':{'type':'string','description':'Id for the new scene'},'discard_unsaved':{'type':"
     "'boolean','description':'App only: open even though the app has unsaved changes'}}",
     MCP_FILES, t_project_open},
    {"project_recording", "Project recording",
     "Replay a project's recording without running it again: the recorded plane, the solver "
     "step of every frame, and the error bounds it was kept within (0: exact). With frame (an "
     "index) or step (the frame at or before that solver step), that frame's component (Ex, "
     "Ey, Ez, Hx, Hy, Hz, E or H; default E) as a picture and its range, values true adds the "
     "numbers; probes true adds every probe's series (thinned to 2000 points).",
     "{'type':'object','properties':{'path':{'type':'string'},'frame':{'type':'integer',"
     "'minimum':0},'step':{'type':'integer','minimum':0},'component':{'type':'string','enum':"
     "['Ex','Ey','Ez','Hx','Hy','Hz','E','H']},'values':{'type':'boolean'},'picture':{'type':"
     "'boolean'},'probes':{'type':'boolean'}},'required':['path']}",
     MCP_FILES | MCP_READ_ONLY | MCP_IDEMPOTENT, t_project_recording},
    {"project_recovery", "Recover unsaved work",
     "Crash recovery in the app (app link only): op list shows the autosaved projects a "
     "session that did not close left (title, state, when), recover opens the one the app "
     "offered at start (or the one at path) as unsaved work that belongs to its own file, "
     "discard removes it. Recover is refused while the app has unsaved changes unless "
     "discard_unsaved is true.",
     "{'type':'object','properties':{'op':{'type':'string','enum':['list','recover','discard']},"
     "'path':{'type':'string'},'discard_unsaved':{'type':'boolean'}}}",
     MCP_HOST_ONLY | MCP_FILES | MCP_DESTRUCTIVE, t_project_recovery},
    {"project_recent", "Recent projects",
     "The app's recent projects and scenes, as its welcome screen lists them (app link only): "
     "each path, whether it still exists, and for a project its title, run state (new, "
     "running, paused, done, failed), progress, whether its run and recording are kept, and "
     "the actions it offers (resume, replay, open: project_open with that mode and scene "
     "app).",
     "{'type':'object','properties':{}}", MCP_HOST_ONLY | MCP_READ_ONLY | MCP_IDEMPOTENT,
     t_project_recent},
    {"project_autosave", "Autosave",
     "Autosave in the app (app link only; Settings > Projects): minutes between autosaves "
     "(0: off), now true to autosave at once. Autosaves go to the app's recovery folder, apart "
     "from the user's files, and are offered back after a crash.",
     "{'type':'object','properties':{'minutes':{'type':'integer','minimum':0,'maximum':60},"
     "'now':{'type':'boolean'}}}",
     MCP_HOST_ONLY | MCP_FILES, t_project_autosave},
    {"project_info", "Project information",
     "What a HEM project file holds without opening it: its title, run state (new, running, "
     "paused, done, failed), how far the run got, the HEM that wrote it, and every chunk with "
     "its size. settings true adds its settings and layout; verify true reads and checks every "
     "chunk's digest.",
     "{'type':'object','properties':{'path':{'type':'string'},'settings':{'type':'boolean'},"
     "'verify':{'type':'boolean'}},'required':['path']}",
     MCP_FILES | MCP_READ_ONLY | MCP_IDEMPOTENT, t_project_info},
};

const int mcp_tools_project_count = (int)(sizeof mcp_tools_project / sizeof mcp_tools_project[0]);
