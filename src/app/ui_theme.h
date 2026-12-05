/*
 * Tactical UI theme for Nuklear and themed widgets (chamfered buttons,
 * section headers, panel corner brackets).
 */
#ifndef HEM_APP_UI_THEME_H
#define HEM_APP_UI_THEME_H

#include "app/nk.h"
#include "app/theme.h"

/** Palette hex (0xRRGGBB) + alpha to a Nuklear color. */
struct nk_color hem_nk(unsigned hex, unsigned char alpha);

/** Apply colors, spacing and the pointy radius scale (clamped to 12 logical px). */
void hem_theme_apply(struct nk_context *ctx, float scale);

/** Button with 45-degree cut corners. `active` draws it filled with the accent. */
int hem_ui_button_chamfer(struct nk_context *ctx, const char *label, unsigned accent, int active,
                          float scale);

/** Section header: "// TITLE" in the accent color followed by a 1px rule. */
void hem_ui_section(struct nk_context *ctx, const char *title, float scale);

/** Corner brackets inside the current window bounds (call right before nk_end). */
void hem_ui_brackets(struct nk_context *ctx, unsigned hex, float scale);

/** Label with an explicit palette color. */
void hem_ui_label(struct nk_context *ctx, const char *text, unsigned hex, nk_flags align);

#endif
