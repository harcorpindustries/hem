/*
 * The option sets of the scene items (see schema/options.h), bound to their structs. Keep each
 * set in the order the editors should show it; labels are sentence case and name the quantity,
 * help lines say what it does in plain words.
 */
#include "schema/sets.h"

#include "hem/scene.h"

#include <stddef.h>

/* lengths from a picometre to 10 km, frequencies from 1 Hz to 100 PHz */
#define LEN_MAX  1e4
#define FREQ_MIN 1.0
#define FREQ_MAX 1e17

#define NUM(k, l, h, u, lo, hi, owner, field)                                                      \
    {.key = (k),                                                                                   \
     .label = (l),                                                                                 \
     .help = (h),                                                                                  \
     .type = HEM_OPT_NUMBER,                                                                       \
     .unit = (u),                                                                                  \
     .min = (lo),                                                                                  \
     .max = (hi),                                                                                  \
     .offset = offsetof(owner, field)}
#define VEC(k, l, h, u, lo, hi, owner, field)                                                      \
    {.key = (k),                                                                                   \
     .label = (l),                                                                                 \
     .help = (h),                                                                                  \
     .type = HEM_OPT_VEC3,                                                                         \
     .unit = (u),                                                                                  \
     .min = (lo),                                                                                  \
     .max = (hi),                                                                                  \
     .offset = offsetof(owner, field)}
#define NAME(owner)                                                                                \
    {.key = "name",                                                                                \
     .label = "Name",                                                                              \
     .help = "Unique name, used in results and by agents",                                         \
     .type = HEM_OPT_STRING,                                                                       \
     .unit = "",                                                                                   \
     .max_count = HEM_NAME_MAX,                                                                    \
     .offset = offsetof(owner, name)}

/* ------------------------------------------------------------------ shared choices */

static const char *const k_axes[3] = {"X", "Y", "Z"};
static const char *const k_axes_json[3] = {"x", "y", "z"};
static const int k_axes_v[3] = {0, 1, 2};
static const char *const k_sign[2] = {"+ (towards larger values)",
                                      "\xe2\x88\x92 (towards smaller values)"};
static const char *const k_sign_json[2] = {"+", "-"};
static const int k_sign_v[2] = {1, -1};
static const char *const k_ecomp[3] = {"Ex", "Ey", "Ez"};
static const char *const k_comp[6] = {"Ex", "Ey", "Ez", "Hx", "Hy", "Hz"};
static const int k_comp_v[6] = {0, 1, 2, 3, 4, 5};

/* ------------------------------------------------------------------ waveform */

static int wave_is_gaussian(const void *o) {
    return ((const HemWaveform *)o)->type == HEM_WAVE_GAUSSIAN;
}
static int wave_has_f0(const void *o) {
    return ((const HemWaveform *)o)->type != HEM_WAVE_GAUSSIAN;
}
static int wave_is_mod(const void *o) {
    return ((const HemWaveform *)o)->type == HEM_WAVE_MOD_GAUSSIAN;
}

static const char *const k_wave[4] = {"Gaussian", "Modulated Gaussian", "Ricker",
                                      "Continuous wave"};
static const char *const k_wave_json[4] = {"gaussian", "modulated_gaussian", "ricker", "sine"};
static const int k_wave_v[4] = {HEM_WAVE_GAUSSIAN, HEM_WAVE_MOD_GAUSSIAN, HEM_WAVE_RICKER,
                                HEM_WAVE_SINE};

static const HemOption k_waveform[] = {
    {.key = "type",
     .label = "Waveform",
     .help = "Shape of the signal in time",
     .type = HEM_OPT_ENUM,
     .unit = "",
     .n_items = 4,
     .items = k_wave,
     .json_items = k_wave_json,
     .values = k_wave_v,
     .offset = offsetof(HemWaveform, type)},
    NUM("amplitude", "Amplitude",
        "Peak value: A for current sources, V/m for plane waves, V for ports", "", -1e12, 1e12,
        HemWaveform, amplitude),
    {.key = "f_max",
     .label = "f max",
     .help = "Highest frequency: the spectrum is 20 dB down here",
     .type = HEM_OPT_NUMBER,
     .unit = "Hz",
     .min = FREQ_MIN,
     .max = FREQ_MAX,
     .offset = offsetof(HemWaveform, f_max),
     .visible = wave_is_gaussian},
    {.key = "f0",
     .label = "f0",
     .help = "Centre, peak or continuous-wave frequency",
     .type = HEM_OPT_NUMBER,
     .unit = "Hz",
     .min = FREQ_MIN,
     .max = FREQ_MAX,
     .offset = offsetof(HemWaveform, f0),
     .visible = wave_has_f0},
    {.key = "bandwidth",
     .label = "Bandwidth",
     .help = "Width of the band, 20 dB down at its edges",
     .type = HEM_OPT_NUMBER,
     .unit = "Hz",
     .min = FREQ_MIN,
     .max = FREQ_MAX,
     .offset = offsetof(HemWaveform, bandwidth),
     .visible = wave_is_mod},
    {.key = "delay",
     .label = "Delay",
     .help = "Time of the peak; 0 picks one automatically",
     .type = HEM_OPT_NUMBER,
     .unit = "s",
     .min = 0.0,
     .max = 1e3,
     .offset = offsetof(HemWaveform, delay),
     .flags = HEM_OPTF_ADVANCED},
};

static const HemOptionSet k_set_waveform = {
    .id = "waveform",
    .title = "Waveform",
    .location = "waveform",
    .description = "A signal over time: what drives a source, a plane wave or a port.",
    .options = k_waveform,
    .count = (int)(sizeof k_waveform / sizeof k_waveform[0]),
    .bound = 1};

#define WAVE(owner, field)                                                                         \
    {.key = "waveform",                                                                            \
     .label = "Signal",                                                                            \
     .help = "What drives it over time",                                                           \
     .type = HEM_OPT_OBJECT,                                                                       \
     .unit = "",                                                                                   \
     .offset = offsetof(owner, field),                                                             \
     .sub = &k_set_waveform}

/* ------------------------------------------------------------------ point source, probe */

static const HemOption k_source[] = {
    NAME(HemSource),
    {.key = "component",
     .label = "Component",
     .help = "Electric field component it drives",
     .type = HEM_OPT_ENUM,
     .unit = "",
     .n_items = 3,
     .items = k_ecomp,
     .json_items = k_ecomp,
     .values = k_comp_v,
     .offset = offsetof(HemSource, component)},
    VEC("position", "Position", "Where the current element sits", "m", -LEN_MAX, LEN_MAX, HemSource,
        position),
    WAVE(HemSource, wave),
};

static const HemOption k_probe[] = {
    NAME(HemProbe),
    {.key = "component",
     .label = "Component",
     .help = "Field component it records",
     .type = HEM_OPT_ENUM,
     .unit = "",
     .n_items = 6,
     .items = k_comp,
     .json_items = k_comp,
     .values = k_comp_v,
     .offset = offsetof(HemProbe, component)},
    VEC("position", "Position", "Where the field is recorded", "m", -LEN_MAX, LEN_MAX, HemProbe,
        position),
};

/* ------------------------------------------------------------------ plane wave */

static int pw_has_box(const void *o) {
    return ((const HemPlaneWave *)o)->has_box;
}

static const HemOption k_plane_wave[] = {
    {.key = "direction",
     .label = "Travels along",
     .help = "Axis the wave travels along",
     .type = HEM_OPT_ENUM,
     .unit = "",
     .n_items = 3,
     .items = k_axes,
     .json_items = k_axes_json,
     .values = k_axes_v,
     .offset = offsetof(HemPlaneWave, axis)},
    {.key = "direction",
     .label = "Towards",
     .help = "Which way along that axis",
     .type = HEM_OPT_ENUM,
     .unit = "",
     .n_items = 2,
     .items = k_sign,
     .json_items = k_sign_json,
     .values = k_sign_v,
     .offset = offsetof(HemPlaneWave, direction)},
    {.key = "polarization",
     .label = "E field along",
     .help = "Axis of the electric field (not the travel axis)",
     .type = HEM_OPT_ENUM,
     .unit = "",
     .n_items = 3,
     .items = k_axes,
     .json_items = k_axes_json,
     .values = k_axes_v,
     .offset = offsetof(HemPlaneWave, polarization)},
    {.key = "box",
     .label = "Own box",
     .help = "Off: the wave fills the domain 4 cells in from its edges",
     .type = HEM_OPT_BOOL,
     .unit = "",
     .offset = offsetof(HemPlaneWave, has_box)},
    {.key = "box",
     .label = "Box min",
     .help = "Corner of the total-field box",
     .type = HEM_OPT_VEC3,
     .unit = "m",
     .min = -LEN_MAX,
     .max = LEN_MAX,
     .offset = offsetof(HemPlaneWave, box_min),
     .visible = pw_has_box},
    {.key = "box",
     .label = "Box max",
     .help = "Opposite corner of the total-field box",
     .type = HEM_OPT_VEC3,
     .unit = "m",
     .min = -LEN_MAX,
     .max = LEN_MAX,
     .offset = offsetof(HemPlaneWave, box_max),
     .visible = pw_has_box},
    WAVE(HemPlaneWave, wave),
};

/* ------------------------------------------------------------------ ports and the sweep */

static const HemOption k_port[] = {
    NAME(HemPort),
    {.key = "direction",
     .label = "Along",
     .help = "Axis of the port's edges (its voltage)",
     .type = HEM_OPT_ENUM,
     .unit = "",
     .n_items = 3,
     .items = k_axes,
     .json_items = k_axes_json,
     .values = k_axes_v,
     .offset = offsetof(HemPort, axis)},
    VEC("min", "Min", "Start of the port's edges (and one corner of its sheet)", "m", -LEN_MAX,
        LEN_MAX, HemPort, min),
    VEC("max", "Max", "End of the port's edges (and the opposite corner)", "m", -LEN_MAX, LEN_MAX,
        HemPort, max),
    NUM("impedance", "Impedance (\xce\xa9)", "Internal resistance and reference impedance", "",
        1e-3, 1e6, HemPort, impedance),
    {.key = "excite",
     .label = "Driven",
     .help = "Drives the port in a plain run (sweeps drive each in turn)",
     .type = HEM_OPT_BOOL,
     .unit = "",
     .offset = offsetof(HemPort, excite)},
    WAVE(HemPort, wave),
};

static const HemOption k_sweep[] = {
    {.key = "points",
     .label = "Points",
     .help = "Frequencies in the sweep (0: none)",
     .type = HEM_OPT_INTEGER,
     .unit = "",
     .min = 0,
     .max = 100000,
     .offset = offsetof(HemSParamSweep, nfreq)},
    NUM("start", "Start", "Lowest frequency of the sweep", "Hz", FREQ_MIN, FREQ_MAX, HemSParamSweep,
        f_start),
    NUM("stop", "Stop", "Highest frequency of the sweep", "Hz", FREQ_MIN, FREQ_MAX, HemSParamSweep,
        f_stop),
};

/* ------------------------------------------------------------------ monitors */

static int mon_has_rect(const void *o) {
    return ((const HemMonitor *)o)->has_rect;
}

static const HemOption k_monitor[] = {
    NAME(HemMonitor),
    {.key = "normal",
     .label = "Normal",
     .help = "Axis at right angles to the plane",
     .type = HEM_OPT_ENUM,
     .unit = "",
     .n_items = 3,
     .items = k_axes,
     .json_items = k_axes_json,
     .values = k_axes_v,
     .offset = offsetof(HemMonitor, axis)},
    NUM("position", "Position", "Where the plane crosses its normal axis", "m", -LEN_MAX, LEN_MAX,
        HemMonitor, position),
    {.key = "frequencies",
     .label = "Frequency",
     .help = "Frequencies the plane records (up to 8)",
     .type = HEM_OPT_FREQS,
     .unit = "Hz",
     .min = FREQ_MIN,
     .max = FREQ_MAX,
     .offset = offsetof(HemMonitor, freq),
     .count_offset = offsetof(HemMonitor, nfreq),
     .max_count = HEM_MAX_DFT_FREQS},
};

static const HemOption k_photon_detector[] = {
    NAME(HemMonitor),
    {.key = "normal",
     .label = "Normal",
     .help = "Axis at right angles to the detector",
     .type = HEM_OPT_ENUM,
     .unit = "",
     .n_items = 3,
     .items = k_axes,
     .json_items = k_axes_json,
     .values = k_axes_v,
     .offset = offsetof(HemMonitor, axis)},
    NUM("position", "Position", "Where the detector crosses its normal axis", "m", -LEN_MAX,
        LEN_MAX, HemMonitor, position),
    NUM("frequency", "Frequency", "Frequency of the light it counts", "Hz", FREQ_MIN, FREQ_MAX,
        HemMonitor, freq),
    NUM("photons", "Photons", "Detection events to sample from the flux", "", 1.0, HEM_MAX_PHOTONS,
        HemMonitor, photons),
    {.key = "seed",
     .label = "Random seed",
     .help = "Same seed, same detection events",
     .type = HEM_OPT_UINT,
     .unit = "",
     .min = 0.0,
     .max = 4294967295.0,
     .offset = offsetof(HemMonitor, seed),
     .flags = HEM_OPTF_ADVANCED},
    {.key = "min",
     .label = "Limit to a rectangle",
     .help = "Off: the whole plane inside the PML",
     .type = HEM_OPT_BOOL,
     .unit = "",
     .offset = offsetof(HemMonitor, has_rect)},
    {.key = "min",
     .label = "Rectangle",
     .help = "In-plane limits: first axis min, max, second axis min, max",
     .type = HEM_OPT_RECT,
     .unit = "m",
     .min = -LEN_MAX,
     .max = LEN_MAX,
     .offset = offsetof(HemMonitor, rect),
     .visible = mon_has_rect},
};

static const HemOption k_far_field[] = {
    VEC("box", "Box min", "Corner of the closed box the far field is computed from", "m", -LEN_MAX,
        LEN_MAX, HemFarField, box_min),
    VEC("box", "Box max", "Opposite corner (it must enclose the plane wave's box)", "m", -LEN_MAX,
        LEN_MAX, HemFarField, box_max),
    {.key = "frequencies",
     .label = "Frequency",
     .help = "Frequencies of the far field (up to 8)",
     .type = HEM_OPT_FREQS,
     .unit = "Hz",
     .min = FREQ_MIN,
     .max = FREQ_MAX,
     .offset = offsetof(HemFarField, freq),
     .count_offset = offsetof(HemFarField, nfreq),
     .max_count = HEM_MAX_DFT_FREQS},
};

/* ------------------------------------------------------------------ boundaries and PML */

static const char *const k_bc[3] = {"Absorbing (PML)", "Metal (PEC)", "Periodic"};
static const char *const k_bc_json[3] = {"cpml", "pec", "periodic"};
static const int k_bc_v[3] = {HEM_BC_CPML, HEM_BC_PEC, HEM_BC_PERIODIC};

#define FACE(k, l, i)                                                                              \
    {.key = (k),                                                                                   \
     .label = (l),                                                                                 \
     .help = "What the domain does at this face",                                                  \
     .type = HEM_OPT_ENUM,                                                                         \
     .unit = "",                                                                                   \
     .n_items = 3,                                                                                 \
     .items = k_bc,                                                                                \
     .json_items = k_bc_json,                                                                      \
     .values = k_bc_v,                                                                             \
     .offset = offsetof(HemScene, boundary) + (i) * sizeof(HemBoundary)}

static const HemOption k_boundaries[] = {
    FACE("x-", "Low X", 0),  FACE("x+", "High X", 1), FACE("y-", "Low Y", 2),
    FACE("y+", "High Y", 3), FACE("z-", "Low Z", 4),  FACE("z+", "High Z", 5),
};

static const HemOption k_pml[] = {
    {.key = "cells",
     .label = "Thickness (cells)",
     .help = "Cells of absorbing layer outside the domain",
     .type = HEM_OPT_INTEGER,
     .unit = "",
     .min = 1,
     .max = 64,
     .offset = offsetof(HemPmlSettings, cells)},
    {.key = "order",
     .label = "Grading order",
     .help = "How fast the absorption grows into the layer",
     .type = HEM_OPT_NUMBER,
     .unit = "",
     .min = 1.0,
     .max = 6.0,
     .offset = offsetof(HemPmlSettings, order),
     .flags = HEM_OPTF_ADVANCED},
    {.key = "sigma_factor",
     .label = "\xcf\x83 factor",
     .help = "Scale of the largest conductivity",
     .type = HEM_OPT_NUMBER,
     .unit = "",
     .min = 0.01,
     .max = 10.0,
     .offset = offsetof(HemPmlSettings, sigma_factor),
     .flags = HEM_OPTF_ADVANCED},
    {.key = "kappa_max",
     .label = "\xce\xba max",
     .help = "Stretching at the outer edge (1: none)",
     .type = HEM_OPT_NUMBER,
     .unit = "",
     .min = 1.0,
     .max = 50.0,
     .offset = offsetof(HemPmlSettings, kappa_max),
     .flags = HEM_OPTF_ADVANCED},
    {.key = "alpha_max",
     .label = "\xce\xb1 max (S/m)",
     .help = "Frequency shift that damps slow waves",
     .type = HEM_OPT_NUMBER,
     .unit = "",
     .min = 0.0,
     .max = 1.0,
     .offset = offsetof(HemPmlSettings, alpha_max),
     .flags = HEM_OPTF_ADVANCED},
};

/* ------------------------------------------------------------------ solver */

static const char *const k_prec[2] = {"Full (32-bit)", "Preview speed (16-bit)"};
static const char *const k_prec_json[2] = {"full", "preview"};
static const int k_prec_v[2] = {HEM_PRECISION_FULL, HEM_PRECISION_PREVIEW};

static const HemOption k_solver[] = {
    {.key = "precision",
     .label = "Field precision",
     .help = "Full: 32-bit fields, for results. Preview speed: the GPU keeps the fields in "
             "16-bit floats where it can (faster, less accurate; a quick look only, never for "
             "validation or results)",
     .type = HEM_OPT_ENUM,
     .unit = "",
     .n_items = 2,
     .items = k_prec,
     .json_items = k_prec_json,
     .values = k_prec_v,
     .offset = offsetof(HemScene, field_precision)},
};

/* ------------------------------------------------------------------ materials */

static int mat_not_pec(const void *o) {
    return !((const HemMaterial *)o)->pec;
}

static const HemOption k_material[] = {
    NAME(HemMaterial),
    {.key = "pec",
     .label = "Perfect conductor",
     .help = "Ideal metal: no field inside",
     .type = HEM_OPT_BOOL,
     .unit = "",
     .offset = offsetof(HemMaterial, pec)},
    {.key = "eps_r",
     .label = "\xce\xb5r",
     .help = "Relative permittivity (at infinite frequency when dispersive)",
     .type = HEM_OPT_NUMBER,
     .unit = "",
     .min = 1.0,
     .max = 1e4,
     .offset = offsetof(HemMaterial, eps_r),
     .visible = mat_not_pec},
    {.key = "mu_r",
     .label = "\xce\xbcr",
     .help = "Relative permeability",
     .type = HEM_OPT_NUMBER,
     .unit = "",
     .min = 1.0,
     .max = 1e4,
     .offset = offsetof(HemMaterial, mu_r),
     .visible = mat_not_pec},
    {.key = "sigma",
     .label = "\xcf\x83 (S/m)",
     .help = "Electric conductivity (losses)",
     .type = HEM_OPT_NUMBER,
     .unit = "",
     .min = 0.0,
     .max = 1e9,
     .offset = offsetof(HemMaterial, sigma),
     .visible = mat_not_pec},
    {.key = "sigma_m",
     .label = "\xcf\x83m (\xce\xa9/m)",
     .help = "Magnetic loss",
     .type = HEM_OPT_NUMBER,
     .unit = "",
     .min = 0.0,
     .max = 1e9,
     .offset = offsetof(HemMaterial, sigma_m),
     .visible = mat_not_pec},
};

static int pole_lorentz(const void *o) {
    return ((const HemPole *)o)->type == HEM_POLE_LORENTZ;
}
static int pole_drude(const void *o) {
    return ((const HemPole *)o)->type == HEM_POLE_DRUDE;
}
static int pole_debye(const void *o) {
    return ((const HemPole *)o)->type == HEM_POLE_DEBYE;
}
static int pole_has_deps(const void *o) {
    return ((const HemPole *)o)->type != HEM_POLE_DRUDE;
}
static int pole_has_gamma(const void *o) {
    return ((const HemPole *)o)->type != HEM_POLE_DEBYE;
}

static const char *const k_pole[3] = {"Lorentz", "Drude", "Debye"};
static const char *const k_pole_json[3] = {"lorentz", "drude", "debye"};
static const int k_pole_v[3] = {HEM_POLE_LORENTZ, HEM_POLE_DRUDE, HEM_POLE_DEBYE};

static const HemOption k_pole_opts[] = {
    {.key = "type",
     .label = "Model",
     .help = "Resonance (Lorentz), free electrons (Drude) or relaxation (Debye)",
     .type = HEM_OPT_ENUM,
     .unit = "",
     .n_items = 3,
     .items = k_pole,
     .json_items = k_pole_json,
     .values = k_pole_v,
     .offset = offsetof(HemPole, type)},
    {.key = "delta_eps",
     .label = "\xce\x94\xce\xb5",
     .help = "Strength of the term",
     .type = HEM_OPT_NUMBER,
     .unit = "",
     .min = -1e6,
     .max = 1e6,
     .offset = offsetof(HemPole, delta_eps),
     .visible = pole_has_deps},
    {.key = "f0",
     .label = "f0",
     .help = "Resonance frequency",
     .type = HEM_OPT_NUMBER,
     .unit = "Hz",
     .min = FREQ_MIN,
     .max = FREQ_MAX,
     .offset = offsetof(HemPole, f0),
     .visible = pole_lorentz},
    {.key = "fp",
     .label = "Plasma frequency",
     .help = "Drude plasma frequency",
     .type = HEM_OPT_NUMBER,
     .unit = "Hz",
     .min = FREQ_MIN,
     .max = FREQ_MAX,
     .offset = offsetof(HemPole, fp),
     .visible = pole_drude},
    {.key = "gamma",
     .label = "Damping (1/s)",
     .help = "Collision or damping rate",
     .type = HEM_OPT_NUMBER,
     .unit = "",
     .min = 0.0,
     .max = 1e18,
     .offset = offsetof(HemPole, gamma),
     .visible = pole_has_gamma},
    {.key = "tau",
     .label = "Relaxation time",
     .help = "Debye relaxation time",
     .type = HEM_OPT_NUMBER,
     .unit = "s",
     .min = 1e-20,
     .max = 1.0,
     .offset = offsetof(HemPole, tau),
     .visible = pole_debye},
};

/* ------------------------------------------------------------------ particle collisions */

#define OPT_STR(k, l, h, owner, field)                                                             \
    {.key = (k),                                                                                   \
     .label = (l),                                                                                 \
     .help = (h),                                                                                  \
     .type = HEM_OPT_STRING,                                                                       \
     .unit = "",                                                                                   \
     .max_count = (int)sizeof(((owner *)0)->field),                                                \
     .offset = offsetof(owner, field)}
#define OPT_BOOL(k, l, h, owner, field, vis)                                                       \
    {.key = (k),                                                                                   \
     .label = (l),                                                                                 \
     .help = (h),                                                                                  \
     .type = HEM_OPT_BOOL,                                                                         \
     .unit = "",                                                                                   \
     .offset = offsetof(owner, field),                                                             \
     .visible = (vis)}

static int gas_by_density(const void *o) {
    return !(((const HemCollisions *)o)->pressure > 0.0);
}

static const HemOption k_collisions[] = {
    {.key = "enabled",
     .label = "Collisions with a gas",
     .help = "Charged particles collide with a uniform background gas (Monte Carlo, null "
             "collisions)",
     .type = HEM_OPT_BOOL,
     .unit = "",
     .offset = offsetof(HemCollisions, enabled)},
    OPT_STR("gas", "Gas", "Name of the background gas, for reports", HemCollisions, gas),
    NUM("pressure", "Pressure",
        "Gas pressure; with the temperature it sets the density (0: "
        "give the density instead)",
        "Pa", 0.0, 1e8, HemCollisions, pressure),
    {.key = "density",
     .label = "Density",
     .help = "Gas atoms per cubic metre (used when the pressure is 0)",
     .type = HEM_OPT_NUMBER,
     .unit = "1/m^3",
     .min = 0.0,
     .max = 1e30,
     .offset = offsetof(HemCollisions, density),
     .visible = gas_by_density},
    NUM("temperature", "Temperature", "Gas temperature (the speeds of the atoms the ions meet)",
        "K", 1e-3, 1e5, HemCollisions, temperature),
    NUM("mass_amu", "Atom mass", "Mass of one gas atom (argon 39.948 u)", "u", 1e-3, 1e4,
        HemCollisions, mass_amu),
    {.key = "seed",
     .label = "Random seed",
     .help = "Seed of the collisions' random numbers: the same seed gives the same run",
     .type = HEM_OPT_UINT,
     .unit = "",
     .min = 0.0,
     .max = 4294967295.0,
     .offset = offsetof(HemCollisions, seed)},
};

static int cs_electron(const void *o) {
    return ((const HemCollisionSet *)o)->kind == HEM_COLL_ELECTRON;
}
static int cs_ion(const void *o) {
    return ((const HemCollisionSet *)o)->kind == HEM_COLL_ION;
}
static int cs_lxcat(const void *o) {
    return ((const HemCollisionSet *)o)->data == HEM_XS_LXCAT;
}
static int cs_ionises(const void *o) {
    const HemCollisionSet *c = (const HemCollisionSet *)o;
    return c->kind == HEM_COLL_ELECTRON && c->ionisation;
}

static const char *const k_coll_kind[2] = {"Electrons", "Ions in their parent gas"};
static const char *const k_coll_kind_json[2] = {"electron", "ion"};
static const int k_coll_kind_v[2] = {HEM_COLL_ELECTRON, HEM_COLL_ION};
static const char *const k_xs[2] = {"Argon (built in, published fits)", "LXCat file"};
static const char *const k_xs_json[2] = {"argon", "lxcat"};
static const int k_xs_v[2] = {HEM_XS_ARGON, HEM_XS_LXCAT};

static const HemOption k_collision_set[] = {
    OPT_STR("species", "Species", "The charged species that collides", HemCollisionSet, species),
    {.key = "kind",
     .label = "Kind",
     .help = "Electrons: elastic, excitation and ionisation. Ions: isotropic elastic and charge "
             "exchange",
     .type = HEM_OPT_ENUM,
     .unit = "",
     .n_items = 2,
     .items = k_coll_kind,
     .json_items = k_coll_kind_json,
     .values = k_coll_kind_v,
     .offset = offsetof(HemCollisionSet, kind)},
    {.key = "cross_sections",
     .label = "Cross-sections",
     .help = "Built-in argon, or an LXCat text file you supply (electrons)",
     .type = HEM_OPT_ENUM,
     .unit = "",
     .n_items = 2,
     .items = k_xs,
     .json_items = k_xs_json,
     .values = k_xs_v,
     .offset = offsetof(HemCollisionSet, data)},
    {.key = "file",
     .label = "LXCat file",
     .help = "Path of the LXCat text file (in the scene's folder)",
     .type = HEM_OPT_STRING,
     .unit = "",
     .max_count = HEM_COLLISION_PATH_MAX,
     .offset = offsetof(HemCollisionSet, file),
     .visible = cs_lxcat},
    {.key = "target",
     .label = "Target",
     .help = "The file's target gas whose blocks are read (\"Ar\"; empty: every block)",
     .type = HEM_OPT_STRING,
     .unit = "",
     .max_count = HEM_NAME_MAX,
     .offset = offsetof(HemCollisionSet, target),
     .visible = cs_lxcat},
    OPT_BOOL("elastic", "Elastic", "Elastic scattering (energy lost to recoil)", HemCollisionSet,
             elastic, cs_electron),
    OPT_BOOL("excitation", "Excitation", "Excitation (the threshold energy is lost)",
             HemCollisionSet, excitation, cs_electron),
    OPT_BOOL("ionisation", "Ionisation", "Ionisation: a new electron and ion", HemCollisionSet,
             ionisation, cs_electron),
    {.key = "ion_species",
     .label = "Ions made",
     .help = "Species of the ions ionisation makes",
     .type = HEM_OPT_STRING,
     .unit = "",
     .max_count = HEM_NAME_MAX,
     .offset = offsetof(HemCollisionSet, ion_species),
     .visible = cs_ionises},
    OPT_BOOL("isotropic", "Isotropic elastic",
             "Elastic scattering, isotropic in the centre of mass", HemCollisionSet, isotropic,
             cs_ion),
    OPT_BOOL("charge_exchange", "Charge exchange", "The ion takes the speed of a gas atom",
             HemCollisionSet, charge_exchange, cs_ion),
};

/* ------------------------------------------------------------------ secondary emission */

static const HemOption k_emission[] = {
    {.key = "enabled",
     .label = "Secondary emission",
     .help = "Charged particles that hit metal release electrons (ion-induced emission, the "
             "gamma of Townsend breakdown, and electron-induced emission)",
     .type = HEM_OPT_BOOL,
     .unit = "",
     .offset = offsetof(HemEmission, enabled)},
};

static int er_constant(const void *o) {
    return ((const HemEmissionRule *)o)->model != HEM_YIELD_ELECTRON;
}
static int er_electron(const void *o) {
    return ((const HemEmissionRule *)o)->model == HEM_YIELD_ELECTRON;
}

static const char *const k_yield[4] = {"Constant", "Ar+ on a practical cathode (fit)",
                                       "Ar+ on a clean metal (fit)", "Electron impact (Vaughan)"};
static const char *const k_yield_json[4] = {"constant", "argon_ion", "argon_ion_clean", "electron"};
static const int k_yield_v[4] = {HEM_YIELD_CONSTANT, HEM_YIELD_ARGON_ION, HEM_YIELD_ARGON_ION_CLEAN,
                                 HEM_YIELD_ELECTRON};
static const char *const k_emit_e[2] = {"Maxwellian flux", "Chung-Everhart"};
static const char *const k_emit_e_json[2] = {"maxwellian", "chung_everhart"};
static const int k_emit_e_v[2] = {HEM_EMIT_MAXWELLIAN, HEM_EMIT_CHUNG_EVERHART};

static const HemOption k_emission_rule[] = {
    OPT_STR("surface", "Surface",
            "Where: an object's or a material's name, walls, one wall (x_min .. z_max), or empty "
            "for every metal surface",
            HemEmissionRule, surface),
    OPT_STR("species", "Impacting species", "The species whose impacts release electrons",
            HemEmissionRule, species),
    OPT_STR("electrons", "Electrons released", "The species of the released electrons",
            HemEmissionRule, electrons),
    {.key = "yield",
     .label = "Yield",
     .help = "Electrons per impact: constant, the published argon-ion fits (energy-dependent), "
             "or the electron-impact curve",
     .type = HEM_OPT_ENUM,
     .unit = "",
     .n_items = 4,
     .items = k_yield,
     .json_items = k_yield_json,
     .values = k_yield_v,
     .offset = offsetof(HemEmissionRule, model)},
    {.key = "gamma",
     .label = "Gamma",
     .help = "Electrons per impact (constant), or a factor on the argon fit (1: as published)",
     .type = HEM_OPT_NUMBER,
     .unit = "",
     .min = 0.0,
     .max = 100.0,
     .offset = offsetof(HemEmissionRule, gamma),
     .visible = er_constant},
    {.key = "yield_max",
     .label = "Largest yield",
     .help = "Electron impact: the most secondary electrons per impact",
     .type = HEM_OPT_NUMBER,
     .unit = "",
     .min = 0.0,
     .max = 100.0,
     .offset = offsetof(HemEmissionRule, yield_max),
     .visible = er_electron},
    {.key = "energy_max_ev",
     .label = "Energy of the largest yield",
     .help = "Electron impact: the impact energy where the yield peaks",
     .type = HEM_OPT_NUMBER,
     .unit = "eV",
     .min = 20.0,
     .max = 1e5,
     .offset = offsetof(HemEmissionRule, energy_max_ev),
     .visible = er_electron},
    {.key = "energy",
     .label = "Emitted energy",
     .help = "Energy distribution of the released electrons (cosine-law directions)",
     .type = HEM_OPT_ENUM,
     .unit = "",
     .n_items = 2,
     .items = k_emit_e,
     .json_items = k_emit_e_json,
     .values = k_emit_e_v,
     .offset = offsetof(HemEmissionRule, energy)},
    NUM("emit_ev", "Emission energy",
        "Maxwellian: the temperature; Chung-Everhart: the surface's work function", "eV", 1e-3,
        100.0, HemEmissionRule, emit_ev),
};

/* ------------------------------------------------------------------ the sets */

#define SET(i, t, loc, opts)                                                                       \
    {.id = (i),                                                                                    \
     .title = (t),                                                                                 \
     .location = (loc),                                                                            \
     .description = (t),                                                                           \
     .options = (opts),                                                                            \
     .count = (int)(sizeof(opts) / sizeof((opts)[0])),                                             \
     .bound = 1}

static const HemOptionSet k_sets[] = {
    SET("waveform", "Waveform", "waveform", k_waveform),
    SET("source", "Point source", "sources[]", k_source),
    SET("probe", "Probe", "probes[]", k_probe),
    SET("plane_wave", "Plane wave", "plane_wave", k_plane_wave),
    SET("port", "Port", "ports[]", k_port),
    SET("sparams", "S-parameter sweep", "sparams", k_sweep),
    SET("monitor", "Field monitor", "monitors[]", k_monitor),
    SET("photon_detector", "Photon detector", "monitors[]", k_photon_detector),
    SET("far_field", "Far-field box", "far_field", k_far_field),
    SET("boundaries", "Boundaries", "boundaries", k_boundaries),
    SET("pml", "Absorbing layer (PML)", "pml", k_pml),
    SET("solver", "Solver", "solver", k_solver),
    SET("material", "Material", "materials[]", k_material),
    SET("pole", "Dispersion term", "materials[].poles[]", k_pole_opts),
    SET("collisions", "Gas collisions", "particles.collisions", k_collisions),
    SET("collision_set", "Collision set", "particles.collisions.sets[]", k_collision_set),
    SET("emission", "Secondary emission", "particles.secondary_emission", k_emission),
    SET("emission_rule", "Emission rule", "particles.secondary_emission.rules[]", k_emission_rule),
};

const HemOptionSet *hem_schema_item_sets(int *count) {
    *count = (int)(sizeof k_sets / sizeof k_sets[0]);
    return k_sets;
}
