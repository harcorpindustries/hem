/*
 * The adaptive tint of glass (DESIGN.md, "Glass"): each frame the glass renderer measures the
 * brightest backdrop under a container (the largest sRGB channel of its blurred backdrop, never
 * a mean, so one bright spot can't break contrast) and takes the lightest black tint, between
 * HEM_UI_GLASS_TINT_MIN and HEM_UI_GLASS_TINT, that keeps label and label-2 text at 4.5:1
 * over it. shaders/glass.wgsl does the same sums; unit.contrast proves these.
 */
#ifndef HEM_APP_GLASS_TINT_H
#define HEM_APP_GLASS_TINT_H

/* the ratio aimed at: 4.5:1 with a margin for the frame buffer's 8-bit rounding */
#define HEM_GLASS_TINT_AIM 4.6

/** The lightest glass grey (sRGB, 0..1) on which label-2 (HEM_COL_TEXT as drawn) keeps
 *  HEM_GLASS_TINT_AIM; label, being lighter, keeps more. */
double hem_glass_grey_max(void);

/** The tint for a backdrop whose brightest channel is `backdrop` (sRGB, 0..1), biased by
 *  `solidness` (0: the lightest safe tint, 1: HEM_UI_GLASS_TINT), within HEM_UI_GLASS_TINT_MIN
 *  and HEM_UI_GLASS_TINT. */
double hem_glass_tint_for(double backdrop, double solidness);

#endif
