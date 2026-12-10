#include "app/tour.h"

#include "app/app.h"

#include <stdio.h>
#include <string.h>

typedef enum Op {
    OP_LOAD,    /* s: example file name */
    OP_VIEW,    /* n: view mode (0 slice, 1 far field, 2 S-parameters, 3 3D) */
    OP_RUN,     /* n: steps per frame; starts the run */
    OP_SWEEP,   /* n: steps per frame; starts an S-parameter sweep */
    OP_ORBIT,   /* x: yaw rate, rad/s */
    OP_CAPTION, /* s: title, s2: subtitle */
    OP_HOLD,    /* x: seconds */
    OP_WAIT,    /* n: condition, x: timeout in seconds */
    OP_END
} Op;

enum { WAIT_DONE = 0, WAIT_FAR_FIELD, WAIT_SPARAMS };

typedef struct Entry {
    Op op;
    int n;
    double x;
    const char *s, *s2;
} Entry;

static const Entry k_script[] = {
    {OP_LOAD, 0, 0, "stl_corner_reflector.json", NULL},
    {OP_VIEW, 3, 0, NULL, NULL},
    {OP_ORBIT, 0, 0.20, NULL, NULL},
    {OP_CAPTION, 0, 0, "HEM: GPU electromagnetic simulation",
     "3D FDTD in C11 and WebGPU, running on Metal, Vulkan and Direct3D 12"},
    {OP_RUN, 3, 0, NULL, NULL},
    {OP_HOLD, 0, 4.0, NULL, NULL},
    {OP_CAPTION, 0, 0, "Import STL geometry",
     "A plane wave hits a trihedral corner reflector, solved live on the GPU"},
    {OP_HOLD, 0, 4.0, NULL, NULL},
    {OP_VIEW, 0, 0, NULL, NULL},
    {OP_CAPTION, 0, 0, "Live field slices", "Ez on a log scale, updated every frame"},
    {OP_HOLD, 0, 3.5, NULL, NULL},
    {OP_VIEW, 3, 0, NULL, NULL},
    {OP_CAPTION, 0, 0, "Fields in 3D", "The slice is drawn in place around the geometry"},
    {OP_WAIT, WAIT_DONE, 12.0, NULL, NULL},
    {OP_VIEW, 1, 0, NULL, NULL},
    {OP_CAPTION, 0, 0, "Radar cross-section",
     "Near-to-far-field transform: bistatic RCS at three frequencies"},
    {OP_WAIT, WAIT_FAR_FIELD, 10.0, NULL, NULL},
    {OP_HOLD, 0, 4.0, NULL, NULL},
    {OP_LOAD, 0, 0, "thin_wire_dipole.json", NULL},
    {OP_VIEW, 3, 0, NULL, NULL},
    {OP_ORBIT, 0, 0.25, NULL, NULL},
    {OP_CAPTION, 0, 0, "Sub-cell thin wires and resistive sheets",
     "A half-wave dipole next to a 377 \xce\xa9 sheet; the wire is 0.2 cells thick"},
    {OP_RUN, 12, 0, NULL, NULL},
    {OP_HOLD, 0, 4.5, NULL, NULL},
    {OP_SWEEP, 40, 0, NULL, NULL},
    {OP_VIEW, 2, 0, NULL, NULL},
    {OP_CAPTION, 0, 0, "S-parameters",
     "Lumped-port sweep: |S11|, phase and Smith chart, with Touchstone export"},
    {OP_WAIT, WAIT_SPARAMS, 15.0, NULL, NULL},
    {OP_HOLD, 0, 4.5, NULL, NULL},
    {OP_LOAD, 0, 0, "pec_sphere_conformal.json", NULL},
    {OP_VIEW, 3, 0, NULL, NULL},
    {OP_ORBIT, 0, 0.30, NULL, NULL},
    {OP_CAPTION, 0, 0, "Conformal PEC",
     "Curved metal without staircasing: cavity resonances within 0.02 %"},
    {OP_RUN, 6, 0, NULL, NULL},
    {OP_HOLD, 0, 5.0, NULL, NULL},
    {OP_CAPTION, 0, 0, "Validated against exact solutions",
     "Cavity modes, Fresnel, Mie RCS and coax impedance, on every commit and platform"},
    {OP_HOLD, 0, 4.5, NULL, NULL},
    {OP_END, 0, 0, NULL, NULL},
};

void hem_tour_start(HemTour *t, const char *examples_dir) {
    memset(t, 0, sizeof *t);
    t->active = 1;
    const size_t n = strlen(examples_dir);
    const int sep = n > 0 && (examples_dir[n - 1] == '/' || examples_dir[n - 1] == '\\');
    snprintf(t->dir, sizeof t->dir, "%s%s", examples_dir, sep || n == 0 ? "" : "/");
}

static int waiting(const App *app, int cond) {
    const HemSim *sim = &app->sim;
    switch (cond) {
    case WAIT_DONE:
        return sim->state == HEM_SIM_RUNNING;
    case WAIT_FAR_FIELD:
        return !sim->ff_ready;
    case WAIT_SPARAMS:
        return !sim->sp_ready;
    default:
        return 0;
    }
}

int hem_tour_update(App *app, double dt) {
    HemTour *t = &app->tour;
    if (!t->active) {
        return 1;
    }
    t->t_caption += dt;
    if (t->orbit != 0.0) {
        app->w->v3d.yaw -= t->orbit * dt;
    }
    /* run as many instantaneous entries as possible; stop at the first timed one */
    for (int guard = 0; guard < 64; ++guard) {
        const Entry *e = &k_script[t->step];
        int advance = 1;
        switch (e->op) {
        case OP_LOAD: {
            char path[1200];
            snprintf(path, sizeof path, "%s%s", t->dir, e->s);
            hem_app_load(app, path);
            break;
        }
        case OP_VIEW:
            app->w->view_mode = e->n;
            break;
        case OP_RUN:
            app->sim.auto_speed = 0;
            app->sim.steps_per_frame = e->n;
            if (app->sim.state == HEM_SIM_READY || app->sim.state == HEM_SIM_PAUSED) {
                hem_sim_toggle_run(&app->sim);
            }
            break;
        case OP_SWEEP:
            app->sim.auto_speed = 0;
            app->sim.steps_per_frame = e->n;
            hem_sim_sweep_start(&app->sim);
            break;
        case OP_ORBIT:
            t->orbit = e->x;
            break;
        case OP_CAPTION:
            snprintf(t->title, sizeof t->title, "%s", e->s);
            snprintf(t->sub, sizeof t->sub, "%s", e->s2 ? e->s2 : "");
            t->t_caption = 0.0;
            break;
        case OP_HOLD:
            advance = t->t_step >= e->x;
            break;
        case OP_WAIT:
            advance = !waiting(app, e->n) || t->t_step >= e->x;
            break;
        case OP_END:
            t->active = 0;
            return 1;
        }
        if (!advance) {
            t->t_step += dt;
            return 0;
        }
        t->step++;
        t->t_step = 0.0;
    }
    return 0;
}
