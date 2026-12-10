#include "acoustics/acoustics_options.h"

#include <stddef.h>

/* clang-format off */
#define BIG 1e300
/* one option: key, type, unit, min, max, min_open, required, default, default string, choices,
 * help, flags, ref */
#define O(k, t, u, lo, hi, open, req, d, ds, ch, h, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = HEM_NO_OFFSET, .flags = (fl), .ref = (r)}
/* the same, applying only when a sibling key has one of some values ("type=impedance") */
#define OW(wh, k, t, u, lo, hi, open, req, d, ds, ch, h, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = HEM_NO_OFFSET, .flags = (fl), .ref = (r), .when = (wh)}
#define ANIM HEM_OPTF_ANIMATABLE
#define ADV  HEM_OPTF_ADVANCED
#define TEMPERATURE_FIELD "temperature_source=auto|environment|coupling"
#define PULSES "signal=gaussian|gaussian_derivative|ricker|sine|tone_burst|chirp"

static const HemOption k_acoustics[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "Unique module name; its fields are called name.field (name.p: sound pressure in Pa).", 0,
      NULL),
    O("kind", HEM_OPT_NAME, "", 0, 31, 0, 1, 0.0, NULL, "acoustics", "Which physics module runs.",
      0, NULL),
    O("region", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "domain", NULL,
      "Region it runs on ('domain': the electromagnetic domain). Cells inside objects take the "
      "object's material: a material with an acoustic group carries sound, any other is a wall.",
      0, "region"),
    O("units", HEM_OPT_OBJECT, "", 0, 0, 0, 0, 0.0, NULL, "units",
      "The module's own units; acoustics works in SI, so only 1, 1, 1 is accepted.", ADV, NULL),
    O("background", HEM_OPT_STRING, "", 0, 47, 0, 0, 0.0, "environment", NULL,
      "What fills cells no object covers: 'environment' (the environment's ambient gas at its "
      "pressure, temperature and composition, so a Mars atmosphere just works; standard air "
      "without one), a scene or library material with an acoustic group (water), or 'none' "
      "(walls).", 0, NULL),
    O("device", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "auto", "auto|cpu|gpu",
      "Where it runs: cpu (double precision), gpu (single precision) or auto (the GPU for "
      "grids of 32768 cells or more, when one is available).", 0, NULL),
    O("courant", HEM_OPT_NUMBER, "1", 0.0, 1.0, 1, 0, 0.9, NULL, NULL,
      "Time step as a fraction of the stability limit h / (c sqrt(3)) of the fastest sound "
      "speed in the region.", 0, NULL),
    O("time_step", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "A fixed time step (0: from courant). Refused when it is above the stability limit.", ADV,
      NULL),
    O("speed_margin", HEM_OPT_NUMBER, "1", 1.0, 10.0, 0, 0, 1.1, NULL, NULL,
      "The time step leaves room for the speed of sound to rise by this factor while it runs "
      "(a region heated by a coupled heat module); faster sound than that is an error.", ADV,
      NULL),
    O("temperature_source", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "auto",
      "auto|environment|coupling|fixed",
      "Where each cell's temperature comes from, for the speed of sound and density c(T), "
      "rho(T): coupling (a module feeding name.temperature, such as heat.T), environment (its "
      "ambient temperature), fixed (the temperature option), or auto (a coupling when one "
      "feeds it, else the environment when the scene has one, else fixed).", 0, NULL),
    O("temperature", HEM_OPT_NUMBER, "K", 0.0, 1e5, 1, 0, 293.15, NULL, NULL,
      "Temperature used when it comes from nowhere else (temperature_source fixed, or auto "
      "without a coupling or an environment).", ANIM, NULL),
    O("pressure", HEM_OPT_NUMBER, "Pa", 0.0, 1e12, 0, 0, 0.0, NULL, NULL,
      "Static pressure of the gases (0: the environment's ambient pressure, else 101325 Pa); "
      "gives their density rho = p M / (R T).", 0, NULL),
    O("gas_law", HEM_OPT_BOOL, "", 0, 0, 0, 0, 1.0, NULL, NULL,
      "Gases (the ambient medium, and materials whose fluid group is an ideal gas) take "
      "c = sqrt(gamma R T / M) and rho = p M / (R T) at each cell's temperature; otherwise "
      "every material uses its acoustic sound_speed and density (constants or tables in T).", 0,
      NULL),
    OW(TEMPERATURE_FIELD, "property_update", HEM_OPT_NUMBER, "K", 0.0, 1e5, 0, 0, 0.25, NULL, NULL,
       "When temperature comes from a field: the speed of sound and density are evaluated again "
       "once a cell's temperature has moved this much since they were (0: every window).", ADV,
       NULL),
    O("air_absorption", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "none", "none|iso9613",
      "Frequency-dependent absorption of the ambient air: none, or ISO 9613-1 (the oxygen and "
      "nitrogen relaxations and classical absorption at the cell's temperature, the ambient "
      "pressure and the humidity), added to every cell of the ambient medium.", 0, NULL),
    OW("air_absorption=iso9613", "humidity", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0, 0, 0.5, NULL, NULL,
       "Relative humidity of the air, 0 to 1 (ISO 9613-1 absorption).", ANIM, NULL),
    O("spl_start", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "The root-mean-square pressure and sound pressure level fields (name.p_rms, name.spl) "
      "average from this time on.", 0, NULL),
    O("max_samples", HEM_OPT_INTEGER, "", 1.0, 1e9, 0, 0, 1e7, NULL, NULL,
      "Safety cap: most samples kept per probe (later samples are dropped, with a warning).", ADV,
      NULL),
    O("boundaries", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Boundary conditions on the faces of the region's box and on the surfaces of walls "
      "(faces not listed are rigid; a wall whose material has an absorption coefficient "
      "absorbs).", 0, "acoustics.boundary"),
    O("sources", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Sound sources: monopoles, dipoles, pistons, plane waves and pressure points, each with "
      "a signal (pulses, tones, sweeps, noise or a WAV file).", 0, "acoustics.source"),
    O("probes", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Listening points: the pressure every step (impulse responses, spectra).", 0,
      "acoustics.probe"),
    O("monitors", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Maps over a plane or the whole region: complex pressure at chosen frequencies (dft) or "
      "the sound pressure level over a time window (spl).", 0, "acoustics.monitor"),
};

static const HemOption k_boundary[] = {
    O("where", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL,
      "xmin|xmax|ymin|ymax|zmin|zmax|surface|all",
      "A face of the region's box, 'surface' (faces between the medium and walls inside the "
      "region), or 'all' (the six faces and the surfaces). Later entries override earlier ones.",
      0, NULL),
    OW("where=surface|all", "entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
       "Only the surfaces of this object (absent: see material).", 0, "object"),
    OW("where=surface|all", "material", HEM_OPT_STRING, "", 0, 47, 0, 0, 0.0, "", NULL,
       "Only the surfaces of walls of this material (absent with no entity: every surface).", 0,
       NULL),
    O("type", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL,
      "rigid|soft|impedance|absorption|cpml|symmetry|periodic",
      "rigid and symmetry: no flow through it; soft: zero pressure (a free water surface); "
      "impedance: a locally reacting surface Z = R + i w M + K / (i w); absorption: the "
      "resistance that absorbs the given fraction at normal incidence; cpml: an absorbing "
      "layer of the region's outer cells (free field); periodic: the opposite face continues "
      "(both faces of an axis).", 0, NULL),
    OW("type=impedance", "resistance", HEM_OPT_NUMBER, "Pa s/m", 0.0, 1e12, 0, 0, 413.0, NULL, NULL,
       "Real part R of the surface impedance (air's characteristic impedance rho c is about "
       "413 Pa s/m).", ANIM, NULL),
    OW("type=impedance", "mass", HEM_OPT_NUMBER, "kg/m^2", 0.0, 1e6, 0, 0, 0.0, NULL, NULL,
       "Mass per area M of the surface (a membrane or panel absorber).", ANIM, NULL),
    OW("type=impedance", "stiffness", HEM_OPT_NUMBER, "Pa/m", 0.0, 1e15, 0, 0, 0.0, NULL, NULL,
       "Stiffness per area K of the surface (the air cavity behind a panel: rho c^2 / depth); "
       "with mass it resonates at sqrt(K / M) / 2 pi.", ANIM, NULL),
    OW("type=absorption", "absorption", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0, 0, 0.5, NULL, NULL,
       "Fraction of the incident energy absorbed at normal incidence (0: rigid, 1: matched to "
       "the medium).", ANIM, NULL),
    OW("type=cpml", "cells", HEM_OPT_INTEGER, "", 1.0, 256.0, 0, 0, 12.0, NULL, NULL,
       "Thickness of the absorbing layer in cells (taken from the region's outer cells: keep "
       "sources and probes out of it).", 0, NULL),
    OW("type=cpml", "reflection", HEM_OPT_NUMBER, "1", 0.0, 0.1, 1, 0, 1e-6, NULL, NULL,
       "Theoretical reflection of the layer at normal incidence; sets its strongest damping.",
       ADV, NULL),
    OW("type=cpml", "order", HEM_OPT_NUMBER, "1", 1.0, 6.0, 0, 0, 3.0, NULL, NULL,
       "Polynomial grading of the damping through the layer.", ADV, NULL),
    OW("type=cpml", "kappa_max", HEM_OPT_NUMBER, "1", 1.0, 50.0, 0, 0, 1.0, NULL, NULL,
       "Coordinate stretching at the outer wall (1: none).", ADV, NULL),
    OW("type=cpml", "alpha_frequency", HEM_OPT_NUMBER, "Hz", 0.0, 1e9, 0, 0, 0.0, NULL, NULL,
       "Complex frequency shift of the layer (CFS alpha = 2 pi f), which absorbs low "
       "frequencies and evanescent waves better (0: none).", ADV, NULL),
};

static const HemOption k_source[] = {
    O("name", HEM_OPT_STRING, "", 0, 47, 0, 0, 0.0, "", NULL, "A label.", 0, NULL),
    O("kind", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL, "monopole|dipole|piston|plane|pressure",
      "monopole: a point that breathes a volume flow; dipole: a point force; piston: a disc "
      "whose faces move with a velocity (a loudspeaker in a wall); plane: a sheet that sends "
      "plane waves both ways; pressure: a point held at a pressure.", 0, NULL),
    O("entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "The source moves with this object: position is then an offset from the object's "
      "centre.", 0, "object"),
    O("position", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Where it is (plane: its position along the axis is used; piston: the centre of the "
      "disc).", ANIM, NULL),
    OW("kind=dipole|piston|plane", "axis", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "x", "x|y|z",
       "Direction of the force, the piston's normal or the plane's normal.", 0, NULL),
    OW("kind=piston", "radius", HEM_OPT_NUMBER, "m", 0.0, BIG, 1, 0, 0.05, NULL, NULL,
       "Radius of the piston.", 0, NULL),
    OW("kind=monopole", "flow", HEM_OPT_NUMBER, "m^3/s", -BIG, BIG, 0, 0, 1e-4, NULL, NULL,
       "Peak volume flow (volume velocity) of the monopole, times the signal.", ANIM, NULL),
    OW("kind=dipole", "force", HEM_OPT_NUMBER, "N", -BIG, BIG, 0, 0, 0.01, NULL, NULL,
       "Peak force of the dipole along its axis, times the signal.", ANIM, NULL),
    OW("kind=piston|plane", "velocity", HEM_OPT_NUMBER, "m/s", -BIG, BIG, 0, 0, 1e-3, NULL, NULL,
       "Peak normal velocity of the piston, or of the plane wave sent each way, times the "
       "signal.", ANIM, NULL),
    OW("kind=pressure", "pressure", HEM_OPT_NUMBER, "Pa", -BIG, BIG, 0, 0, 1.0, NULL, NULL,
       "Peak pressure the point is held at, times the signal.", ANIM, NULL),
    O("signal", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "gaussian",
      "gaussian|gaussian_derivative|ricker|sine|tone_burst|chirp|impulse|noise|wav",
      "Time signal, peak 1: gaussian (a smooth pulse 60 dB down at frequency), its time "
      "derivative, ricker (a wavelet peaking at frequency), sine (smoothly ramped on), "
      "tone_burst (cycles of a sine in a Hann window), chirp (a linear sweep), impulse (one "
      "step: an impulse response), noise (white, Gaussian), or wav (a recording).", 0, NULL),
    OW(PULSES, "frequency", HEM_OPT_NUMBER, "Hz", 0.0, 1e12, 1, 0, 1000.0, NULL, NULL,
       "Frequency of the signal (gaussian: where its spectrum is 60 dB down; chirp: where the "
       "sweep starts).", ANIM, NULL),
    OW("signal=chirp", "frequency_end", HEM_OPT_NUMBER, "Hz", 0.0, 1e12, 1, 0, 4000.0, NULL, NULL,
       "Where the sweep ends.", 0, NULL),
    OW("signal=chirp|noise", "duration", HEM_OPT_NUMBER, "s", 0.0, BIG, 1, 0, 0.01, NULL, NULL,
       "Length of the sweep or the noise.", 0, NULL),
    OW("signal=tone_burst", "cycles", HEM_OPT_NUMBER, "1", 0.0, 1e6, 1, 0, 5.0, NULL, NULL,
       "Number of cycles in the burst.", 0, NULL),
    OW("signal=sine", "ramp_cycles", HEM_OPT_NUMBER, "1", 0.0, 1e6, 0, 0, 2.0, NULL, NULL,
       "Cycles over which the sine is ramped on (raised cosine), so it starts without a click.",
       0, NULL),
    OW("signal=sine", "phase", HEM_OPT_NUMBER, "deg", -360.0, 360.0, 0, 0, 0.0, NULL, NULL,
       "Phase of the sine.", ANIM, NULL),
    O("delay", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "The signal starts this much later (pulses already start late enough to start "
      "smoothly).", ANIM, NULL),
    OW("signal=noise", "seed", HEM_OPT_INTEGER, "", 0.0, 4294967295.0, 0, 0, 1.0, NULL, NULL,
       "Seed of the noise (the same seed gives the same noise on every machine).", 0, NULL),
    OW("signal=wav", "file", HEM_OPT_STRING, "", 0, 1023, 0, 0, 0.0, "", NULL,
       "The WAV file (PCM 8, 16, 24 or 32 bit, or 32/64-bit float; any sample rate, "
       "resampled to the time step).", 0, NULL),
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
      "Where it listens (the pressure is interpolated between cell centres).", ANIM, NULL),
    O("velocity", HEM_OPT_BOOL, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Also record the particle velocity (3 components, m/s).", ADV, NULL),
};

static const HemOption k_op_setup[] = {
    O("entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "The object to fill with sound (a room, an enclosure): its region follows its bounds.", 0,
      "object"),
    O("region", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "An existing region (or 'domain') instead of an object; with an object, the name of its "
      "region (default: the object's name).", 0, "region"),
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 0, 0.0, "acoustics", NULL,
      "The acoustics module (created, or updated when it exists).", 0, NULL),
    O("cell", HEM_OPT_VEC3, "m", 0.0, 1e299, 1, 0, 0.0, NULL, NULL,
      "Cell size of the region (needed when it is new; 10 cells per shortest wavelength).", 0,
      NULL),
    O("options", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Options of the module (module.acoustics), merged into it; null removes one.", 0, NULL),
    O("temperature_from", HEM_OPT_FIELD, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "A temperature (K) of another module that sets the speed of sound, e.g. heat.T.", 0, NULL),
};

static const HemOption k_monitor[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL, "Name of the monitor.", 0, NULL),
    O("kind", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "dft", "dft|spl",
      "dft: the complex pressure at each frequency (a running Fourier transform); spl: the "
      "sound pressure level (Leq) between start and end.", 0, NULL),
    O("extent", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "plane", "plane|volume",
      "A plane through the region, or the whole region.", 0, NULL),
    OW("extent=plane", "axis", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "z", "x|y|z",
       "Normal of the plane.", 0, NULL),
    OW("extent=plane", "position", HEM_OPT_NUMBER, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "Coordinate of the plane along its axis (the nearest layer of cell centres).", 0, NULL),
    OW("kind=dft", "frequencies", HEM_OPT_ARRAY, "Hz", 0.0, 1e12, 1, 0, 0.0, NULL, NULL,
       "Frequencies of the map (up to 64).", 0, NULL),
    O("start", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Accumulation starts at this time.", 0, NULL),
    O("end", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Accumulation stops at this time (0: never).", 0, NULL),
};
/* clang-format on */

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const HemOptionSet k_sets[] = {
    {"module.acoustics", "Acoustics", "physics[] (kind acoustics)",
     "Linear acoustics on its region: sound pressure and particle velocity on a staggered "
     "grid, with each material's speed of sound, density and attenuation (relaxation "
     "processes), boundaries from rigid to absorbing, sources, probes and maps. Publishes p "
     "(Pa), v (m/s), p_rms (Pa) and spl (dB re 20 uPa); needs temperature (K), from a coupling "
     "or the environment, when the speed of sound follows it.",
     k_acoustics, N(k_acoustics), 1, 0},
    {"acoustics.boundary", "Acoustic boundary", "physics[].boundaries[] (kind acoustics)",
     "A boundary condition of an acoustics module.", k_boundary, N(k_boundary), 1, 0},
    {"acoustics.source", "Sound source", "physics[].sources[] (kind acoustics)",
     "A sound source of an acoustics module.", k_source, N(k_source), 1, 0},
    {"acoustics.probe", "Microphone", "physics[].probes[] (kind acoustics)",
     "A point where an acoustics module records the pressure.", k_probe, N(k_probe), 1, 0},
    {"acoustics.monitor", "Sound map", "physics[].monitors[] (kind acoustics)",
     "A frequency or level map of an acoustics module.", k_monitor, N(k_monitor), 1, 0},
    {"op.acoustics.setup", "Acoustics", "operator", "Parameters of the acoustics.setup operator.",
     k_op_setup, N(k_op_setup), 0, 0},
};

const HemOptionSet *hem_acoustics_option_sets(int *count) {
    *count = N(k_sets);
    return k_sets;
}
