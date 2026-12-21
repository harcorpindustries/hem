/*
 * Monte Carlo collisions of PIC particles with a background gas (particles.collisions) through
 * the public solver API, shared by the CPU and GPU runs of tests/gpu/test_pic_backends.c:
 *
 *   cooling     electrons in a gas of light atoms (M = 100 m_e) with a constant collision
 *               frequency nu (an LXCat file with sigma = nu / (n v)): the mean energy decays as
 *               E0 exp(-2 (m / M) nu t); the kinetic energy lost equals the heat the gas gains
 *   ionisation  a 30 eV electron and 1 eV ion plasma in argon (built-in cross-sections, every
 *               process on): count budget (held = start + 2 ionisations - dropped), energy
 *               budget (kinetic + field + gas heat + thresholds is constant), per-process counts
 *               and, with a small store, dropped pairs counted
 */
#ifndef HEM_TEST_PIC_MCC_CASES_H
#define HEM_TEST_PIC_MCC_CASES_H

#include "hem_test.h"

#include "hem/hem.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MCC_CASE_LXCAT    "mcc_constant_nu.txt"
#define MCC_COOL_NU_DT    0.01 /* collision frequency x step */
#define MCC_COOL_NU_T     25.0 /* collision frequency x run time */
#define MCC_COOL_DENSITY  1e22 /* gas atoms per m^3 */
#define MCC_COOL_MASS_AMU (100.0 * HEM_ME / HEM_AMU)

typedef struct MccCoolResult {
    int ok;
    double ratio, expected; /* mean energy at the end over the start */
    double collisions, expected_collisions;
    double ke0, ke1, heat; /* J */
    long count;
} MccCoolResult;

/* An LXCat file with one elastic table sigma(E) = nu / (n v(E)) (a constant frequency). */
static inline int mcc_write_constant_nu(const char *path, double nu, double n) {
    FILE *f = fopen(path, "w");
    if (!f) {
        return -1;
    }
    fprintf(f, "Constant collision frequency (unit test)\nELASTIC\nX\n 5.4858e-6\n"
               "COMMENT: sigma = nu / (n v)\n-----------------------------\n");
    for (int i = 0; i <= 400; ++i) {
        const double e = 1e-4 * pow(10.0, 7.0 * i / 400.0);
        const double v = sqrt(2.0 * e * HEM_QE / HEM_ME);
        fprintf(f, "%.9e\t%.9e\n", e, nu / (n * v));
    }
    fprintf(f, "-----------------------------\n");
    return fclose(f) == 0 ? 0 : -1;
}

static inline MccCoolResult mcc_cooling_case(HemBackend backend) {
    MccCoolResult r;
    memset(&r, 0, sizeof r);
    /* the step of this grid, for the frequency */
    const char *grid = "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.004,\"cell\":0.001},"
                       "\"time\":{\"steps\":10},\"boundaries\":\"periodic\"}";
    HemScene s0;
    char err[512] = "";
    if (hem_scene_parse_json(grid, &s0, err, sizeof err) != 0) {
        fprintf(stderr, "cooling: %s\n", err);
        return r;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = HEM_BACKEND_CPU;
    HemSolver *probe = hem_solver_create(&s0, &opt, err, sizeof err);
    HemSolverInfo info;
    memset(&info, 0, sizeof info);
    if (probe) {
        hem_solver_get_info(probe, &info);
        hem_solver_destroy(probe);
    }
    hem_scene_free(&s0);
    if (!(info.dt > 0.0)) {
        return r;
    }
    const double nu = MCC_COOL_NU_DT / info.dt;
    if (mcc_write_constant_nu(MCC_CASE_LXCAT, nu, MCC_COOL_DENSITY) != 0) {
        return r;
    }
    const int steps = (int)(MCC_COOL_NU_T / MCC_COOL_NU_DT + 0.5);
    char txt[2048];
    snprintf(txt, sizeof txt,
             "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.004,\"cell\":0.001},"
             "\"time\":{\"steps\":%d},\"boundaries\":\"periodic\","
             "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":0.032}],"
             "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\",\"box\":{\"min\":0,"
             "\"max\":0.004},\"density\":1e10,\"temperature_ev\":10}],"
             "\"particles\":{\"max\":30000,\"seed\":3,\"collisions\":{\"enabled\":true,"
             "\"gas\":\"light\",\"density\":%.17g,\"temperature\":300,\"mass_amu\":%.17g,"
             "\"seed\":11,\"sets\":[{\"species\":\"e\",\"kind\":\"electron\","
             "\"cross_sections\":\"lxcat\",\"file\":\"%s\",\"target\":\"X\","
             "\"excitation\":false,\"ionisation\":false}]}}}",
             steps, MCC_COOL_DENSITY, MCC_COOL_MASS_AMU, MCC_CASE_LXCAT);
    HemScene s;
    if (hem_scene_parse_json(txt, &s, err, sizeof err) != 0) {
        fprintf(stderr, "cooling: %s\n", err);
        return r;
    }
    opt.backend = backend;
    HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "cooling: %s\n", err);
        hem_scene_free(&s);
        return r;
    }
    HemParticleStats a, b;
    if (hem_solver_particle_stats(sv, &a) == 0 && hem_solver_step(sv, steps) >= 0 &&
        hem_solver_particle_stats(sv, &b) == 0 && a.count > 0) {
        const double m_over_m = HEM_ME / (MCC_COOL_MASS_AMU * HEM_AMU);
        r.ok = 1;
        r.ratio = b.kinetic_energy / a.kinetic_energy;
        r.expected = exp(-2.0 * m_over_m * MCC_COOL_NU_T);
        r.collisions = b.collisions;
        r.expected_collisions = (double)a.count * steps * (1.0 - exp(-MCC_COOL_NU_DT));
        r.ke0 = a.kinetic_energy;
        r.ke1 = b.kinetic_energy;
        r.heat = b.gas_heat;
        r.count = b.count;
    }
    hem_solver_destroy(sv);
    hem_scene_free(&s);
    remove(MCC_CASE_LXCAT);
    return r;
}

/* ---- ionisation in argon */

typedef struct MccIonResult {
    int ok;
    long count0, count, injected, dropped, removed;
    double collisions, ionisations;
    double counts_e[16], counts_i[16];
    int kinds_e[16], kinds_i[16];
    int np_e, np_i;
    double ke0, ke1, fe0, fe1, heat, inelastic; /* J */
    unsigned long long digest; /* of every particle (position, momentum, species), sorted */
} MccIonResult;

typedef struct MccRow {
    float v[7];
} MccRow;

static int mcc_row_cmp(const void *a, const void *b) {
    return memcmp(a, b, sizeof(MccRow));
}

/* FNV-1a of the particles sorted by their bytes: the same for two runs that hold the same
 * particles, whatever slots they sit in. */
static inline unsigned long long mcc_particle_digest(HemSolver *sv, long count) {
    unsigned long long h = 1469598103934665603ull;
    float *pos = (float *)malloc((size_t)(count + 1) * 3 * sizeof(float));
    float *mom = (float *)malloc((size_t)(count + 1) * 3 * sizeof(float));
    int *spc = (int *)malloc((size_t)(count + 1) * sizeof(int));
    MccRow *rows = (MccRow *)calloc((size_t)(count + 1), sizeof(MccRow));
    const long n =
        pos && mom && spc && rows ? hem_solver_read_particles(sv, pos, mom, spc, count) : -1;
    for (long i = 0; i < n; ++i) {
        for (int a = 0; a < 3; ++a) {
            rows[i].v[a] = pos[3 * i + a];
            rows[i].v[3 + a] = mom[3 * i + a];
        }
        rows[i].v[6] = (float)spc[i];
    }
    if (n > 0) {
        qsort(rows, (size_t)n, sizeof(MccRow), mcc_row_cmp);
        const unsigned char *b = (const unsigned char *)rows;
        for (size_t i = 0; i < (size_t)n * sizeof(MccRow); ++i) {
            h = (h ^ b[i]) * 1099511628211ull;
        }
    }
    free(pos);
    free(mom);
    free(spc);
    free(rows);
    return n >= 0 ? h : 0ull;
}

static inline MccIonResult mcc_ionisation_case(HemBackend backend, long max, int steps) {
    MccIonResult r;
    memset(&r, 0, sizeof r);
    char txt[2048];
    snprintf(txt, sizeof txt,
             "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.004,\"cell\":0.001},"
             "\"time\":{\"steps\":%d},\"boundaries\":\"periodic\","
             "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":0.016},"
             "{\"name\":\"Ar+\",\"preset\":\"ion\",\"mass_amu\":39.948,\"charge_state\":1,"
             "\"weight\":0.016}],"
             "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\",\"box\":{\"min\":0,"
             "\"max\":0.004},\"density\":1e9,\"temperature_ev\":30},"
             "{\"type\":\"plasma\",\"species\":\"Ar+\",\"box\":{\"min\":0,\"max\":0.004},"
             "\"density\":1e9,\"temperature_ev\":1}],"
             "\"particles\":{\"max\":%ld,\"seed\":5,\"collisions\":{\"enabled\":true,"
             "\"gas\":\"Ar\",\"pressure\":133.322,\"temperature\":300,\"mass_amu\":39.948,"
             "\"seed\":7,\"sets\":[{\"species\":\"e\",\"kind\":\"electron\","
             "\"cross_sections\":\"argon\",\"ion_species\":\"Ar+\"},"
             "{\"species\":\"Ar+\",\"kind\":\"ion\",\"cross_sections\":\"argon\"}]}}}",
             steps, max);
    HemScene s;
    char err[512] = "";
    if (hem_scene_parse_json(txt, &s, err, sizeof err) != 0) {
        fprintf(stderr, "ionisation: %s\n", err);
        return r;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = backend;
    HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "ionisation: %s\n", err);
        hem_scene_free(&s);
        return r;
    }
    HemParticleStats a, b;
    if (hem_solver_particle_stats(sv, &a) == 0 && hem_solver_step(sv, steps) >= 0 &&
        hem_solver_particle_stats(sv, &b) == 0) {
        r.ok = 1;
        r.count0 = a.count;
        r.count = b.count;
        r.injected = b.injected;
        r.dropped = b.dropped;
        r.removed = b.removed;
        r.collisions = b.collisions;
        r.ionisations = b.ionisations;
        r.ke0 = a.kinetic_energy;
        r.ke1 = b.kinetic_energy;
        r.fe0 = a.field_energy;
        r.fe1 = b.field_energy;
        r.heat = b.gas_heat;
        r.inelastic = b.inelastic_energy;
        r.np_e = hem_solver_collision_counts(sv, 0, r.counts_e, r.kinds_e, 16);
        r.np_i = hem_solver_collision_counts(sv, 1, r.counts_i, r.kinds_i, 16);
        r.digest = mcc_particle_digest(sv, b.count);
    }
    hem_solver_destroy(sv);
    hem_scene_free(&s);
    return r;
}

/* ---- ids through many particles made and removed: ionisation in argon between two PEC walls
 * that absorb the particles reaching them. The ids (sorted, caller frees) and their count. */

static int mcc_u32_cmp(const void *a, const void *b) {
    const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

static inline long mcc_ids_case(HemBackend backend, int steps, double pressure, double t_ev,
                                double density, uint32_t **out, long *made) {
    *out = NULL;
    *made = 0;
    char txt[2048];
    snprintf(txt, sizeof txt,
             "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.004,\"cell\":0.001},"
             "\"time\":{\"steps\":%d},\"boundaries\":{\"x-\":\"periodic\",\"x+\":"
             "\"periodic\",\"y-\":\"periodic\",\"y+\":\"periodic\",\"z-\":\"pec\","
             "\"z+\":\"pec\"},"
             "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":0.016},"
             "{\"name\":\"Ar+\",\"preset\":\"ion\",\"mass_amu\":39.948,\"charge_state\":1,"
             "\"weight\":0.016}],"
             "\"particle_sources\":[{\"type\":\"plasma\",\"species\":\"e\",\"box\":{\"min\":0,"
             "\"max\":0.004},\"density\":%.17g,\"temperature_ev\":%.17g}],"
             "\"particles\":{\"max\":400000,\"seed\":8,\"collisions\":{\"enabled\":true,"
             "\"gas\":\"Ar\",\"pressure\":%.17g,\"temperature\":300,\"mass_amu\":39.948,"
             "\"seed\":4,\"sets\":[{\"species\":\"e\",\"kind\":\"electron\","
             "\"cross_sections\":\"argon\",\"ion_species\":\"Ar+\"}]}}}",
             steps, density, t_ev, pressure);
    HemScene s;
    char err[512] = "";
    if (hem_scene_parse_json(txt, &s, err, sizeof err) != 0) {
        fprintf(stderr, "ids: %s\n", err);
        return -1;
    }
    HemSolverOptions opt;
    hem_solver_options_init(&opt);
    opt.backend = backend;
    HemSolver *sv = hem_solver_create(&s, &opt, err, sizeof err);
    if (!sv) {
        fprintf(stderr, "ids: %s\n", err);
        hem_scene_free(&s);
        return -1;
    }
    long n = -1;
    HemParticleStats st;
    if (hem_solver_step(sv, steps) >= 0 && hem_solver_particle_stats(sv, &st) == 0) {
        uint32_t *ids = (uint32_t *)malloc((size_t)(st.count + 1) * sizeof(uint32_t));
        n = ids ? hem_solver_read_particle_ids(sv, ids, st.count) : -1;
        if (n >= 0) {
            qsort(ids, (size_t)n, sizeof *ids, mcc_u32_cmp);
            *out = ids;
            *made = st.injected;
            if (st.removed == 0) {
                fprintf(stderr, "ids: nothing was removed\n");
            }
        } else {
            free(ids);
        }
    }
    hem_solver_destroy(sv);
    hem_scene_free(&s);
    return n;
}

/* Two Poisson counts agree when they differ by less than 5 standard deviations of the
 * difference (plus one for small counts). */
static inline int mcc_counts_agree(double a, double b) {
    return fabs(a - b) <= 5.0 * sqrt(a + b) + 1.0;
}

#endif
