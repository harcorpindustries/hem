/*
 * The operating system's accessibility display settings that change how HEM draws glass and
 * motion (DESIGN.md, "OS preferences"; EN 301 549 V4.1.1 clause 11.7, user preferences):
 *
 *   - Reduce Transparency: macOS "Reduce transparency"; Windows "Transparency effects" off;
 *     Linux has no such setting (HEM's own setting only);
 *   - Increase Contrast: macOS "Increase contrast"; Windows a contrast theme; GNOME's
 *     "High Contrast";
 *   - Reduce Motion: macOS "Reduce motion"; Windows "Animation effects" off; GNOME's
 *     animations off.
 */
#ifndef HEM_PLATFORM_OS_PREFS_H
#define HEM_PLATFORM_OS_PREFS_H

typedef struct HemOsPrefs {
    /* 1 on, 0 off, -1 the platform has no such setting or it can't be read */
    int reduce_transparency;
    int increase_contrast;
    int reduce_motion;
} HemOsPrefs;

/** Read the settings now. Cheap on macOS and Windows (call it every few seconds to follow a
 *  change); on Linux it asks gsettings once and returns the first answer afterwards. */
void hem_os_prefs_read(HemOsPrefs *out);

#endif
