#include "struct/struct_options.h"

#include <stddef.h>

/* clang-format off */
#define BIG 1e300
#define O(k, t, u, lo, hi, open, req, d, ds, ch, h, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = HEM_NO_OFFSET, .flags = (fl), .ref = (r)}
#define OW(wh, k, t, u, lo, hi, open, req, d, ds, ch, h, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = HEM_NO_OFFSET, .flags = (fl), .ref = (r), .when = (wh)}
#define ANIM HEM_OPTF_ANIMATABLE
#define ADV  HEM_OPTF_ADVANCED
#define PULSES "signal=gaussian|gaussian_derivative|ricker|sine|tone_burst|chirp"

static const HemOption k_struct[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "Unique module name; its fields are called name.field (name.u: displacement in m).", 0,
      NULL),
    O("kind", HEM_OPT_NAME, "", 0, 31, 0, 1, 0.0, NULL, "struct", "Which physics module runs.", 0,
      NULL),
    O("region", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "domain", NULL,
      "Region it runs on ('domain': the electromagnetic domain). Cells inside objects take the "
      "object's material: a material with a mechanical group is solid, any other is void "
      "(a free surface).", 0, "region"),
    O("units", HEM_OPT_OBJECT, "", 0, 0, 0, 0, 0.0, NULL, "units",
      "The module's own units; structures work in SI, so only 1, 1, 1 is accepted.", ADV, NULL),
    O("analysis", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "dynamic", "dynamic|static|modal",
      "dynamic: elastic waves in time (seismic and ultrasonic waves, vibration) on the "
      "staggered velocity-stress grid; static: the deformation and stress under loads, gravity "
      "and thermal expansion, solved again whenever the temperature changes (thermal stress, "
      "slow deformation); modal: the natural frequencies and mode shapes.", 0, NULL),
    O("background", HEM_OPT_STRING, "", 0, 47, 0, 0, 0.0, "none", NULL,
      "What fills cells no object covers: 'none' (void: the bodies' surfaces are free) or a "
      "scene or library material with a mechanical group (a half-space of rock, a block of "
      "steel).", 0, NULL),
    O("device", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "auto", "auto|cpu|gpu",
      "Where it runs: cpu (double precision), gpu (single precision) or auto (the GPU for "
      "grids of 32768 cells or more, when one is available).", 0, NULL),
    O("courant", HEM_OPT_NUMBER, "1", 0.0, 1.0, 1, 0, 0.9, NULL, NULL,
      "Time step as a fraction of the stability limit 1 / (c_P sqrt(1/hx^2 + 1/hy^2 + "
      "1/hz^2)) of the fastest (unrelaxed) compressional speed in the region.", 0, NULL),
    O("time_step", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "A fixed time step (0: from courant). Refused when it is above the stability limit.", ADV,
      NULL),
    O("attenuation", HEM_OPT_BOOL, "", 0, 0, 0, 0, 1.0, NULL, NULL,
      "Materials with a loss factor attenuate waves (a constant quality factor Q = 1 / loss "
      "factor over the attenuation band, with the matching velocity dispersion); off: every "
      "material is perfectly elastic.", 0, NULL),
    O("mechanisms", HEM_OPT_INTEGER, "", 1.0, 4.0, 0, 0, 3.0, NULL, NULL,
      "Relaxation mechanisms of the standard linear solids that make the constant Q (more: a "
      "flatter Q over a wider band, more memory).", ADV, NULL),
    O("band_low", HEM_OPT_NUMBER, "Hz", 0.0, 1e12, 0, 0, 0.0, NULL, NULL,
      "Lowest frequency of the band Q is held constant over (0: a twentieth of the highest "
      "source frequency).", ADV, NULL),
    O("band_high", HEM_OPT_NUMBER, "Hz", 0.0, 1e12, 0, 0, 0.0, NULL, NULL,
      "Highest frequency of the constant-Q band (0: twice the highest source frequency).", ADV,
      NULL),
    O("temperature_source", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "auto", "auto|coupling|fixed|none",
      "Where each cell's temperature comes from for thermal expansion (static analysis): "
      "coupling (a module feeding name.temperature, such as heat.T), fixed (the temperature "
      "option everywhere), none (no thermal strain), or auto (a coupling when one feeds it, else "
      "none).", 0, NULL),
    OW("temperature_source=fixed", "temperature", HEM_OPT_NUMBER, "K", 0.0, 1e5, 1, 0, 293.15,
       NULL, NULL, "The temperature of every cell when temperature_source is fixed.", ANIM, NULL),
    O("reference_temperature", HEM_OPT_NUMBER, "K", 0.0, 1e5, 1, 0, 293.15, NULL, NULL,
      "The stress-free temperature: a cell expands by alpha (T - reference_temperature).", 0,
      NULL),
    O("gravity", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "none", "none|environment|standard",
      "Self-weight (static analysis): none, the environment's gravity at each cell (a planet's, "
      "an orbit's), or standard gravity 9.80665 m/s^2 down the z axis.", 0, NULL),
    O("loads", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Static loads: point forces, pressures and tractions on faces of the region's box.", 0,
      "struct.load"),
    O("tolerance", HEM_OPT_NUMBER, "1", 1e-14, 0.1, 0, 0, 1e-8, NULL, NULL,
      "Relative residual the conjugate-gradient solves stop at (static and modal analysis; on "
      "the GPU, single-precision corrections are refined against double-precision residuals "
      "until they meet it).", ADV, NULL),
    O("max_iterations", HEM_OPT_INTEGER, "", 1.0, 1e9, 0, 0, 200000.0, NULL, NULL,
      "Most conjugate-gradient iterations of one solve.", ADV, NULL),
    OW("analysis=modal", "modes", HEM_OPT_INTEGER, "", 1.0, 50.0, 0, 0, 6.0, NULL, NULL,
       "How many of the lowest natural frequencies and mode shapes to find.", 0, NULL),
    OW("analysis=modal", "mode_shown", HEM_OPT_INTEGER, "", 1.0, 50.0, 0, 0, 1.0, NULL, NULL,
       "The mode whose shape the fields (u, stress, von_mises) show.", ANIM, NULL),
    OW("analysis=modal", "mode_scale", HEM_OPT_NUMBER, "m", 0.0, 1e9, 0, 0, 0.0, NULL, NULL,
       "Largest displacement of the shown mode shape in the fields (0: 1 % of the region's "
       "largest side).", 0, NULL),
    O("max_samples", HEM_OPT_INTEGER, "", 1.0, 1e9, 0, 0, 1e7, NULL, NULL,
      "Safety cap: most samples kept per probe (later samples are dropped, with a warning).", ADV,
      NULL),
    O("boundaries", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Conditions on the faces of the region's box (faces not listed are free surfaces).", 0,
      "struct.boundary"),
    O("sources", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Wave sources: point forces, explosions, moment tensors (earthquakes), transducers and "
      "plane waves, each with a signal.", 0, "struct.source"),
    O("probes", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Points where the velocity and displacement are recorded every step (seismograms, "
      "receiver traces).", 0, "struct.probe"),
};

static const HemOption k_boundary[] = {
    O("where", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL,
      "xmin|xmax|ymin|ymax|zmin|zmax|all|object",
      "A face of the region's box, all six, or an object (static and modal analysis: every "
      "node of the object's cells is held). Later entries override earlier ones.", 0, NULL),
    OW("where=object", "entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
       "The object that is held (a wall mount, a foundation).", 0, "object"),
    O("type", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL, "free|fixed|symmetry|cpml",
      "free: no traction (a free surface); fixed: no motion (clamped); symmetry: no normal "
      "motion and no shear traction (a mirror plane); cpml: an absorbing layer of the "
      "region's outer cells (an unbounded medium).", 0, NULL),
    OW("type=cpml", "cells", HEM_OPT_INTEGER, "", 1.0, 256.0, 0, 0, 12.0, NULL, NULL,
       "Thickness of the absorbing layer in cells (taken from the region's outer cells: keep "
       "sources and probes out of it).", 0, NULL),
    OW("type=cpml", "reflection", HEM_OPT_NUMBER, "1", 0.0, 0.1, 1, 0, 1e-6, NULL, NULL,
       "Theoretical reflection of the layer at normal incidence; sets its strongest damping.",
       ADV, NULL),
    OW("type=cpml", "order", HEM_OPT_NUMBER, "1", 1.0, 6.0, 0, 0, 2.0, NULL, NULL,
       "Polynomial grading of the damping through the layer.", ADV, NULL),
    OW("type=cpml", "kappa_max", HEM_OPT_NUMBER, "1", 1.0, 50.0, 0, 0, 1.0, NULL, NULL,
       "Coordinate stretching at the outer wall (1: none).", ADV, NULL),
    OW("type=cpml", "alpha_frequency", HEM_OPT_NUMBER, "Hz", 0.0, 1e12, 0, 0, 0.0, NULL, NULL,
       "Complex frequency shift of the layer (CFS alpha = 2 pi f), which absorbs grazing and "
       "evanescent waves better (0: half the highest source frequency).", ADV, NULL),
};

static const HemOption k_load[] = {
    O("kind", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL, "force|pressure|traction",
      "force: a point force; pressure: a normal pressure on a face of the box (pushing into the "
      "body); traction: a force per area along direction on a face (shear or any direction).", 0,
      NULL),
    OW("kind=pressure|traction", "where", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "zmax",
       "xmin|xmax|ymin|ymax|zmin|zmax", "The face of the region's box the load acts on.", 0,
       NULL),
    OW("kind=pressure|traction", "entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
       "Only the face's cells of this object.", 0, "object"),
    OW("kind=force", "position", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "Where the force acts (spread over the eight nodes of its cell).", ANIM, NULL),
    OW("kind=force|traction", "direction", HEM_OPT_VEC3, "1", -1.0, 1.0, 0, 0, 0.0, NULL, NULL,
       "Direction of the force or traction (normalised; zero: down, -z).", 0, NULL),
    O("amount", HEM_OPT_NUMBER, "", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "The force (N) or the pressure or traction (Pa).", ANIM, NULL),
};

static const HemOption k_source[] = {
    O("name", HEM_OPT_STRING, "", 0, 47, 0, 0, 0.0, "", NULL, "A label.", 0, NULL),
    O("kind", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL,
      "force|explosion|moment_tensor|transducer|plane",
      "force: a point force; explosion: an isotropic moment (a blast, a volume source); "
      "moment_tensor: an earthquake's six moment components; transducer: a disc of traction "
      "(an ultrasonic probe on a surface); plane: a whole plane of traction that sends plane "
      "waves.", 0, NULL),
    O("entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "The source moves with this object: position is then an offset from the object's "
      "centre.", 0, "object"),
    O("position", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Where it acts (transducer: the centre of the disc; plane: its position along the axis).",
      ANIM, NULL),
    OW("kind=force|transducer|plane", "direction", HEM_OPT_VEC3, "1", -1.0, 1.0, 0, 0, 0.0, NULL,
       NULL,
       "Direction of the force or traction (normalised; zero: along the axis, or -z for a "
       "force). Along the normal a transducer or plane sends compressional waves, across it "
       "shear waves.", 0, NULL),
    OW("kind=transducer|plane", "axis", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "z", "x|y|z",
       "Normal of the disc or plane.", 0, NULL),
    OW("kind=transducer", "radius", HEM_OPT_NUMBER, "m", 0.0, BIG, 1, 0, 0.005, NULL, NULL,
       "Radius of the transducer's disc.", 0, NULL),
    OW("kind=force", "force", HEM_OPT_NUMBER, "N", -BIG, BIG, 0, 0, 1.0, NULL, NULL,
       "Peak force, times the signal.", ANIM, NULL),
    OW("kind=explosion", "moment", HEM_OPT_NUMBER, "N m", -BIG, BIG, 0, 0, 1.0, NULL, NULL,
       "Peak isotropic moment M0 (its moment history is M0 times the signal).", ANIM, NULL),
    {.key = "moment_tensor",
     .type = HEM_OPT_ARRAY,
     .unit = "N m",
     .min = -BIG,
     .max = BIG,
     .help = "Moment tensor components Mxx, Myy, Mzz, Myz, Mxz, Mxy (the moment history is "
             "each times the signal).",
     .offset = HEM_NO_OFFSET,
     .when = "kind=moment_tensor"},
    OW("kind=transducer|plane", "stress", HEM_OPT_NUMBER, "Pa", -BIG, BIG, 0, 0, 1e3, NULL, NULL,
       "Peak traction on the disc or plane, times the signal.", ANIM, NULL),
    O("signal", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "ricker",
      "gaussian|gaussian_derivative|ricker|sine|tone_burst|chirp|impulse|noise|wav",
      "Time signal, peak 1: gaussian (a smooth pulse 60 dB down at frequency), its time "
      "derivative, ricker (a wavelet peaking at frequency, the usual seismic source), sine "
      "(smoothly ramped on), tone_burst (cycles of a sine in a Hann window, the usual "
      "ultrasonic pulse), chirp (a linear sweep), impulse (one step), noise (white, Gaussian), "
      "or wav (a recording).", 0, NULL),
    OW(PULSES, "frequency", HEM_OPT_NUMBER, "Hz", 0.0, 1e12, 1, 0, 10.0, NULL, NULL,
       "Frequency of the signal (gaussian: where its spectrum is 60 dB down; ricker: its peak; "
       "chirp: where the sweep starts).", ANIM, NULL),
    OW("signal=chirp", "frequency_end", HEM_OPT_NUMBER, "Hz", 0.0, 1e12, 1, 0, 40.0, NULL, NULL,
       "Where the sweep ends.", 0, NULL),
    OW("signal=chirp|noise", "duration", HEM_OPT_NUMBER, "s", 0.0, BIG, 1, 0, 1.0, NULL, NULL,
       "Length of the sweep or the noise.", 0, NULL),
    OW("signal=tone_burst", "cycles", HEM_OPT_NUMBER, "1", 0.0, 1e6, 1, 0, 5.0, NULL, NULL,
       "Number of cycles in the burst.", 0, NULL),
    OW("signal=sine", "ramp_cycles", HEM_OPT_NUMBER, "1", 0.0, 1e6, 0, 0, 2.0, NULL, NULL,
       "Cycles over which the sine is ramped on (raised cosine).", 0, NULL),
    OW("signal=sine", "phase", HEM_OPT_NUMBER, "deg", -360.0, 360.0, 0, 0, 0.0, NULL, NULL,
       "Phase of the sine.", ANIM, NULL),
    O("delay", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "The signal starts this much later (pulses already start late enough to start "
      "smoothly).", ANIM, NULL),
    OW("signal=noise", "seed", HEM_OPT_INTEGER, "", 0.0, 4294967295.0, 0, 0, 1.0, NULL, NULL,
       "Seed of the noise (the same seed gives the same noise on every machine).", 0, NULL),
    OW("signal=wav", "file", HEM_OPT_STRING, "", 0, 1023, 0, 0, 0.0, "", NULL,
       "The WAV file (a recorded ground motion or drive signal; resampled to the time step).", 0,
       NULL),
    OW("signal=wav", "channel", HEM_OPT_INTEGER, "", 0.0, 255.0, 0, 0, 0.0, NULL, NULL,
       "Channel of the recording (0: the first).", 0, NULL),
    OW("signal=wav", "gain", HEM_OPT_NUMBER, "1", -BIG, BIG, 0, 0, 1.0, NULL, NULL,
       "Scale of the recording: full scale times gain is the source's peak.", ANIM, NULL),
};

static const HemOption k_probe[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "Name of the probe (its series is reported under it).", 0, NULL),
    O("entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "The probe moves with this object: position is then an offset from the object's centre.",
      0, "object"),
    O("position", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Where it records (each component is interpolated between its staggered points).", ANIM,
      NULL),
};

static const HemOption k_op_setup[] = {
    O("entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "The object to give structures (a bracket, a beam, a block of ground): its region "
      "follows its bounds.", 0, "object"),
    O("region", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "An existing region (or 'domain') instead of an object; with an object, the name of its "
      "region (default: the object's name).", 0, "region"),
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 0, 0.0, "struct", NULL,
      "The structures module (created, or updated when it exists).", 0, NULL),
    O("cell", HEM_OPT_VEC3, "m", 0.0, 1e299, 1, 0, 0.0, NULL, NULL,
      "Cell size of the region (needed when it is new; cubes).", 0, NULL),
    O("options", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Options of the module (module.struct), merged into it; null removes one.", 0, NULL),
    O("temperature_from", HEM_OPT_FIELD, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "A temperature (K) of another module to couple into the module's temperature for "
      "thermal stress (heat.T): the analysis becomes static when not given and the "
      "temperature comes from the coupling.", 0, NULL),
};
/* clang-format on */

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const HemOptionSet k_sets[] = {
    {"module.struct", "Structures", "physics[] (kind struct)",
     "Structural mechanics on its region: elastic waves on a staggered velocity-stress grid, "
     "statics and thermal stress by voxel finite elements, or natural frequencies and modes, "
     "with each material's density, Young's modulus, Poisson's ratio, thermal expansion and "
     "loss factor; free, fixed, symmetry and absorbing boundaries, supports, loads, sources "
     "and probes. Publishes u (displacement, m), v (velocity, m/s), stress (Pa: xx yy zz yz "
     "xz xy), von_mises (Pa) and yield_ratio (von Mises over the yield strength); needs "
     "temperature (K) for thermal stress and gravity (m/s^2) from the environment.",
     k_struct, N(k_struct), 1, 0},
    {"struct.boundary", "Structural boundary", "physics[].boundaries[] (kind struct)",
     "A condition on a face of a structures module's box.", k_boundary, N(k_boundary), 1, 0},
    {"struct.source", "Wave source", "physics[].sources[] (kind struct)",
     "A source of elastic waves of a structures module.", k_source, N(k_source), 1, 0},
    {"struct.load", "Load", "physics[].loads[] (kind struct)",
     "A static load of a structures module.", k_load, N(k_load), 1, 0},
    {"struct.probe", "Receiver", "physics[].probes[] (kind struct)",
     "A point where a structures module records velocity and displacement.", k_probe, N(k_probe), 1,
     0},
    {"op.struct.setup", "Structures", "operator", "Parameters of the struct.setup operator.",
     k_op_setup, N(k_op_setup), 0, 0},
};

const HemOptionSet *hem_struct_option_sets(int *count) {
    *count = N(k_sets);
    return k_sets;
}
