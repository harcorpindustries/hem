#include "io/image_png.h"

#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

int hem_write_png_rgba8(const char *path, uint32_t width, uint32_t height, const uint8_t *rgba,
                        uint32_t stride) {
    return stbi_write_png(path, (int)width, (int)height, 4, rgba, (int)stride) ? 0 : -1;
}

typedef struct PngSink {
    uint8_t *data;
    size_t size, cap;
    int failed;
} PngSink;

static void png_append(void *ctx, void *data, int size) {
    PngSink *s = (PngSink *)ctx;
    if (s->failed || size <= 0) {
        return;
    }
    if (s->size + (size_t)size > s->cap) {
        size_t cap = s->cap ? s->cap * 2u : 65536u;
        while (cap < s->size + (size_t)size) {
            cap *= 2u;
        }
        uint8_t *p = (uint8_t *)realloc(s->data, cap);
        if (!p) {
            s->failed = 1;
            return;
        }
        s->data = p;
        s->cap = cap;
    }
    memcpy(s->data + s->size, data, (size_t)size);
    s->size += (size_t)size;
}

uint8_t *hem_encode_png_rgba8(uint32_t width, uint32_t height, const uint8_t *rgba, uint32_t stride,
                              size_t *size) {
    PngSink s = {0};
    if (!stbi_write_png_to_func(png_append, &s, (int)width, (int)height, 4, rgba, (int)stride) ||
        s.failed) {
        free(s.data);
        return NULL;
    }
    *size = s.size;
    return s.data;
}
