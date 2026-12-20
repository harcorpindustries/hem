/*
 * Monte Carlo collisions of charged particles with a background gas (PIC-MCC), the
 * null-collision method of Vahedi and Surendra (1995), docs/physics/particles.md.
 *
 * Each process has a cross-section table sigma(E) (E the particle's kinetic energy in the
 * frame of the gas, eV; piecewise linear between the points, zero below the first point and
 * past a threshold, the last value held beyond the last point). For a species the largest total
 * collision frequency nu_max = n_g max_E (v(E) sum_k sigma_k(E)) is found once over the tables'
 * points; each step a particle collides with probability P = 1 - exp(-nu_max dt), and the
 * process is chosen by the cumulative shares nu_k(E) / nu_max, the rest being a null
 * collision. Random numbers are Philox words the caller passes (keyed by particle and step), so
 * the CPU and the GPU make the same choices for the same words.
 *
 * Kinematics (non-relativistic: the energies of gas discharges are far below m c^2):
 *   elastic (electrons): isotropic scattering, energy lost 2 m / M (1 - cos chi) E
 *   excitation: the threshold is lost, then isotropic scattering
 *   ionisation: the threshold is lost, the rest shared between the scattered and the new
 *     electron (a uniform split), both isotropic; a new ion with the velocity of a gas atom
 *   isotropic (ions): elastic, isotropic in the centre-of-mass frame with a gas atom drawn
 *     from the Maxwellian at the gas temperature
 *   charge exchange (ions): the ion takes the velocity of the gas atom
 */
#ifndef HEM_PIC_MCC_H
#define HEM_PIC_MCC_H

#include <stddef.h>
#include <stdint.h>

#define MCC_MAX_PROCESSES 16
#define MCC_MAX_POINTS    512

typedef enum MccKind {
    MCC_ELASTIC = 0,
    MCC_EXCITATION,
    MCC_IONISATION,
    MCC_ISOTROPIC,
    MCC_CHARGE_EXCHANGE
} MccKind;

typedef struct MccProcess {
    MccKind kind;
    double threshold;             /* eV (excitation, ionisation) */
    int n;                        /* points */
    double e[MCC_MAX_POINTS];     /* eV, increasing */
    double sigma[MCC_MAX_POINTS]; /* m^2 */
} MccProcess;

typedef struct MccSpecies {
    double mass; /* kg of one particle */
    int nproc;
    MccProcess proc[MCC_MAX_PROCESSES];
    double nu_max; /* 1/s, set by mcc_prepare */
} MccSpecies;

typedef struct MccGas {
    double density;     /* 1/m^3 */
    double temperature; /* K */
    double mass;        /* kg of one atom */
} MccGas;

/** Cross-section of a process at E (eV), m^2. */
double mcc_sigma(const MccProcess *p, double e_ev);
/** nu_max of a species in a gas (also stored in s->nu_max). */
double mcc_prepare(MccSpecies *s, const MccGas *g);
/** Probability that a particle collides in a step dt. */
double mcc_probability(const MccSpecies *s, double dt);

/* The outcome of one collision test. */
typedef struct MccResult {
    int process;   /* index of the process, or -1 (no collision or a null collision) */
    double v[3];   /* the particle's new velocity, m/s */
    int made_pair; /* ionisation: a new electron (v_new) and a new ion (v_ion) */
    double v_new[3];
    double v_ion[3];
    double lost; /* J: energy given to the gas (thresholds, recoil) */
} MccResult;

/** One particle's collision test. r: 12 uniform numbers in [0, 1) (r[0] decides whether it
 *  collides, r[1] which process, the rest the angles, the energy split and the gas atom).
 *  `collides`: r[0] < P already known true / false is decided here. */
void mcc_collide(const MccSpecies *s, const MccGas *g, double dt, const double v[3],
                 const float r[12], MccResult *out);

/** Parse cross-sections in the LXCat text format (blocks ELASTIC, EFFECTIVE, EXCITATION,
 *  IONIZATION, ATTACHMENT: the keyword, the target, a parameter line (mass ratio or threshold,
 *  eV), optional comment lines, then the table between two lines of dashes, energy in eV and
 *  cross-section in m^2). Blocks for other targets than `target` (NULL: any) are skipped;
 *  ATTACHMENT is not supported and refused. Processes are appended to s. 0, or -1 with a
 *  message. */
int mcc_parse_lxcat(const char *text, const char *target, MccSpecies *s, char *err,
                    size_t err_size);

#endif
