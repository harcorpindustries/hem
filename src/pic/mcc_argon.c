/*
 * Built-in argon cross-sections (mcc_setup.h): tables made from the published analytic fits of
 * A. V. Phelps's collision data compilation (JILA, University of Colorado; docs/standards.md
 * #phelps-argon), copied term by term:
 *
 *   electrons (energy en in eV, cross-sections in m^2; file electronneutral/ELECTRON.TXT,
 *   "Analytic cross sections", corrected 04/27/02):
 *     Qmel = (|6 / (1 + en/0.1 + (en/0.6)^2)^3.3
 *              - 1.1 en^1.4 / (1 + (en/15)^1.2) / (1 + (en/5.5)^2.5 + (en/60)^4.1)^0.5|
 *             + 0.05 / (1 + en/10)^2 + 0.01 en^3 / (1 + (en/12)^6)) 1e-20
 *     Qex  = 0.85 (4e-22 (en - 11.5)^1.1 (1 + (en/15)^2.8) / (1 + (en/23)^5.5)
 *                  + 2.7e-22 (en - 11.5) / (1 + en/80)^1.9)            (en > 11.5 eV)
 *     Qion = 9.7e-18 (en - 15.8) / (70 + en)^2 + 6e-22 (en - 15.8)^2 exp(-en/9)   (en > 15.8)
 *   Ar+ in Ar (file ionneutral/IONATOM.TXT, "Argon ions elastic", updated 08/20/05; the model
 *   of Phelps, J. Appl. Phys. 76, 747 (1994): isotropic scattering plus backward scattering,
 *   which is charge transfer; Erel the centre-of-mass energy in eV, cross-sections in
 *   1e-20 m^2):
 *     Qi = 21.6 / Erel^0.5
 *     Qb = 52 / Erel^0.08 / (1 + 0.08 / Erel) / (1 + Erel / 1000)^0.3
 *
 * The MCC tables are in the ion's energy in the frame of the atom (mcc.c: E = m g^2 / 2 with g
 * the relative speed); for an ion in its parent gas Erel = E / 2.
 */
#include "pic/mcc_setup.h"

#include <math.h>
#include <string.h>

#define TABLE_POINTS 500

typedef double (*SigmaFn)(double e_ev);

/* A table of fn on a logarithmic grid from e0 to e1 (eV). */
static int table(MccSpecies *s, MccKind kind, double threshold, double e0, double e1, SigmaFn fn) {
    if (s->nproc == MCC_MAX_PROCESSES) {
        return -1;
    }
    MccProcess *p = &s->proc[s->nproc++];
    memset(p, 0, sizeof *p);
    p->kind = kind;
    p->threshold = threshold;
    p->n = TABLE_POINTS;
    for (int i = 0; i < TABLE_POINTS; ++i) {
        const double e = e0 * pow(e1 / e0, (double)i / (TABLE_POINTS - 1));
        p->e[i] = e;
        p->sigma[i] = fn(e);
    }
    return 0;
}

static double e_elastic(double en) {
    const double a = 6.0 / pow(1.0 + en / 0.1 + pow(en / 0.6, 2.0), 3.3);
    const double b = 1.1 * pow(en, 1.4) / (1.0 + pow(en / 15.0, 1.2)) /
                     sqrt(1.0 + pow(en / 5.5, 2.5) + pow(en / 60.0, 4.1));
    return (fabs(a - b) + 0.05 / pow(1.0 + en / 10.0, 2.0) +
            0.01 * pow(en, 3.0) / (1.0 + pow(en / 12.0, 6.0))) *
           1e-20;
}

static double e_excitation(double en) {
    if (!(en > 11.5)) {
        return 0.0;
    }
    return 0.85 * (4e-22 * pow(en - 11.5, 1.1) * (1.0 + pow(en / 15.0, 2.8)) /
                       (1.0 + pow(en / 23.0, 5.5)) +
                   2.7e-22 * (en - 11.5) / pow(1.0 + en / 80.0, 1.9));
}

static double e_ionisation(double en) {
    if (!(en > 15.8)) {
        return 0.0;
    }
    return 9.7e-18 * (en - 15.8) / ((70.0 + en) * (70.0 + en)) +
           6e-22 * (en - 15.8) * (en - 15.8) * exp(-en / 9.0);
}

static double ion_isotropic(double e_lab) {
    const double er = 0.5 * e_lab; /* centre-of-mass energy of equal masses */
    return 21.6 / sqrt(er) * 1e-20;
}

static double ion_backward(double e_lab) {
    const double er = 0.5 * e_lab;
    return 52.0 / pow(er, 0.08) / (1.0 + 0.08 / er) / pow(1.0 + er / 1000.0, 0.3) * 1e-20;
}

int mcc_argon_electron(MccSpecies *s, int elastic, int excitation, int ionisation) {
    int rc = 0;
    if (elastic) {
        rc |= table(s, MCC_ELASTIC, 0.0, 1e-4, 1e4, e_elastic);
    }
    if (excitation) {
        rc |= table(s, MCC_EXCITATION, 11.5, 11.5, 1e4, e_excitation);
    }
    if (ionisation) {
        rc |= table(s, MCC_IONISATION, 15.8, 15.8, 1e4, e_ionisation);
    }
    return rc;
}

int mcc_argon_ion(MccSpecies *s, int isotropic, int charge_exchange) {
    int rc = 0;
    if (isotropic) {
        rc |= table(s, MCC_ISOTROPIC, 0.0, 1e-5, 1e4, ion_isotropic);
    }
    if (charge_exchange) {
        rc |= table(s, MCC_CHARGE_EXCHANGE, 0.0, 1e-5, 1e4, ion_backward);
    }
    return rc;
}
