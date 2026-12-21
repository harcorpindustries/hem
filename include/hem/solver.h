/*
 * HEM solver API: run a scene on the GPU (or the CPU reference solver) and read the results.
 *
 *   HemSolverOptions opt;
 *   hem_solver_options_init(&opt);
 *   HemSolver *sv = hem_solver_create(&scene, &opt, err, sizeof err);
 *   hem_solver_run(sv, NULL, NULL);
 *   hem_solver_write_probes_csv(sv, "probes.csv");
 *   hem_solver_destroy(sv);
 *
 * Conventions: functions returning int give 0 on success and -1 on failure; the most recent
 * failure message of a solver is available from hem_solver_error(). A solver keeps no
 * reference to the scene it was created from. Solver objects are not thread-safe; use one
 * solver per thread. Times are in seconds, frequencies in Hz, lengths in metres.
 *
 * Grid: the solver works on a Yee grid of nodes (i, j, k) that includes the CPML layers.
 * Node (0, 0, 0) is at `origin`; each field component is offset by half a cell along its own
 * axis (E) or the two other axes (H). Field arrays are stored with linear index
 * i + nx * (j + ny * k).
 *
 * Copyright (c) 2026 Harcorp Industries. All rights reserved.
 */
#ifndef HEM_SOLVER_H
#define HEM_SOLVER_H

#include "hem/export.h"

#include <stddef.h>
#include <stdint.h>

#include "hem/scene.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum HemBackend {
    HEM_BACKEND_AUTO = 0, /* GPU when one is available, else the CPU reference solver */
    HEM_BACKEND_GPU = 1,
    HEM_BACKEND_CPU = 2
} HemBackend;

/** Graphics API used to reach the GPU. */
typedef enum HemGpuApi {
    HEM_GPU_API_ANY = 0, /* the platform's best (Metal, D3D12 or Vulkan) */
    HEM_GPU_API_VULKAN,
    HEM_GPU_API_METAL,
    HEM_GPU_API_DX12,
    HEM_GPU_API_GL
} HemGpuApi;

#define HEM_GPUS_ALL 1000 /* HemSolverOptions.gpu_count: every hardware GPU */

typedef struct HemSolverOptions {
    HemBackend backend;
    /* GPU selection. The HEM_FORCE_FALLBACK_ADAPTER, HEM_GPU_BACKEND and HEM_GPU_VALIDATION
     * environment variables are applied first; these fields can only switch features on,
     * except gpu_api, which overrides HEM_GPU_BACKEND when not HEM_GPU_API_ANY. */
    int force_fallback_adapter; /* prefer a software adapter */
    int gpu_validation;         /* enable backend validation layers (slow) */
    int gpu_api;                /* HemGpuApi (since 1.1) */
    int gpu_tiling;             /* FDTD field updates through workgroup memory: 0 = HEM_GPU_TILING
                                 * (default off), 1 = on, 2 = off (since 1.5) */
    /* Several GPUs (since 1.5): 0 = HEM_GPUS (default one GPU), 1 = one, N >= 2 = the first N
     * hardware GPUs, HEM_GPUS_ALL = every hardware GPU, -N = N devices on the adapter a
     * single-GPU run would use (testing). The grid is cut into slabs, one per GPU, with
     * gpu_halo ghost layers swapped every gpu_halo steps (0 = HEM_HALO, else chosen from the
     * exchange latency). The results are the single GPU's; scenes with particles need one
     * GPU. */
    int gpu_count;
    int gpu_halo;
    double reserved[6]; /* zero; room for new fields within 1.x */
} HemSolverOptions;

/** Defaults: automatic backend, hardware adapter, no validation. */
HEM_API void hem_solver_options_init(HemSolverOptions *opt);

typedef struct HemSolver HemSolver;

typedef struct HemSolverInfo {
    HemBackend backend;     /* HEM_BACKEND_GPU or HEM_BACKEND_CPU (never AUTO) */
    char device[256];       /* GPU adapter name, or "CPU reference" */
    int nodes[3];           /* grid nodes per axis, CPML layers included */
    double origin[3];       /* position of node (0, 0, 0) */
    double cell[3];         /* dx, dy, dz */
    double dt;              /* time step */
    long steps;             /* total number of steps */
    double courant;         /* Courant factor in use (lowered automatically for thin wires) */
    uint64_t gpu_bytes;     /* GPU memory the solver needs (also reported for the CPU backend) */
    int n_probes;           /* probes, in scene order */
    int n_monitors;         /* DFT plane monitors, in scene order (photon detectors excluded) */
    int n_ports;            /* lumped ports, in scene order */
    int far_field;          /* 1 when the scene has a near-to-far-field box */
    int far_field_nfreq;    /* far-field frequencies */
    unsigned subcell_faces; /* conformal / thin-wire face corrections */
    int n_detectors;        /* photon detectors, in scene order */
    int dft_decimation;     /* DFT monitors accumulate every this many steps (since 1.5) */
    int gpu_tiling;         /* 1: the GPU field updates go through workgroup memory (1.5) */
    int gpu_count;          /* GPUs the grid runs on (1 unless cut into slabs; since 1.5) */
    int gpu_halo;           /* ghost layers between slabs (0 on one GPU) */
    int field_precision;    /* HEM_PRECISION_* the GPU fields are stored in (since 1.12) */
    double reserved[5];     /* zero; room for new fields within 1.x */
} HemSolverInfo;

/** Discretise `scene` and allocate the solver. NULL on failure (message in err). */
HEM_API HemSolver *hem_solver_create(const HemScene *scene, const HemSolverOptions *opt, char *err,
                                     size_t err_size);
HEM_API void hem_solver_destroy(HemSolver *sv);

HEM_API void hem_solver_get_info(const HemSolver *sv, HemSolverInfo *info);
/** Message of the most recent failure ("" if none). */
HEM_API const char *hem_solver_error(const HemSolver *sv);

/** Advance up to `n` steps (clamped to the total) and wait for completion. Returns the
 *  number of steps completed so far, or -1 on failure. */
HEM_API long hem_solver_step(HemSolver *sv, long n);
/** Steps completed so far. */
HEM_API long hem_solver_steps_done(const HemSolver *sv);

/** Progress callback: return non-zero to stop the run early. */
typedef int (*HemProgressFn)(long steps_done, long steps_total, void *user);
/** Run to the end, calling `progress` (may be NULL) about every 2 % of the run.
 *  0 when finished or stopped by the callback, -1 on failure. */
HEM_API int hem_solver_run(HemSolver *sv, HemProgressFn progress, void *user);

/* ------------------------------------------------------------------ probes */

HEM_API const char *hem_solver_probe_name(const HemSolver *sv, int probe);
/** Probe samples so far: out[step * n_probes + probe] for step < steps_done. The sample of
 *  step s is taken at time (s + 1) dt for E and (s + 1/2) dt for H. */
HEM_API int hem_solver_read_probes(HemSolver *sv, float *out, size_t count);

/* ------------------------------------------------------------------ fields */

/** Current values of one field component: nodes[0] * nodes[1] * nodes[2] floats. */
HEM_API int hem_solver_read_field(HemSolver *sv, HemComponent comp, float *out, size_t count);
/** Start summing E^2 at every E node after each step from now on, the sums starting from zero
 *  (on = 1), or stop summing and keep the sums (on = 0). Time averages such as the
 *  cycle-averaged absorbed power come from these sums: on one GPU they stay on the device and
 *  come back once, in hem_solver_read_e2, instead of a whole-field read per step. 0 or -1. */
HEM_API int hem_solver_accumulate_e2(HemSolver *sv, int on);
/** The sums of E^2 since accumulation last started: out[comp * nodes + node] for comp 0..2
 *  (Ex, Ey, Ez; 3 * nodes doubles, nodes = nodes[0] * nodes[1] * nodes[2]). Returns the number
 *  of steps summed, or -1. */
HEM_API long hem_solver_read_e2(HemSolver *sv, double *out, size_t count);
/** Current values of one field component on the grid plane normal to `axis` (0 = x, 1 = y,
 *  2 = z) at node `index`: out[u + w * v], where u and v run along the two other axes in x, y,
 *  z order and w, h are their node counts (w * h floats). On the GPU this copies one plane
 *  instead of the whole grid. */
HEM_API int hem_solver_read_slice(HemSolver *sv, HemComponent comp, int axis, int index, float *out,
                                  size_t count);
/** Material index (into the scene's material table; 0 vacuum, 1 pec) that the solver
 *  assigned to the nodes of E component `comp` (HEM_EX..HEM_EZ) on a grid plane, laid out as
 *  in hem_solver_read_slice: shows how the objects were discretised. Indices at or above the
 *  scene's material count are internal (e.g. sheet resistances). (since 1.1) */
HEM_API int hem_solver_read_material_slice(HemSolver *sv, HemComponent comp, int axis, int index,
                                           int *out, size_t count);
/** Physical position of node (i, j, k) of a field component. */
HEM_API void hem_solver_node_position(const HemSolver *sv, HemComponent comp, int i, int j, int k,
                                      double pos[3]);

/* ------------------------------------------------------------------ DFT plane monitors */

typedef struct HemMonitorInfo {
    char name[HEM_NAME_MAX];
    int axis;          /* plane normal */
    double position;   /* plane coordinate after snapping to the grid */
    int width, height; /* nodes along the in-plane axes (x, y, z order, normal skipped) */
    double origin[3];  /* position of in-plane node (0, 0) */
    int nfreq;
    double freq[HEM_MAX_DFT_FREQS];
    double reserved[4]; /* zero; room for new fields within 1.x */
} HemMonitorInfo;

HEM_API int hem_solver_monitor_info(const HemSolver *sv, int monitor, HemMonitorInfo *info);
/** Complex E amplitude, sum over steps of E(t) exp(-j w t) dt, of one monitor frequency:
 *  out[(comp * 2 + part) * width * height + u + width * v] with comp 0..2 = Ex, Ey, Ez and
 *  part 0 = real, 1 = imaginary. Needs 6 * width * height floats. */
HEM_API int hem_solver_read_monitor(HemSolver *sv, int monitor, int freq_index, float *out,
                                    size_t count);

/* ------------------------------------------------------------------ photon detectors */

/** A photon detector: the energy flux through a plane at one frequency, and detection events
 *  drawn from it with probability proportional to the local flux (light seen as particles;
 *  semi-classical, see docs/scene-format.md). u and v are the two in-plane axes in x, y, z
 *  order. */
typedef struct HemDetectorInfo {
    char name[HEM_NAME_MAX];
    int axis;              /* plane normal */
    double position;       /* plane coordinate after snapping to the grid */
    int width, height;     /* flux cells along u and v */
    double origin[3];      /* corner of cell (0, 0) */
    double cell[2];        /* cell size along u and v */
    double frequency;      /* Hz */
    long photons;          /* events the scene asks for */
    unsigned int seed;     /* sampling seed from the scene */
    double energy_per_hz;  /* J/Hz through the detector so far: sum of |S_n| dA */
    double photons_per_hz; /* energy_per_hz / (h f): photons per hertz of bandwidth */
    double reserved[4];    /* zero; room for new fields within 1.x */
} HemDetectorInfo;

HEM_API int hem_solver_detector_info(HemSolver *sv, int detector, HemDetectorInfo *info);
/** Flux density along the normal at the cell centres, out[u + width * v], in J/(m^2 Hz)
 *  (energy per area per hertz around the frequency, so far). Needs width * height doubles. */
HEM_API int hem_solver_read_detector_flux(HemSolver *sv, int detector, double *out, size_t count);
/** Draw `n` detection events (positions in m along u and v: out[2 i], out[2 i + 1]) with
 *  probability proportional to |flux| dA. The same seed gives the same events. Needs 2 n
 *  doubles; fails when no light has reached the detector yet. */
HEM_API int hem_solver_detector_hits(HemSolver *sv, int detector, long n, unsigned int seed,
                                     double *out, size_t count);
/** The detector's events (the scene's photon count and seed) as CSV: a comment header with
 *  the frequency, energy and photons per hertz, then index,<u>_m,<v>_m per event. */
HEM_API int hem_solver_write_photons_csv(HemSolver *sv, int detector, const char *path);

/* ------------------------------------------------------------------ far field */

HEM_API double hem_solver_far_field_freq(const HemSolver *sv, int freq_index);
/** Bistatic radar cross-section (m^2) towards (theta, phi) in radians, for the plane-wave
 *  excitation: out[0] total, out[1] theta-polarised, out[2] phi-polarised. */
HEM_API int hem_solver_rcs(HemSolver *sv, int freq_index, double theta, double phi, double out[3]);
/** The same for `count` directions at once (theta[i], phi[i] in radians), into out[3 i],
 *  out[3 i + 1], out[3 i + 2]: the fields are weighted once and each face's sums run as
 *  complex matrix products, much faster than `count` calls of hem_solver_rcs, and equal to
 *  them to about 1e-13 relative. Needs 3 * count doubles. 0 directions is a no-op. */
HEM_API int hem_solver_rcs_many(HemSolver *sv, int freq_index, size_t count, const double *theta,
                                const double *phi, double *out);

/* ------------------------------------------------------------------ ports */

/** Port voltages so far: out[step * n_ports + port], sampled at (step + 1) dt. */
HEM_API int hem_solver_read_port_voltages(HemSolver *sv, float *out, size_t count);

/* ------------------------------------------------------------------ files */

/** step,time_s,<probe>... one row per completed step. */
HEM_API int hem_solver_write_probes_csv(HemSolver *sv, const char *path);
/** freq_hz,phi_deg,theta_deg,rcs_m2,rcs_dbsm,rcs_theta_m2,rcs_phi_m2 for phi = 0 and 90 deg,
 *  theta = 0..180 deg in 1 deg steps. */
HEM_API int hem_solver_write_far_field_csv(HemSolver *sv, const char *path);
/** One DFT monitor as VTK ImageData (.vti, ParaView). */
HEM_API int hem_solver_write_monitor_vti(HemSolver *sv, int monitor, const char *path);
/** Current E and H on the whole grid as VTK ImageData (.vti). */
HEM_API int hem_solver_write_fields_vti(HemSolver *sv, const char *path);

/* ------------------------------------------------------------------ charged particles */

/* Scenes with particle species run on both backends. On the GPU the particles stay on the
 * device: the calls below read them back (positions and momenta in float precision). */

typedef struct HemParticleStats {
    long count;            /* macro-particles alive */
    long injected;         /* added during the run (beams, hem_solver_add_particles) */
    long removed;          /* absorbed by metal objects or the domain boundary */
    long dropped;          /* not added because the store was full (particles.max) */
    double kinetic_energy; /* J, sum of (gamma - 1) m c^2 over the real particles */
    double field_energy;   /* J, electric and magnetic energy on the grid */
    double escaped_charge; /* C, carried out through the domain boundary */
    /* collisions with the background gas (particles.collisions; since 1.13) */
    double collisions;       /* collision events so far (all species and processes) */
    double ionisations;      /* of them, ionisations (each made an electron and an ion) */
    double gas_heat;         /* J the gas gained as heat (elastic recoil, ion exchange) */
    double inelastic_energy; /* J spent on excitation and ionisation thresholds */
    /* secondary emission at surfaces (particles.secondary_emission; since 1.13) */
    double secondary_electrons; /* macro-particles of electrons released so far */
    double reserved[3];         /* zero; room for new fields within 1.x */
} HemParticleStats;

/** Particle totals. -1 when the scene has no particles. */
HEM_API int hem_solver_particle_stats(HemSolver *sv, HemParticleStats *out);
/** Collisions with the gas of one species so far, per process: counts[k] for k < the return
 *  value (at most `max`), kinds[k] (0 elastic, 1 excitation, 2 ionisation, 3 isotropic, 4
 *  charge exchange; may be NULL). Returns the number of processes (0 when the species does not
 *  collide), or -1 when the scene has no particles or no such species. */
HEM_API int hem_solver_collision_counts(HemSolver *sv, int species, double *counts, int *kinds,
                                        int max);
/** Secondary emission so far at one surface: `surface` is a scene object's index, or
 *  n_shapes + w for the domain's face w (0 x_min, 1 x_max, 2 y_min, 3 y_max, 4 z_min, 5 z_max).
 *  impacts: real particles of `species` that hit it; emitted: real electrons of `species` it
 *  released (either may be NULL). 0, or -1 when the scene has no emission, no such surface or
 *  species, or the object is not metal. */
HEM_API int hem_solver_emission(HemSolver *sv, int surface, int species, double *impacts,
                                double *emitted);

/** Breakdown verdicts of hem_breakdown_analyse. */
typedef enum HemBreakdownVerdict {
    HEM_BREAKDOWN_UNKNOWN = 0, /* too few samples (fewer than 8 positive ones in the window) */
    HEM_BREAKDOWN_DECAYING,    /* the count falls: at least halves over the window */
    HEM_BREAKDOWN_STEADY,      /* neither doubles nor halves over the window */
    HEM_BREAKDOWN_GROWING      /* sustained exponential growth: breakdown */
} HemBreakdownVerdict;

/** Growth of a count (particles, ionisations per interval, a current) over time. */
typedef struct HemBreakdown {
    int verdict;          /* HemBreakdownVerdict */
    int samples;          /* samples in the window */
    double t0, t1;        /* the window: the later half of the series, s */
    double growth_rate;   /* least-squares slope of ln(y) over the window, 1/s */
    double doubling_time; /* ln 2 / growth_rate when it grows, else 0 */
    double r2;            /* coefficient of determination of that fit */
    double late_rate;     /* the slope over the window's later half, 1/s */
    double reserved[4];
} HemBreakdown;

/** Judge breakdown from n samples (t ascending, y >= 0) over the later half of the series
 *  (samples with y > 0): sustained exponential growth is a fitted growth that at least doubles
 *  y over the window, with a fit r2 of 0.8 or more and a positive rate over the window's later
 *  half too; decay at least halves it. 0, or -1 on bad arguments. */
HEM_API int hem_breakdown_analyse(const double *t, const double *y, int n, HemBreakdown *out);

/** Charge absorbed so far by scene object `object` (its index), C. -1 when the scene has no
 *  particles or no such object. */
HEM_API int hem_solver_collected_charge(const HemSolver *sv, int object, double *charge);
/** Kinetic energy (J) that charged particles carried into metal (scene objects and PEC walls
 *  of the domain) since the run started or the last reset, at the grid node nearest to where
 *  each went in: out[node] for nodes[0] * nodes[1] * nodes[2] nodes (out may be NULL to reset
 *  only). reset = 1 zeroes the sums after reading. On a GPU the sums are kept in float on the
 *  device and come back only here. 0, or -1 when the scene has no particles. */
HEM_API int hem_solver_read_wall_heat(HemSolver *sv, double *out, size_t count, int reset);
/** Copy up to `max` particles: positions (m, 3 per particle), momenta gamma v (m/s, 3 per
 *  particle) and species indices; any output may be NULL. Returns the number copied, or -1. */
HEM_API long hem_solver_read_particles(HemSolver *sv, float *pos, float *mom, int *species,
                                       long max);
/** The permanent ids of up to `max` particles, in the order hem_solver_read_particles gives
 *  them (each id is unique for the run and keys the particle's collision random numbers; the
 *  same particle has the same id on the CPU and the GPU). Returns the number copied, or -1. */
HEM_API long hem_solver_read_particle_ids(HemSolver *sv, uint32_t *ids, long max);
/** Add `count` particles of a species at positions `pos` (m) with momenta `mom` (gamma v,
 *  m/s), 3 values each. Particles with a non-finite value, outside the particle region, inside
 *  metal, or past particles.max are skipped. Returns the number added, or -1. */
HEM_API long hem_solver_add_particles(HemSolver *sv, int species, const double *pos,
                                      const double *mom, long count);

/* ------------------------------------------------------------------ S-parameters */

typedef struct HemSParamResult HemSParamResult;

/** Run one simulation per port of `scene` (sweep from scene->sparams) and compute the
 *  S-matrix. `progress` is called after each port with (ports_done, ports_total); returning
 *  non-zero cancels the sweep (the result is then NULL). NULL on failure (message in err). */
HEM_API HemSParamResult *hem_sparams_run(const HemScene *scene, const HemSolverOptions *opt,
                                         HemProgressFn progress, void *user, char *err,
                                         size_t err_size);
HEM_API void hem_sparams_destroy(HemSParamResult *r);
HEM_API int hem_sparams_port_count(const HemSParamResult *r);
HEM_API int hem_sparams_freq_count(const HemSParamResult *r);
HEM_API double hem_sparams_freq(const HemSParamResult *r, int freq_index);
/** S[i][j] (port j driven, ports numbered from 0) as real and imaginary parts. */
HEM_API int hem_sparams_get(const HemSParamResult *r, int freq_index, int i, int j, double out[2]);
/** Reference impedance of a port, ohm. */
HEM_API double hem_sparams_port_impedance(const HemSParamResult *r, int port);
/** Touchstone version 2 (.sNp; [Version] 2.0 keywords, RI format, ascending frequencies;
 *  ports with different impedances are listed under [Reference]). 0, or -1 on a write error. */
HEM_API int hem_sparams_write_touchstone(const HemSParamResult *r, const char *path);
/** CSV: freq, then |S|, dB and phase for every (i, j). */
HEM_API int hem_sparams_write_csv(const HemSParamResult *r, const char *path);

/* ------------------------------------------------------------------ GPU device */

typedef struct HemDeviceInfo {
    char name[256];
    char vendor[128];
    char driver[256];
    char backend[32];      /* "Vulkan", "Metal", "D3D12", ... */
    char adapter_type[32]; /* "discrete", "integrated", "cpu" or "unknown" */
    uint64_t max_buffer_bytes;
    uint64_t max_storage_binding_bytes;
    double reserved[4]; /* zero; room for new fields within 1.x */
} HemDeviceInfo;

/** Open the GPU that a solver with these options would use and describe it. */
HEM_API int hem_device_query(const HemSolverOptions *opt, HemDeviceInfo *info, char *err,
                             size_t err_size);
/** Run a small compute self-test on that GPU. 0 when the results are correct. */
HEM_API int hem_device_selftest(const HemSolverOptions *opt, char *err, size_t err_size);

#ifdef __cplusplus
}
#endif

#endif /* HEM_SOLVER_H */
