#ifndef HEM_IO_IMAGE_PNG_H
#define HEM_IO_IMAGE_PNG_H

#include <stdint.h>

/** Write 8-bit RGBA pixels as PNG. `stride` is bytes per row. 0 on success. */
int hem_write_png_rgba8(const char *path, uint32_t width, uint32_t height, const uint8_t *rgba,
                        uint32_t stride);

#endif
