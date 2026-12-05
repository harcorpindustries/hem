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

/** Apply colors, spacing and the radius scale (clamped to 12 logical px). */
void hem_theme_apply(struct nk_context *ctx, float scale);

/** Fonts used by themed widgets: title (sections), mono (numbers), small (captions). */
void hem_theme_set_fonts(const struct nk_user_font *title, const struct nk_user_font *mono,
                         const struct nk_user_font *small);
const struct nk_user_font *hem_theme_font_title(void);
const struct nk_user_font *hem_theme_font_mono(void);
const struct nk_user_font *hem_theme_font_small(void);

/** Label in the monospace font (numbers), with a palette colour. */
void hem_ui_mono(struct nk_context *ctx, const char *text, unsigned hex, nk_flags align);

/** Button with 45-degree cut corners. `active` draws it filled with the accent. */
int hem_ui_button_chamfer(struct nk_context *ctx, const char *label, unsigned accent, int active,
                          float scale);

/** Section title in Inter Medium (no rule, no decoration). */
void hem_ui_section(struct nk_context *ctx, const char *title, float scale);

/** Deprecated decoration from the tactical style; no-op in the minimal style. */
void hem_ui_brackets(struct nk_context *ctx, unsigned hex, float scale);

/** Label with an explicit palette color. */
void hem_ui_label(struct nk_context *ctx, const char *text, unsigned hex, nk_flags align);

#endif
