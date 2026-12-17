/*
 * The app's side of a project's settings.json and layout.json (src/project/project.h): what
 * the app writes from its state and how it takes them back, key for key as the option sets
 * project.settings and project.layout describe them (unit.project checks both directions
 * against the sets). Windows are opened and closed by the caller (main_app.c), from the list
 * hem_app_layout_windows() reads.
 */
#ifndef HEM_APP_PROJECT_STATE_H
#define HEM_APP_PROJECT_STATE_H

#include "app/app.h"

#include <cJSON.h>

/** View and run settings of the app (the main window's view), as project.settings. */
cJSON *hem_app_settings_capture(const App *app);
/** Take checked settings back (hem_project_check_settings passed). Keys left out keep their
 *  current values. */
void hem_app_settings_apply(App *app, const cJSON *settings);

/** The main window's panels and the open windows, as project.layout. `wins` holds each open
 *  window's kind, view mode, x, y, width and height (n of them). */
cJSON *hem_app_layout_capture(const App *app, const int (*wins)[6], int n);
/** Take a checked layout back (panels and focus). Returns how many windows it lists, with
 *  their kind, view mode, x, y, width and height in `wins` (at most `max`). */
int hem_app_layout_apply(App *app, const cJSON *layout, int (*wins)[6], int max);

/** The names the settings use for the working area's views (field, far_field, sparams, 3d,
 *  photons, sound, flow) and their count; -1 from an unknown name. */
const char *hem_app_view_name(int mode);
int hem_app_view_from_name(const char *name);

#endif
