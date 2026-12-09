/*
 * The option sets of the scene items (see options.h). Keep each set in the order the
 * editors should show it; labels are sentence case and name the quantity, help lines say
 * what it does in plain words.
 */
#include "schema/options.h"

#include "hem/scene.h"

#include <cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
     .flags = HEM_OPT_ADVANCED},
};

static const HemOptionSet k_set_waveform = {"waveform", "Waveform", "waveform", k_waveform,
                                            (int)(sizeof k_waveform / sizeof k_waveform[0])};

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
     .type = HEM_OPT_INT,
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
     .flags = HEM_OPT_ADVANCED},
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
     .type = HEM_OPT_INT,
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
     .flags = HEM_OPT_ADVANCED},
    {.key = "sigma_factor",
     .label = "\xcf\x83 factor",
     .help = "Scale of the largest conductivity",
     .type = HEM_OPT_NUMBER,
     .unit = "",
     .min = 0.01,
     .max = 10.0,
     .offset = offsetof(HemPmlSettings, sigma_factor),
     .flags = HEM_OPT_ADVANCED},
    {.key = "kappa_max",
     .label = "\xce\xba max",
     .help = "Stretching at the outer edge (1: none)",
     .type = HEM_OPT_NUMBER,
     .unit = "",
     .min = 1.0,
     .max = 50.0,
     .offset = offsetof(HemPmlSettings, kappa_max),
     .flags = HEM_OPT_ADVANCED},
    {.key = "alpha_max",
     .label = "\xce\xb1 max (S/m)",
     .help = "Frequency shift that damps slow waves",
     .type = HEM_OPT_NUMBER,
     .unit = "",
     .min = 0.0,
     .max = 1.0,
     .offset = offsetof(HemPmlSettings, alpha_max),
     .flags = HEM_OPT_ADVANCED},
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

/* ------------------------------------------------------------------ the sets */

#define SET(id, title, json, opts) {id, title, json, opts, (int)(sizeof opts / sizeof opts[0])}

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
    SET("material", "Material", "materials[]", k_material),
    SET("pole", "Dispersion term", "materials[].poles[]", k_pole_opts),
};

int hem_option_set_count(void) {
    return (int)(sizeof k_sets / sizeof k_sets[0]);
}

const HemOptionSet *hem_option_set_at(int i) {
    return i >= 0 && i < hem_option_set_count() ? &k_sets[i] : NULL;
}

const HemOptionSet *hem_option_set_find(const char *id) {
    for (int i = 0; id && i < hem_option_set_count(); ++i) {
        if (strcmp(k_sets[i].id, id) == 0) {
            return &k_sets[i];
        }
    }
    return NULL;
}

void *hem_option_ptr(const HemOption *o, void *owner) {
    return (char *)owner + o->offset;
}

int hem_option_visible(const HemOption *o, const void *owner) {
    return !o->visible || o->visible(owner);
}

int hem_option_enum_index(const HemOption *o, const void *owner) {
    const int v = *(const int *)((const char *)owner + o->offset);
    for (int i = 0; i < o->n_items; ++i) {
        if (o->values[i] == v) {
            return i;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ JSON schema */

static cJSON *option_schema(const HemOption *o);

static cJSON *set_schema(const HemOptionSet *set) {
    cJSON *s = cJSON_CreateObject();
    cJSON_AddStringToObject(s, "type", "object");
    cJSON_AddStringToObject(s, "title", set->title);
    cJSON *props = cJSON_AddObjectToObject(s, "properties");
    for (int i = 0; i < set->n; ++i) {
        const HemOption *o = &set->opts[i];
        cJSON *prev = cJSON_GetObjectItemCaseSensitive(props, o->key);
        cJSON *p = option_schema(o);
        if (!prev) {
            cJSON_AddItemToObject(props, o->key, p);
            continue;
        }
        /* several options share one key ("direction" = axis and sign; "box" = min and max):
         * describe the key once, with every part's label and help */
        const cJSON *d = cJSON_GetObjectItemCaseSensitive(p, "description");
        const cJSON *pd = cJSON_GetObjectItemCaseSensitive(prev, "description");
        if (cJSON_IsString(d) && cJSON_IsString(pd)) {
            char buf[1024];
            snprintf(buf, sizeof buf, "%s; %s", pd->valuestring, d->valuestring);
            cJSON_ReplaceItemInObjectCaseSensitive(prev, "description", cJSON_CreateString(buf));
        }
        cJSON_DeleteItemFromObjectCaseSensitive(prev, "enum");
        cJSON_DeleteItemFromObjectCaseSensitive(prev, "type");
        cJSON_Delete(p);
    }
    return s;
}

static cJSON *option_schema(const HemOption *o) {
    if (o->type == HEM_OPT_OBJECT && o->sub) {
        return set_schema(o->sub);
    }
    cJSON *p = cJSON_CreateObject();
    char desc[512];
    snprintf(desc, sizeof desc, "%s: %s%s%s%s", o->label, o->help, o->unit[0] ? " (unit: " : "",
             o->unit, o->unit[0] ? ")" : "");
    cJSON_AddStringToObject(p, "description", desc);
    switch (o->type) {
    case HEM_OPT_NUMBER:
    case HEM_OPT_INT:
    case HEM_OPT_UINT:
        cJSON_AddStringToObject(p, "type", o->type == HEM_OPT_NUMBER ? "number" : "integer");
        cJSON_AddNumberToObject(p, "minimum", o->min);
        cJSON_AddNumberToObject(p, "maximum", o->max);
        break;
    case HEM_OPT_BOOL:
        cJSON_AddStringToObject(p, "type", "boolean");
        break;
    case HEM_OPT_ENUM: {
        cJSON_AddStringToObject(p, "type", "string");
        cJSON *e = cJSON_AddArrayToObject(p, "enum");
        for (int i = 0; i < o->n_items; ++i) {
            cJSON_AddItemToArray(
                e, cJSON_CreateString(o->json_items ? o->json_items[i] : o->items[i]));
        }
        break;
    }
    case HEM_OPT_VEC3:
        cJSON_AddStringToObject(p, "type", "array");
        cJSON_AddNumberToObject(p, "minItems", 3);
        cJSON_AddNumberToObject(p, "maxItems", 3);
        cJSON_AddItemToObject(p, "items", cJSON_Parse("{\"type\":\"number\"}"));
        break;
    case HEM_OPT_STRING:
        cJSON_AddStringToObject(p, "type", "string");
        cJSON_AddNumberToObject(p, "maxLength", o->max_count - 1);
        break;
    case HEM_OPT_FREQS:
        cJSON_AddStringToObject(p, "type", "array");
        cJSON_AddNumberToObject(p, "minItems", 1);
        cJSON_AddNumberToObject(p, "maxItems", o->max_count);
        cJSON_AddItemToObject(p, "items", cJSON_Parse("{\"type\":\"number\"}"));
        break;
    case HEM_OPT_RECT:
        cJSON_AddStringToObject(p, "type", "array");
        break;
    case HEM_OPT_OBJECT:
        cJSON_AddStringToObject(p, "type", "object");
        break;
    }
    return p;
}

char *hem_option_set_json_schema(const HemOptionSet *set) {
    if (!set) {
        return NULL;
    }
    cJSON *s = set_schema(set);
    if (!s) {
        return NULL;
    }
    char *text = cJSON_PrintUnformatted(s);
    cJSON_Delete(s);
    if (!text) {
        return NULL;
    }
    const size_t n = strlen(text);
    char *out = (char *)malloc(n + 1); /* plain malloc memory: callers free() it */
    if (out) {
        memcpy(out, text, n + 1);
    }
    cJSON_free(text);
    return out;
}
