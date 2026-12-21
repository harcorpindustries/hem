/*
 * Charged particles (particle-in-cell) on the Yee grid: CPU reference.
 *
 * Macro-particles carry position x (grid units: node i is at x = i) at integer times n and
 * momentum u = gamma v at half-integer times n - 1/2, so the push interleaves with the field
 * update (E at n, H at n + 1/2):
 *   1. before the H update: gather H^{n-1/2} at x^n          (hem_pic_gather_h)
 *   2. after the H update:  gather E^n and H^{n+1/2}, B^n = mu0 (H^{n-1/2} + H^{n+1/2}) / 2,
 *      relativistic Boris push u^{n-1/2} -> u^{n+1/2}, move x^n -> x^{n+1}, deposit
 *      J^{n+1/2} with the charge-conserving Esirkepov scheme (first-order shape), remove
 *      particles that hit metal or leave the domain, inject beams, emit from cathodes
 *      (hem_pic_advance)
 *   3. the E update subtracts Cb J (E^{n+1} = Ca E^n + Cb (curl H - J)).
 * Charge is a node quantity with the same linear shape (rho at node i), so with the
 * Esirkepov current the discrete Gauss law eps0 div E = rho - rho^0 holds to rounding.
 */
#ifndef HEM_FDTD_PIC_H
#define HEM_FDTD_PIC_H

#include <stddef.h>
#include <stdint.h>

#include "hem/scene.h"
#include "pic/mcc.h"

struct HemFdtdSetup;
struct MccSetup;
struct SeeSetup;

/* A space-charge-limited emitter: the node plane `plane` normal to `axis`, cells
 * [lo, lo + n) along the two other axes b = (axis + 1) % 3 and c = (axis + 2) % 3, one cell in
 * front of the cathode. Each step every cell releases the charge eps0 |E_n| dA that cancels
 * the normal field between the cathode and the plane (when that field pulls the species
 * away): `per_field` macro-particles per V/m. Particles start on the plane at a uniform place
 * in the cell; their current is deposited as a one-cell move from the cathode. */
typedef struct HemPicEmitter {
    int species;
    int axis, dir;
    uint32_t plane;
    uint32_t lo[2], n[2];
    double per_field; /* eps0 dA / (|q| w) */
    double u0;        /* starting gamma v along dir, m/s */
    uint64_t off;     /* first cell in the carry arrays */
} HemPicEmitter;

/* At most this many macro-particles leave one emitter cell in one step. */
#define HEM_PIC_EMIT_CELL_MAX 1024

typedef struct HemPicSetup {
    int nspecies;
    double q[HEM_MAX_SPECIES]; /* charge per real particle, C */
    double m[HEM_MAX_SPECIES]; /* mass per real particle, kg */
    double w[HEM_MAX_SPECIES]; /* weight */
    int nsrc;
    HemParticleSource *src; /* copies */
    long max;
    unsigned seed;
    double static_e[3], static_b[3];
    /* grid (from the FDTD setup) */
    uint32_t n[3];
    uint64_t nn; /* nodes per component */
    uint32_t periodic[3];
    double origin[3], d[3], dt;
    double dom_min[3], dom_max[3]; /* the scene's domain, m */
    double lo[3], hi[3];           /* where particles may be, grid units (non-periodic axes) */
    int hold_axis;              /* particles.hold_voltage: the axis of the held voltage, else -1 */
    double hold_count;          /* distinct edges along it */
    int wall_lo[3], wall_hi[3]; /* the face is a PEC wall: removed particles' charge goes
                                 * onto it (no PML, not periodic) */
    /* metal objects: per node, index into pec_shape + 1 (0: no metal) */
    uint16_t *pec;
    int npec;
    HemShape *pec_shape; /* copies (meshes retained) */
    int *pec_index;      /* scene object index of each */
    int nshapes;         /* objects in the scene: collected charge is kept per object */
    /* space-charge-limited emitters */
    int nemit;
    HemPicEmitter *emit;
    uint64_t emit_cells; /* cells over all emitters */
    /* Monte Carlo collisions with a background gas (particles.collisions), NULL without */
    struct MccSetup *mcc;
    /* secondary electron emission at surfaces (particles.secondary_emission), NULL without */
    struct SeeSetup *see;
} HemPicSetup;

/* Secondary emission so far (both solvers): per surface (pic/see.h numbering) and species,
 * macro-particles. */
typedef struct HemPicSeeTally {
    double *imp;  /* [nsurf * nspecies] impacts of each species on each surface */
    double *emi;  /* [nsurf * nspecies] electrons released, by the released species */
    double extra; /* electrons that did not fit in the store or the GPU's list */
} HemPicSeeTally;

/* Totals of the collisions with the gas (both solvers). */
typedef struct HemPicCollisions {
    double count[HEM_MAX_SPECIES][MCC_MAX_PROCESSES]; /* collisions per species and process */
    double heat[HEM_MAX_SPECIES];      /* J the gas gained as heat (recoil, ion exchange) */
    double inelastic[HEM_MAX_SPECIES]; /* J spent on excitation and ionisation thresholds */
} HemPicCollisions;

/** Build the particle part of a setup (o->pic) from a validated scene with particles. */
int hem_pic_setup_build(const HemScene *scene, struct HemFdtdSetup *o, char *err, size_t err_size);
void hem_pic_setup_free(HemPicSetup *ps);

typedef struct HemPic {
    const HemPicSetup *ps;
    long n, cap;
    double *x;         /* [3 cap] position, grid units */
    double *u;         /* [3 cap] gamma v, m/s */
    uint8_t *sp;       /* [cap] species */
    uint32_t *id;      /* [cap] permanent ids (fdtd/pic_id.h): they key the collisions'
                        * random numbers */
    uint64_t next_id;  /* the next id (every particle made so far, stored or not) */
    int ids_exhausted; /* more than HEM_PIC_ID_LIMIT particles were to be made: the run stops */
    float *hold;       /* [3 cap] H^{n-1/2} at x^n */
    double *carry;     /* [nsrc] beams: fraction of a macro-particle not yet injected */
    double *ecarry;    /* [emit_cells] emitters: the same per cell */
    double *collected; /* [nshapes] charge absorbed by each object, C */
    double escaped;    /* charge that left through the domain boundary, C */
    double *wall_heat; /* [nn] kinetic energy carried into metal (objects and PEC walls), J,
                        * at the node nearest to where each particle went in */
    long injected, removed, dropped;
    uint64_t rng;
    HemPicCollisions coll; /* collisions with the gas so far */
    /* threads (set by the CPU solver; NULL: serial). The push and the current deposit run in
     * parallel over blocks of particles; injection, emission and removal stay serial, so a
     * run is reproducible for a given thread count. */
    struct HemPool *pool;
    int force_threads; /* HEM_THREADS was set: use the pool even for few particles */
    int exact_serial;  /* a metal object is a mesh: its inside test is not thread-safe */
    long scratch_cap;  /* size of xn / hit */
    double *xn;        /* [3 scratch_cap] positions after the push */
    int *hit;          /* [scratch_cap] absorbed() of xn, or PIC_HIT_LATER */
    float **jt;        /* [threads - 1] private current buffers (3 nn floats each) */
    int njt;
    int jt_failed; /* allocation refused once: deposit serially from then on */
    /* collisions: per part of the threaded test, the pairs ionisation makes and the totals */
    struct HemPicCollPart *cpart;
    int ncpart;
    /* secondary emission: the tallies and the electrons waiting to be added this step */
    HemPicSeeTally see;
    struct HemPicSeePend *see_pend;
    long see_n, see_cap;
} HemPic;

/** Allocate the particle store and load the plasmas. 0 on success. */
int hem_pic_init(HemPic *p, const HemPicSetup *ps);
void hem_pic_free(HemPic *p);
/** Add one particle at `pos` (m) with momentum `u` (gamma v, m/s). 0 when added, -1 when it
 *  lies outside the particle region or in metal, or the store is full (counted as dropped). */
int hem_pic_add(HemPic *p, int species, const double pos[3], const double u[3]);
/** Step 1: H^{n-1/2} at every particle (before the H update). */
void hem_pic_gather_h(HemPic *p, const float *H);
/** Step 2: push, move, deposit J^{n+1/2} (3 nn floats, overwritten), absorb and inject. */
void hem_pic_advance(HemPic *p, const float *E, const float *H, float *J, uint32_t step);
/** Beams only: inject the particles of step `step` into the store (the GPU solver collects
 *  them on the host this way and uploads them). */
void hem_pic_inject_beams(HemPic *p, uint32_t step);
/** Normal field behind emitter cell `cell` (0 .. ncell) and the macro-particles it
 *  releases now (rounded down; `carry` keeps the remainder). E is the grid's E. */
double hem_pic_emit_count(const HemPicSetup *ps, const HemPicEmitter *em, const float *E,
                          uint64_t cell, double *carry);
/** Charge density at the nodes (nn doubles, C/m^3) from the particles' linear shapes. On a
 *  periodic axis node n-1 is the image of node 0 and is left at zero. */
void hem_pic_charge_density(const HemPic *p, double *rho);
/** The node nearest to grid position x (clamped to the grid): where a particle that went
 *  into metal at x leaves its kinetic energy. */
uint64_t hem_pic_heat_node(const HemPicSetup *ps, const double x[3]);
/** Does a particle that left the particle region at x go into a PEC wall of the domain? */
int hem_pic_into_wall(const HemPicSetup *ps, const double x[3]);
/** Step 2b (after hem_pic_advance's push and removal, called from it): the collisions of every
 *  particle with the gas in step `step`, and the pairs ionisation makes. */
void hem_pic_collide(HemPic *p, uint32_t step);
/** Secondary emission (pic/see.h): the impact of the particle of id `pid` and species s that
 *  moved from x_old to xn (grid units) with momentum u and ended in `hit` (absorbed()), in step
 *  `step`. Its id keys the random numbers (as on the GPU). The electrons it releases wait in the
 *  list until hem_pic_see_flush. */
void hem_pic_see_impact(HemPic *p, int s, uint32_t pid, const double x_old[3], const double xn[3],
                        const double u[3], int hit, uint32_t step);
/** Add the waiting electrons at their emission points, with the current of their move from the
 *  charge's place on the surface (so the discrete Gauss law holds), into J. */
void hem_pic_see_flush(HemPic *p, float *J);
/** Allocate the tallies of a setup with emission (zeroed). 0 or -1. */
int hem_pic_see_tally_init(HemPicSeeTally *t, const HemPicSetup *ps);
void hem_pic_see_tally_free(HemPicSeeTally *t);
/** The outward unit normal of the surface a particle crossed from x_old to xn (grid units),
 *  hit as absorbed() returned: the axis whose move alone ends in metal, the largest such; else
 *  the reverse of the move. */
void hem_pic_see_normal(const HemPicSetup *ps, const double x_old[3], const double xn[3], int hit,
                        double n[3]);
/** The surface (pic/see.h numbering) of a particle absorbed at xn with absorbed() = hit, or -1
 *  when it left through an open boundary. */
int hem_pic_see_surface(const HemPicSetup *ps, const double xn[3], int hit);
/** Kinetic energy of all real particles, J. */
double hem_pic_kinetic_energy(const HemPic *p);

struct HemState;
/** The particles' state for a checkpoint (io/run_state.h), parts named `prefix` + ...: the
 *  particles, the injection and emission carries, the totals and the random-number state. */
int hem_pic_state_get(const HemPic *p, struct HemState *st, const char *prefix);
/** Take a saved state back: every part is checked first (sizes against this setup, species,
 *  finite values, positions where particles may be), so a refused state changes nothing.
 *  0, or -1 with a message. */
int hem_pic_state_set(HemPic *p, const struct HemState *st, const char *prefix, char *err,
                      size_t err_size);

#endif
