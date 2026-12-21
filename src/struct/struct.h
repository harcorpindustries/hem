/*
 * Structural mechanics (internal): the world module "struct" (docs/physics/structures.md).
 *
 * Elastodynamics (analysis "dynamic"):
 *
 *   rho dv/dt = div sigma + f
 *   d sigma/dt = lambda_U tr(e') I + 2 mu_U e' - sum_l r_l,   e' = sym grad v
 *   dr_l/dt + w_l r_l = w_l (Y_l^P M_R tr(e') I + 2 Y_l^S mu_R (e' - tr(e') I))   (normal parts)
 *   dr_l/dt + w_l r_l = w_l 2 Y_l^S mu_R e'                                         (shear parts)
 *
 * on the cells of a region's grid: the velocity-stress staggered scheme of Virieux (1986) (the
 * Yee scheme of the electromagnetic and acoustic solvers with v and sigma in place of H and E):
 * normal stresses at cell centres, the normal velocity components on the faces between cells,
 * shear stresses on the edges, leapfrogged half a step apart. Attenuation is a generalised
 * standard linear solid of L relaxation mechanisms per modulus (P modulus M = lambda + 2 mu and
 * shear modulus mu), fitted to a constant quality factor Q = 1 / loss factor over a frequency
 * band; the memory variables r_l are integrated with the trapezoidal rule, centred on the
 * stress update.
 *
 * Cells whose material has no mechanical group are void (vacuum): rho, lambda and mu are zero
 * there, densities are averaged arithmetically onto the faces and the shear modulus
 * harmonically onto the edges, which makes every surface of a body a free (traction-free)
 * surface and reproduces the stress image of a planar free surface exactly. The faces of the box
 * are free, fixed (zero velocity), symmetry planes (zero normal velocity, zero shear traction)
 * or CPML (the convolutional PML of Komatitsch and Martin 2007, the profiles of the acoustic
 * solver).
 *
 * Every array of the scheme uses one padded index over (nx+1)(ny+1)(nz+1) points: index
 * (i, j, k) is cell (i, j, k) for the normal stresses, the x face at x = i h (between cells
 * i - 1 and i) for v_x, and so on (see struct_wave.c). The same arithmetic runs on the CPU in
 * double precision (the reference) and on the GPU in float (shaders/struct.wgsl).
 */
#ifndef HEM_STRUCT_STRUCT_H
#define HEM_STRUCT_STRUCT_H

#include "numerics/poisson.h"
#include "numerics/signal.h"
#include "hem/scene.h"
#include "hem/world.h"

#include <stddef.h>
#include <stdint.h>

#define SM_MAGIC     "STRU" /* first bytes of an SmSetup (a JSON string starts with {) */
#define SM_MAX_MECH  4      /* relaxation mechanisms per modulus */
#define SM_MAX_PROBE 256

typedef enum SmAnalysis { SM_DYNAMIC = 0, SM_STATIC, SM_MODAL } SmAnalysis;

typedef enum SmDevice { SM_DEVICE_AUTO = 0, SM_DEVICE_CPU, SM_DEVICE_GPU } SmDevice;

/* Faces of the box. */
typedef enum SmFace { SM_FACE_FREE = 0, SM_FACE_FIXED, SM_FACE_SYMMETRY, SM_FACE_CPML } SmFace;

typedef enum SmSourceKind {
    SM_SRC_FORCE = 0,     /* a point force along `dir`, N */
    SM_SRC_EXPLOSION,     /* an isotropic moment, N m (the moment history M(t)) */
    SM_SRC_MOMENT_TENSOR, /* six moment components, N m */
    SM_SRC_TRANSDUCER,    /* a disc of traction on the faces it crosses, Pa */
    SM_SRC_PLANE          /* a whole plane of traction (plane P or S waves), Pa */
} SmSourceKind;

/* A material that carries stress. */
typedef struct SmMaterial {
    char name[HEM_NAME_MAX];
    double rho, E, nu;   /* kg/m^3, Pa, 1 (relaxed / static values) */
    double alpha;        /* linear thermal expansion, 1/K */
    double yield;        /* Pa (0: not given) */
    double eta_p, eta_s; /* loss factors 1/Q of the P and shear moduli (0: elastic) */
} SmMaterial;

typedef struct SmCpml {
    int cells;
    double reflection, order, kappa_max, alpha;
} SmCpml;

typedef struct SmSourceDef {
    char name[HEM_NAME_MAX];
    SmSourceKind kind;
    double pos[3];
    double dir[3];    /* force / traction direction (unit) */
    int axis;         /* transducer and plane: the normal */
    double radius;    /* transducer */
    double amplitude; /* N, N m or Pa */
    double mt[6];     /* moment tensor xx yy zz yz xz xy, N m */
    HemSignal sig;
} SmSourceDef;

typedef struct SmProbeDef {
    char name[HEM_NAME_MAX];
    double pos[3];
} SmProbeDef;

/* Everything create() needs, built from a scene by sm_prepare (or from the JSON alone). */
typedef struct SmSetup {
    char magic[4]; /* "STRU" */
    char *json;    /* the physics entry: options of module.struct */
    HemGridSpec grid;
    int nmat;
    SmMaterial *mat;
    int *cell_mat; /* per cell: material >= 0, or -1 (void) */
    int *cell_obj; /* per cell: object index, or -1 */
    int nobj;
    char (*obj_name)[HEM_NAME_MAX];
    double (*obj_centre)[3];
    int coupled_temp; /* a coupling feeds <name>.temperature */
} SmSetup;

/* Options resolved. */
typedef enum SmTempSource {
    SM_TEMP_AUTO = 0,
    SM_TEMP_COUPLING,
    SM_TEMP_FIXED,
    SM_TEMP_NONE
} SmTempSource;

typedef enum SmGravity {
    SM_GRAVITY_NONE = 0,
    SM_GRAVITY_ENVIRONMENT,
    SM_GRAVITY_STANDARD
} SmGravity;

typedef enum SmLoadKind { SM_LOAD_FORCE = 0, SM_LOAD_PRESSURE, SM_LOAD_TRACTION } SmLoadKind;

/* A static load. */
typedef struct SmLoadDef {
    SmLoadKind kind;
    int face;      /* pressure / traction: the box face */
    int obj;       /* only this object's cells (-1: any) */
    double pos[3]; /* force: where */
    double dir[3]; /* force / traction: direction (unit) */
    double amount; /* N or Pa */
} SmLoadDef;

/* A support on an object: the components held at every node of its cells. */
typedef struct SmSupportDef {
    int obj;
    int comp[3];
} SmSupportDef;

typedef struct SmConfig {
    SmAnalysis analysis;
    SmDevice device;
    double courant, time_step;
    SmFace face[6];
    SmCpml cpml[6];
    int attenuation; /* use the materials' loss factors */
    int nmech;
    double band[2]; /* Hz: the band Q is fitted over */
    double velocity_margin;
    long max_samples;
    int nsrc;
    SmSourceDef *src;
    int nprobe;
    SmProbeDef *probe;
    /* statics and modes */
    SmTempSource temp_source;
    double temperature, t_ref; /* K */
    SmGravity gravity;
    double tolerance;
    int max_iter;
    int nload;
    SmLoadDef *load;
    int nsupport;
    SmSupportDef *support;
    int modes, mode_shown;
    double mode_scale;
} SmConfig;

/* A point the sources act on: component comp (0..2 velocity x y z, 3 the three normal stresses
 * of a cell, 4..6 the shear stresses yz xz xy) at padded index `index`, and the sources acting
 * on it, contrib[first .. first + count). */
typedef struct SmTarget {
    uint32_t index, comp, first, count;
} SmTarget;

typedef struct SmContribution {
    uint32_t source;
    double w[3]; /* per unit amplitude x signal: velocity targets use w[0] (an acceleration
                    times dt); stress targets the increments of their (up to three) components
                    per unit of M(t) change */
} SmContribution;

/* A probe: per velocity component, 8 points and weights. */
typedef struct SmProbePoint {
    uint32_t idx[3][8];
    double w[3][8];
} SmProbePoint;

/* The discretised problem, in double precision. */
typedef struct SmModel {
    uint32_t n[3];
    uint32_t s[3];    /* padded strides: 1, nx + 1, (nx + 1)(ny + 1) */
    size_t ncell, np; /* cells, padded points */
    double h[3], vol, dt;
    int nmat;
    SmMaterial *mat; /* owned */
    int *cell_mat;   /* owned: per cell (natural index) */
    /* per padded point: 1/rho at the three velocity positions (0: no velocity there) */
    double *irho[3];
    /* cells: unrelaxed lambda and mu (0: void); edges yz xz xy: unrelaxed mu */
    double *lam, *mu, *mue[3];
    /* attenuation: nmech mechanisms of angular frequency w[l]; per mechanism the relaxed
     * moduli times their anelastic coefficients: cells Y^P M_R, Y^S mu_R; edges Y^S mu_R */
    int nmech;
    double w[SM_MAX_MECH];
    double *yp, *ys, *yse[3]; /* nmech * np each */
    /* trapezoidal memory update factors per mechanism: (1 - w dt / 2) / (1 + w dt / 2) and
     * w dt / (1 + w dt / 2) */
    double ra[SM_MAX_MECH], rb[SM_MAX_MECH];
    SmFace face[6];
    double vimg[6]; /* tangential velocity mirrored across the face: -1 fixed / cpml, 0 else */
    /* CPML: per axis, profiles at integer (i h) and half ((i + 1/2) h) positions, n_a + 1
     * entries of b, a, 1/kappa */
    int has_cpml;
    double cpml_c_ref;
    double *cpml_i[3], *cpml_h[3];
    double cp_max, cs_min; /* fastest (unrelaxed) P, slowest shear speed */
    /* sources */
    int ntarget;
    SmTarget *target;
    int ncontrib;
    SmContribution *contrib;
    int nprobe;
    SmProbePoint *probe;
    int active; /* cells with material */
} SmModel;

/* ------------------------------------------------------------------ set-up (struct_setup.c) */

int sm_config_parse(const SmSetup *s, SmConfig *cfg, char *err, size_t err_size);
void sm_config_free(SmConfig *cfg);
SmSetup *sm_prepare(const HemScene *scene, const HemPhysicsSpec *p, const HemGridSpec *g, char *err,
                    size_t err_size);
SmSetup *sm_setup_from_json(const char *json, const HemGridSpec *g, char *err, size_t err_size);
SmSetup *sm_setup_copy(const SmSetup *s);
void sm_setup_free(SmSetup *s);

/* Lame constants of a material. */
void sm_lame(const SmMaterial *m, double *lambda, double *mu);
/* Anelastic coefficients Y_l (l < nmech) for a constant loss factor eta over [f1, f2], with the
 * mechanisms' angular frequencies w (log-spaced over the band, a little beyond it for four):
 * the least-squares fit of Im M(w) = eta Re M(w) at 4 nmech + 1 frequencies. */
void sm_fit_q(int nmech, const double band[2], double eta, double *w, double *Y);
/* The complex modulus factor M(w) / M_R of mechanisms (w_l, Y_l) at angular frequency w. */
void sm_modulus_factor(int nmech, const double *wl, const double *Y, double w, double *re,
                       double *im);

int sm_model_init(SmModel *m, const SmSetup *s, const SmConfig *cfg, char *err, size_t err_size);
void sm_model_free(SmModel *m);

/* ------------------------------------------------------------------ elastodynamics (CPU) */

/* State: v (3 np), v_prev (3 np), u (3 np, displacement at the velocity positions), sigma
 * (6 np: xx yy zz yz xz xy), memory variables (6 nmech np), CPML psi (9 np for the velocity
 * update, 9 np for the stress update), doubles on the CPU. */
typedef struct SmState {
    double *v, *v_prev, *u, *s, *r, *psi_v, *psi_s;
} SmState;

size_t sm_state_doubles(const SmModel *m);
int sm_state_alloc(SmState *st, const SmModel *m);
void sm_state_free(SmState *st);

/* Amplitudes of the sources at step n: amp_v[k] (forces, at t_n+1/2 ... the velocity update of
 * step n) and the moment histories amp_s[k] at t_n+1/2 (the stress update uses the change). */
void sm_source_values(const SmConfig *cfg, double t_n, double dt, double *amp_v, double *amp_s);

/* One step: stresses (sources: amp_s - amp_s_prev), then velocities (amp_v). work += the energy
 * the sources put in (J, exact for the scheme's energy), using amp_v_prev. */
void sm_cpu_step(const SmModel *m, SmState *st, const double *amp_v, const double *amp_v_prev,
                 const double *amp_s, const double *amp_s_prev, double *work);
/* The scheme's conserved energy (J): kinetic 1/2 m v_prev . v plus strain energy of sigma. */
double sm_energy(const SmModel *m, const SmState *st);
/* Velocity and displacement of probe i (interpolated). */
void sm_probe_value(const SmModel *m, const SmState *st, int probe, double vel[3], double disp[3]);
/* Cell values: displacement, velocity (averages of the two faces), stress (6, shear averaged
 * from the four edges) and von Mises stress. */
void sm_cell_values(const SmModel *m, const SmState *st, size_t cell, double u[3], double v[3],
                    double s[6], double *von_mises);

/* ------------------------------------------------------------------ statics (struct_fe.c,
 * struct_static.c) */

/* The 24 x 24 stiffness of a brick of size h (incompatible: with Wilson's bubbles condensed),
 * its thermal load per kelvin (24) and energy constant per kelvin^2. 0, or -1. */
int sm_fe_element(const double h[3], double lam, double mu, double alpha, int incompatible,
                  double *ke, double *ge, double *ce);
/* The strain (xx yy zz yz xz xy) at a brick's centre from its 24 nodal displacements. */
void sm_fe_centre_strain(const double h[3], const double *ue, double e[6]);

/* The finite-element model of a region's grid. */
typedef struct SmFe {
    uint32_t n[3], s[3];
    size_t np, ncell, ndof; /* ndof = 3 np */
    double h[3], vol;
    int nmat;
    double *ke;                             /* 576 per material */
    double *ge, *ce;                        /* thermal load (24) and energy constant per material */
    double *lam, *mu, *alpha, *rho, *yield; /* per material */
    int *emat;                              /* per cell (natural index): material, or -1 */
    unsigned char *fixed;                   /* per dof */
    double *diag;                           /* per dof (1 at fixed dofs) */
    double *mass;                           /* per node: lumped mass, kg */
    double *load; /* per dof: external loads at amplitude 1 (forces, pressures) */
} SmFe;

int sm_fe_init(SmFe *fe, const SmSetup *s, const SmConfig *cfg, char *err, size_t err_size);
void sm_fe_free(SmFe *fe);
/* y = K x (fixed dofs: y = x). */
void sm_fe_apply(const SmFe *fe, const double *x, double *y);
/* The right-hand side: loads (times load_scale), gravity per cell (m/s^2, 3 components after
 * one another over the cells, NULL: none) and the temperature rise dT per cell (NULL: none);
 * fixed dofs 0. */
void sm_fe_rhs(const SmFe *fe, double load_scale, const double *g, const double *dT, double *b);
/* Solve K u = b from the u given (warm start). 0 converged, 1 not, -1 error. */
int sm_fe_solve(const SmFe *fe, const double *b, double *u, double tol, int max_iter,
                HemSolveStats *stats);
/* Stress (xx yy zz yz xz xy) at a cell's centre, with its temperature rise. */
void sm_fe_cell_stress(const SmFe *fe, const double *u, size_t cell, double dT, double s[6]);
/* Strain energy sum_e 1/2 u K u - dT u.g + dT^2 c (J). */
double sm_fe_energy(const SmFe *fe, const double *u, const double *dT);
/* The work of the temperature change dT0 -> dT1 on the strain energy along the straight path
 * from (u0, dT0) to (u1, dT1): sum_e (dW/dT_e) dT_e by the trapezoidal rule (exact: the energy
 * is quadratic). */
double sm_fe_thermal_work(const SmFe *fe, const double *u0, const double *u1, const double *dT0,
                          const double *dT1);

/* The lowest modes (struct_modal.c): frequencies (Hz), mass-normalised shapes (ndof each),
 * participation factors and effective masses (kg) along x, y, z. */
typedef struct SmModes {
    int count, iterations, converged;
    long cg_iterations;     /* 0 when direct */
    int direct;             /* the solves were by a banded Cholesky factorisation of K + s M */
    double *freq;           /* count */
    double *participation;  /* 3 per mode */
    double *effective_mass; /* 3 per mode */
    double total_mass[3];   /* of the free unknowns, per direction */
    double *shape;          /* count x ndof */
} SmModes;

int sm_fe_modes(const SmFe *fe, int nev, double tol, int max_iter, SmModes *out, char *err,
                size_t err_size);
void sm_modes_free(SmModes *m);
/* Tests: 0 makes the modal solves use the conjugate gradients even where the banded
 * factorisation fits (1, the default, uses it there). */
void sm_modal_direct(int on);

/* Statics on the GPU (struct_gpu_fe.c): K u = b by the shared conjugate gradients. */
typedef struct SmGpuFe SmGpuFe;
SmGpuFe *sm_gpu_fe_create(const SmFe *fe, char *err, size_t err_size);
void sm_gpu_fe_destroy(SmGpuFe *g);
/* Mixed precision: residuals in double on the CPU, corrections in single precision on the
 * GPU, refined until the double-precision residual is below tol. */
int sm_gpu_fe_solve(SmGpuFe *g, const SmFe *fe, const double *b, double *u, double tol,
                    int max_iter, HemSolveStats *stats);

/* ------------------------------------------------------------------ GPU (struct_gpu.c) */

typedef struct SmGpu SmGpu;

SmGpu *sm_gpu_create(const SmModel *m, const SmConfig *cfg, char *err, size_t err_size);
void sm_gpu_destroy(SmGpu *g);
const char *sm_gpu_adapter(const SmGpu *g);
int sm_gpu_set_state(SmGpu *g, const SmModel *m, const SmState *st);
int sm_gpu_get_state(SmGpu *g, const SmModel *m, SmState *st);
uint32_t sm_gpu_steps_cap(const SmGpu *g);
/* Floats recorded per step: per probe velocity (3) and displacement (3), then per target its
 * value(s) after the step (3 floats each). */
uint32_t sm_gpu_stride(const SmGpu *g);
/* Run `steps` (<= cap) steps: amp per step and source (amp_v, amp_s - amp_s_prev). */
int sm_gpu_run(SmGpu *g, const SmModel *m, int steps, const float *amp, float *rec, char *err,
               size_t err_size);

/* ------------------------------------------------------------------ the module */

extern const HemModuleClass hem_struct_module;

void *hem_struct_prepare_config(const HemScene *s, const HemPhysicsSpec *p, const HemGridSpec *g,
                                char *err, size_t err_size);
void hem_struct_release_config(void *config);

typedef struct SmReport {
    SmAnalysis analysis;
    double time, dt;
    long steps;
    double u_max;                                 /* m: largest displacement magnitude */
    double v_max;                                 /* m/s */
    double vm_max;                                /* Pa: largest von Mises stress */
    double energy_stored, energy_in, energy_lost; /* J */
    double cp_max, cs_min;
    int on_gpu, active, nprobe, nsrc;
    size_t samples;
    int iterations;  /* static: conjugate-gradient iterations of the last solve */
    double residual; /* its relative residual */
} SmReport;

int sm_module_report(void *state, SmReport *out);
/* Static and modal analysis: the mean of displacement component c over the solid nodes of the
 * node plane nearest coordinate `at` along `axis`; the mean of stress component c over the solid
 * cells; the natural frequencies (Hz) found, and mode i's participation factors and effective
 * masses (3 each, NULL when not modal). */
double sm_module_face_mean(void *state, int axis, double at, int c);
double sm_module_mean_stress(void *state, int c);
const double *sm_module_frequencies(void *state, int *count);
const SmModes *sm_module_modes(void *state);
/* Modal analysis: write mode `mode` (1 the lowest) into the fields, scaled as mode_scale says,
 * without solving again (the app's Structures view shows the mode the scene's mode_shown names).
 * 0, or -1 when there is no such mode. */
int sm_module_show_mode(void *state, int mode);
/* Per cell of the module's grid (natural index): its material (>= 0), or -1 (void); NULL before
 * set-up. */
const int *sm_module_cell_materials(void *state);
int sm_module_probe_find(void *state, const char *name);
/* A probe's samples: 6 per sample (velocity x y z, displacement x y z), sample i at (i + 1) dt. */
const double *sm_module_probe_series(void *state, int probe, size_t *count, double *dt);
void *sm_world_module(HemWorld *w, int module, const char **name);
const SmModel *sm_module_model(void *state);
const SmConfig *sm_module_config(void *state);

#endif
