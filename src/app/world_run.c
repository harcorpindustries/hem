/*
 * The scene's world run inside the app (world_run.h).
 */
#include "app/world_run.h"

#include "hem/hem.h"
#include "world/modules.h"

#include <stdio.h>
#include <string.h>

void hem_world_run_init(HemWorldRun *r) {
    memset(r, 0, sizeof *r);
    r->budget = 0.012;
}

void hem_world_run_free(HemWorldRun *r) {
    hem_world_destroy(r->w);
    r->w = NULL;
    r->state = HEM_WR_NONE;
    ++r->serial;
}

void hem_world_run_build(HemWorldRun *r, const HemScene *scene) {
    hem_world_run_free(r);
    r->error[0] = '\0';
    const HemWorldScene *ws = scene ? scene->world : NULL;
    int modules = 0;
    for (int i = 0; ws && i < ws->n_physics; ++i) {
        const HemModuleKind *k = hem_module_kind_find(ws->physics[i].kind);
        modules += k && k->cls ? 1 : 0;
    }
    if (modules == 0) {
        return;
    }
    r->w = hem_world_from_scene(scene, r->error, sizeof r->error);
    if (!r->w) {
        r->state = HEM_WR_ERROR;
        return;
    }
    r->window = ws->window > 0.0 ? ws->window : 1e-3;
    r->end_time = ws->end_time;
    r->state = HEM_WR_READY;
}

void hem_world_run_toggle(HemWorldRun *r) {
    if (r->state == HEM_WR_RUNNING) {
        r->state = HEM_WR_PAUSED;
    } else if (r->state == HEM_WR_READY || r->state == HEM_WR_PAUSED) {
        r->state = HEM_WR_RUNNING;
    }
}

void hem_world_run_frame(HemWorldRun *r) {
    if (r->state != HEM_WR_RUNNING || !r->w) {
        return;
    }
    const double t0 = hem_clock_seconds(), s0 = hem_world_time(r->w);
    while (hem_clock_seconds() - t0 < r->budget) {
        if (r->end_time > 0.0 && hem_world_time(r->w) >= r->end_time * (1.0 - 1e-12)) {
            r->state = HEM_WR_DONE;
            break;
        }
        double dt = r->window;
        if (r->end_time > 0.0 && r->end_time - hem_world_time(r->w) < dt) {
            dt = r->end_time - hem_world_time(r->w);
        }
        if (hem_world_step(r->w, dt) != 0) {
            snprintf(r->error, sizeof r->error, "%s", hem_world_error(r->w));
            r->state = HEM_WR_ERROR;
            break;
        }
        ++r->serial;
    }
    const double wall = hem_clock_seconds() - t0;
    if (wall > 0.0) {
        r->rate = (hem_world_time(r->w) - s0) / wall;
    }
}

double hem_world_run_time(const HemWorldRun *r) {
    return r->w ? hem_world_time(r->w) : 0.0;
}

const char *hem_world_run_state_name(HemWorldRunState s) {
    static const char *const names[] = {"No world modules", "Ready", "Running",
                                        "Paused",           "Done",  "Error"};
    return (int)s >= 0 && (int)s < 6 ? names[s] : "";
}
