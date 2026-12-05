#include "io/image_png.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

int hem_write_png_rgba8(const char *path, uint32_t width, uint32_t height, const uint8_t *rgba,
                        uint32_t stride) {
    return stbi_write_png(path, (int)width, (int)height, 4, rgba, (int)stride) ? 0 : -1;
}
