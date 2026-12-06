/*
 * Scripted product tour: loads the bundled examples, runs them, switches views, orbits the
 * 3D camera and shows captions. Used with --record to produce a demo video at a fixed frame
 * rate (frames are piped to ffmpeg).
 */
#ifndef HEM_APP_TOUR_H
#define HEM_APP_TOUR_H

struct App;

typedef struct HemTour {
    int active;
    int step;        /* current script entry */
    double t_step;   /* seconds spent in the current entry */
    double orbit;    /* 3D camera yaw rate, rad/s */
    char dir[1024];  /* examples directory (with trailing separator) */
    char title[128]; /* caption */
    char sub[192];
    double t_caption; /* seconds since the caption changed */
} HemTour;

/** Start the tour; `examples_dir` holds the bundled example scenes. */
void hem_tour_start(HemTour *t, const char *examples_dir);
/** Advance by dt seconds. Returns 1 when the tour has finished. */
int hem_tour_update(struct App *app, double dt);

#endif
