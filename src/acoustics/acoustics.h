/*
 * Linear acoustics (internal): the world module "acoustics" (docs/physics/acoustics.md).
 *
 *   rho dv/dt + sigma rho v = -grad p + f
 *   dp/dt + sigma p = -K0 div v + sum_k dK_k dr_k/dt + K0 q,   dr_k/dt = -div v - r_k / tau_k
 *
 * on the cells of a region's grid: the pressure p at cell centres and the normal particle
 * velocity on the faces between cells, leapfrogged half a step apart (the Yee scheme of the
 * electromagnetic solver, with p in place of one field and v of the other). K0 = rho c^2 is the
 * relaxed bulk modulus; each relaxation process k (frequency 1 / (2 pi tau_k), strength
 * eps_k = dK_k / K0) gives frequency-dependent attenuation and dispersion through its memory
 * variable r_k, integrated exactly over a step; sigma = c alpha is a matched damping of both
 * equations that attenuates every frequency alike (alpha in Np/m) without dispersion.
 *
 * Cells whose material has no acoustic group are walls. Faces between the medium and a wall,
 * and the faces of the box, take a boundary condition: rigid, soft (zero pressure), or a
 * locally reacting impedance R + i w M + K / (i w) (mass, spring and damper: integrated in time
 * with the face's displacement); CPML layers (the CFS-CPML of the electromagnetic solver)
 * absorb outgoing waves; faces of the box may be periodic.
 *
 * c and rho come from each material's acoustic group, or for gases (the environment's ambient
 * gas, ideal-gas materials) from the gas law at each cell's temperature, which a coupling
 * (heat.T) or the environment provides; a Mars atmosphere is the environment's composition,
 * pressure and temperature, nothing else.
 *
 * The same discretisation runs on the CPU in double precision (the reference, and the default
 * for small grids) and on the GPU in float (shaders/acoustics.wgsl), kernel for kernel.
 */
#ifndef HEM_ACOUSTICS_ACOUSTICS_H
#define HEM_ACOUSTICS_ACOUSTICS_H

#include "hem/scene.h"
#include "hem/world.h"
#include "numerics/signal.h"

#include <stddef.h>
#include <stdint.h>

#define AC_MAGIC        "ACOU" /* first bytes of an AcSetup (a JSON string starts with {) */
#define AC_MAX_POLES    8      /* relaxation processes per cell (material ones + ISO 9613) */
#define AC_MAX_SLOTS    64     /* distinct boundary conditions */
#define AC_P_REF        2e-5   /* Pa: reference of the sound pressure level */
#define AC_MAX_FREQS    64     /* frequencies of one DFT monitor */
#define AC_MAX_MONITORS 31     /* maps per module (a bit each in a word, with the p_rms map) */

typedef enum AcBcType {
    AC_BC_RIGID = 0,
    AC_BC_IMPEDANCE, /* R, M, K; soft is R = M = K = 0 */
    AC_BC_CPML,      /* the outer wall of a CPML layer: rigid, the layer does the work */
    AC_BC_PERIODIC
} AcBcType;

typedef enum AcDevice { AC_DEVICE_AUTO = 0, AC_DEVICE_CPU, AC_DEVICE_GPU } AcDevice;

typedef enum AcTempSource {
    AC_TEMP_AUTO = 0,
    AC_TEMP_ENVIRONMENT,
    AC_TEMP_COUPLING,
    AC_TEMP_FIXED
} AcTempSource;

typedef enum AcSourceKind {
    AC_SRC_MONOPOLE = 0,
    AC_SRC_DIPOLE,
    AC_SRC_PISTON,
    AC_SRC_PLANE,
    AC_SRC_PRESSURE
} AcSourceKind;

/* The signals are the shared ones (numerics/signal.h). */
typedef HemSignalKind AcSignal;
#define AC_SIG_GAUSSIAN            HEM_SIG_GAUSSIAN
#define AC_SIG_GAUSSIAN_DERIVATIVE HEM_SIG_GAUSSIAN_DERIVATIVE
#define AC_SIG_RICKER              HEM_SIG_RICKER
#define AC_SIG_SINE                HEM_SIG_SINE
#define AC_SIG_TONE_BURST          HEM_SIG_TONE_BURST
#define AC_SIG_CHIRP               HEM_SIG_CHIRP
#define AC_SIG_IMPULSE             HEM_SIG_IMPULSE
#define AC_SIG_NOISE               HEM_SIG_NOISE
#define AC_SIG_WAV                 HEM_SIG_WAV

/* One boundary condition, resolved. */
typedef struct AcBoundary {
    AcBcType type;
    double r, m, k; /* impedance: Pa s/m, kg/m^2, Pa/m */
} AcBoundary;

/* CPML of one face of the box. */
typedef struct AcCpml {
    int cells; /* 0: none */
    double reflection, order, kappa_max, alpha;
} AcCpml;

/* A material that carries sound. */
typedef struct AcMaterial {
    char name[HEM_NAME_MAX];
    HemProperty c, rho, alpha; /* m/s, kg/m^3, Np/m */
    int gas;                   /* follows the gas law: c^2 = gamma R T / M, rho = p M / (R T) */
    double molar_mass, gamma;
    int ambient; /* the environment's medium: ISO 9613 air absorption applies */
    int npole;
    double pole_f[AC_MAX_POLES], pole_eps[AC_MAX_POLES];
    double absorption; /* of its surfaces, when it is a wall */
} AcMaterial;

typedef HemSignal AcSignalDef;

typedef struct AcSourceDef {
    char name[HEM_NAME_MAX];
    AcSourceKind kind;
    double pos[3];
    int axis;
    double radius, amplitude;
    AcSignalDef sig;
} AcSourceDef;

typedef struct AcProbeDef {
    char name[HEM_NAME_MAX];
    double pos[3];
    int velocity;
} AcProbeDef;

typedef struct AcMonitorDef {
    char name[HEM_NAME_MAX];
    int dft;    /* 1: dft, 0: spl */
    int volume; /* 1: the whole region */
    int axis;
    double position, start, end;
    int nfreq;
    double freq[AC_MAX_FREQS];
} AcMonitorDef;

/* Everything create() needs, built from a scene by ac_prepare (or from the JSON alone). */
typedef struct AcSetup {
    char magic[4]; /* "ACOU": this is an AcSetup, not a JSON string */
    char *json;    /* the physics entry: options of module.acoustics */
    HemGridSpec grid;
    int nmat;
    AcMaterial *mat;
    int nwall; /* wall materials (index -1 - w in cell_mat), for surface boundaries */
    char (*wall_name)[HEM_NAME_MAX];
    double *wall_absorption;
    int *cell_mat;       /* per cell: material >= 0, or -1 - wall material (-1 - nwall: none) */
    int *cell_obj;       /* per cell: object index, or -1 */
    int coupled_temp;    /* a coupling feeds <name>.temperature */
    int has_env;         /* the scene has an environment */
    double env_pressure; /* Pa (0: not given) */
    double env_temperature;
    int env_nspecies;
    char env_species[16][16];
    double env_fraction[16];
    /* objects the options reference (entity), by index: their centres */
    int nobj;
    char (*obj_name)[HEM_NAME_MAX];
    double (*obj_centre)[3];
} AcSetup;

/* Options and setup resolved. */
typedef struct AcConfig {
    AcDevice device;
    double courant, time_step, speed_margin;
    AcTempSource temp_source;
    double temperature, pressure;
    int gas_law;
    double property_update;
    int iso9613;
    double humidity;
    double spl_start;
    long max_samples;
    AcBoundary face_bc[6]; /* the faces of the box */
    AcCpml cpml[6];
    unsigned periodic;
    /* surface boundaries: per wall material, its slot (resolved with entities in the model) */
    int nsurf;
    struct {
        AcBoundary bc;
        int obj; /* -1: any */
        char mat[HEM_NAME_MAX];
        int all; /* matches every wall */
    } surf[AC_MAX_SLOTS];
    int nsrc;
    AcSourceDef *src;
    int nprobe;
    AcProbeDef *probe;
    int nmon;
    AcMonitorDef *mon;
} AcConfig;

/* A target of the sources: one cell (pressure) or face (velocity) and the sources acting on it,
 * contributions[first .. first + count) */
typedef struct AcTarget {
    uint32_t index; /* cell, or face (global face index) */
    uint32_t face;  /* 1: a face (velocity) */
    uint32_t hard;  /* 1: set, 0: add */
    uint32_t first, count;
} AcTarget;

typedef struct AcContribution {
    uint32_t source;
    double weight; /* per unit of the source's amplitude times signal: the increment per step
                      (soft) or the value (hard) */
} AcContribution;

/* A probe's interpolation: 8 cells and weights (pressure). */
typedef struct AcProbePoint {
    uint32_t cell[8];
    double w[8];
} AcProbePoint;

/* The discretised problem, in double precision. */
typedef struct AcModel {
    uint32_t n[3];
    size_t ncell;
    double h[3], vol, dt;
    size_t nf[3], foff[3], nface; /* faces per axis (n_a + 1 along a), offsets, total */
    unsigned periodic;
    int nmat;
    AcMaterial *mat;  /* owned */
    int *cell_mat;    /* owned: >= 0 medium, < 0 wall: -1 - slot of its surface condition */
    int *cell_medium; /* owned: material index (>= 0) or -1 */
    int nslot;
    AcBoundary slot[AC_MAX_SLOTS]; /* 0..5 the box faces, then surfaces */
    /* per cell (medium): density, relaxed bulk modulus, damping rate, temperature now */
    double *rho, *kmod, *sigma, *temp;
    int npole;
    /* per pole and cell (npole * ncell): strength dK / K0, and the exact integration factors
     * of the memory variable over a step, exp(-dt / tau) and tau (1 - exp(-dt / tau)) */
    double *pole_eps, *pole_e, *pole_t;
    double c_max; /* fastest (high-frequency) sound speed now, m/s */
    /* CPML: per axis, profiles at cell centres (n_a) and faces (n_a + 1): b, a, 1/kappa */
    int has_cpml;
    double cpml_c_ref;             /* the sound speed the profiles are graded for */
    double *cpml_c[3], *cpml_f[3]; /* 3 values per position */
    int has_xi;                    /* some impedance has stiffness: face displacements kept */
    /* sources */
    int ntarget;
    AcTarget *target;
    int ncontrib;
    AcContribution *contrib;
    /* probes */
    int nprobe;
    AcProbePoint *probe;
    /* monitors: the cells of each, concatenated */
    int nmon;
    size_t *mon_first, *mon_count; /* per monitor, into mon_cell */
    uint32_t *mon_cell;
    size_t nmon_cell;
    int active; /* cells of the medium */
    int varies; /* properties depend on temperature */
    double ambient_pressure;
} AcModel;

/* ------------------------------------------------------------------ physics (acoustics_setup.c)
 */

/* Speed of sound (m/s) and density (kg/m^3) of material m at temperature T and pressure p. */
void ac_material_state(const AcMaterial *m, double T, double p, double *c, double *rho);
/* ISO 9613-1 air absorption as relaxation processes at T (K), p (Pa), relative humidity rh,
 * for sound speed c: the oxygen and nitrogen relaxations, and the classical absorption as a
 * process at f_classical. Writes 3 frequencies and strengths. */
void ac_iso9613_poles(double T, double p, double rh, double c, double f_classical, double f[3],
                      double eps[3]);
/* Absorption (Np/m) of ISO 9613-1 at frequency f (the standard's formula, for tests). */
double ac_iso9613_alpha(double T, double p, double rh, double f);
/* Amplitude attenuation (Np/m) of relaxation processes at frequency f, for sound speed c (the
 * exact dispersion relation of the scheme's continuum model). */
double ac_relaxation_alpha(int npole, const double *fr, const double *eps, double c, double f);
/* The real impedance that absorbs a fraction alpha at normal incidence, for medium rho c. */
double ac_absorption_impedance(double alpha, double rho_c);
/* Random-incidence (Paris) absorption of a locally reacting real impedance z = Z / (rho c). */
double ac_random_incidence_absorption(double z);

/* Parse and resolve the options (setup gives the environment). */
int ac_config_parse(const AcSetup *s, AcConfig *cfg, char *err, size_t err_size);
void ac_config_free(AcConfig *cfg);
/* The setup a scene gives the module named p->name on grid g (owned by the caller). */
AcSetup *ac_prepare(const HemScene *scene, const HemPhysicsSpec *p, const HemGridSpec *g, char *err,
                    size_t err_size);
void ac_setup_free(AcSetup *s);
AcSetup *ac_setup_copy(const AcSetup *s);
/* A setup from the options alone: every cell is the background medium. */
AcSetup *ac_setup_from_json(const char *json, const HemGridSpec *g, char *err, size_t err_size);

/* Build the model: materials on cells, boundaries, CPML, sources, probes and monitors; the
 * time step from the fastest sound at temperature T (NULL: the configured temperature). */
int ac_model_init(AcModel *m, const AcSetup *s, const AcConfig *cfg, const double *temp, char *err,
                  size_t err_size);
void ac_model_free(AcModel *m);
/* Evaluate density, bulk modulus, damping and relaxation at each cell's temperature (temp:
 * per cell, K, or NULL for the configured temperature). c_max follows. */
void ac_model_properties(AcModel *m, const AcConfig *cfg, const double *temp);
/* Choose the time step again (dt > 0: that one) at the current properties, with the CPML
 * profiles for reference speed c_ref (0: the fastest sound now); the relaxation factors and
 * CPML profiles follow. */
int ac_model_retime(AcModel *m, const AcConfig *cfg, double dt, double c_ref, char *err,
                    size_t err_size);

/* ------------------------------------------------------------------ signals (numerics/signal.h)
 */

static inline void ac_signal_prepare(AcSignalDef *s) {
    hem_signal_prepare(s);
}
static inline double ac_signal_value(const AcSignalDef *s, double t, double dt) {
    return hem_signal_value(s, t, dt);
}
static inline void ac_signal_free(AcSignalDef *s) {
    hem_signal_free(s);
}
static inline int ac_wav_read(const char *path, int channel, float **samples, size_t *count,
                              double *rate, char *err, size_t err_size) {
    return hem_wav_read(path, channel, samples, count, rate, err, err_size);
}
static inline int ac_wav_write(const char *path, const float *samples, size_t frames, int channels,
                               double rate, int pcm16, char *err, size_t err_size) {
    return hem_wav_write(path, samples, frames, channels, rate, pcm16, err, err_size);
}

/* ------------------------------------------------------------------ steppers */

/* The state: p (ncell), v (nface), memory variables (npole * ncell), CPML psi (3 ncell for p,
 * nface for v) and face displacements (nface), all double on the CPU. */
typedef struct AcState {
    double *p, *p_prev, *v, *r, *psi_p, *psi_v, *xi;
    double *tmp; /* scratch: one per source target */
} AcState;

int ac_state_alloc(AcState *st, const AcModel *m);
void ac_state_free(AcState *st);
size_t ac_state_doubles(const AcModel *m);

/* Source values of one step: amp[k] for source k at the velocity (t_n) and pressure (t_n+1/2)
 * half steps. */
void ac_source_values(const AcConfig *cfg, double t_n, double dt, double *amp_v, double *amp_p);

/* One step on the CPU: velocity (sources), pressure (sources). amp_p_prev: the pressure
 * sources' values of the step before (NULL: zero). work: energy put in by soft sources this
 * step (J, added; may be NULL). */
void ac_cpu_step(const AcModel *m, AcState *st, const double *amp_v, const double *amp_p,
                 const double *amp_p_prev, double *work);
/* Pressure at a probe (interpolated) and the stored energy (J, the scheme's conserved form). */
double ac_probe_value(const AcModel *m, const double *p, int probe);
double ac_energy(const AcModel *m, const AcState *st);
/* Cell-centred velocity (3 components, averaged from the faces). */
void ac_cell_velocity(const AcModel *m, const double *v, size_t q, double out[3]);

/* GPU stepper (acoustics_gpu.c) */
typedef struct AcGpu AcGpu;

/* NULL with a message when there is no GPU (the caller falls back to the CPU). */
AcGpu *ac_gpu_create(const AcModel *m, const AcConfig *cfg, char *err, size_t err_size);
void ac_gpu_destroy(AcGpu *g);
const char *ac_gpu_adapter(const AcGpu *g);
/* Upload the per-cell coefficients (after properties change). */
int ac_gpu_upload_model(AcGpu *g, const AcModel *m);
/* Upload / download the whole state (float on the GPU). */
int ac_gpu_set_state(AcGpu *g, const AcModel *m, const AcState *st);
int ac_gpu_get_state(AcGpu *g, const AcModel *m, AcState *st);
/* The sums (p^2 for the p_rms map, n; the monitors', M) then their compensations: 2 (n + M)
 * floats. */
size_t ac_gpu_acc_floats(const AcGpu *g, const AcModel *m);
int ac_gpu_get_acc_raw(AcGpu *g, const AcModel *m, float *raw);
int ac_gpu_set_acc_raw(AcGpu *g, const AcModel *m, const float *raw);
/* Steps per batch, and floats recorded per step: the probes' pressures [nprobe], their
 * velocities [3 nprobe], the source targets' values [ntarget]. */
uint32_t ac_gpu_steps_cap(const AcGpu *g);
uint32_t ac_gpu_stride(const AcGpu *g);
/* Run `steps` (<= steps_cap) steps: amp has the sources' (velocity, pressure) values per step
 * and source; acc_on per step: bit 0 the p_rms map, bit m + 1 monitor m; dft_tab per step the
 * (cos w t dt, -sin w t dt) of every frequency of every dft monitor. save_last keeps p before
 * the last step's pressure update (for the energy). rec gets steps * stride floats. */
int ac_gpu_run(AcGpu *g, const AcModel *m, int steps, const float *amp, const uint32_t *acc_on,
               const float *dft_tab, int save_last, float *rec, char *err, size_t err_size);

/* ------------------------------------------------------------------ the module */

extern const HemModuleClass hem_acoustics_module;

void *hem_acoustics_prepare_config(const HemScene *s, const HemPhysicsSpec *p, const HemGridSpec *g,
                                   char *err, size_t err_size);
void hem_acoustics_release_config(void *config);

/* What an acoustics module reports (for tools and tests). */
typedef struct AcReport {
    double time; /* s: the module's own time */
    double dt;   /* s */
    long steps;
    double p_min, p_max;  /* Pa now */
    double c_min, c_max;  /* m/s over the medium now */
    double energy_stored; /* J */
    double energy_in;     /* J put in by soft sources */
    double energy_lost;   /* J absorbed (in - stored) */
    double temperature_min, temperature_max;
    int on_gpu;
    int active; /* cells of the medium */
    int nprobe, nmon, nsrc;
    size_t samples; /* per probe */
} AcReport;

int ac_module_report(void *state, AcReport *out);
/* A probe's series: its index by name (-1: none), and its samples (pressure; velocity: 3 per
 * sample when recorded), time of sample i = (i + 1) dt. */
int ac_module_probe_find(void *state, const char *name);
const double *ac_module_probe_series(void *state, int probe, size_t *count, double *dt);
const double *ac_module_probe_velocity(void *state, int probe, size_t *count);
/* A monitor's accumulated map: values per cell (spl: dB; dft: re, im per frequency per cell),
 * its cells' grid dims (plane: 2 dims, the third 1). */
int ac_module_monitor(void *state, int monitor, double **values, size_t *count, uint32_t dims[3]);
/* Pressure (Pa) at a point now (interpolated; NAN outside the medium). */
double ac_module_probe_at(void *state, const double p[3]);
/* The state of module `module` of a world when it is an acoustics module (its name in
 * *name), else NULL. */
void *ac_world_module(HemWorld *w, int module, const char **name);
/* The module's model and configuration (read-only, for tools and tests). */
const AcModel *ac_module_model(void *state);
const AcConfig *ac_module_config(void *state);

#endif
