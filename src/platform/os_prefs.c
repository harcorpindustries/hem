#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* popen for gsettings */
#endif
#include "platform/os_prefs.h"

#include <stdio.h>
#include <string.h>

#if defined(__APPLE__)

#include <objc/message.h>
#include <objc/runtime.h>

typedef id (*MsgId)(id, SEL);
typedef signed char (*MsgBool)(id, SEL);

/* -[NSWorkspace accessibilityDisplayShould...] (macOS 10.10 and later) */
static int workspace_flag(id ws, const char *name) {
    const SEL s = sel_registerName(name);
    if (!ws || !class_respondsToSelector(object_getClass(ws), s)) {
        return -1;
    }
    return ((MsgBool)objc_msgSend)(ws, s) ? 1 : 0;
}

void hem_os_prefs_read(HemOsPrefs *out) {
    out->reduce_transparency = out->increase_contrast = out->reduce_motion = -1;
    id cls = (id)objc_getClass("NSWorkspace");
    if (!cls) {
        return;
    }
    id ws = ((MsgId)objc_msgSend)(cls, sel_registerName("sharedWorkspace"));
    out->reduce_transparency = workspace_flag(ws, "accessibilityDisplayShouldReduceTransparency");
    out->increase_contrast = workspace_flag(ws, "accessibilityDisplayShouldIncreaseContrast");
    out->reduce_motion = workspace_flag(ws, "accessibilityDisplayShouldReduceMotion");
}

#elif defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

void hem_os_prefs_read(HemOsPrefs *out) {
    out->reduce_transparency = out->increase_contrast = out->reduce_motion = -1;
    /* Settings > Personalisation > Colours > Transparency effects */
    DWORD v = 0, size = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"EnableTransparency", RRF_RT_REG_DWORD, NULL, &v, &size) == ERROR_SUCCESS) {
        out->reduce_transparency = v == 0;
    }
    /* Settings > Accessibility > Contrast themes */
    HIGHCONTRASTW hc;
    memset(&hc, 0, sizeof hc);
    hc.cbSize = sizeof hc;
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0)) {
        out->increase_contrast = (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    }
    /* Settings > Accessibility > Visual effects > Animation effects */
    BOOL anim = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &anim, 0)) {
        out->reduce_motion = !anim;
    }
}

#else

#include <stdlib.h>

/* "true" / "false" from `gsettings get SCHEMA KEY`, -1 when there is no answer */
static int gsettings_bool(const char *schema, const char *key) {
    char cmd[256];
    snprintf(cmd, sizeof cmd, "gsettings get %s %s 2>/dev/null", schema, key);
    FILE *p = popen(cmd, "r"); // NOLINT(cert-env33-c): a fixed command, no user input
    if (!p) {
        return -1;
    }
    char line[64] = {0};
    const int got = fgets(line, sizeof line, p) != NULL;
    pclose(p);
    if (!got) {
        return -1;
    }
    if (strncmp(line, "true", 4) == 0) {
        return 1;
    }
    return strncmp(line, "false", 5) == 0 ? 0 : -1;
}

void hem_os_prefs_read(HemOsPrefs *out) {
    static int read = 0;
    static HemOsPrefs cached;
    if (!read) {
        read = 1;
        cached.reduce_transparency = -1; /* GNOME has no such setting */
        cached.increase_contrast = gsettings_bool("org.gnome.desktop.a11y.interface",
                                                  "high-contrast");
        const int anim = gsettings_bool("org.gnome.desktop.interface", "enable-animations");
        cached.reduce_motion = anim < 0 ? -1 : !anim;
        /* a high-contrast GTK theme chosen by name counts too */
        const char *theme = getenv("GTK_THEME");
        if (theme && strstr(theme, "HighContrast")) {
            cached.increase_contrast = 1;
        }
    }
    *out = cached;
}

#endif
