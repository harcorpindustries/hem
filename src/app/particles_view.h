/*
 * Charged particles in the app: what the running solver holds, read back a few times a
 * second (a sample of up to HEM_PART_MAX_DRAW particles for drawing, the totals for the
 * Particles plot), drawn as points on the slice and in the 3D view, coloured by kinetic
 * energy or by species.
 */
#ifndef HEM_APP_PARTICLES_VIEW_H
#define HEM_APP_PARTICLES_VIEW_H

#include <stdint.h>

#define HEM_PART_MAX_DRAW 200000 /* particles read back for drawing */
#define HEM_PART_HIST     2048   /* samples kept for the plot (halved when full) */
#define HEM_PART_OBJECTS  6      /* metal objects whose collected current is plotted */

typedef enum HemParticleColor {
    HEM_PART_COLOR_ENERGY = 0, /* kinetic energy, on a log scale */
    HEM_PART_COLOR_SPECIES     /* one colour per species */
} HemParticleColor;

typedef struct HemParticleView {
    /* the drawn sample */
    float *pos, *mom; /* 3 per particle: m, and gamma v in m/s */
    int *species;
    float *ev;           /* kinetic energy, eV */
    long n;              /* particles in the sample */
    double ev_lo, ev_hi; /* colour range, eV */

    /* totals of the last read */
    int has_stats;
    long count, injected, removed, dropped;
    double kinetic, escaped; /* J, C */
    int has_field;
    double field; /* J (electric + magnetic) */

    /* history for the plot */
    int nh;
    uint32_t *h_step;
    double *h_count, *h_kinetic, *h_field;
    double *h_q; /* [nh][HEM_PART_OBJECTS] collected charge, C */
    int nobj;
    int obj[HEM_PART_OBJECTS]; /* scene object indices tracked */

    /* bookkeeping */
    unsigned gen;       /* sim generation the data belongs to (+1; 0 none) */
    uint32_t step;      /* solver step of the last read */
    double t_read;      /* clock time of the last read */
    double t_field;     /* clock time of the last field energy */
    float *field_buf;   /* E and H readback scratch */
    uint64_t field_cap; /* floats it holds */
} HemParticleView;

struct App;
struct HemSim;
struct nk_command_buffer;
struct nk_user_font;

void hem_particles_init(HemParticleView *v);
void hem_particles_free(HemParticleView *v);
/** Forget everything (a new scene or a new run). */
void hem_particles_clear(HemParticleView *v);
/** Read the solver's particles when the run moved (at most every 0.2 s). `draw`: also read
 *  the sample for drawing. */
void hem_particles_update(HemParticleView *v, struct HemSim *sim, int draw);
/** Colour of sample particle `i` (0xRRGGBB). */
unsigned hem_particles_color(const struct App *app, long i);
/** Energy ramp colour at t in [0, 1]. */
unsigned hem_particles_ramp(double t);

/** Particles on the slice: those within the slab around the plane, as points. */
void hem_particles_draw_slice(struct App *app, struct nk_command_buffer *cv);
/** Their legend at the bottom right of the viewport, its bottom at `bottom`. Returns its
 *  height (0 when nothing is shown). */
float hem_particles_draw_legend(struct App *app, struct nk_command_buffer *cv,
                                const struct nk_user_font *f, float bottom);
/** Hand the sample to the 3D view (call every frame in 3D). */
void hem_particles_to_3d(struct App *app);

#endif
