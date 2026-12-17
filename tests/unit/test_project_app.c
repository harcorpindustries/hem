/*
 * The app's project settings and layout (src/app/project_state.c) against their option sets
 * (project.settings, project.layout and the sets nested in them): every key of every set is
 * written by the app, what it writes passes the sets, and taking it back gives the same state
 * key for key. This is the parity check of the project settings: the app, the project file and
 * MCP (options_schema, project_info) describe them with the same sets.
 *
 * usage: test_project_app
 */
#include "hem_test.h"

#include "app/project_state.h"
#include "project/project.h"
#include "schema/options.h"

#include <cJSON.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* every key of `set` (and of the sets nested in it) is in `obj` */
static int covers(const HemOptionSet *set, const cJSON *obj, const char *where) {
    int ok = 1;
    for (int k = 0; k < set->count; ++k) {
        const HemOption *o = &set->options[k];
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, o->key);
        if (!v) {
            fprintf(stderr, "  %s: the app does not write '%s'\n", where, o->key);
            ok = 0;
            continue;
        }
        if (o->type == HEM_OPT_OBJECT) {
            char w2[128];
            snprintf(w2, sizeof w2, "%s.%s", where, o->key);
            ok &= covers(hem_option_subset(o), v, w2);
        } else if (o->type == HEM_OPT_ARRAY && o->ref && cJSON_GetArraySize(v) > 0) {
            ok &= covers(hem_option_set_find(o->ref), cJSON_GetArrayItem(v, 0), o->key);
        }
    }
    return ok;
}

static App *new_app(void) {
    App *app = (App *)calloc(1, sizeof(App));
    if (app) {
        app->w = &app->main_w;
        app->main_w.layout = &app->prefs.layout;
    }
    return app;
}

static void set_state(App *a) {
    HemWindow *w = &a->main_w;
    w->view_mode = 3;
    w->view.axis = 0;
    w->view.index = 7;
    w->view.component = 4;
    w->view.colormap = 4;
    w->view.auto_range = 0;
    w->view.range = 0.25f;
    w->view.log_scale = 1;
    w->view.log_db = 50.0f;
    w->view.show_materials = 1;
    w->view.show_pml = 0;
    w->view.effects = 1;
    w->view.smooth = 1;
    w->zoom = 2.5f;
    w->pan_x = 0.125f;
    w->pan_y = -0.25f;
    w->v3d.target[0] = 0.01;
    w->v3d.target[1] = 0.02;
    w->v3d.target[2] = 0.03;
    w->v3d.yaw = 0.5;
    w->v3d.pitch = 0.25;
    w->v3d.dist = 0.2;
    a->prefs.volume.mode = 2;
    a->prefs.volume.threshold = 0.25f;
    a->prefs.volume.opacity = 0.5f;
    a->prefs.volume.iso_db = 6.0f;
    a->prefs.volume.iso2_db = 12.0f;
    a->prefs.volume.two_levels = 1;
    a->prefs.volume.quality = 2;
    a->sim.auto_speed = 0;
    a->sim.steps_per_frame = 9;
    a->show_particles = 1;
    a->particle_color = 1;
    a->particle_slab = 3;
    snprintf(a->fv.quantity, sizeof a->fv.quantity, "vorticity");
    a->fv.axis = 1;
    a->fv.position = 0.015;
    a->fv.arrows = 1;
    a->fv.range[0] = -1.0;
    a->fv.range[1] = 2.0;
    a->sv.probe = 1;
    a->sv.show = 2;
    a->sv.log_time = 1;
    a->sel_kind = 2;
    a->sel_index = 1;
    a->prefs.n_hidden = 2;
    snprintf(a->prefs.hidden[0], HEM_HIDDEN_NAME, "plate");
    snprintf(a->prefs.hidden[1], HEM_HIDDEN_NAME, "horn-2");
    HemLayout *l = &a->prefs.layout;
    l->left_w = 300.0f;
    l->right_w = 280.0f;
    l->log_h = 140.0f;
    l->split_left = 0.5f;
    l->split_right = 0.75f;
    l->left = HEM_PANEL_OPEN;
    l->right = HEM_PANEL_COLLAPSED;
    l->log = HEM_PANEL_HIDDEN;
}

static void test_settings(void) {
    App *a = new_app(), *b = new_app();
    CHECK(a && b);
    if (!a || !b) {
        free(a);
        free(b);
        return;
    }
    set_state(a);
    cJSON *s = hem_app_settings_capture(a);
    char err[256] = "";
    CHECK(hem_project_check_settings(s, err, sizeof err) == 0);
    if (err[0]) {
        fprintf(stderr, "  %s\n", err);
    }
    CHECK(covers(hem_option_set_find("project.settings"), s, "settings"));
    hem_app_settings_apply(b, s);
    cJSON *s2 = hem_app_settings_capture(b);
    CHECK(cJSON_Compare(s, s2, 1));
    CHECK(b->main_w.view_mode == 3 && b->main_w.view.component == 4 && b->sim.steps_per_frame == 9);
    CHECK(b->prefs.n_hidden == 2 && strcmp(b->prefs.hidden[1], "horn-2") == 0);
    CHECK(b->fv.axis == 1 && b->fv.position == 0.015 && b->fv.range[1] == 2.0);
    cJSON_Delete(s2);
    /* keys left out keep what the app has; "auto" axis and a missing position are the
     * defaults */
    cJSON *partial = cJSON_Parse("{\"flow\":{\"axis\":\"auto\"}}");
    hem_app_settings_apply(b, partial);
    CHECK(b->fv.axis == -1 && isnan(b->fv.position) && b->main_w.view_mode == 3);
    cJSON_Delete(partial);
    cJSON_Delete(s);
    free(a);
    free(b);
}

static void test_layout(void) {
    App *a = new_app(), *b = new_app();
    CHECK(a && b);
    if (!a || !b) {
        free(a);
        free(b);
        return;
    }
    set_state(a);
    const int wins[2][6] = {{0, 3, 100, 120, 800, 600}, {3, 0, 40, 60, 900, 300}};
    cJSON *l = hem_app_layout_capture(a, wins, 2);
    char err[256] = "";
    CHECK(hem_project_check_layout(l, err, sizeof err) == 0);
    CHECK(covers(hem_option_set_find("project.layout"), l, "layout"));
    int back[6][6];
    CHECK(hem_app_layout_apply(b, l, back, 6) == 2);
    CHECK(memcmp(back[0], wins[0], sizeof wins[0]) == 0 &&
          memcmp(back[1], wins[1], sizeof wins[1]) == 0);
    cJSON *l2 = hem_app_layout_capture(b, (const int(*)[6])back, 2);
    CHECK(cJSON_Compare(l, l2, 1));
    cJSON_Delete(l2);
    cJSON_Delete(l);
    free(a);
    free(b);
}

static void test_views(void) {
    for (int m = 0; m < 7; ++m) {
        CHECK(hem_app_view_from_name(hem_app_view_name(m)) == m);
    }
    CHECK(hem_app_view_from_name("cinema") == -1);
    /* the names are the choices of the settings' view option */
    const HemOption *o = hem_option_find(hem_option_set_find("project.settings"), "view");
    CHECK(o && hem_option_choice_count(o) == 7);
    for (int m = 0; o && m < 7; ++m) {
        char buf[32];
        CHECK(strcmp(hem_option_choice(o, m, buf, sizeof buf), hem_app_view_name(m)) == 0);
    }
}

int main(void) {
    RUN_TEST(test_settings);
    RUN_TEST(test_layout);
    RUN_TEST(test_views);
    return TEST_EXIT();
}
