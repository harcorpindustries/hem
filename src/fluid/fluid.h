/*
 * Fluid flow (internal): the world module "fluid" (docs/physics/fluids.md).
 *
 * The lattice Boltzmann method on the cells of a region's grid: each cell holds Q particle
 * distributions f_i (D3Q19 or D3Q27 velocity sets) that stream to the neighbouring cells and
 * relax towards the local equilibrium,
 *
 *   f_i(x + c_i, t + 1) = f_i(x, t) - omega (f_i - f_i^eq) + F_i        (lattice units)
 *
 * which recovers the weakly compressible Navier-Stokes equations with kinematic viscosity
 * nu = (1 / omega - 1/2) / 3 (in lattice units: cells and steps). Collisions are BGK (one
 * relaxation time), TRT (two, with the "magic" parameter that puts walls exactly half way) or
 * regularised (the non-equilibrium part projected onto its second-order Hermite moment, for
 * stability at high Reynolds numbers); large-eddy turbulence models (Smagorinsky, WALE) raise
 * the relaxation time cell by cell; forces enter by Guo's scheme.
 *
 * Distributions are stored as deviations from the rest equilibrium (f_i - w_i), so the
 * increments stay well inside float precision on the GPU.
 * Each step pulls the post-collision values of the step before from the upstream cells
 * (streaming), applies the boundary conditions where the upstream cell is a wall or outside the
 * box, collides and stores the post-collision values: one fused kernel, local except for a
 * one-cell halo, the same on the CPU (double precision, the reference) and on the GPU
 * (shaders/lbm.wgsl).
 *
 * Boundaries: walls half way between cells (bounce-back), curved walls at their exact place on
 * each link (Bouzidi's interpolation), moving walls and rotating bodies, velocity inlets
 * (bounce-back of a moving wall), pressure outlets (anti-bounce-back), zero-gradient outflow,
 * symmetry (specular reflection), periodic faces, and a log-law wall function that lets the
 * wall slip by what the law of the wall says the unresolved layer carries.
 *
 * Physical units: the region's cells are the lattice spacing (they must be cubes); the time
 * step comes from the velocity scale and a target lattice Mach number, checked against the
 * relaxation time the fluid's viscosity then needs, and refused with a clear message when the
 * flow would be unstable.
 */
#ifndef HEM_FLUID_FLUID_H
#define HEM_FLUID_FLUID_H

#include "hem/scene.h"
#include "hem/world.h"

#include <stddef.h>
#include <stdint.h>

#define FL_MAGIC       "FLUI" /* first bytes of an FlSetup (a JSON string starts with {) */
#define FL_QMAX        27     /* directions of the largest lattice */
#define FL_MAX_SLOTS   64     /* distinct surface conditions */
#define FL_MAX_MATS    255    /* fluid materials in one region */
#define FL_CS2         (1.0 / 3.0)
#define FL_MAX_SCALARS 8 /* passive scalars of one module */
#define FL_MAX_FIELDS  9 /* advection-diffusion fields: temperature and the scalars */
#define FL_TQ          7 /* D3Q7: directions of the advection-diffusion lattice */

typedef enum FlLattice { FL_D3Q19 = 0, FL_D3Q27 } FlLattice;
typedef enum FlCollision { FL_BGK = 0, FL_TRT, FL_REGULARIZED } FlCollision;
typedef enum FlTurbulence { FL_LES_NONE = 0, FL_LES_SMAGORINSKY, FL_LES_WALE } FlTurbulence;
typedef enum FlDevice { FL_DEVICE_AUTO = 0, FL_DEVICE_CPU, FL_DEVICE_GPU } FlDevice;
/* The flow solver: lattice Boltzmann (weakly compressible) or incompressible projection on a
 * staggered grid (fluid_proj.c). */
typedef enum FlSolver { FL_SOLVER_LBM = 0, FL_SOLVER_PROJECTION, FL_SOLVER_COMPRESSIBLE } FlSolver;
/* The compressible solver (fluid_comp.c): equations, reconstruction, limiter, Riemann solver and
 * time integration. */
typedef enum FlEquations { FL_EQ_NAVIER_STOKES = 0, FL_EQ_EULER } FlEquations;
typedef enum FlReconstruction {
    FL_RECON_MUSCL = 0,
    FL_RECON_WENO5,
    FL_RECON_FIRST
} FlReconstruction;
typedef enum FlLimiter { FL_LIMITER_VAN_LEER = 0, FL_LIMITER_MINMOD, FL_LIMITER_MC } FlLimiter;
typedef enum FlRiemann { FL_RIEMANN_HLLC = 0, FL_RIEMANN_HLL, FL_RIEMANN_RUSANOV } FlRiemann;
typedef enum FlTimeScheme { FL_RK_SSP3 = 0, FL_RK_SSP2 } FlTimeScheme;
/* How the projection solver advects heat and scalars: central (second order, not bounded) or
 * van Leer's limited upwind-biased values (second order where smooth, no new extrema). */
typedef enum FlAdvection { FL_ADVECTION_VAN_LEER = 0, FL_ADVECTION_CENTRAL } FlAdvection;

/* Conditions of the faces of the box, in order of precedence where faces meet (an edge between
 * a wall and an inlet is a wall). */
typedef enum FlFaceType {
    FL_FACE_WALL = 0,
    FL_FACE_VELOCITY,
    FL_FACE_PRESSURE,
    FL_FACE_OUTFLOW,
    FL_FACE_SYMMETRY,
    FL_FACE_PERIODIC
} FlFaceType;

typedef enum FlProfile { FL_PROFILE_UNIFORM = 0, FL_PROFILE_PARABOLIC } FlProfile;

/* Temperature: none (isothermal), carried with Boussinesq buoyancy, or carried passively. */
typedef enum FlThermal { FL_THERMAL_NONE = 0, FL_THERMAL_BOUSSINESQ, FL_THERMAL_PASSIVE } FlThermal;

/* Conditions of an advection-diffusion field (temperature, scalars) where a link leaves the
 * fluid: no flux (bounce-back), a value (anti-bounce-back), a flux into the fluid, the value of
 * a coupled field (temperature: the solid's), zero gradient (open faces). */
typedef enum FlTBc {
    FL_TBC_ZERO_FLUX = 0,
    FL_TBC_VALUE,
    FL_TBC_FLUX,
    FL_TBC_COUPLED,
    FL_TBC_ZERO_GRADIENT
} FlTBc;

typedef enum FlGravity { FL_GRAVITY_ENVIRONMENT = 0, FL_GRAVITY_FIXED, FL_GRAVITY_NONE } FlGravity;

/* ------------------------------------------------------------------ lattice */

typedef struct FlLatticeDef {
    int q;
    int c[FL_QMAX][3];
    double w[FL_QMAX];
    int opp[FL_QMAX];
    int refl[3][FL_QMAX]; /* the direction with the component along axis a reversed */
} FlLatticeDef;

/* The velocity set (D3Q27 lists D3Q19's directions first, in the same order; the opposite of
 * direction i > 0 is i + 1 for odd i, i - 1 for even i). */
void fl_lattice_get(FlLattice l, FlLatticeDef *out);

/* ------------------------------------------------------------------ set-up */

/* A fluid material: its properties at the reference state. */
typedef struct FlMaterial {
    char name[HEM_NAME_MAX];
    double rho;               /* kg/m^3 */
    double mu;                /* Pa s */
    double nu;                /* m^2/s */
    double k;                 /* W/(m K) (0: not given) */
    double cp;                /* J/(kg K) (0: not given) */
    double beta;              /* 1/K: volumetric thermal expansion (0: not given) */
    int gas;                  /* an ideal gas: beta = 1 / T */
    double gamma, molar_mass; /* of an ideal gas (1, kg/mol; 0: not given) */
    int ambient;
} FlMaterial;

/* A wall link: fluid cell `cell`, direction `dir` (its upstream cell is a wall), the fraction
 * q of the link from the fluid cell centre to the wall (0, 1], and the wall's object (-1:
 * none, the background). Directions follow D3Q27's numbering. */
typedef struct FlLink {
    uint32_t cell;
    uint8_t dir;
    float q;
    int obj;
} FlLink;

/* Everything create() needs, built from a scene by fl_prepare (or from the JSON alone). */
typedef struct FlSetup {
    char magic[4]; /* "FLUI": this is an FlSetup, not a JSON string */
    char *json;    /* the physics entry: options of module.fluid */
    HemGridSpec grid;
    int nmat;
    FlMaterial *mat;
    int *cell_mat; /* per cell: fluid material >= 0, or -1 (a wall) */
    int *cell_obj; /* per cell: object index, or -1 */
    int nlink;
    FlLink *link; /* sorted by cell, then direction */
    int has_env;
    double env_pressure, env_temperature, env_density;
    int env_nspecies;
    char env_species[16][16];
    double env_fraction[16];
    double env_gravity[3];
    int coupled_wall_t; /* a coupling feeds <name>.wall_temperature */
    int coupled_force;  /* a coupling feeds <name>.force_density (particles' drag) */
    /* objects of the scene: names, centres and bounds (entities the options reference) */
    int nobj;
    char (*obj_name)[HEM_NAME_MAX];
    double (*obj_lo)[3], (*obj_hi)[3];
    char (*obj_mat)[HEM_NAME_MAX];
    char bg_name[HEM_NAME_MAX]; /* the background: a material, "environment" or "none" */
} FlSetup;

/* One face of the box, resolved (velocities in m/s, pressure in Pa gauge). */
typedef struct FlFace {
    FlFaceType type;
    FlProfile profile;
    double velocity[3];
    double pressure;
    double ramp;   /* s */
    double sponge; /* m: thickness of the absorbing layer of an open face */
    int wall_function;
    /* advection-diffusion fields (temperature first, then the scalars): condition and value
     * (K or W/m^2 for temperature; the scalar's unit, or its unit times m/s for a flux) */
    FlTBc t_type[FL_MAX_FIELDS];
    double t_value[FL_MAX_FIELDS];
} FlFace;

/* A surface condition (walls of bodies), resolved. */
typedef struct FlSlot {
    int obj;                /* -1: any */
    char mat[HEM_NAME_MAX]; /* "": any */
    int all;                /* every surface */
    int bouzidi;            /* interpolated (curved) wall */
    int wall_function;      /* log-law wall function */
    double velocity[3];     /* m/s */
    double angular[3];      /* rad/s about centre */
    double centre[3];       /* m */
    double ramp;            /* s */
    FlTBc t_type[FL_MAX_FIELDS];
    double t_value[FL_MAX_FIELDS];
} FlSlot;

typedef struct FlForceDef {
    char name[HEM_NAME_MAX];
    int obj;                /* -1: by material */
    char mat[HEM_NAME_MAX]; /* "" with obj -1: every wall */
    double area, length, velocity;
    int drag_axis, lift_axis;
} FlForceDef;

typedef struct FlProbeDef {
    char name[HEM_NAME_MAX];
    double pos[3];
} FlProbeDef;

typedef struct FlPlaneDef {
    char name[HEM_NAME_MAX];
    int axis;
    double position;
} FlPlaneDef;

/* A passive scalar (smoke, humidity, a pollutant). */
typedef struct FlScalarDef {
    char name[HEM_NAME_MAX];
    char unit[32];
    double diffusivity; /* m^2/s */
    double initial;
    double schmidt_t; /* turbulent Schmidt number */
} FlScalarDef;

/* Where a source or an initial condition acts: an object's cells, a box, or a point. */
typedef struct FlPlace {
    int obj; /* >= 0: the object's cells */
    int box; /* lo .. hi */
    double lo[3], hi[3];
    int point; /* the cell at lo */
} FlPlace;

/* A source of heat (field 0, W) or of a scalar (field 1 + k, its unit times m^3/s). */
typedef struct FlSourceDef {
    char name[HEM_NAME_MAX];
    int field;
    FlPlace at;
    double rate;
} FlSourceDef;

/* An initial condition over a place: temperature (K, 0: none), velocity, scalar values. */
typedef struct FlInitDef {
    FlPlace at;
    double temperature;
    double pressure; /* Pa absolute (compressible solver; 0: none) */
    int has_velocity;
    double velocity[3];
    unsigned scalar_set; /* bit k: scalar k given */
    double scalar[FL_MAX_SCALARS];
} FlInitDef;

/* Options resolved: what the model and the steppers read. */
typedef struct FlConfig {
    FlSolver solver;
    double cfl;            /* projection: Courant number of the velocity scale */
    double p_tolerance;    /* projection: relative residual of the pressure solve */
    int p_iterations;      /* projection: most preconditioned CG iterations per step */
    FlAdvection advection; /* projection: of heat and scalars */
    FlEquations equations; /* compressible */
    FlReconstruction reconstruction;
    FlLimiter limiter;
    FlRiemann riemann;
    FlTimeScheme time_scheme;
    FlDevice device;
    FlLattice lattice;
    FlCollision collision;
    double magic;
    FlTurbulence turbulence;
    double c_smag, c_wale;
    double velocity_scale, length_scale, mach, mach_limit, min_tau, max_tau, time_step;
    double temperature, pressure;
    double initial_velocity[3];
    double body_force[3]; /* m/s^2 */
    double sample_interval, average_start;
    long max_samples;
    FlFace face[6];
    unsigned periodic;
    int nslot;
    FlSlot slot[FL_MAX_SLOTS];
    int nforce;
    FlForceDef *force;
    int nprobe;
    FlProbeDef *probe;
    int nplane;
    FlPlaneDef *plane;
    /* heat and scalars */
    FlThermal thermal;
    double t_gradient[3]; /* K/m: initial temperature gradient about the region's centre */
    double t_noise;       /* K: amplitude of a random initial perturbation */
    uint32_t seed;
    double expansion; /* 1/K (0: from the fluid) */
    double prandtl_t; /* turbulent Prandtl number */
    FlGravity gravity;
    double gravity_vector[3];
    int nscalar;
    FlScalarDef scalar[FL_MAX_SCALARS];
    int nsource;
    FlSourceDef *source;
    int ninit;
    FlInitDef *init;
} FlConfig;

/* ------------------------------------------------------------------ the model (lattice units) */

/* The scales between lattice and SI units. */
typedef struct FlUnits {
    double dx, dt; /* m, s */
    double rho0;   /* kg/m^3: the reference density (the background fluid's) */
    double p0;     /* Pa: the reference pressure */
    double u_lat;  /* lattice velocity of the velocity scale */
    double u_scale, l_scale;
    double tau0;   /* relaxation time of the background fluid */
    double t0;     /* K: the reference temperature (theta = T - t0) */
    double rhocp0; /* J/(m^3 K) of the reference fluid */
} FlUnits;

/* Per-cell information word (FlModel.info): bits 0-1 the kind, bits 8-15 the fluid material. */
#define FL_KIND_FLUID 0u
#define FL_KIND_SOLID 1u

/* The discretised problem. Coordinates are cell indices; the centre of cell (i, j, k) is at
 * (i + 1/2, j + 1/2, k + 1/2) in lattice units from the region's origin. */
typedef struct FlModel {
    uint32_t n[3];
    size_t ncell;
    int q;
    FlLatticeDef lat;
    FlUnits units;
    unsigned periodic;
    FlCollision collision;
    double magic;
    FlTurbulence turbulence;
    double c_les;    /* Smagorinsky or WALE constant */
    double force[3]; /* body acceleration, lattice units */
    double *sponge;  /* per cell: what the absorbing layers add to tau, or NULL */
    uint32_t *info;
    uint32_t *mask;  /* per cell: bit i set when the upstream cell along i is a wall link */
    uint32_t *lbase; /* per cell: its first link (links of the set mask bits, in order) */
    int nlink;
    float *lq;       /* per link: the fraction q */
    uint16_t *lslot; /* per link: its surface condition */
    int *lobj;       /* per link: the wall's object */
    uint32_t *lcell; /* per link: its cell */
    uint8_t *ldir;   /* per link: its direction */
    int nmat;
    double omega[FL_MAX_MATS]; /* 1 / tau of each fluid material */
    int nslot;
    /* surface slots in lattice units: bouzidi, wall_function, velocity, angular, centre, ramp
     * (steps) */
    struct {
        int bouzidi, wall_function;
        double v[3], w[3], c[3], ramp;
    } slot[FL_MAX_SLOTS];
    /* faces in lattice units: velocity, density of the pressure, ramp (steps) */
    struct {
        FlFaceType type;
        FlProfile profile;
        int wall_function;
        double v[3], rho, ramp;
    } face[6];
    int active; /* fluid cells */
    /* forces: per definition, its links */
    int nforce;
    int *force_first, *force_count, *force_link;
    /* probes: 8 cells and weights each */
    int nprobe;
    uint32_t (*probe_cell)[8];
    double (*probe_w)[8];
    /* advection-diffusion fields (D3Q7): temperature (when thermal) then the scalars */
    int nd;                                     /* fields */
    int thermal;                                /* FlThermal */
    int field0;                                 /* scalar k is field field0 + k */
    double omega_g[FL_MAX_FIELDS][FL_MAX_MATS]; /* 1 / tau of each field in each material */
    double turb_g[FL_MAX_FIELDS];               /* 4 / (turbulent Prandtl or Schmidt number) */
    double beta[FL_MAX_MATS];                   /* 1/K of each material */
    double rhocp[FL_MAX_MATS];                  /* J/(m^3 K) of each material */
    double *grav;                               /* per cell: gravity (lattice), 3 n; or NULL */
    double *fext; /* per cell: coupled force density f dt^2 / (rho0 dx) (lattice), 3 n; or NULL */
    struct {
        FlTBc type[FL_MAX_FIELDS];
        double value[FL_MAX_FIELDS]; /* theta (K) or a value; per link per step for a flux */
    } tface[6], tslot[FL_MAX_SLOTS];
    double *gsrc;       /* per field and cell: the source per step (nd n), or NULL */
    double *wall_theta; /* per cell: the coupled wall temperature, theta (n), or NULL */
    int nwall;          /* solid cells next to the fluid across a face (for their heat) */
    uint32_t *wall_cell;
} FlModel;

/* Macroscopic values per cell kept by the steppers (component after component): rho - 1, ux,
 * uy, uz (lattice), the viscous dissipation 2 rho nu_eff S:S, then each advection-diffusion
 * field (theta for temperature). FL_MAC + nd of them. */
#define FL_MAC     5
#define FL_NMAC(m) (FL_MAC + (m)->nd)

/* ------------------------------------------------------------------ set-up (fluid_setup.c) */

/* Parse and resolve the options (the setup gives the environment and objects). */
int fl_config_parse(const FlSetup *s, FlConfig *cfg, char *err, size_t err_size);
void fl_config_free(FlConfig *cfg);
/* The setup a scene gives the module named p->name on grid g (owned by the caller). */
FlSetup *fl_prepare(const HemScene *scene, const HemPhysicsSpec *p, const HemGridSpec *g, char *err,
                    size_t err_size);
void fl_setup_free(FlSetup *s);
FlSetup *fl_setup_copy(const FlSetup *s);
/* A setup from the options alone: every cell is the background fluid. */
FlSetup *fl_setup_from_json(const char *json, const HemGridSpec *g, char *err, size_t err_size);

/* The lattice scales for this setup and configuration (time step, relaxation time), with the
 * stability checks; 0, or -1 with a message saying what to change. */
int fl_choose_units(const FlSetup *s, const FlConfig *cfg, FlUnits *u, char *err, size_t err_size);
/* Build the model. */
int fl_model_init(FlModel *m, const FlSetup *s, const FlConfig *cfg, char *err, size_t err_size);
/* Is cell q in the place (an object's cells, a box of cell centres, a point's cell)? */
int fl_place_has(const FlSetup *s, const FlPlace *pl, size_t q);
void fl_model_free(FlModel *m);

/* ------------------------------------------------------------------ steppers (fluid_cpu.c) */

/* Distributions (deviations f_i - w_i, direction after direction: f[i * ncell + q]) and
 * macroscopic values (FL_MAC * ncell), double on the CPU. */
typedef struct FlState {
    double *f[2];   /* post-collision distributions: [cur] is the latest */
    double *g[2];   /* advection-diffusion distributions: g[(k * 7 + i) * ncell + q] */
    double *mac[2]; /* macroscopic values of the latest step [cur] and the one before */
    int cur;
} FlState;

int fl_state_alloc(FlState *st, const FlModel *m);
void fl_state_free(FlState *st);
/* Equilibrium at density 1 and velocity u (lattice) everywhere in the fluid, and the fields at
 * their values theta[k] (NULL: zero). */
void fl_state_init(const FlModel *m, FlState *st, const double u[3]);
/* Set cell q to equilibrium at velocity u and field values val[0 .. nd) (initial conditions). */
void fl_state_set_cell(const FlModel *m, FlState *st, size_t q, const double u[3],
                       const double *val);
/* Equilibrium deviation f_i^eq - w_i of direction i. */
double fl_feq(const FlLatticeDef *lat, int i, double rho, const double u[3]);

/* One step on the CPU: from st->f[cur] to the other buffer, then cur flips. `step` is the
 * number of steps taken before (ramps). pool: a HemPool or NULL. */
void fl_cpu_step(const FlModel *m, FlState *st, long step, void *pool);
/* The force (lattice units) the fluid exerts on the links of force definition k during the step
 * just taken (call after fl_cpu_step: it reads the input of that step). */
void fl_cpu_force(const FlModel *m, const FlState *st, int k, long step, double out[3]);
/* Probe values (rho - 1, ux, uy, uz) interpolated from the latest macroscopic values. */
void fl_probe_values(const FlModel *m, const double *mac, int k, double out[4]);
/* The heat (J) the step just taken carried from the fluid into each solid cell of the wall list
 * (added to acc[0 .. nwall)); call after fl_cpu_step. */
void fl_cpu_wall_heat(const FlModel *m, const FlState *st, long step, double *acc);

/* The law of the wall: the friction velocity u_tau (lattice) for a tangential speed u at
 * distance y from a wall in a fluid of kinematic viscosity nu (viscous sublayer below
 * y+ = 11.81, log law above), and the slip speed the wall takes so a half-way wall gives that
 * shear. */
double fl_wall_utau(double u, double y, double nu);
double fl_wall_slip(double u, double y, double nu);

/* ------------------------------------------------------------------ GPU (fluid_gpu.c) */

typedef struct FlGpu FlGpu;

/* NULL with a message when there is no GPU (the caller falls back to the CPU). */
FlGpu *fl_gpu_create(const FlModel *m, char *err, size_t err_size);
void fl_gpu_destroy(FlGpu *g);
const char *fl_gpu_adapter(const FlGpu *g);
/* Upload / download the whole state (floats on the GPU; the CPU's cur buffer). */
int fl_gpu_set_state(FlGpu *g, const FlModel *m, const FlState *st);
int fl_gpu_get_state(FlGpu *g, const FlModel *m, FlState *st);
/* Steps per batch, and floats recorded per sample: per probe 4, per force definition 3. */
uint32_t fl_gpu_batch_cap(const FlGpu *g);
uint32_t fl_gpu_stride(const FlGpu *g);
/* Run `steps` steps from step number `first`; sample[s] != 0 records after step s (into the
 * next row of rec). The number of rows written goes to *rows. */
int fl_gpu_run(FlGpu *g, const FlModel *m, long first, int steps, const uint8_t *sample, float *rec,
               int *rows, char *err, size_t err_size);
/* The latest macroscopic values (FL_NMAC * ncell floats). */
int fl_gpu_get_mac(FlGpu *g, const FlModel *m, float *mac);
/* The heat carried into the wall cells since the last call (J per wall cell, then zeroed). */
int fl_gpu_take_wall_heat(FlGpu *g, const FlModel *m, double *acc);
/* Set the GPU's wall heat accumulators (a restore). */
int fl_gpu_set_wall_heat(FlGpu *g, const FlModel *m, const double *acc);
/* Upload what fields from other modules set in the model: the gravity of the buoyancy and the
 * coupled wall temperatures. */
int fl_gpu_upload_fields(FlGpu *g, const FlModel *m);

/* ------------------------------------------------------------------ the module (fluid_module.c) */

extern const HemModuleClass hem_fluid_module;

void *hem_fluid_prepare_config(const HemScene *s, const HemPhysicsSpec *p, const HemGridSpec *g,
                               char *err, size_t err_size);
void hem_fluid_release_config(void *config);

/* What a fluid module reports (SI units). */
typedef struct FlForceReport {
    char name[HEM_NAME_MAX];
    double force[3]; /* N, now */
    double mean[3];  /* N, averaged since average_start */
    double cd, cl;   /* of the mean force */
    double cd_now, cl_now;
    double strouhal; /* from the lift's period since average_start (0: not periodic yet) */
    double area, length, velocity;
} FlForceReport;

typedef struct FlPlaneReport {
    char name[HEM_NAME_MAX];
    double flow;                         /* m^3/s along the axis */
    double mass_flow;                    /* kg/s */
    double mean_velocity, mean_pressure; /* m/s, Pa gauge */
    double area;                         /* m^2 of fluid */
} FlPlaneReport;

typedef struct FlReport {
    double time, dt; /* s */
    long steps;
    double dx, tau, nu;    /* m, lattice relaxation time, m^2/s */
    double rho0, p0;       /* kg/m^3, Pa */
    double velocity_scale; /* m/s */
    double length_scale;   /* m */
    double reynolds;
    double mach_max;              /* now, of the fastest cell */
    double u_max;                 /* m/s now */
    double p_min, p_max;          /* Pa gauge */
    double mass, mass_initial;    /* kg in the region */
    double mass_inflow;           /* kg that came in through open faces so far (net) */
    double kinetic_energy;        /* J */
    int pressure_iterations;      /* projection: of the last step's pressure solve */
    double pressure_residual;     /* projection: its relative residual */
    double divergence;            /* projection: largest |div u| dt over the cells */
    double compression_energy;    /* J: p'^2 / (2 rho0 c_s^2) over the fluid (acoustic) */
    double energy_in;             /* J: work of body forces and net energy flux in through faces */
    double dissipated;            /* J: viscous dissipation so far */
    double power_in, dissipation; /* W now */
    double t_min, t_max, t_mean;  /* K over the fluid (thermal) */
    double heat_to_walls;         /* W into solid bodies now (over the last window) */
    double heat_to_walls_total;   /* J so far */
    double thermal_energy;        /* J: rho cp (T - t0) over the fluid */
    /* compressible: the density range (kg/m^3), the total energy (J) and momentum (kg m/s) of
     * the fluid, the gas's heat capacity ratio and reference sound speed (m/s) */
    int compressible;
    double rho_min, rho_max;
    double energy_total, momentum[3]; /* momentum: every solver */
    double gamma, sound_speed;
    /* a coupled force density (the drag of particles): its integral now (N) */
    int external;
    double external_force[3];
    int on_gpu;
    int active;
    int nforce, nplane, nprobe;
    const FlForceReport *force;
    const FlPlaneReport *plane;
    size_t samples;
} FlReport;

/* The report (its arrays live in the module until the next call). 0, or -1. */
int fl_module_report(void *state, FlReport *out);
/* A probe's series: index by name (-1: none); samples of (ux, uy, uz, p) in m/s and Pa gauge at
 * times t_i (s). */
int fl_module_probe_find(void *state, const char *name);
const double *fl_module_probe_series(void *state, int probe, size_t *count);
/* A force's series: samples of (Fx, Fy, Fz) in N. */
int fl_module_force_find(void *state, const char *name);
const double *fl_module_force_series(void *state, int force, size_t *count);
/* Times of the samples (s). */
const double *fl_module_sample_times(void *state, size_t *count);
/* Velocity (m/s) and gauge pressure (Pa) at a point now (nearest cell; NAN in walls). */
int fl_module_value_at(void *state, const double p[3], double u[3], double *pressure);
const FlModel *fl_module_model(void *state);
const FlConfig *fl_module_config(void *state);
/* The latest macroscopic values (FL_NMAC * ncell, lattice units). */
int fl_module_mac(void *state, double **mac);
/* The projection solver of a module (NULL: solver lbm). */
struct FlProj *fl_module_proj(void *state);
/* Index of the field of scalar `name` (-1: none), and temperature (K) at a point now. */
int fl_module_scalar_find(void *state, const char *name);
double fl_module_temperature_at(void *state, const double p[3]);
/* ------------------------------------------------------------------ projection solver */

typedef struct FlProj FlProj;
/* The solver of a model (its faces, masks and multigrid levels); tol and max_iter for the
 * pressure solve. NULL with a message. */
FlProj *fl_proj_create(const FlModel *m, double tol, int max_iter, int advection, char *err,
                       size_t err_size);
void fl_proj_destroy(FlProj *p);
/* Face velocities from the cell-centred ones of mac (lattice units). */
void fl_proj_init(FlProj *p, const double *mac);
/* One step; the macroscopic values (rho - 1 = p / c_s^2, velocity, dissipation) into mac. 0, 1
 * when the pressure solve stopped short of its tolerance, -1 on failure. */
int fl_proj_step(FlProj *p, double *mac);
/* Solve the masked Poisson problem A x = rhs (A = -Laplacian on the fluid cells, Neumann at
 * walls, Dirichlet at open faces) by MGPCG from x. 0 converged, 1 not, -1 failure. */
int fl_proj_poisson(FlProj *p, const double *rhs, double *x);
int fl_proj_iterations(const FlProj *p, double *residual);
/* The pressure operator's coefficients (4 per cell, numerics/stencil.h) and its multigrid. */
struct HemStencilMg;
const double *fl_proj_operator(const FlProj *p, const struct HemStencilMg **mg);
double fl_proj_divergence(const FlProj *p);
/* Force on the walls of force definition k, lattice units (pressure and viscous shear). */
void fl_proj_force(FlProj *p, int k, double out[3]);
size_t fl_proj_state_size(const FlProj *p);
void fl_proj_pack(const FlProj *p, double *dst);
void fl_proj_unpack(FlProj *p, const double *src, double *mac);
/* The heat and scalar fields with their previous right sides (doubles), for checkpoints. */
size_t fl_proj_fields_size(const FlProj *p);
void fl_proj_pack_fields(const FlProj *p, double *dst);
void fl_proj_unpack_fields(FlProj *p, const double *src);
/* Add the heat (J) carried into each wall cell since the last call to acc[0 .. nwall). */
void fl_proj_take_wall_heat(FlProj *p, double *acc);

/* The projection solver's arrays, for its GPU twin (fluid_proj_gpu.c), which keeps its state in
 * step with them on upload and download. */
typedef struct FlProjView {
    uint32_t n[3], nf[3];
    int per[3];
    size_t nc, fcount[3];
    double *u[3], *ro[3], *p;
    const uint8_t *fix[3];
    const double *nu;
    int nd;
    double *phi[FL_MAX_FIELDS], *so[FL_MAX_FIELDS];
    const double *dif[FL_MAX_FIELDS];
    int scheme;
    int *have_old;
    double *t;
    double tol;
    int max_iter;
    int *last_iter;
    double *last_res;
    const double *coef;
    const struct HemStencilMg *mg;
} FlProjView;
void fl_proj_view(FlProj *p, FlProjView *v);
/* The macroscopic values from the solver's state (after a download). */
void fl_proj_refresh_mac(FlProj *p, double *mac);

typedef struct FlProjGpu FlProjGpu;
/* The projection solver on the GPU: kernels for the momentum, the heat and scalars, the
 * projection and the records (shaders/fluid_proj.wgsl), the pressure correction by the shared
 * numerics' multigrid-preconditioned conjugate gradients, in single precision. NULL with a
 * message when there is no GPU. */
FlProjGpu *fl_proj_gpu_create(const FlModel *m, FlProj *p, char *err, size_t err_size);
void fl_proj_gpu_destroy(FlProjGpu *g);
const char *fl_proj_gpu_adapter(const FlProjGpu *g);
/* The CPU solver's state to the GPU, and back. */
int fl_proj_gpu_upload(FlProjGpu *g);
int fl_proj_gpu_download(FlProjGpu *g);
/* Floats recorded per sample (4 per probe, 3 per force definition) and rows per call. */
uint32_t fl_proj_gpu_stride(const FlProjGpu *g);
uint32_t fl_proj_gpu_batch_cap(const FlProjGpu *g);
/* `steps` steps; sample[s] != 0 records after step s into the next row of rec. 0, 1 when a
 * pressure solve stopped short of its tolerance, -1 on failure (with a message). */
int fl_proj_gpu_run(FlProjGpu *g, int steps, const uint8_t *sample, float *rec, int *rows,
                    char *err, size_t err_size);
/* The latest macroscopic values (FL_NMAC * ncell floats). */
int fl_proj_gpu_get_mac(FlProjGpu *g, float *mac);
/* The heat carried into the wall cells since the last call, added to acc (J), then zeroed. */
int fl_proj_gpu_take_wall_heat(FlProjGpu *g, double *acc);
/* Gravity and coupled wall temperatures from the model. */
int fl_proj_gpu_upload_fields(FlProjGpu *g);

/* ------------------------------------------------------------------ compressible solver */

typedef struct FlComp FlComp;
/* The reference density (kg/m^3), sound speed (m/s) and heat capacity ratio of the region's gas
 * at the configuration's temperature and pressure. 0, or -1 with a message. */
int fl_comp_reference(const FlSetup *s, const FlConfig *cfg, double *rho0, double *c0,
                      double *gamma, char *err, size_t err_size);
/* The solver of a model; it keeps the setup and configuration pointers. NULL with a message. */
FlComp *fl_comp_create(const FlModel *m, const FlSetup *s, const FlConfig *cfg, char *err,
                       size_t err_size);
void fl_comp_destroy(FlComp *c);
/* The initial state from the configuration (reference state, initial velocity, initial
 * conditions with their temperature, pressure, velocity and scalars). */
void fl_comp_init(FlComp *c);
/* The step (s) the next step takes: from the Courant number, or the fixed time_step; negative
 * when the fixed step is above the stable one, NAN when the state is not physical. */
double fl_comp_next_dt(FlComp *c);
/* One step of dt (s); the heat into each wall cell (J) is added to acc (or NULL). 0, or -1 when
 * the state stops being physical (fl_comp_error says where). */
int fl_comp_step(FlComp *c, double dt, double *acc);
const char *fl_comp_error(const FlComp *c);
double fl_comp_time(const FlComp *c); /* s */
void fl_comp_set_time(FlComp *c, double t);
double fl_comp_sound_speed(const FlComp *c); /* m/s at the reference state */
double fl_comp_gamma(const FlComp *c);
/* The module's values now: mac (FL_NMAC * ncell, the model's lattice units: rho / rho0 - 1,
 * velocity, dissipation, T - t0, scalars), the gauge pressure (Pa) and the Mach number per cell. */
void fl_comp_write(FlComp *c, double *mac, double *p_gauge, double *mach);
/* Mass (kg), momentum (kg m/s) and total energy (J) of the fluid. */
void fl_comp_totals(const FlComp *c, double *mass, double mom[3], double *energy);
/* The force (N) on the walls of force definition k; the gauge pressure (Pa) at probe k. */
void fl_comp_force(FlComp *c, int k, double out[3]);
double fl_comp_probe_pressure(FlComp *c, int k);
/* Checkpoints: the conserved values and the time (doubles). */
size_t fl_comp_state_size(const FlComp *c);
void fl_comp_pack(const FlComp *c, double *dst);
void fl_comp_unpack(FlComp *c, const double *src);
/* The conserved values (nv per cell, cell after cell, dimensionless), for the GPU. */
double *fl_comp_state(FlComp *c, int *nv);

/* The compressible solver's dimensionless set-up and state, for its GPU twin. */
typedef struct FlCompView {
    uint32_t n[3];
    int per[3];
    size_t nc;
    int nv, ns, dims;
    double gamma, rho0, c0, p0, t0, dx;
    double mu, kappa, dif[FL_MAX_SCALARS], g[3];
    int viscous, recon, limiter, riemann, rk;
    double cfl, fixed_dt;
    double *U;
    const double *esrc, *ssrc;
    double *t;
    const FlConfig *cfg;
    const FlSetup *setup;
} FlCompView;
void fl_comp_view(FlComp *c, FlCompView *v);

typedef struct FlCompGpu FlCompGpu;
/* The compressible solver on the GPU (shaders/fluid_comp.wgsl), in single precision, kernel for
 * kernel the CPU reference; it shares the CPU solver's clock and state on upload and download.
 * NULL with a message when there is no GPU. */
FlCompGpu *fl_comp_gpu_create(const FlModel *m, FlComp *c, char *err, size_t err_size);
void fl_comp_gpu_destroy(FlCompGpu *g);
int fl_comp_gpu_upload(FlCompGpu *g);   /* the CPU solver's state to the GPU */
int fl_comp_gpu_download(FlCompGpu *g); /* and back */
/* The next step (s), as fl_comp_next_dt (one read per step). */
double fl_comp_gpu_next_dt(FlCompGpu *g);
/* One step of dt (s); the wall heat stays on the GPU until taken. 0, or -1. */
int fl_comp_gpu_step(FlCompGpu *g, double dt);
/* The heat into each wall cell since the last take (J), added to acc and zeroed. */
int fl_comp_gpu_take_wall_heat(FlCompGpu *g, double *acc);
/* The coupled wall temperatures from the model. */
int fl_comp_gpu_upload_fields(FlCompGpu *g);

/* The state of module `module` of a world when it is a fluid module (its name in *name). */
void *fl_world_module(HemWorld *w, int module, const char **name);

#endif
