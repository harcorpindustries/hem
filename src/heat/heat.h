/*
 * Heat conduction (internal): the world module "heat" (docs/physics/heat.md).
 *
 *   rho cp dT/dt = div(k grad T) + Q
 *
 * on the cells of a region's grid, finite volumes: one temperature per cell, conductances on
 * the faces between cells (series resistances of the two half cells, so material interfaces
 * take the harmonic mean, plus a contact resistance where one is given), and boundary
 * conductances on the faces of the box and on the surfaces of bodies (cells next to cells with
 * no thermal material). Time stepping is explicit (forward Euler at the stability limit),
 * linearly implicit backward Euler or Crank-Nicolson (conjugate gradients on the variable-
 * coefficient 7-point operator, numerics/stencil.h), or a steady-state Newton solve.
 *
 * The unknown is theta = T - T0, T0 the initial temperature, so increments stay well inside
 * float precision on the GPU. The same discretisation runs on the CPU in double precision (the
 * reference, and the default for small grids) and on the GPU in float.
 *
 * Energy: every step adds the energy that crossed the boundary (consistent with the scheme, so
 * the budget closes to the linear solver's tolerance) to a per-cell compensated (Kahan) sum,
 * and the source energy to a double. stored(t) - stored(0) = sources - lost.
 */
#ifndef HEM_HEAT_HEAT_H
#define HEM_HEAT_HEAT_H

#include "hem/scene.h"
#include "hem/world.h"
#include "numerics/poisson.h"

#include <stddef.h>
#include <stdint.h>

/* HEAT_SIGMA is exact in the 2019 SI (2 pi^5 k^4 / (15 h^3 c^2) with h, k and c fixed), so it
 * did not change from the previous adjustment; ten significant digits. */
#define HEAT_SIGMA   5.670374419e-8 /* Stefan-Boltzmann constant, W/(m^2 K^4) (CODATA 2022) */
#define HEAT_MAGIC   "HEAT"         /* first bytes of a HeatSetup (a JSON string starts with {) */
#define HEAT_FACES   7              /* xmin xmax ymin ymax zmin zmax, and body surfaces */
#define HEAT_SURFACE 6

typedef enum HeatScheme {
    HEAT_EXPLICIT = 0,
    HEAT_BACKWARD_EULER,
    HEAT_CRANK_NICOLSON,
    HEAT_STEADY
} HeatScheme;

typedef enum HeatBcType {
    HEAT_BC_ADIABATIC = 0, /* also symmetry */
    HEAT_BC_TEMPERATURE,
    HEAT_BC_FLUX,
    HEAT_BC_CONVECTION,
    HEAT_BC_RADIATION,
    HEAT_BC_CONVECTION_RADIATION,
    HEAT_BC_PERIODIC,
    HEAT_BC_EXCHANGE /* surface-to-surface radiation in an enclosure */
} HeatBcType;

typedef enum HeatDevice { HEAT_DEVICE_AUTO = 0, HEAT_DEVICE_CPU, HEAT_DEVICE_GPU } HeatDevice;

/* One boundary condition, resolved (ambient and radiation temperatures in K, absolute). */
typedef struct HeatBoundary {
    HeatBcType type;
    double temperature; /* fixed temperature */
    double flux;        /* W/m^2 into the body */
    double h;           /* W/(m^2 K) */
    double ambient;     /* K: convection */
    double emissivity;  /* < 0: the material's */
    double rad_temp;    /* K: radiation sink */
} HeatBoundary;

typedef struct HeatMaterial {
    char name[HEM_NAME_MAX];
    HemProperty k, rho, cp, eps;
    double kscale[3]; /* anisotropy: conductivity along x, y, z = k * kscale */
    int varies;       /* a property is a table against temperature */
    double t_melt;    /* K: melting point (phase change), 0 for none */
    double latent;    /* J/kg: latent heat of fusion, 0 for none */
} HeatMaterial;

/* A contact resistance between two sets of cells, each an object or a material. */
typedef struct HeatContact {
    int obj[2], mat[2]; /* -1 where not used */
    double resistance;  /* m^2 K / W */
} HeatContact;

/* Everything create() needs, built from a scene by heat_prepare (or from the JSON alone). */
typedef struct HeatSetup {
    char magic[4]; /* "HEAT": this is a HeatSetup, not a JSON string */
    char *json;    /* the physics entry: options of module.heat */
    HemGridSpec grid;
    int nmat;
    HeatMaterial *mat;
    int *cell_mat;      /* per cell: material, or -1 (no thermal material: not part of it) */
    int *cell_obj;      /* per cell: object index, or -1 */
    double *cell_power; /* per cell: W from the module's own sources (NULL: none) */
    int ncontact;
    HeatContact *contact;
    int nshape;          /* the scene's shapes (meshes without their triangles): the true */
    HemShape *shape;     /* surfaces behind the cells' faces, for radiation exchange */
    int external_source; /* a coupling feeds <name>.source */
    int has_env;         /* the scene has an environment: */
    double env_temperature, env_background, env_pressure;
} HeatSetup;

/* A gray, diffuse surface element of a radiation enclosure: the face of a cell. */
typedef struct HeatPatch {
    size_t cell;
    int axis, dir, face; /* the face: axis, side (0: -, 1: +), and its boundary (0..6) */
    double area;         /* the true surface area the face stands for (cut-cell corrected) */
    double eps;
    double normal[3]; /* outward normal of the true surface there */
    double shift[3];  /* from the face to the true surface (rays start there) */
    int shape;        /* the object whose true surface it stands for (-1: the face itself) */
    int body_sign;    /* +1: the body is inside that shape; -1: outside it (a cavity) */
} HeatPatch;

/* Options and setup resolved: what the model and the steppers read. */
typedef struct HeatConfig {
    HeatScheme scheme;
    HeatDevice device;
    double t_initial; /* K: also T0, the reference of theta */
    double max_step, safety, tolerance;
    int max_iterations, newton_iterations;
    double newton_tolerance; /* K */
    double property_update;  /* K: re-evaluate properties when T moved this much (0: never) */
    int phase_change;        /* melting and solidification of materials with latent heat */
    int exchange_rays;       /* Monte Carlo rays per enclosure patch */
    unsigned exchange_seed;
    double mushy; /* K: width of the mushy zone around the melting point */
    HeatBoundary bc[HEAT_FACES];
    unsigned periodic; /* bit a: axis a periodic */
} HeatConfig;

/* The discretised problem, in double precision. */
typedef struct HeatModel {
    uint32_t n[3];
    size_t ncell;
    double h[3], vol;
    unsigned periodic;
    double t0;
    int nmat;
    HeatMaterial *mat; /* owned */
    int *cell_mat;     /* owned; -1: inactive */
    int *cell_obj;     /* owned (may be NULL) */
    double *coef;      /* 4 per cell: diag (scratch), w+x, w+y, w+z (W/K) */
    double *gb, *sb;   /* boundary: W/K to outside, W in at theta = 0 (fixed-T, convection, flux) */
    double *rc, *tr;   /* radiation: sum A eps sigma (W/K^4), effective sink temperature (K) */
    double *cv;        /* J/K (0: inactive) */
    double *p_static;  /* W per cell from the module's own sources */
    double *p;         /* W per cell now: own sources + the coupled source */
    int ncontact;
    HeatContact *contact; /* owned */
    double origin[3];     /* of the region's grid */
    int nshape;
    HemShape *shape; /* owned copy */
    HeatBoundary bc[HEAT_FACES];
    int active; /* number of active cells */
    int varies; /* some property depends on temperature */
    /* phase change (enthalpy method): latent heat of each cell (J, 0: none), its melting point
     * and the width of the mushy zone; NULL when no cell changes phase */
    double *lc, *tm;
    double mushy;
    /* radiation exchange: patches, view factors (CSR rows; column npatch: the surroundings),
     * the irradiation of each patch (W/m^2) and the radiating boundaries without exchange */
    int npatch, rays;
    uint64_t seed;
    HeatPatch *patch;
    long *patch_of; /* 6 per cell: patch of each face, or -1 */
    long *vf_row, *vf_col;
    double *vf_val, *irr;
    double *rc_bc, *rt4_bc;
} HeatModel;

/* ------------------------------------------------------------------ setup and model */

/* Parse and resolve the options (setup gives the environment and grid). */
int heat_config_parse(const HeatSetup *s, HeatConfig *cfg, char *err, size_t err_size);
/* The setup a scene gives the module named p->name on grid g (owned by the caller). */
HeatSetup *heat_prepare(const HemScene *scene, const HemPhysicsSpec *p, const HemGridSpec *g,
                        char *err, size_t err_size);
void heat_setup_free(HeatSetup *s);
/* A deep copy (create keeps its own). */
HeatSetup *heat_setup_copy(const HeatSetup *s);
/* A setup from the options alone: every cell of the grid is the `background` material, taken
 * from the built-in library. */
HeatSetup *heat_setup_from_json(const char *json, const HemGridSpec *g, char *err, size_t err_size);

/* Signed distance from p to the surface of a box, sphere or cylinder (negative inside; NAN for
 * other shapes), and the outward unit normal nearest to p (central differences of step). */
double heat_shape_sdf(const HemShape *sh, const double p[3]);
void heat_shape_normal(const HemShape *sh, const double p[3], double step, double n[3]);

int heat_model_init(HeatModel *m, const HeatSetup *s, const HeatConfig *cfg, char *err,
                    size_t err_size);
void heat_model_free(HeatModel *m);
/* Evaluate the properties at T0 + theta (NULL: T0) and rebuild the weights, the boundary
 * terms and the capacities. */
void heat_model_coefficients(HeatModel *m, const double *theta);
/* Radiation exchange (heat_radiation.c): patches and Monte Carlo view factors; emissivities
 * from the cells'; the radiosity solve that sets each patch's irradiation and so the cells'
 * radiating terms; those terms from the current irradiation; release. */
int heat_exchange_init(HeatModel *m, int rays, uint64_t seed, char *err, size_t err_size);
/* The rays of every patch (rays per patch, patch after patch): the patch each lands on, or
 * npatch for the surroundings; on the CPU, or on the GPU (heat_gpu_cast_rays). Then the view
 * factors from them (hits is sorted in place). */
int heat_exchange_cast_cpu(const HeatModel *m, int32_t *hits);
int heat_exchange_view_factors(HeatModel *m, int32_t *hits, char *err, size_t err_size);
void heat_exchange_emissivities(HeatModel *m, const double *eps_cell);
void heat_exchange_update(HeatModel *m, const double *theta, int iterations);
void heat_exchange_apply(HeatModel *m);
void heat_exchange_free(HeatModel *m);
/* Largest stable explicit step for temperatures up to t_max (K). */
double heat_model_stable_dt(const HeatModel *m, double t_max);
/* Phase change: liquid fraction of cell q at theta; its enthalpy relative to T0 (sensible
 * plus latent, J); theta from that enthalpy; the apparent capacity dH/dT (J/K). */
double heat_liquid_fraction(const HeatModel *m, size_t q, double theta);
double heat_enthalpy(const HeatModel *m, size_t q, double theta);
double heat_theta_of(const HeatModel *m, size_t q, double enthalpy);
double heat_capacity_apparent(const HeatModel *m, size_t q, double theta);

/* ------------------------------------------------------------------ CPU stepper (heat_cpu.c) */

typedef struct HeatStepStats {
    int iterations;      /* linear solver iterations (summed over Newton steps) */
    double rel_residual; /* of the last solve */
    int newton;          /* Newton iterations (steady) */
    int substeps;        /* explicit sub-steps */
    int converged;
} HeatStepStats;

/* Net power into each cell at theta (W), its boundary part fb and the radiation derivative hr
 * (W/K); writes the implicit diagonal cv s + beta (sum of weights + gb + hr) into m->coef for
 * s = 1/dt (0: steady) and weight beta (1 on cells that take no part). */
void heat_cpu_net(HeatModel *m, const double *theta, double s, double beta, double *net, double *fb,
                  double *hr);
/* One step of dt (explicit: sub-steps at the stability limit). energy_boundary gets the energy
 * that crossed the boundary (J, added), energy_source the source energy. */
int heat_cpu_step(HeatModel *m, const HeatConfig *cfg, double *theta, double dt, double *acc,
                  double *acc_c, double *energy_source, HeatStepStats *st, char *err,
                  size_t err_size);
/* The same with phase change: the enthalpy H (J per cell, relative to T0) is the state, theta
 * follows from it; implicit steps iterate Newton with enthalpy correction. */
int heat_cpu_step_enthalpy(HeatModel *m, const HeatConfig *cfg, double *theta, double *enthalpy,
                           double dt, double *acc, double *acc_c, double *energy_source,
                           HeatStepStats *st, char *err, size_t err_size);

/* ------------------------------------------------------------------ GPU stepper (heat_gpu.c) */

typedef struct HeatGpu HeatGpu;

/* NULL with a message when there is no GPU (the caller falls back to the CPU). */
HeatGpu *heat_gpu_create(const HeatModel *m, char *err, size_t err_size);
void heat_gpu_destroy(HeatGpu *g);
/* Upload the model's coefficients, capacities and boundary terms / its source powers. */
int heat_gpu_upload_model(HeatGpu *g, const HeatModel *m);
int heat_gpu_upload_power(HeatGpu *g, const HeatModel *m);
int heat_gpu_set_state(HeatGpu *g, const float *theta, const float *acc2);
int heat_gpu_get_theta(HeatGpu *g, float *theta);
int heat_gpu_get_acc(HeatGpu *g, float *acc2);
/* Phase change: the enthalpy per cell (J relative to T0). */
int heat_gpu_set_enthalpy(HeatGpu *g, const float *h);
int heat_gpu_set_enthalpy_d(HeatGpu *g, const double *h, size_t n);
int heat_gpu_get_enthalpy(HeatGpu *g, float *h);
int heat_gpu_step(HeatGpu *g, const HeatModel *m, const HeatConfig *cfg, double dt,
                  double *energy_source, HeatStepStats *st, char *err, size_t err_size);
const char *heat_gpu_adapter(const HeatGpu *g);
/* Radiation exchange: the same rays as heat_exchange_cast_cpu, on the GPU. */
int heat_gpu_cast_rays(HeatGpu *g, const HeatModel *m, int32_t *hits, char *err, size_t err_size);

/* ------------------------------------------------------------------ the module (heat_module.c) */

/* The class. Its configuration is a HeatSetup (from hem_heat_prepare_config), or the JSON of
 * the physics entry alone (then every cell is the library material named by 'background'). */
extern const HemModuleClass hem_heat_module;

/* The module kind's hooks (world/modules.h): the configuration a scene gives a heat module on
 * its region's grid, and its release. */
void *hem_heat_prepare_config(const HemScene *s, const HemPhysicsSpec *p, const HemGridSpec *g,
                              char *err, size_t err_size);
void hem_heat_release_config(void *config);

/* What a heat module reports beyond the energy budget (for tools and tests). */
typedef struct HeatReport {
    double t_min, t_max, t_mean; /* K over active cells */
    double power_source;         /* W into the cells from sources now */
    double power_boundary;       /* W into the body through its boundaries now */
    double energy_boundary;      /* J into the body through its boundaries so far */
    double energy_source;        /* J from sources so far */
    double energy_stored;        /* J relative to T0 */
    long steps;                  /* module steps */
    HeatStepStats last;          /* the last step */
    int on_gpu;
    int active;             /* cells taking part */
    double stable_dt;       /* explicit stability limit now */
    double liquid_fraction; /* phase change: mean over the cells that melt (NAN: none) */
} HeatReport;

int heat_module_report(void *state, HeatReport *out);
/* The state of module `module` of a world when it is a heat module (its name in *name), else
 * NULL. */
void *heat_world_module(HemWorld *w, int module, const char **name);
/* Temperature (K) at a point of the region (cell value, inactive cells give NAN). */
double heat_module_probe(void *state, const double p[3]);

#endif
