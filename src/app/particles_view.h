/*
 * Charged particles in the app: what the running solver holds, read back a few times a
 * second (a sample of up to HEM_PART_MAX_DRAW particles for drawing, the totals for the
 * Particles plot), drawn as points on the slice and in the 3D view, coloured by kinetic
 * energy or by species. The energies are summed and the sample is picked on the GPU, and both
 * come back asynchronously: the app never waits for them.
 */
#ifndef HEM_APP_PARTICLES_VIEW_H
#define HEM_APP_PARTICLES_VIEW_H

#include <stdint.h>

#include "gpu/readback.h"

#define HEM_PART_MAX_DRAW 200000 /* particles read back for drawing */
#define HEM_PART_HIST     2048   /* samples kept for the plot (halved when full) */
#define HEM_PART_OBJECTS  6      /* metal objects whose collected current is plotted */

typedef enum HemParticleColor {
    HEM_PART_COLOR_ENERGY = 0, /* kinetic energy, on a log scale (particle modules: speed) */
    HEM_PART_COLOR_SPECIES,    /* one colour per species */
    HEM_PART_COLOR_ID,         /* one colour per particle (particle modules: by id) */
    HEM_PART_COLOR_PLASTIC,    /* material points: plastic strain (PIC: energy) */
    HEM_PART_COLOR_STRESS,     /* material points: von Mises stress (PIC: energy) */
    HEM_PART_COLOR_PRESSURE,   /* SPH pressure, linear over the frame (others: as energy) */
    HEM_PART_COLOR_ROTATION,   /* particle modules: grains by angular speed (others: energy) */
    HEM_PART_COLOR_CONTACTS    /* particle modules: grains by contacts with other grains */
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
    unsigned gen;  /* sim generation the data belongs to (+1; 0 none) */
    uint32_t step; /* solver step of the last read that came back */
    double t_read; /* clock time of the last request */

    /* reads in flight: the energies' partial sums and the sample */
    HemReadback rb_stats, rb_sample;
    uint32_t req_step; /* solver step they were asked at */
    uint32_t req_nk;   /* kinetic partial sums, then req_nf field partial sums */
    uint32_t req_nf;
    int req_sampled; /* the last request also asked for a sample */
    long req_count_alive, req_injected, req_removed, req_dropped;
    double req_escaped;
    double req_q[HEM_PART_OBJECTS]; /* collected charge when asked */
    float *stats_buf;               /* partial sums read back */
    uint64_t stats_cap;             /* floats it holds */
    float *sample_buf;              /* HEM_PART_MAX_DRAW slots, 8 floats each */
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
/** 1 while a read is in flight (the app keeps drawing frames until it lands). */
int hem_particles_busy(const HemParticleView *v);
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
/** The one particle renderer of the 3D view (call every frame in 3D): the charged particles'
 *  sample and the frame shown (app->particle_frame) of every particle module of the scene's
 *  world (the lagrangian module, docs/physics/particles.md), coloured alike, as one set of
 *  points. */
void hem_particles_to_3d(struct App *app);
/** The frame of a particle module the views show: app->particle_frame clamped to its frames
 *  (-1: its latest), or -1 when it has none. */
int hem_particles_frame_shown(const struct App *app, void *module_state);
/** Particle modules of the app's world: count, and the i-th module's state and name. */
int hem_particles_module_count(struct App *app);
void *hem_particles_module_at(struct App *app, int i, const char **name);
/** Step the frame shown: delta -1 / +1 (from the latest when following it), 0 back to the
 *  latest. */
void hem_particles_step_frame(struct App *app, int delta);

#endif
