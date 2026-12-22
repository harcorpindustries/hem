/*
 * Workspaces as layout presets (DESIGN.md "One tool, not a bundle", rule C.1; PLAN.md Phase
 * 12g item 12g.8): a preset arranges the panels and the view over the one document and never
 * changes what can be selected, edited or undone. The presets offered follow the project's
 * capabilities; the person's own are saved by name with the preferences. Pure: the app applies
 * what these give (menu.c, main_app.c).
 */
#ifndef HEM_APP_LAYOUTS_H
#define HEM_APP_LAYOUTS_H

#include "doc/doc.h"

#include <stddef.h>

/* What a layout sets: panel states (HEM_PANEL_*), the left panel's tab and the view. */
typedef struct HemLayoutPreset {
    const char *name;        /* "Simulate" */
    const char *capability;  /* shown only while one of these is on ("core": always);
                                space-separated */
    const char *description; /* one line, for the menu's screen-reader text and MCP */
    int left, right, log;    /* HEM_PANEL_* */
    int side_tab;            /* 0 Project, 1 Tools */
    int view_mode;           /* 0 Slice, 3 3D, ..., or -1: the first results view that is on */
} HemLayoutPreset;

int hem_layout_preset_count(void);
const HemLayoutPreset *hem_layout_preset_at(int index);
const HemLayoutPreset *hem_layout_preset_find(const char *name);
/* 1 when the preset is offered with these capabilities. */
int hem_layout_preset_offered(const HemLayoutPreset *p, const HemCapabilitySet *caps);
/* The view the preset shows with these capabilities: its own, or for -1 the first results
 * view whose capability is on (Far field, Photons, Sound, Flow, Structures), else the Slice. */
int hem_layout_preset_view(const HemLayoutPreset *p, const HemCapabilitySet *caps);
/* The capability of a view mode (0 Slice, 1 Far field, ... 7 Structures): "core" for Slice and
 * 3D. */
const char *hem_layout_view_capability(int mode);

#endif
