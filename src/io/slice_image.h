/*
 * Field slice to picture on the CPU, with the same colour maps as the app's slice view, so
 * programs without a window (the MCP server, tests) can show a field.
 */
#ifndef HEM_IO_SLICE_IMAGE_H
#define HEM_IO_SLICE_IMAGE_H

#include <stddef.h>
#include <stdint.h>

/* Viridis and cividis are perceptually uniform and keep their lightness order for the three
 * colour-vision deficiencies (van der Walt and Smith 2015; Nunez, Anderton and Renslow 2018);
 * the diverging map's two hues stay apart for all three. CI checks this (unit.colormap_cvd). */
typedef enum HemImageCmap {
    HEM_IMAGE_CMAP_AUTO = 0,  /* viridis for magnitudes, diverging for signed values */
    HEM_IMAGE_CMAP_NIGHT,     /* black - deep green - phosphor green - white */
    HEM_IMAGE_CMAP_DIVERGING, /* cyan (negative) - black - amber (positive) */
    HEM_IMAGE_CMAP_VIRIDIS,
    HEM_IMAGE_CMAP_CIVIDIS /* blue - grey - yellow, made for colour-vision deficiency */
} HemImageCmap;

typedef struct HemSliceStyle {
    HemImageCmap cmap;
    int is_signed; /* values are a signed component (else a magnitude >= 0) */
    float range;   /* full-scale value; <= 0: the largest |value| on the slice */
    float log_db;  /* > 0: logarithmic magnitude scale with this dynamic range in dB */
    int scale;     /* integer upscale factor (nearest), >= 1 */
} HemSliceStyle;

/** Colour-map w x h values (u fastest) into RGBA8 with +v up: an image of (w * scale) x
 *  (h * scale) pixels, malloc'd into *rgba. Returns the full-scale value used, or a negative
 *  number on failure. */
float hem_slice_to_rgba(const float *values, int w, int h, const HemSliceStyle *style,
                        uint8_t **rgba);

/** Name to colour map ("auto", "night", "diverging", "viridis", "cividis"); -1 if unknown. */
int hem_image_cmap_from_name(const char *name);

/** The colour of map `cmap` (not AUTO) at `t` in [0, 1] along its whole ramp, as sRGB in
 *  [0, 1]. For the diverging map t = 0 is the negative end and t = 1 the positive end. */
void hem_image_cmap_eval(HemImageCmap cmap, float t, float out[3]);

#endif
