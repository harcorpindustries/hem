/*
 * The app's project settings and layout (project_state.h).
 */
#include "app/project_state.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const char *const k_views[] = {"field",   "far_field", "sparams", "3d",
                                      "photons", "sound",     "flow"};
#define N_VIEWS 7
static const char *const k_axes[] = {"x", "y", "z"};
static const char *const k_comps[] = {"Ex", "Ey", "Ez", "Hx", "Hy", "Hz", "E", "H"};
static const char *const k_cmaps[] = {"auto", "night", "diverging", "viridis", "cividis"};
static const char *const k_volume[] = {"off", "cloud", "iso", "both"};
static const char *const k_quality[] = {"low", "medium", "high"};
static const char *const k_pcolor[] = {"energy", "species",  "id",       "plastic_strain",
                                       "stress", "pressure", "rotation", "contacts"};
static const char *const k_show[] = {"both", "signal", "spectrum"};
static const char *const k_panels[] = {"open", "collapsed", "hidden"};
static const char *const k_wins[] = {"view", "scene", "simulation", "log"};

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

const char *hem_app_view_name(int mode) {
    return mode >= 0 && mode < N_VIEWS ? k_views[mode] : k_views[0];
}

static int index_of(const char *s, const char *const *names, int n) {
    for (int i = 0; s && i < n; ++i) {
        if (strcmp(s, names[i]) == 0) {
            return i;
        }
    }
    return -1;
}

int hem_app_view_from_name(const char *name) {
    return index_of(name, k_views, N_VIEWS);
}

static const char *pick(const char *const *names, int n, int i) {
    return names[i >= 0 && i < n ? i : 0];
}

/* ------------------------------------------------------------------ reading values back */

static const cJSON *item(const cJSON *o, const char *k) {
    return o ? cJSON_GetObjectItemCaseSensitive(o, k) : NULL;
}

static void get_bool(const cJSON *o, const char *k, int *out) {
    const cJSON *v = item(o, k);
    if (cJSON_IsBool(v)) {
        *out = cJSON_IsTrue(v);
    }
}

static void get_int(const cJSON *o, const char *k, int *out) {
    const cJSON *v = item(o, k);
    if (cJSON_IsNumber(v) && isfinite(v->valuedouble) && fabs(v->valuedouble) < 2e9) {
        *out = (int)v->valuedouble;
    }
}

static void get_double(const cJSON *o, const char *k, double *out) {
    const cJSON *v = item(o, k);
    if (cJSON_IsNumber(v) && isfinite(v->valuedouble)) {
        *out = v->valuedouble;
    }
}

static void get_float(const cJSON *o, const char *k, float *out) {
    double d = *out;
    get_double(o, k, &d);
    if (fabs(d) < 3e38) {
        *out = (float)d;
    }
}

static void get_enum(const cJSON *o, const char *k, const char *const *names, int n, int *out) {
    const int i = index_of(cJSON_GetStringValue(item(o, k)), names, n);
    if (i >= 0) {
        *out = i;
    }
}

/* ------------------------------------------------------------------ settings */

cJSON *hem_app_settings_capture(const App *app) {
    const HemWindow *w = &app->main_w;
    cJSON *s = cJSON_CreateObject();
    if (!s) {
        return NULL;
    }
    cJSON_AddStringToObject(s, "view", hem_app_view_name(w->view_mode));
    cJSON *sl = cJSON_AddObjectToObject(s, "slice");
    cJSON_AddStringToObject(sl, "axis", pick(k_axes, 3, w->view.axis));
    cJSON_AddNumberToObject(sl, "index", w->view.index < 0 ? 0 : w->view.index);
    cJSON_AddStringToObject(sl, "component", pick(k_comps, COUNT(k_comps), w->view.component));
    cJSON_AddStringToObject(sl, "colormap", pick(k_cmaps, COUNT(k_cmaps), w->view.colormap));
    cJSON_AddBoolToObject(sl, "auto_range", w->view.auto_range != 0);
    cJSON_AddNumberToObject(sl, "range", w->view.range > 0.0f ? (double)w->view.range : 1.0);
    cJSON_AddBoolToObject(sl, "log_scale", w->view.log_scale != 0);
    cJSON_AddNumberToObject(sl, "log_db", w->view.log_db >= 1.0f ? (double)w->view.log_db : 60.0);
    cJSON_AddBoolToObject(sl, "materials", w->view.show_materials != 0);
    cJSON_AddBoolToObject(sl, "pml", w->view.show_pml != 0);
    cJSON_AddBoolToObject(sl, "effects", w->view.effects != 0);
    cJSON_AddBoolToObject(sl, "smooth", w->view.smooth != 0);
    cJSON_AddNumberToObject(sl, "zoom", w->zoom > 1e-3f ? (double)w->zoom : 1.0);
    cJSON_AddNumberToObject(sl, "pan_x", (double)w->pan_x);
    cJSON_AddNumberToObject(sl, "pan_y", (double)w->pan_y);
    cJSON *cam = cJSON_AddObjectToObject(s, "camera");
    cJSON_AddItemToObject(cam, "target", cJSON_CreateDoubleArray(w->v3d.target, 3));
    cJSON_AddNumberToObject(cam, "yaw", w->v3d.yaw);
    cJSON_AddNumberToObject(cam, "pitch", w->v3d.pitch);
    cJSON_AddNumberToObject(cam, "distance", w->v3d.dist > 0.0 ? w->v3d.dist : 1.0);
    cJSON_AddStringToObject(cam, "projection", w->v3d.ortho ? "orthographic" : "perspective");
    const HemVolumeSettings *vs = &app->prefs.volume;
    cJSON *vo = cJSON_AddObjectToObject(s, "volume");
    cJSON_AddStringToObject(vo, "mode", pick(k_volume, COUNT(k_volume), vs->mode));
    cJSON_AddNumberToObject(vo, "threshold", (double)vs->threshold);
    cJSON_AddNumberToObject(vo, "opacity", (double)vs->opacity);
    cJSON_AddNumberToObject(vo, "iso_level_db", (double)vs->iso_db);
    cJSON_AddNumberToObject(vo, "iso_level2_db", vs->two_levels ? (double)vs->iso2_db : 0.0);
    cJSON_AddStringToObject(vo, "quality", pick(k_quality, COUNT(k_quality), vs->quality));
    cJSON *run = cJSON_AddObjectToObject(s, "run");
    cJSON_AddBoolToObject(run, "auto_speed", app->sim.auto_speed != 0);
    cJSON_AddNumberToObject(run, "steps_per_frame",
                            app->sim.steps_per_frame > 0 ? app->sim.steps_per_frame : 1);
    cJSON *pa = cJSON_AddObjectToObject(s, "particles");
    cJSON_AddBoolToObject(pa, "show", app->show_particles != 0);
    cJSON_AddStringToObject(pa, "color", pick(k_pcolor, COUNT(k_pcolor), app->particle_color));
    cJSON_AddNumberToObject(pa, "slab", app->particle_slab > 0 ? app->particle_slab : 0);
    cJSON_AddNumberToObject(pa, "frame", app->particle_frame >= 0 ? app->particle_frame : -1);
    cJSON *fl = cJSON_AddObjectToObject(s, "flow");
    cJSON_AddStringToObject(fl, "quantity", app->fv.quantity);
    cJSON_AddStringToObject(fl, "axis",
                            app->fv.axis >= 0 && app->fv.axis < 3 ? k_axes[app->fv.axis] : "auto");
    if (isfinite(app->fv.position)) {
        cJSON_AddNumberToObject(fl, "position", app->fv.position);
    }
    cJSON_AddBoolToObject(fl, "arrows", app->fv.arrows != 0);
    cJSON_AddItemToObject(fl, "range", cJSON_CreateDoubleArray(app->fv.range, 2));
    cJSON *so = cJSON_AddObjectToObject(s, "sound");
    cJSON_AddNumberToObject(so, "probe", app->sv.probe > 0 ? app->sv.probe : 0);
    cJSON_AddStringToObject(so, "show", pick(k_show, COUNT(k_show), app->sv.show));
    cJSON_AddBoolToObject(so, "log_time", app->sv.log_time != 0);
    cJSON *sel = cJSON_AddObjectToObject(s, "selection");
    cJSON_AddNumberToObject(sel, "kind", app->sel_kind > 0 ? app->sel_kind : 0);
    cJSON_AddNumberToObject(sel, "index", app->sel_index > 0 ? app->sel_index : 0);
    cJSON *hid = cJSON_AddArrayToObject(s, "hidden_objects");
    for (int i = 0; i < app->prefs.n_hidden && i < HEM_HIDDEN_MAX; ++i) {
        cJSON_AddItemToArray(hid, cJSON_CreateString(app->prefs.hidden[i]));
    }
    return s;
}

void hem_app_settings_apply(App *app, const cJSON *s) {
    HemWindow *w = &app->main_w;
    int v = w->view_mode;
    get_enum(s, "view", k_views, N_VIEWS, &v);
    w->view_mode = v;
    const cJSON *sl = item(s, "slice");
    if (sl) {
        HemSliceSettings *vs = &w->view;
        get_enum(sl, "axis", k_axes, 3, &vs->axis);
        get_int(sl, "index", &vs->index);
        get_enum(sl, "component", k_comps, COUNT(k_comps), &vs->component);
        get_enum(sl, "colormap", k_cmaps, COUNT(k_cmaps), &vs->colormap);
        get_bool(sl, "auto_range", &vs->auto_range);
        get_float(sl, "range", &vs->range);
        get_bool(sl, "log_scale", &vs->log_scale);
        get_float(sl, "log_db", &vs->log_db);
        get_bool(sl, "materials", &vs->show_materials);
        get_bool(sl, "pml", &vs->show_pml);
        get_bool(sl, "effects", &vs->effects);
        get_bool(sl, "smooth", &vs->smooth);
        get_float(sl, "zoom", &w->zoom);
        get_float(sl, "pan_x", &w->pan_x);
        get_float(sl, "pan_y", &w->pan_y);
        if (app->sim.has_setup) {
            const uint32_t n[3] = {app->sim.setup.nx, app->sim.setup.ny, app->sim.setup.nz};
            const int a = vs->axis >= 0 && vs->axis < 3 ? vs->axis : 2;
            if (vs->index >= (int)n[a]) {
                vs->index = n[a] > 0 ? (int)n[a] - 1 : 0;
            }
        }
    }
    const cJSON *cam = item(s, "camera");
    if (cam) {
        const cJSON *t = item(cam, "target");
        for (int a = 0; a < 3 && cJSON_IsArray(t); ++a) {
            const cJSON *x = cJSON_GetArrayItem(t, a);
            if (cJSON_IsNumber(x) && isfinite(x->valuedouble)) {
                w->v3d.target[a] = x->valuedouble;
            }
        }
        get_double(cam, "yaw", &w->v3d.yaw);
        get_double(cam, "pitch", &w->v3d.pitch);
        get_double(cam, "distance", &w->v3d.dist);
        const char *pj = cJSON_GetStringValue(item(cam, "projection"));
        if (pj) { /* older projects have none: perspective */
            w->v3d.ortho = strcmp(pj, "orthographic") == 0;
        }
        w->v3d.pitch = fmax(-0.5 * HEM_CAM3D_PI, fmin(0.5 * HEM_CAM3D_PI, w->v3d.pitch));
        w->v3d.anim = 0;
        /* the camera is the project's: the view keeps it instead of framing the domain anew */
        if (app->sim.has_scene) {
            w->v3d.framed = 1;
            memcpy(w->v3d.framed_box, app->sim.scene.domain_min, sizeof app->sim.scene.domain_min);
            memcpy(w->v3d.framed_box + 3, app->sim.scene.domain_max,
                   sizeof app->sim.scene.domain_max);
        }
    }
    const cJSON *vo = item(s, "volume");
    if (vo) {
        HemVolumeSettings *vs = &app->prefs.volume;
        get_enum(vo, "mode", k_volume, COUNT(k_volume), &vs->mode);
        get_float(vo, "threshold", &vs->threshold);
        get_float(vo, "opacity", &vs->opacity);
        get_float(vo, "iso_level_db", &vs->iso_db);
        float iso2 = vs->two_levels ? vs->iso2_db : 0.0f;
        get_float(vo, "iso_level2_db", &iso2);
        vs->two_levels = iso2 > 0.0f;
        if (vs->two_levels) {
            vs->iso2_db = iso2;
        }
        get_enum(vo, "quality", k_quality, COUNT(k_quality), &vs->quality);
    }
    const cJSON *run = item(s, "run");
    get_bool(run, "auto_speed", &app->sim.auto_speed);
    get_int(run, "steps_per_frame", &app->sim.steps_per_frame);
    if (app->sim.steps_per_frame < 1) {
        app->sim.steps_per_frame = 1;
    }
    const cJSON *pa = item(s, "particles");
    get_bool(pa, "show", &app->show_particles);
    get_enum(pa, "color", k_pcolor, COUNT(k_pcolor), &app->particle_color);
    get_int(pa, "slab", &app->particle_slab);
    get_int(pa, "frame", &app->particle_frame);
    if (app->particle_frame < -1) {
        app->particle_frame = -1;
    }
    const cJSON *fl = item(s, "flow");
    if (fl) {
        const char *q = cJSON_GetStringValue(item(fl, "quantity"));
        if (q) {
            snprintf(app->fv.quantity, sizeof app->fv.quantity, "%s", q);
        }
        const char *ax = cJSON_GetStringValue(item(fl, "axis"));
        if (ax) {
            app->fv.axis = index_of(ax, k_axes, 3); /* "auto": -1 */
        }
        app->fv.position = NAN; /* absent: the middle */
        get_double(fl, "position", &app->fv.position);
        get_bool(fl, "arrows", &app->fv.arrows);
        const cJSON *rg = item(fl, "range");
        const cJSON *lo = cJSON_GetArrayItem(rg, 0), *hi = cJSON_GetArrayItem(rg, 1);
        if (cJSON_GetArraySize(rg) == 2 && cJSON_IsNumber(lo) && cJSON_IsNumber(hi) &&
            isfinite(lo->valuedouble) && isfinite(hi->valuedouble)) {
            app->fv.range[0] = lo->valuedouble;
            app->fv.range[1] = hi->valuedouble;
        }
    }
    const cJSON *so = item(s, "sound");
    get_int(so, "probe", &app->sv.probe);
    get_enum(so, "show", k_show, COUNT(k_show), &app->sv.show);
    get_bool(so, "log_time", &app->sv.log_time);
    const cJSON *sel = item(s, "selection");
    get_int(sel, "kind", &app->sel_kind);
    get_int(sel, "index", &app->sel_index);
    const cJSON *hid = item(s, "hidden_objects");
    if (cJSON_IsArray(hid)) {
        app->prefs.n_hidden = 0;
        for (const cJSON *it = hid->child; it && app->prefs.n_hidden < HEM_HIDDEN_MAX;
             it = it->next) {
            if (cJSON_IsString(it)) {
                snprintf(app->prefs.hidden[app->prefs.n_hidden++], HEM_HIDDEN_NAME, "%s",
                         it->valuestring);
            }
        }
    }
}

/* ------------------------------------------------------------------ layout */

cJSON *hem_app_layout_capture(const App *app, const int (*wins)[6], int n) {
    const HemLayout *l = app->focus ? &app->focus_saved : &app->prefs.layout;
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return NULL;
    }
    cJSON_AddNumberToObject(o, "left_width", l->left_w > 0.0f ? (double)l->left_w : 0.0);
    cJSON_AddNumberToObject(o, "right_width", l->right_w > 0.0f ? (double)l->right_w : 0.0);
    cJSON_AddNumberToObject(o, "log_height", l->log_h > 0.0f ? (double)l->log_h : 0.0);
    cJSON_AddNumberToObject(o, "split_left",
                            l->split_left > 0.0f && l->split_left <= 1.0f ? l->split_left : 0.0);
    cJSON_AddNumberToObject(o, "split_right",
                            l->split_right > 0.0f && l->split_right <= 1.0f ? (double)l->split_right
                                                                            : 0.0);
    cJSON_AddStringToObject(o, "left", pick(k_panels, 3, l->left));
    cJSON_AddStringToObject(o, "right", pick(k_panels, 3, l->right));
    cJSON_AddStringToObject(o, "log", pick(k_panels, 3, l->log));
    cJSON_AddBoolToObject(o, "focus", app->focus != 0);
    cJSON *arr = cJSON_AddArrayToObject(o, "windows");
    for (int i = 0; i < n && i < HEM_PREFS_WINS; ++i) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "kind", pick(k_wins, COUNT(k_wins), wins[i][0]));
        cJSON_AddStringToObject(e, "mode", hem_app_view_name(wins[i][1]));
        cJSON_AddNumberToObject(e, "x", wins[i][2]);
        cJSON_AddNumberToObject(e, "y", wins[i][3]);
        cJSON_AddNumberToObject(e, "width", wins[i][4] > 0 ? wins[i][4] : 0);
        cJSON_AddNumberToObject(e, "height", wins[i][5] > 0 ? wins[i][5] : 0);
        cJSON_AddItemToArray(arr, e);
    }
    return o;
}

int hem_app_layout_apply(App *app, const cJSON *o, int (*wins)[6], int max) {
    HemLayout *l = &app->prefs.layout;
    get_float(o, "left_width", &l->left_w);
    get_float(o, "right_width", &l->right_w);
    get_float(o, "log_height", &l->log_h);
    get_float(o, "split_left", &l->split_left);
    get_float(o, "split_right", &l->split_right);
    get_enum(o, "left", k_panels, 3, &l->left);
    get_enum(o, "right", k_panels, 3, &l->right);
    get_enum(o, "log", k_panels, 3, &l->log);
    int n = 0;
    const cJSON *arr = item(o, "windows");
    for (const cJSON *e = arr ? arr->child : NULL; e && n < max; e = e->next) {
        int kind = -1, mode = 0;
        get_enum(e, "kind", k_wins, COUNT(k_wins), &kind);
        if (kind < 0) {
            continue;
        }
        get_enum(e, "mode", k_views, N_VIEWS, &mode);
        wins[n][0] = kind;
        wins[n][1] = mode;
        wins[n][2] = wins[n][3] = wins[n][4] = wins[n][5] = 0;
        get_int(e, "x", &wins[n][2]);
        get_int(e, "y", &wins[n][3]);
        get_int(e, "width", &wins[n][4]);
        get_int(e, "height", &wins[n][5]);
        ++n;
    }
    return n;
}
