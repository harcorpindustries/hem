/*
 * Particles of the world engine (internal): the shared machinery of PLAN.md Phase 6 and the
 * world module "lagrangian" (docs/physics/particles.md).
 *
 * One store holds every particle of a module, whatever its species, as a structure of arrays
 * in binary32: position x (m, relative to the region's origin: the floating origin), velocity
 * v (m/s), species and a unique id. Each step
 *
 *   1. sources inject new particles at the end of the store (their random numbers come from
 *      Philox keyed by the particle's id, so they do not depend on order, threads or device)
 *   2. every particle moves by its species' method (tracer: midpoint rule through the carrier
 *      velocity; ballistic: kick-drift-kick under gravity; droplet: the exact exponential
 *      relaxation towards the carrier under drag, gravity and buoyancy), then meets the
 *      region's faces (reflect, absorb or periodic)
 *   3. a key per particle (its cell of the region's grid; removed particles: the dead key) is
 *      sorted by a stable radix sort, each cell's range is found from the sorted keys, and the
 *      store is gathered into the sorted order, so neighbours sit together and the order is
 *      the same on the CPU and the GPU
 *   4. each cell sums its particles in that order: the deposits (count, mass, momentum,
 *      kinetic energy, first moment of mass, volume) behind the module's fields, and the drag
 *      impulses of the droplets that end the step in it (the reaction on the carrier fluid,
 *      summed over the steps of a window: the force_density field).
 *
 * pt_cpu_* is the reference; particles_gpu.c runs the same steps with the same arithmetic in
 * binary32 (shaders/particles.wgsl), and the sort gives the same permutation bit for bit.
 */
#ifndef HEM_PARTICLES_PARTICLES_H
#define HEM_PARTICLES_PARTICLES_H

#include "hem/scene.h"
#include "hem/world.h"

#include <stddef.h>
#include <stdint.h>

#define PT_MAGIC       "LAGR" /* first bytes of a PtSetup (a JSON string starts with {) */
#define PT_MAX_SPECIES 16
#define PT_MAX_SOURCES 32
#define PT_DEPOSIT                                                                                 \
    10 /* floats per cell: count, mass, momentum (3), kinetic energy,                              \
        * first moment of mass (3), volume */

/* random-number purposes (the third word of the counter) */
enum { PT_RNG_POSITION = 0, PT_RNG_VELOCITY = 1 };

typedef enum PtMethod {
    PT_TRACER = 0, /* follows the carrier velocity (no carrier: keeps its own) */
    PT_BALLISTIC,  /* a point mass under gravity */
    PT_DROPLET     /* an inertial sphere: drag from the carrier, gravity and buoyancy */
} PtMethod;

/* Drag law of a droplet species: the drag factor f = Cd Re / 24 that divides the Stokes
 * relaxation time (Stokes: 1; Schiller-Naumann: 1 + 0.15 Re^0.687 up to Re 1000, Newton's
 * Cd = 0.44 above). */
typedef enum PtDrag { PT_DRAG_SCHILLER_NAUMANN = 0, PT_DRAG_STOKES } PtDrag;

typedef enum PtWall { PT_WALL_ABSORB = 0, PT_WALL_REFLECT, PT_WALL_PERIODIC } PtWall;

typedef enum PtGravity {
    PT_GRAVITY_NONE = 0,
    PT_GRAVITY_ENVIRONMENT,
    PT_GRAVITY_STANDARD
} PtGravity;

typedef enum PtDevice { PT_DEVICE_AUTO = 0, PT_DEVICE_CPU, PT_DEVICE_GPU } PtDevice;

typedef enum PtColor { PT_COLOR_SPECIES = 0, PT_COLOR_SPEED, PT_COLOR_ID } PtColor;

typedef struct PtSpecies {
    char name[HEM_NAME_MAX];
    PtMethod method;
    PtDrag drag;     /* droplets */
    double density;  /* kg/m^3 of the material */
    double diameter; /* m */
    double weight;   /* real particles per computational particle */
    double mass;     /* kg per computational particle: weight density pi d^3 / 6 */
    double volume;   /* m^3 per computational particle */
} PtSpecies;

typedef struct PtSource {
    char name[HEM_NAME_MAX];
    int species;
    double lo[3], hi[3]; /* box, m (scene); a point: lo == hi */
    double count;        /* particles at the start */
    double rate;         /* particles per second */
    double start, stop;  /* s: when the rate runs (stop <= start: forever) */
    double velocity[3];  /* m/s */
    double spread[3];    /* m/s: uniform in +-spread per component */
} PtSource;

typedef struct PtConfig {
    PtDevice device;
    PtGravity gravity;
    double dt; /* s */
    uint64_t seed;
    long cap;       /* most particles held */
    PtWall wall[6]; /* xmin xmax ymin ymax zmin zmax */
    int nspecies;
    PtSpecies species[PT_MAX_SPECIES];
    int nsource;
    PtSource source[PT_MAX_SOURCES];
    double carrier_density;   /* kg/m^3: of the carrier fluid when no field is coupled in */
    double carrier_viscosity; /* Pa s: dynamic viscosity of the carrier fluid */
    double record_interval;   /* s: frames this often (0: every window) */
    long record_max;          /* particles per frame */
    int max_frames;
} PtConfig;

/* Everything create() needs, from a scene (prepare) or from the JSON alone. */
typedef struct PtSetup {
    char magic[4];       /* "LAGR" */
    char *json;          /* the physics entry: options of module.lagrangian */
    int coupled_carrier; /* a coupling feeds <name>.carrier_velocity */
    int coupled_density; /* a coupling feeds <name>.carrier_density */
    int coupled_force;   /* a coupling takes <name>.force_density (two-way) */
} PtSetup;

/** Parse and check a configuration. 0, or -1 with a message. */
int pt_config_parse(const char *json, PtConfig *cfg, char *err, size_t err_size);

/* ------------------------------------------------------------------ store */

typedef struct PtStore {
    long n, cap;
    float *x;     /* [3 cap]: x of every particle, then y, then z */
    float *v;     /* [3 cap] */
    uint32_t *sp; /* [cap] species */
    uint32_t *id; /* [cap] */
} PtStore;

int pt_store_init(PtStore *s, long cap);
void pt_store_free(PtStore *s);

/* ------------------------------------------------------------------ random numbers */

/** Four Philox4x32-10 words for (particle id, purpose) under the module's seed: the counter is
 *  (id, purpose, 0, 0), the key the seed's two halves (the same words on the GPU). */
void pt_rand4(uint64_t seed, uint32_t id, uint32_t purpose, uint32_t out[4]);

/* ------------------------------------------------------------------ the step (shared state) */

/* What one step needs besides the store: the grid, the fields read, the walls and the
 * species' methods, all as the GPU gets them (binary32). */
typedef struct PtStep {
    uint32_t n[3]; /* cells */
    float h[3];    /* cell size, m */
    float L[3];    /* region size, m */
    float dt;
    uint32_t wall[6];
    const float *carrier;     /* [3 ncell] m/s, or NULL */
    const float *gravity;     /* [3 ncell] m/s^2, or NULL (then g below) */
    const float *carrier_rho; /* [ncell] kg/m^3, or NULL (then rho_f below) */
    float g[3];
    float rho_f, mu_f; /* carrier density (kg/m^3) and dynamic viscosity (Pa s) */
    int nspecies;
    uint32_t method[PT_MAX_SPECIES];
    float mass[PT_MAX_SPECIES], volume[PT_MAX_SPECIES];
    /* droplets: drag law, material density (kg/m^3), diameter (m) and Stokes relaxation time
     * rho_p d^2 / (18 mu_f) (s) */
    uint32_t drag[PT_MAX_SPECIES];
    float rho_p[PT_MAX_SPECIES], diam[PT_MAX_SPECIES], tau_s[PT_MAX_SPECIES];
    /* two-way coupling: the droplets' drag goes to a fluid, so each cell's droplets and its
     * fluid (mass rho_f x vol) relax together, exactly (pt_cpu_exchange) */
    uint32_t two_way;
    float vol; /* m^3 of a cell */
} PtStep;

/* An injection of `count` particles by source `src` with ids from `first_id` on. */
typedef struct PtInject {
    uint32_t count, first_id, species;
    float lo[3], ext[3]; /* box relative to the region's origin */
    float vel[3], spread[3];
} PtInject;

/* Scratch of the CPU step: keys and values (and their sort copies), each cell's first
 * particle in the sorted store (kept: the bins neighbour searches read), the gather target,
 * the drag impulse of each particle in the step (in the order before the sort) and each cell's
 * sum of them over the steps of the window. */
typedef struct PtWork {
    uint32_t *keys, *vals, *keys2, *vals2;
    uint32_t *cell_start; /* [ncell + 3] */
    PtStore tmp;          /* gather target */
    float *imp;           /* [3 cap] N s: drag impulse on each particle this step */
    float *facc;          /* [3 ncell] N s: impulse on the carrier, summed (component-major) */
    float *jpub;          /* [3 ncell] N s: the impulse published last, not in the carrier yet */
    long cap;
    size_t ncell;
} PtWork;

int pt_work_init(PtWork *w, long cap, size_t ncell);
void pt_work_free(PtWork *w);

/** Place injection `inj` at the end of the store (as the GPU does). Returns how many were
 *  added; the rest are dropped. */
long pt_cpu_inject(PtStore *s, const PtInject *inj, uint64_t seed);
/** Move every particle by its method, apply the walls, and write the keys (removed particles:
 *  the dead key ncell, counted per species into removed). */
void pt_cpu_push(PtStore *s, const PtStep *st, PtWork *w, long *removed);
/** Stable sort of (keys, vals) of the first n items by a least-significant-bit-first radix
 *  sort over `bits` bits, as the GPU does it pass by pass. The result is in keys/vals. */
void pt_radix_sort(uint32_t *keys, uint32_t *vals, uint32_t *keys2, uint32_t *vals2, uint32_t n,
                   int bits);
/** Bits (an even number) that hold keys up to max_key. */
int pt_key_bits(size_t max_key);
/** First index of each key 0 .. nkeys - 1 in sorted keys, and start[nkeys] = n (keys: cells
 *  0 .. ncell - 1, ncell removed, ncell + 1 empty slot; so nkeys = ncell + 2 and
 *  start[ncell] is the first removed particle). */
void pt_cell_ranges(const uint32_t *keys, uint32_t n, size_t nkeys, uint32_t *start);
/** Sort, find the ranges, gather the store into the sorted order and drop the removed
 *  particles. */
void pt_cpu_sort(PtStore *s, PtWork *w);
/** Bin the store where it is (no motion): keys from the positions, sort, ranges. */
void pt_cpu_rebin(PtStore *s, const PtStep *st, PtWork *w);
/** Deposits per cell (PT_DEPOSIT floats each, cell-major) of the sorted store. */
void pt_cpu_deposit(const PtStore *s, const PtWork *w, const PtStep *st, float *dep);
/** Two-way coupling, before pt_cpu_push: each cell's droplets binned by the last sort and the
 *  cell's fluid relax together over the step, exactly, as one particle cloud and one fluid mass
 *  (the fluid's velocity offset since the carrier field was taken is (jpub + facc) / (rho vol));
 *  every droplet then follows the fluid's resulting velocity with its own relaxation time, and
 *  minus the droplets' drag impulse goes to facc of the cell, so momentum is kept exactly.
 *  pt_cpu_push then only applies the faces to those droplets. */
void pt_cpu_exchange(PtStore *s, const PtStep *st, PtWork *w);
/** The cell-implicit update of one droplet: carrier velocity u, carrier density rf, gravity g
 *  at the particle, and the cell's fluid drift d(t) = a t + c (1 - e^-lambda t). Writes its
 *  drag impulse to imp. (a = c = 0: pt_droplet_step.) */
void pt_droplet_coupled(const PtStep *st, uint32_t sp, const float u[3], float rf, const float g[3],
                        const float a[3], const float c[3], float lambda, float x[3], float v[3],
                        float imp[3]);
/** After pt_cpu_sort: add to w->facc minus the drag impulse of the particles that ended the
 *  step in each cell, summed in the sorted order (the reaction on the carrier). */
void pt_cpu_force(PtWork *w);
/** One droplet step (binary32, the GPU's arithmetic): position x, velocity v, carrier
 *  velocity u and density rho_f at x, gravity g, species sp. Writes the drag impulse on the
 *  particle (N s, per computational particle) to imp. */
void pt_droplet_step(const PtStep *st, uint32_t sp, const float u[3], float rho_f, const float g[3],
                     float x[3], float v[3], float imp[3]);
/** The drag factor f = Cd Re / 24 of a drag law at particle Reynolds number re. */
float pt_drag_factor(uint32_t drag, float re);
/** Stokes relaxation time rho_p d^2 / (18 mu) of a species (s). */
double pt_relaxation_time(const PtSpecies *s, double mu);
/** Settling velocity (m/s, the speed) of a sphere in still fluid under gravity g by a drag law:
 *  the root of v f(Re(v)) = tau_s g (1 - rho_f / rho_p), solved in double by bisection (0 when
 *  the sphere does not sink, or g is 0; a rising sphere's speed is returned negative). */
double pt_terminal_velocity(PtDrag drag, double rho_p, double d, double rho_f, double mu, double g);
/** A scalar carrier field at x (trilinear between cell centres, clamped). */
float pt_sample1(const float *f, const uint32_t n[3], const float h[3], const float x[3]);

/** The carrier or gravity field at x (relative position), trilinear between cell centres,
 *  clamped to the grid (as the GPU does). */
void pt_sample(const float *f, const uint32_t n[3], const float h[3], const float x[3],
               float out[3]);

/* ------------------------------------------------------------------ GPU */

typedef struct PtGpu PtGpu;

PtGpu *pt_gpu_create(long cap, const PtStep *st, char *err, size_t err_size);
void pt_gpu_destroy(PtGpu *g);
const char *pt_gpu_adapter(const PtGpu *g);
/** Upload the whole store (count n) and the fields of `st`. */
int pt_gpu_set_store(PtGpu *g, const PtStore *s);
int pt_gpu_set_fields(PtGpu *g, const PtStep *st);
/** Record one step: the injections, the push, the sort and the gather (nothing is read back:
 *  the GPU counts what it holds, and the work is bounded by the count last read plus what was
 *  injected since). */
int pt_gpu_step(PtGpu *g, const PtStep *st, const PtInject *inj, int ninj, uint64_t seed);
/** Bin the store where it is (after pt_gpu_set_store from a checkpoint). */
int pt_gpu_rebin(PtGpu *g, const PtStep *st);
/** Read the drag impulses on the carrier summed since the last call (3 ncell floats,
 *  component-major) and zero them. */
int pt_gpu_take_force(PtGpu *g, float *facc);
/** Upload the impulse published last (3 ncell floats), for the two-way exchange. */
int pt_gpu_set_published(PtGpu *g, const float *jpub);
/** Read the store back (count, every array) and the removal counters. */
int pt_gpu_get_store(PtGpu *g, PtStore *s, long *removed, long *dropped);
/** Deposits of the sorted store (ncell PT_DEPOSIT floats). */
int pt_gpu_deposit(PtGpu *g, float *dep);
/** The particles held now. */
int pt_gpu_count(PtGpu *g, long *n);

/** Test hooks: the GPU sort of given keys (with vals = 0 .. n - 1) and the ranges of nkeys keys
 *  (nkeys + 1 words; at most ncell + 2 keys), and Philox words for ids 0 .. n - 1. */
int pt_gpu_sort_test(PtGpu *g, const uint32_t *keys, uint32_t n, size_t nkeys, uint32_t *out_keys,
                     uint32_t *out_vals, uint32_t *cell_start);
int pt_gpu_rand_test(PtGpu *g, uint64_t seed, uint32_t purpose, uint32_t n, uint32_t *out);

/* ------------------------------------------------------------------ the module */

extern const HemModuleClass hem_lagrangian_module;

void *hem_lagrangian_prepare_config(const HemScene *s, const HemPhysicsSpec *p,
                                    const HemGridSpec *g, char *err, size_t err_size);
void hem_lagrangian_release_config(void *config);

#define PT_FRAME_CHANNELS 5 /* x, y, z (m, scene), speed (m/s), species */

/* A recorded frame: a sample of the particles (every k-th of the sorted store). */
typedef struct PtFrame {
    double time;
    long n;       /* particles in the sample */
    long held;    /* particles held when it was taken */
    float *data;  /* PT_FRAME_CHANNELS per particle */
    uint32_t *id; /* [n] */
} PtFrame;

typedef struct PtReport {
    double time, dt;
    long steps;
    long held, injected, removed, dropped;
    int on_gpu;
    double kinetic, potential; /* J (potential: uniform gravity only, else 0) */
    double mass;               /* kg held */
    double momentum[3];        /* kg m/s */
    long held_species[PT_MAX_SPECIES], injected_species[PT_MAX_SPECIES],
        removed_species[PT_MAX_SPECIES];
    int frames;
    /* droplets: the force on the carrier fluid of the last window (N, the published
     * force_density integrated over the region), the impulse given to the carrier so far
     * (N s, windows closed) and the carrier properties used */
    int two_way;  /* the module publishes force_density */
    int implicit; /* a coupling takes it: droplets and fluid step together */
    double carrier_force[3];
    double carrier_impulse[3];
    double carrier_density, carrier_viscosity;
} PtReport;

/** The module state of world module `module` when it is a lagrangian module (its name in
 *  *name), else NULL. */
void *pt_world_module(HemWorld *w, int module, const char **name);
int pt_module_report(void *state, PtReport *out);
const PtConfig *pt_module_config(void *state);
/** The current store (read back from the GPU first when it runs there). */
const PtStore *pt_module_store(void *state);
int pt_module_frame_count(void *state);
const PtFrame *pt_module_frame(void *state, int index);
/** Origin of the module's region (positions in the store are relative to it). */
const double *pt_module_origin(void *state);

#endif
