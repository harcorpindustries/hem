/*
 * HEM scene model: domain, grid, materials, geometry, sources and probes.
 * Units are SI throughout (metres, seconds, S/m).
 *
 * Copyright (c) 2026 Harcorp Industries. All rights reserved.
 */
#ifndef HEM_SCENE_H
#define HEM_SCENE_H

#include "hem/export.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HEM_NAME_MAX        48
#define HEM_SCENE_SCHEMA    1
#define HEM_MAX_MATERIALS   255
#define HEM_MATERIAL_VACUUM 0
#define HEM_MATERIAL_PEC    1

/* limits checked by hem_scene_validate */
#define HEM_MAX_GRID_NODES 1048576    /* nodes along one axis */
#define HEM_MAX_GRID_TOTAL 700000000  /* nodes in the whole grid */
#define HEM_MAX_STEPS      1000000000 /* time steps */

/* physical constants */
#define HEM_C0     299792458.0      /* speed of light in vacuum, m/s (exact) */
#define HEM_MU0    1.25663706127e-6 /* vacuum magnetic permeability, N/A^2 (CODATA 2022) */
#define HEM_EPS0   (1.0 / (HEM_MU0 * HEM_C0 * HEM_C0))
#define HEM_QE     1.602176634e-19   /* elementary charge, C (exact, SI 2019) */
#define HEM_ME     9.1093837139e-31  /* electron mass, kg (CODATA 2022) */
#define HEM_MP     1.67262192595e-27 /* proton mass, kg (CODATA 2022) */
#define HEM_AMU    1.66053906892e-27 /* atomic mass constant, kg (CODATA 2022) */
#define HEM_PLANCK 6.62607015e-34    /* Planck constant, J s (exact, SI 2019) */
#define HEM_KB     1.380649e-23      /* Boltzmann constant, J/K (exact, SI 2019) */

typedef enum HemComponent { HEM_EX = 0, HEM_EY, HEM_EZ, HEM_HX, HEM_HY, HEM_HZ } HemComponent;

typedef enum HemBoundary { HEM_BC_PEC = 0, HEM_BC_CPML = 1, HEM_BC_PERIODIC = 2 } HemBoundary;
/* boundary face order */
enum {
    HEM_FACE_XMIN = 0,
    HEM_FACE_XMAX,
    HEM_FACE_YMIN,
    HEM_FACE_YMAX,
    HEM_FACE_ZMIN,
    HEM_FACE_ZMAX
};

#define HEM_MAX_POLES 4

typedef enum HemPoleType { HEM_POLE_LORENTZ = 0, HEM_POLE_DRUDE, HEM_POLE_DEBYE } HemPoleType;

/** One dispersion term of eps(w) = eps_inf + sum(poles) - j sigma / (w eps0), e^{jwt}:
 *   Lorentz: delta_eps w0^2 / (w0^2 - w^2 + j w gamma),  w0 = 2 pi f0
 *   Drude:   wp^2 / (-w^2 + j w gamma),                  wp = 2 pi fp
 *   Debye:   delta_eps / (1 + j w tau)                                        */
typedef struct HemPole {
    HemPoleType type;
    double delta_eps;
    double f0;          /* Lorentz resonance, Hz */
    double fp;          /* Drude plasma frequency, Hz */
    double gamma;       /* damping, 1/s */
    double tau;         /* Debye relaxation time, s */
    double reserved[2]; /* zero; room for new fields within 1.x */
} HemPole;

typedef struct HemMaterial {
    char name[HEM_NAME_MAX];
    double eps_r;   /* relative permittivity (eps_inf for dispersive materials) */
    double mu_r;    /* relative permeability */
    double sigma;   /* electric conductivity, S/m */
    double sigma_m; /* magnetic loss, ohm/m */
    int pec;        /* perfect electric conductor */
    int npoles;     /* dispersion terms (0 = non-dispersive) */
    HemPole poles[HEM_MAX_POLES];
    double reserved[8]; /* zero; room for new fields within 1.x */
} HemMaterial;

typedef enum HemShapeType {
    HEM_SHAPE_BOX = 0,
    HEM_SHAPE_SPHERE,
    HEM_SHAPE_CYLINDER,
    HEM_SHAPE_MESH,
    HEM_SHAPE_WIRE, /* thin PEC wire along a grid axis from min to max, radius < cell / 2 */
    HEM_SHAPE_SHEET /* zero-thickness rectangle min..max (one axis has min == max) */
} HemShapeType;

/** Reference-counted triangle mesh (STL). Inside tests use the even-odd rule, so meshes
 *  should be closed and separate parts must not overlap. */
typedef struct HemMesh HemMesh;

typedef struct HemShape {
    char name[HEM_NAME_MAX];
    HemShapeType type;
    int material;            /* index into scene materials */
    double min[3];           /* box */
    double max[3];           /* box */
    double center[3];        /* sphere centre; cylinder base centre */
    double radius;           /* sphere, cylinder */
    double height;           /* cylinder, along axis */
    int axis;                /* cylinder axis 0=x 1=y 2=z */
    HemMesh *mesh;           /* mesh: geometry (the scene holds a reference) */
    double scale;            /* mesh: file units -> metres (e.g. 0.001 for mm) */
    double translate[3];     /* mesh: offset in metres, applied after scaling */
    double sheet_resistance; /* sheet: ohm per square; 0 = use the (PEC) material */
    double reserved[16];     /* zero; room for new fields within 1.x */
} HemShape;

typedef enum HemWaveformType {
    HEM_WAVE_GAUSSIAN = 0, /* exp(-((t-t0)/tau)^2); spectrum -20 dB at f_max */
    HEM_WAVE_MOD_GAUSSIAN, /* gaussian envelope * sin(2 pi f0 (t-t0)); -20 dB at f0 +- bw/2 */
    HEM_WAVE_RICKER,       /* Ricker wavelet with peak frequency f0 */
    HEM_WAVE_SINE          /* continuous wave at f0 with smooth ramp-up */
} HemWaveformType;

typedef struct HemWaveform {
    HemWaveformType type;
    double amplitude;   /* current in A (current sources) */
    double f0;          /* centre / peak / CW frequency, Hz */
    double bandwidth;   /* mod. gaussian bandwidth, Hz */
    double f_max;       /* gaussian: frequency where spectrum is -20 dB, Hz */
    double delay;       /* t0 in s; <= 0 selects an automatic delay */
    double reserved[4]; /* zero; room for new fields within 1.x */
} HemWaveform;

/** Electric current element on one E component (a Hertzian dipole of length one cell). */
typedef struct HemSource {
    char name[HEM_NAME_MAX];
    HemComponent component; /* HEM_EX..HEM_EZ */
    double position[3];
    HemWaveform wave;
    double reserved[4]; /* zero; room for new fields within 1.x */
} HemSource;

/** Axis-aligned plane wave injected with a total-field/scattered-field (TFSF) box.
 *  The box may extend beyond the domain: faces outside the grid are not used, which gives a
 *  one-sided injection (e.g. for half-space reflection problems). Periodic axes always span
 *  the full period. */
typedef struct HemPlaneWave {
    int enabled;
    int axis;         /* propagation axis 0..2 */
    int direction;    /* +1 or -1 */
    int polarization; /* E-field axis 0..2, != axis */
    int has_box;      /* 0: default box inset 4 cells from the domain */
    double box_min[3];
    double box_max[3];
    HemWaveform wave;   /* amplitude in V/m */
    double reserved[8]; /* zero; room for new fields within 1.x */
} HemPlaneWave;

#define HEM_MAX_DFT_FREQS      8
#define HEM_MAX_DFT_DECIMATION 1024 /* largest explicit time.dft_decimation */

/* HemScene.field_precision */
#define HEM_PRECISION_FULL 0 /* 32-bit floats (default) */
#define HEM_PRECISION_PREVIEW                                                                      \
    1 /* 16-bit float storage on the GPU: a quick look, not for results                            \
       */

typedef enum HemMonitorType {
    HEM_MONITOR_DFT_PLANE = 0,
    HEM_MONITOR_PHOTON_DETECTOR = 1
} HemMonitorType;

#define HEM_MAX_PHOTONS 10000000 /* hits a photon detector samples at most */

/** A monitor on a grid plane.
 *  DFT plane: running DFT of Ex, Ey, Ez at up to 8 frequencies.
 *  Photon detector: the flux through the plane at one frequency (freq[0], nfreq = 1), from
 *  which `photons` detection events are sampled with probability proportional to the local
 *  flux (a semi-classical picture of light as particles; see docs/scene-format.md). */
typedef struct HemMonitor {
    char name[HEM_NAME_MAX];
    HemMonitorType type;
    int axis;        /* plane normal */
    double position; /* coordinate along the normal */
    int nfreq;
    double freq[HEM_MAX_DFT_FREQS];
    /* photon detector only (zero for DFT planes) */
    double photons; /* detection events to sample, 1..HEM_MAX_PHOTONS */
    unsigned int seed;
    int has_rect;  /* 0: the whole plane inside the PML */
    float rect[4]; /* in-plane limits in m: u min, u max, v min, v max (u, v: the two other axes
                    * in x, y, z order) */
} HemMonitor;

/** Near-to-far-field box: six DFT face monitors on a closed box that must enclose the
 *  plane-wave TF/SF box (it lies in the scattered-field region). */
typedef struct HemFarField {
    int enabled;
    double box_min[3];
    double box_max[3];
    int nfreq;
    double freq[HEM_MAX_DFT_FREQS];
    double reserved[4]; /* zero; room for new fields within 1.x */
} HemFarField;

#define HEM_MAX_PORTS 8

/** Lumped "sheet" port: a Thevenin source (voltage `wave`, internal resistance `impedance`)
 *  spread over a rectangle of grid edges. Edges run along `axis` from min to max; all node
 *  columns inside the box on the other two axes are in parallel. Port voltage is the line
 *  integral of E along `axis`, positive in the +axis direction. */
typedef struct HemPort {
    char name[HEM_NAME_MAX];
    int axis;
    double min[3];
    double max[3];
    double impedance;   /* ohm */
    int excite;         /* driven in a plain run (S-parameter sweeps drive each port in turn) */
    HemWaveform wave;   /* source voltage, V */
    double reserved[8]; /* zero; room for new fields within 1.x */
} HemPort;

/** Linear S-parameter frequency sweep. */
typedef struct HemSParamSweep {
    int nfreq;
    double f_start, f_stop;
    double reserved[2]; /* zero; room for new fields within 1.x */
} HemSParamSweep;

typedef struct HemProbe {
    char name[HEM_NAME_MAX];
    HemComponent component;
    double position[3];
    double reserved[4]; /* zero; room for new fields within 1.x */
} HemProbe;

/** Convolutional PML (CFS-CPML, Roden & Gedney) settings, applied on faces set to CPML.
 *  The PML is added outside the user domain. */
typedef struct HemPmlSettings {
    int cells;           /* thickness in cells (default 10) */
    double order;        /* polynomial grading order m (default 3) */
    double sigma_factor; /* sigma_max = factor * 0.8 (m + 1) / (eta0 d) (default 1) */
    double kappa_max;    /* default 1 */
    double alpha_max;    /* CFS alpha, S/m (default 0.05) */
    double reserved[4];  /* zero; room for new fields within 1.x */
} HemPmlSettings;

/* ------------------------------------------------------------ charged particles (PIC) */

#define HEM_MAX_SPECIES 16

/** A particle species. Each simulated macro-particle stands for `weight` real particles. */
typedef struct HemSpecies {
    char name[HEM_NAME_MAX];
    double charge;      /* C per real particle (electron: -HEM_QE) */
    double mass;        /* kg per real particle */
    double weight;      /* real particles per macro-particle (> 0) */
    double reserved[4]; /* zero; room for new fields within 1.x */
} HemSpecies;

typedef enum HemParticleSourceType {
    HEM_PSRC_BEAM = 0, /* particles enter through a disc during the run */
    HEM_PSRC_PLASMA,   /* particles fill a box at t = 0 */
    HEM_PSRC_EMISSION  /* a space-charge-limited emitting surface (a cathode) */
} HemParticleSourceType;

/** Where particles come from. A beam injects mono-energetic particles through a disc
 *  centred at `center` with its normal along `axis`, moving in `direction`, at the current
 *  `current` (times `wave`(t) when `has_waveform`; negative parts inject nothing). Beam
 *  particles appear on the disc, so place it on a metal surface (a cathode) or accept the
 *  charge that appears there. A plasma fills a box at t = 0 with uniformly placed particles
 *  of a Maxwellian velocity distribution; the fields start at zero, which implies an
 *  immobile background of the opposite charge (the plasma starts neutral). An emission
 *  source is a cathode surface: each step it releases as much charge as makes the normal
 *  field at the surface zero (space-charge-limited emission, Gauss's law), which gives the
 *  Child-Langmuir current in a planar diode. */
typedef struct HemParticleSource {
    char name[HEM_NAME_MAX];
    HemParticleSourceType type;
    int species; /* index into HemParticles.species */
    /* beam */
    double center[3];
    double radius;    /* m; 0 for a point */
    int axis;         /* 0..2 */
    int direction;    /* +1 or -1 */
    double energy_ev; /* kinetic energy per particle, eV */
    double current;   /* A (magnitude) */
    int has_waveform; /* 0: constant current from t = 0 */
    HemWaveform wave; /* current shape (amplitude 1 means `current`) */
    /* plasma */
    double box_min[3];
    double box_max[3];
    double density;        /* real particles per m^3 */
    double temperature_ev; /* Maxwellian temperature, eV (0: cold) */
    double drift[3];       /* mean velocity, m/s */
    /* emission: the plane through center[axis] normal to `axis`, over box_min..box_max on the
     * other two axes; particles leave in `direction` with `energy_ev` (may be 0) */
    double reserved[8]; /* zero; room for new fields within 1.x */
} HemParticleSource;

/* ---- Monte Carlo collisions with a background gas (particles.collisions) */

#define HEM_MAX_COLLISION_SETS HEM_MAX_SPECIES
#define HEM_COLLISION_PATH_MAX 1024

/** What the charged species of a collision set is: which processes it has. */
typedef enum HemCollisionKind {
    HEM_COLL_ELECTRON = 0, /* elastic, excitation, ionisation */
    HEM_COLL_ION           /* isotropic elastic, charge exchange (an ion in its parent gas) */
} HemCollisionKind;

/** Where a set's cross-sections come from. */
typedef enum HemCrossSections {
    HEM_XS_ARGON = 0, /* built in: argon from published analytic fits (docs/physics/particles.md) */
    HEM_XS_LXCAT      /* an LXCat text file the user supplies (electrons; HEM bundles none) */
} HemCrossSections;

/** The collisions of one charged species with the background gas. */
typedef struct HemCollisionSet {
    char species[HEM_NAME_MAX];          /* the colliding species (a species name) */
    int kind;                            /* HemCollisionKind */
    int data;                            /* HemCrossSections */
    char file[HEM_COLLISION_PATH_MAX];   /* LXCat file (resolved when loaded; written relative to
                                          * the scene's folder when it lies below it) */
    char target[HEM_NAME_MAX];           /* LXCat target ("Ar"); "" takes every block */
    char ion_species[HEM_NAME_MAX];      /* electrons: the ion species ionisation makes ("" when
                                          * ionisation is off) */
    int elastic, excitation, ionisation; /* electron processes on (1) or off (0) */
    int isotropic, charge_exchange;      /* ion processes on (1) or off (0) */
    int pad;
    double reserved[4]; /* zero; room for new fields within 1.x */
} HemCollisionSet;

/** A uniform background gas the charged particles collide with (particles.collisions). */
typedef struct HemCollisions {
    int enabled;
    int pad;
    char gas[HEM_NAME_MAX]; /* the gas's name (reports) */
    double pressure;        /* Pa; with temperature it sets the density (ideal gas). 0: use
                             * density */
    double density;         /* atoms per m^3 (when pressure is 0) */
    double temperature;     /* K */
    double mass_amu;        /* mass of one atom, u (argon 39.948) */
    unsigned seed;          /* random seed of the collisions (Philox key) */
    int n_sets, cap_sets;
    HemCollisionSet *sets;
    double reserved[8]; /* zero; room for new fields within 1.x */
} HemCollisions;

/* ---- Secondary electron emission at surfaces (particles.secondary_emission) */

#define HEM_MAX_EMISSION_RULES 32

/** How many electrons one impact releases (the yield), per real impacting particle. */
typedef enum HemYieldModel {
    HEM_YIELD_CONSTANT = 0,    /* `gamma` per impact, whatever the energy */
    HEM_YIELD_ARGON_ION,       /* Ar+ on a practical (oxidised, gas-covered) metal cathode: the
                                * fit of Phelps and Petrovic 1999, times `gamma` */
    HEM_YIELD_ARGON_ION_CLEAN, /* Ar+ on an atomically clean metal: their other fit, times gamma */
    HEM_YIELD_ELECTRON         /* electron impact: Vaughan 1989 from `yield_max` at
                                * `energy_max_ev` (true secondaries) */
} HemYieldModel;

/** The energy the released electrons leave with (their direction follows the cosine law). */
typedef enum HemEmitEnergy {
    HEM_EMIT_MAXWELLIAN = 0, /* the flux of a Maxwellian of temperature `emit_ev` */
    HEM_EMIT_CHUNG_EVERHART  /* Chung and Everhart 1974 with work function `emit_ev`, below 50 eV */
} HemEmitEnergy;

/** One rule: impacts of `species` on `surface` release electrons of species `electrons`. */
typedef struct HemEmissionRule {
    char surface[HEM_NAME_MAX];   /* "" every metal surface and PEC wall; "walls"; one wall
                                   * ("x_min" .. "z_max"); an object's name; a material's name */
    char species[HEM_NAME_MAX];   /* the impacting species */
    char electrons[HEM_NAME_MAX]; /* the species of the released electrons */
    int model;                    /* HemYieldModel */
    int energy;                   /* HemEmitEnergy */
    double gamma;                 /* constant yield; a factor on the argon fits (1: as published) */
    double yield_max;             /* electron impact: the largest yield */
    double energy_max_ev;         /* electron impact: the impact energy of the largest yield, eV */
    double emit_ev;               /* Maxwellian: temperature, eV; Chung-Everhart: work function */
    double reserved[4];           /* zero; room for new fields within 1.x */
} HemEmissionRule;

/** Secondary electron emission where charged particles hit metal (particles.secondary_emission).
 *  The first rule that matches an impact's species and surface applies. */
typedef struct HemEmission {
    int enabled;
    int n_rules, cap_rules;
    int pad;
    HemEmissionRule *rules;
    double reserved[4]; /* zero; room for new fields within 1.x */
} HemEmission;

/** Particle settings and lists (HemScene.particles; NULL in a scene without particles). */
typedef struct HemParticles {
    HemSpecies *species;
    int n_species, cap_species;
    HemParticleSource *sources;
    int n_sources, cap_sources;
    long max;           /* most macro-particles alive at once (default 1000000) */
    unsigned seed;      /* random seed for plasma loading and beam injection (default 1) */
    double static_e[3]; /* uniform external E, V/m: acts on the particles only */
    double static_b[3]; /* uniform external B, T: acts on the particles only */
    /* 1: static_e is a voltage held by an ideal source between the end walls of its axis
     * (the axis of its largest component): the source returns the current the particles carry
     * across, so the voltage stays put (a diode with a battery; periodic sides) */
    int hold_voltage;
    int pad;
    /* Monte Carlo collisions with a background gas, or NULL (takes one of the reserved slots;
     * since 1.13) */
    HemCollisions *collisions;
    /* secondary electron emission at surfaces, or NULL (a reserved slot; since 1.13) */
    HemEmission *emission;
    double reserved[5]; /* zero; room for new fields within 1.x */
} HemParticles;

#define HEM_PARTICLES_DEFAULT_MAX 1000000L
#define HEM_PARTICLES_MAX         100000000L

/* ------------------------------------------------------------------ world (schema_version 2)
 * Beyond electromagnetics: material properties for heat, fluids, structures, acoustics and
 * phase change, and the description of a multiphysics world (regions, physics modules,
 * couplings, outputs). Scenes with none of it stay schema_version 1. See docs/scene-format.md. */

#define HEM_SCENE_SCHEMA_MAX    3  /* newest schema_version read and written */
#define HEM_SCENE_SCHEMA_WORLD  2  /* the world model (this section) */
#define HEM_SCENE_SCHEMA_DESIGN 3  /* the design sections: variables, datums, sketches (CAD) */
#define HEM_PROP_POINTS         16 /* points of a property table */
#define HEM_MAX_REGIONS         64
#define HEM_MAX_PHYSICS         64
#define HEM_MAX_COUPLINGS       128
#define HEM_MAX_OUTPUTS         64
#define HEM_MAX_FRAMES          63
#define HEM_FIELD_NAME_MAX      (2 * HEM_NAME_MAX) /* "module.field" */
#define HEM_ACOUSTIC_POLES      4   /* relaxation processes of an acoustic material */
#define HEM_DISMISSED_MAX       192 /* "id|key" of a dismissed coupling advice */
#define HEM_MAX_DISMISSED       64

/** A material property: unset (n = 0), a constant (n = 1, v[0]), or a table against
 *  temperature (n >= 2, T ascending in kelvin, linear between points, constant beyond). */
typedef struct HemProperty {
    int n;
    double T[HEM_PROP_POINTS];
    double v[HEM_PROP_POINTS];
} HemProperty;

typedef enum HemEos {
    HEM_EOS_NONE = 0,
    HEM_EOS_INCOMPRESSIBLE, /* constant density */
    HEM_EOS_IDEAL_GAS       /* p = rho R T / M */
} HemEos;

/** Non-electromagnetic properties of the material of the same name (SI units). Groups not
 *  present are zero. Density is shared by all groups. */
typedef struct HemMaterialPhysics {
    char name[HEM_NAME_MAX];
    int has_thermal, has_fluid, has_mechanical, has_acoustic, has_phase_change;
    HemProperty density;       /* kg/m^3 */
    HemProperty conductivity;  /* thermal, W/(m K) */
    HemProperty heat_capacity; /* J/(kg K) */
    HemProperty emissivity;    /* 0..1 */
    HemProperty viscosity;     /* dynamic, Pa s */
    HemEos eos;
    double molar_mass;             /* kg/mol (ideal gas) */
    double gamma;                  /* heat capacity ratio (ideal gas) */
    double surface_tension;        /* N/m */
    HemProperty youngs_modulus;    /* Pa */
    HemProperty poisson_ratio;     /* 1 */
    HemProperty thermal_expansion; /* 1/K, linear */
    HemProperty yield_strength;    /* Pa */
    HemProperty sound_speed;       /* m/s */
    HemProperty attenuation;       /* acoustic, Np/m */
    double melting_point;          /* K */
    double latent_fusion;          /* J/kg */
    double boiling_point;          /* K (at 1 atm) */
    double latent_vaporization;    /* J/kg */
    /* acoustic relaxation processes (frequency-dependent attenuation and dispersion): each
     * relaxation frequency (Hz, 0: unused) with its strength, the relative stiffening of the
     * bulk modulus above it (delta K / K, dimensionless) */
    double relaxation_frequency[HEM_ACOUSTIC_POLES];
    double relaxation_strength[HEM_ACOUSTIC_POLES];
    double absorption; /* acoustic: normal-incidence absorption coefficient of its surfaces */
    double expansion;  /* fluid: volumetric thermal expansion coefficient, 1/K (buoyancy) */
    /* mechanical damping: loss factor eta = 1/Q of the P (compressional) modulus, and of the
     * shear modulus (0: the same as loss_factor) */
    double loss_factor;
    double shear_loss_factor;
    double reserved[4];
} HemMaterialPhysics;

/** A region of the world: a box with its own grid. "domain" names the electromagnetic domain. */
typedef struct HemRegionSpec {
    char name[HEM_NAME_MAX];
    double min[3], max[3], cell[3];
    char frame[HEM_NAME_MAX];  /* the frame it is placed in ("": the root) */
    char entity[HEM_NAME_MAX]; /* attached to this object: its box is the object's bounds */
} HemRegionSpec;

/** One physics module of the world. `config` is the module's whole JSON entry (heap). */
typedef struct HemPhysicsSpec {
    char name[HEM_NAME_MAX];
    char kind[32];
    char region[HEM_NAME_MAX];
    char *config;
} HemPhysicsSpec;

/** A coupling: kind 0 direct, 1 time-averaged, 2 Picard; transfer 0 trilinear, 1 conservative
 *  (the same numbers as HemCouplingKind / HemTransferMode in hem/world.h). */
typedef struct HemCouplingSpec {
    char from[HEM_FIELD_NAME_MAX], to[HEM_FIELD_NAME_MAX];
    int kind, transfer;
    double fill;
    int max_iterations;
    double tolerance, theta;
} HemCouplingSpec;

/** An output: "series" (a probe at `at`), "slice" (axis, position) or "volume", every `every` s. */
typedef struct HemOutputSpec {
    char field[HEM_FIELD_NAME_MAX];
    char kind[16];
    double every;
    char file[256];
    double at[3];
    int axis;
    double position;
} HemOutputSpec;

/** A reference frame (docs/world.md): kind 0 fixed, 1 rotating, 2 moving, 3 enu (the numbers of
 *  HemFrameKind in hem/world.h). parent "" is the world's root frame. */
typedef struct HemFrameSpec {
    char name[HEM_NAME_MAX];
    char parent[HEM_NAME_MAX];
    int kind;
    double origin[3];
    double rotation_axis[3], rotation_angle; /* orientation in the parent: axis, degrees */
    double axis[3], rate;                    /* rotating: axis, rad/s */
    double velocity[3];                      /* moving: m/s */
    double epoch;                            /* s */
    double lat, lon, height;                 /* enu: degrees, degrees, m */
    double equatorial_radius, flattening;    /* enu: the parent body's ellipsoid */
} HemFrameSpec;

/** The world's environment (all SI; vectors and centres in `frame`, "" the root). Models:
 *  gravity 0 none, 1 uniform, 2 point mass; magnetic 0 none, 1 uniform, 2 dipole. */
typedef struct HemEnvironmentSpec {
    int present;
    char frame[HEM_NAME_MAX];
    int gravity_model;
    double gravity[3], mu, center[3], radius, j2;
    double pressure, temperature, density;
    int n_species;
    char species[16][16];
    double fraction[16];
    double irradiance, direction[3], background_temperature;
    int magnetic_model;
    double magnetic[3], moment[3], dipole_center[3];
} HemEnvironmentSpec;

/** An object placed in a frame (objects without one sit in the scene's own frame). */
typedef struct HemObjectFrame {
    char object[HEM_NAME_MAX];
    char frame[HEM_NAME_MAX];
} HemObjectFrame;

typedef struct HemWorldScene {
    double end_time; /* s (0: not set) */
    double window;   /* synchronisation window, s (0: chosen by the world) */
    /* the one time axis: playback (animation, timeline) time = time_offset + simulation time /
     * playback_rate (simulation seconds per playback second; 0: 1) */
    double playback_rate, time_offset;
    HemRegionSpec *regions;
    int n_regions;
    HemPhysicsSpec *physics;
    int n_physics;
    HemCouplingSpec *couplings;
    int n_couplings;
    HemOutputSpec *outputs;
    int n_outputs;
    HemMaterialPhysics *materials; /* by material name; entries for removed materials are ignored */
    int n_materials;
    HemFrameSpec *frames;
    int n_frames;
    HemEnvironmentSpec environment;
    HemObjectFrame *object_frames;
    int n_object_frames;
    /* coupling detection (docs/world.md, "Couplings found, not only declared"):
     * world.auto_couplings: 0 not given (on), 1 true, 2 false (the coupler wires nothing by
     * itself);
     * dismissed holds "id|key" of each coupling advice the person or the agent set aside */
    int auto_couplings;
    int n_dismissed;
    char (*dismissed)[HEM_DISMISSED_MAX];
    double reserved[14];
} HemWorldScene;

typedef struct HemScene {
    char name[96];
    double domain_min[3];
    double domain_max[3];
    double cell[3];  /* dx, dy, dz */
    double courant;  /* fraction of the 3D CFL limit, (0, 1] */
    long steps;      /* number of time steps (> 0), or 0 to use duration */
    double duration; /* simulated time in s when steps == 0 */
    HemBoundary boundary[6];
    HemPmlSettings pml;
    int conformal; /* conformal PEC: curved metal surfaces are not staircased */

    HemMaterial *materials;
    int n_materials, cap_materials;
    HemShape *shapes;
    int n_shapes, cap_shapes;
    HemSource *sources;
    int n_sources, cap_sources;
    HemProbe *probes;
    int n_probes, cap_probes;
    HemMonitor *monitors;
    int n_monitors, cap_monitors;
    HemPlaneWave plane_wave;
    HemFarField far_field;
    HemPort *ports;
    int n_ports, cap_ports;
    HemSParamSweep sparams;
    HemParticles *particles; /* charged particles, or NULL (takes one of the reserved slots) */
    /* DFT monitors accumulate every N steps: 0 = auto (from the spectrum of the sources),
     * 1 = every step (takes one of the reserved slots; since 1.5) */
    int dft_decimation;
    /* Field storage of the GPU solver (since 1.12): HEM_PRECISION_FULL (32-bit floats, the
     * default) or HEM_PRECISION_PREVIEW (16-bit floats where the GPU has them: faster, less
     * accurate; never for validation). JSON: "solver": {"precision": "full" | "preview"}. */
    int field_precision;
    HemWorldScene *world; /* schema 2 world description, or NULL (another reserved slot) */
    /* The document's design sections (since 1.13): the top-level keys the solvers do not read
     * ("ids", and the CAD sections as they are added: docs/suite/cad.md) as one JSON object in
     * text, kept so a scene round-trips through this struct; NULL when there are none. Owned by
     * the scene (heap); takes one of the reserved slots. */
    char *design;
    double reserved[12]; /* zero; room for new fields within 1.x */
} HemScene;

/** Initialise an empty scene with built-in materials "vacuum" (0) and "pec" (1). */
HEM_API void hem_scene_init(HemScene *s);
HEM_API void hem_scene_free(HemScene *s);

HEM_API int hem_scene_add_material(HemScene *s, const HemMaterial *m);    /* returns index or -1 */
HEM_API int hem_scene_find_material(const HemScene *s, const char *name); /* index or -1 */
HEM_API int hem_scene_add_shape(HemScene *s, const HemShape *shape);
HEM_API int hem_scene_add_source(HemScene *s, const HemSource *src);
HEM_API int hem_scene_add_probe(HemScene *s, const HemProbe *probe);
HEM_API int hem_scene_add_monitor(HemScene *s, const HemMonitor *m);
HEM_API int hem_scene_add_port(HemScene *s, const HemPort *p);

/** The scene's particle block, created with defaults on first use (NULL when out of memory). */
HEM_API HemParticles *hem_scene_particles(HemScene *s);
/** 1 when the scene has at least one particle species (the particle solver runs). */
HEM_API int hem_scene_has_particles(const HemScene *s);
HEM_API int hem_scene_add_species(HemScene *s, const HemSpecies *sp);    /* index or -1 */
HEM_API int hem_scene_find_species(const HemScene *s, const char *name); /* index or -1 */
HEM_API int hem_scene_add_particle_source(HemScene *s, const HemParticleSource *src);
/** The particles' collision block, created with defaults on first use (argon at 1 Torr and
 *  300 K, no sets, disabled; NULL when out of memory). */
HEM_API HemCollisions *hem_scene_collisions(HemScene *s);
/** A collision set with every process of `kind` on and the built-in argon cross-sections. */
HEM_API void hem_collision_set_defaults(HemCollisionSet *cs, HemCollisionKind kind);
HEM_API int hem_scene_add_collision_set(HemScene *s, const HemCollisionSet *cs); /* index, -1 */
/** The particles' secondary emission block, created on first use (disabled, no rules; NULL
 *  when out of memory). */
HEM_API HemEmission *hem_scene_emission(HemScene *s);
/** A rule with a constant yield 0.07, Maxwellian electrons of 2 eV, every surface. */
HEM_API void hem_emission_rule_defaults(HemEmissionRule *r);
HEM_API int hem_scene_add_emission_rule(HemScene *s, const HemEmissionRule *r); /* index, -1 */
/** The gas's number density, 1/m^3: p / (k T) when a pressure is set, else `density`. */
HEM_API double hem_collisions_density(const HemCollisions *c);
/** Fill a species from a preset: "electron", "positron", "proton" or "ion" (charge_state
 *  elementary charges, mass_amu atomic mass units). Weight 1. 0 on success. */
HEM_API int hem_species_preset(const char *preset, int charge_state, double mass_amu,
                               HemSpecies *out);

/* Editing: the item kinds that can be listed, duplicated and removed. */
typedef enum HemSceneItem {
    HEM_ITEM_MATERIAL = 0,
    HEM_ITEM_SHAPE,
    HEM_ITEM_SOURCE,
    HEM_ITEM_PROBE,
    HEM_ITEM_SPECIES,        /* particle species (HemScene.particles) */
    HEM_ITEM_PARTICLE_SOURCE /* particle sources (HemScene.particles) */
} HemSceneItem;

HEM_API int hem_scene_item_count(const HemScene *s, HemSceneItem kind);
/** Remove an item; later items shift down. Built-in materials, materials still used by an
 *  object and species still used by a particle source cannot be removed (-1, message in err).
 *  Object material and particle source species indices are kept valid. */
HEM_API int hem_scene_remove_item(HemScene *s, HemSceneItem kind, int index, char *err,
                                  size_t err_size);
/** Append a copy of an item under a new unique name; returns its index or -1. */
HEM_API int hem_scene_duplicate_item(HemScene *s, HemSceneItem kind, int index);
/** `base` if no item of this kind uses it, else its stem (trailing digits removed) followed by
 *  2, 3, ...: "box" -> "box2", "box2" -> "box3". */
HEM_API void hem_scene_unique_name(const HemScene *s, HemSceneItem kind, const char *base,
                                   char out[HEM_NAME_MAX]);

/* Meshes: load (binary or ASCII STL) or wrap triangles [ntri][3][xyz]; each returns one
 * reference. hem_scene_add_shape takes its own reference, so release yours afterwards. */
HEM_API HemMesh *hem_mesh_load_stl(const char *path, char *err, size_t err_size);
HEM_API HemMesh *hem_mesh_from_triangles(const float *xyz, unsigned ntri);
HEM_API void hem_mesh_retain(HemMesh *mesh);
HEM_API void hem_mesh_release(HemMesh *mesh);
HEM_API unsigned hem_mesh_triangle_count(const HemMesh *mesh);
/** Absolute path of the source file ("" for meshes made from triangles). */
HEM_API const char *hem_mesh_path(const HemMesh *mesh);
HEM_API void hem_mesh_set_path(HemMesh *mesh, const char *path);
/** The mesh's triangles as loaded ([ntri][3][xyz], file units). */
HEM_API const float *hem_mesh_raw_triangles(const HemMesh *mesh, unsigned *ntri);
/** Bounding box in file units (before scale / translate). */
HEM_API void hem_mesh_raw_bounds(const HemMesh *mesh, double min[3], double max[3]);
/** Point-in-mesh test for the mesh placed with `scale` and `translate`. */
HEM_API int hem_mesh_contains(HemMesh *mesh, double scale, const double translate[3],
                              const double p[3]);

/** Axis-aligned bounds of a shape (box, sphere, cylinder, mesh; wires and sheets by their
 *  min / max). */
HEM_API void hem_shape_bounds(const HemShape *shape, double lo[3], double hi[3]);
/** A region's box: its own min / max, or the bounds of the object it is attached to (derived on
 *  every call, so it follows edits of the object). -1 when that object does not exist. */
HEM_API int hem_scene_region_bounds(const HemScene *s, const HemRegionSpec *r, double lo[3],
                                    double hi[3]);
/** Simulation time to playback (animation / timeline) time and back, by the world's mapping. */
HEM_API double hem_world_playback_time(const HemWorldScene *w, double simulation_time);
HEM_API double hem_world_simulation_time(const HemWorldScene *w, double playback_time);

/** The scene's world block, created empty on first use (NULL when out of memory). */
HEM_API HemWorldScene *hem_scene_world(HemScene *s);
/** 1 when the scene uses anything of schema_version 2 (it is then saved as version 2). */
HEM_API int hem_scene_has_world(const HemScene *s);
/** Physics properties of a material by name, or NULL. */
HEM_API const HemMaterialPhysics *hem_scene_material_physics(const HemScene *s,
                                                             const char *material);
/** Add or replace the physics properties of the material named p->name. 0 on success. */
HEM_API int hem_scene_set_material_physics(HemScene *s, const HemMaterialPhysics *p);
/** A property at temperature T (K): the constant, or the table interpolated (clamped at the
 *  ends). 0 when unset. */
HEM_API double hem_property_eval(const HemProperty *p, double T);

/** The built-in material library (data/materials/library.json, every value with its source):
 *  names, and one material's electromagnetic and physical properties. */
HEM_API int hem_material_library_count(void);
HEM_API const char *hem_material_library_name(int index);
HEM_API int hem_material_library_get(const char *name, HemMaterial *em, HemMaterialPhysics *phys,
                                     char *err, size_t err_size);

/** Load / parse a JSON scene (schema_version 1, 2 or 3). 0 on success, else message in err. */
HEM_API int hem_scene_load_json(const char *path, HemScene *s, char *err, size_t err_size);
HEM_API int hem_scene_parse_json(const char *text, HemScene *s, char *err, size_t err_size);

/** Serialise a scene to JSON (schema_version 1; 2 when hem_scene_has_world; 3 when it has the
 *  design sections: variables, datums, sketches); free() the result. NULL on failure.
 *  The text parses back with hem_scene_parse_json to an identical scene. */
HEM_API char *hem_scene_to_json(const HemScene *s);
/** Write a scene as a JSON file. 0 on success, else message in err. */
HEM_API int hem_scene_save_json(const HemScene *s, const char *path, char *err, size_t err_size);

/** Validate ranges and consistency. 0 if valid, else message in err. */
HEM_API int hem_scene_validate(const HemScene *s, char *err, size_t err_size);

/** Time step from cell sizes and Courant factor. */
HEM_API double hem_scene_dt(const HemScene *s);
/** Number of steps (explicit or from duration); -1 when the duration needs more than
 *  HEM_MAX_STEPS. */
HEM_API long hem_scene_step_count(const HemScene *s);
/** Grid node counts per axis. */
HEM_API void hem_scene_grid_nodes(const HemScene *s, int nodes[3]);

/** Evaluate a source waveform at time t. */
HEM_API double hem_waveform_eval(const HemWaveform *w, double t);
/** Effective delay t0 (automatic when w->delay <= 0). */
HEM_API double hem_waveform_delay(const HemWaveform *w);

HEM_API const char *hem_component_name(HemComponent c);
HEM_API int hem_component_from_name(const char *name); /* -1 if unknown */

/** Complex relative permittivity of a material at frequency f (e^{jwt} convention). */
HEM_API void hem_material_eps(const HemMaterial *m, double f, double *re, double *im);

/** Point-in-shape test. */
HEM_API int hem_shape_contains(const HemShape *shape, const double p[3]);

#ifdef __cplusplus
}
#endif

#endif /* HEM_SCENE_H */
