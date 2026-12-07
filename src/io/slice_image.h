/*
 * Field slice to picture on the CPU, with the same colour maps as the app's slice view, so
 * programs without a window (the MCP server, tests) can show a field.
 */
#ifndef HEM_IO_SLICE_IMAGE_H
#define HEM_IO_SLICE_IMAGE_H

#include <stddef.h>
#include <stdint.h>

typedef enum HemImageCmap {
    HEM_IMAGE_CMAP_AUTO = 0,  /* night vision for magnitudes, diverging for signed values */
    HEM_IMAGE_CMAP_NIGHT,     /* black - deep green - phosphor green - white */
    HEM_IMAGE_CMAP_DIVERGING, /* cyan (negative) - black - amber (positive) */
    HEM_IMAGE_CMAP_VIRIDIS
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

/** Name to colour map ("auto", "night", "diverging", "viridis"); -1 if unknown. */
int hem_image_cmap_from_name(const char *name);

#endif
