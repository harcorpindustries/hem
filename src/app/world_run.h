/*
 * The scene's world (physics modules beyond the electromagnetic solver: acoustics, heat, ...)
 * run inside the app: built from the in-memory scene, advanced a few windows per frame within
 * a time budget so the UI stays responsive, and read by the result views (the Sound view).
 */
#ifndef HEM_APP_WORLD_RUN_H
#define HEM_APP_WORLD_RUN_H

#include "hem/scene.h"
#include "hem/world.h"

typedef enum HemWorldRunState {
    HEM_WR_NONE = 0, /* the scene has no world modules */
    HEM_WR_READY,
    HEM_WR_RUNNING,
    HEM_WR_PAUSED,
    HEM_WR_DONE,
    HEM_WR_ERROR
} HemWorldRunState;

typedef struct HemWorldRun {
    HemWorld *w;
    HemWorldRunState state;
    char error[512];
    double window, end_time; /* s */
    double budget;           /* s of work per frame */
    double rate;             /* simulated seconds per wall second, measured */
    unsigned serial;         /* grows whenever the world changes (results may be cached by it) */
} HemWorldRun;

void hem_world_run_init(HemWorldRun *r);
void hem_world_run_free(HemWorldRun *r);
/* Build the world of a scene (NONE when it has no world modules; ERROR with a message). */
void hem_world_run_build(HemWorldRun *r, const HemScene *scene);
void hem_world_run_toggle(HemWorldRun *r);
/* Advance while running, within the budget; call once per frame. */
void hem_world_run_frame(HemWorldRun *r);
double hem_world_run_time(const HemWorldRun *r);
const char *hem_world_run_state_name(HemWorldRunState s);

#endif
