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
 *      particles that hit metal or leave the domain, inject beams    (hem_pic_advance)
 *   3. the E update subtracts Cb J (E^{n+1} = Ca E^n + Cb (curl H - J)).
 * Charge is a node quantity with the same linear shape (rho at node i), so with the
 * Esirkepov current the discrete Gauss law eps0 div E = rho - rho^0 holds to rounding.
 */
#ifndef HEM_FDTD_PIC_H
#define HEM_FDTD_PIC_H

#include <stddef.h>
#include <stdint.h>

#include "hem/scene.h"

struct HemFdtdSetup;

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
    /* metal objects: per node, index into pec_shape + 1 (0: no metal) */
    uint16_t *pec;
    int npec;
    HemShape *pec_shape; /* copies (meshes retained) */
    int *pec_index;      /* scene object index of each */
    int nshapes;         /* objects in the scene: collected charge is kept per object */
} HemPicSetup;

/** Build the particle part of a setup (o->pic) from a validated scene with particles. */
int hem_pic_setup_build(const HemScene *scene, struct HemFdtdSetup *o, char *err, size_t err_size);
void hem_pic_setup_free(HemPicSetup *ps);

typedef struct HemPic {
    const HemPicSetup *ps;
    long n, cap;
    double *x;         /* [3 cap] position, grid units */
    double *u;         /* [3 cap] gamma v, m/s */
    uint8_t *sp;       /* [cap] species */
    float *hold;       /* [3 cap] H^{n-1/2} at x^n */
    double *carry;     /* [nsrc] beams: fraction of a macro-particle not yet injected */
    double *collected; /* [nshapes] charge absorbed by each object, C */
    double escaped;    /* charge that left through the domain boundary, C */
    long injected, removed, dropped;
    uint64_t rng;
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
/** Charge density at the nodes (nn doubles, C/m^3) from the particles' linear shapes. On a
 *  periodic axis node n-1 is the image of node 0 and is left at zero. */
void hem_pic_charge_density(const HemPic *p, double *rho);
/** Kinetic energy of all real particles, J. */
double hem_pic_kinetic_energy(const HemPic *p);

#endif
