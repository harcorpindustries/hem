/* Layout presets (layouts.h). */
#include "app/layouts.h"

#include "app/prefs.h"

#include <string.h>

static const HemLayoutPreset k_presets[] = {
    {"Simulate", "core", "The slice, the scene tree, the run controls and the log.", HEM_PANEL_OPEN,
     HEM_PANEL_OPEN, HEM_PANEL_OPEN, 0, 0},
    {"Model", "core", "The 3D view with the Tools tab; the run controls folded away.",
     HEM_PANEL_OPEN, HEM_PANEL_COLLAPSED, HEM_PANEL_HIDDEN, 1, 3},
    {"Results", "physics.em physics.particles physics.acoustics physics.fluid physics.structures",
     "The first results view with the run controls; the scene tree folded away.",
     HEM_PANEL_COLLAPSED, HEM_PANEL_OPEN, HEM_PANEL_HIDDEN, 0, -1},
};
#define N_PRESETS ((int)(sizeof k_presets / sizeof k_presets[0]))

int hem_layout_preset_count(void) {
    return N_PRESETS;
}

const HemLayoutPreset *hem_layout_preset_at(int index) {
    return index >= 0 && index < N_PRESETS ? &k_presets[index] : NULL;
}

const HemLayoutPreset *hem_layout_preset_find(const char *name) {
    for (int i = 0; name && i < N_PRESETS; ++i) {
        if (strcmp(k_presets[i].name, name) == 0) {
            return &k_presets[i];
        }
    }
    return NULL;
}

int hem_layout_preset_offered(const HemLayoutPreset *p, const HemCapabilitySet *caps) {
    if (!p) {
        return 0;
    }
    char buf[160];
    size_t n = strlen(p->capability);
    if (n >= sizeof buf) {
        n = sizeof buf - 1;
    }
    memcpy(buf, p->capability, n);
    buf[n] = '\0';
    for (char *w = buf, *e; w && *w; w = e ? e + 1 : NULL) {
        e = strchr(w, ' ');
        if (e) {
            *e = '\0';
        }
        if (hem_capabilities_on(caps, w)) {
            return 1;
        }
    }
    return 0;
}

const char *hem_layout_view_capability(int mode) {
    static const char *const caps[9] = {"core",          "physics.em",         "physics.em",
                                        "core",          "physics.particles",  "physics.acoustics",
                                        "physics.fluid", "physics.structures", "modelling"};
    return mode >= 0 && mode < 9 ? caps[mode] : "core";
}

int hem_layout_preset_view(const HemLayoutPreset *p, const HemCapabilitySet *caps) {
    if (!p) {
        return 0;
    }
    if (p->view_mode >= 0) {
        return hem_capabilities_on(caps, hem_layout_view_capability(p->view_mode)) ? p->view_mode
                                                                                   : 0;
    }
    static const int results[5] = {1, 4, 5, 6, 7}; /* Far field, Photons, Sound, Flow, Structures */
    for (int i = 0; i < 5; ++i) {
        if (hem_capabilities_on(caps, hem_layout_view_capability(results[i]))) {
            return results[i];
        }
    }
    return 0;
}
