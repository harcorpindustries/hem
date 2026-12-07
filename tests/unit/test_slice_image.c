/* Field slice pictures on the CPU: colour maps, orientation, scaling and PNG encoding. */
#include "hem_test.h"

#include <stdlib.h>
#include <string.h>

#include "io/image_png.h"
#include "io/slice_image.h"

static const uint8_t *px(const uint8_t *img, int W, int x, int y) {
    return img + ((size_t)y * W + x) * 4u;
}

static void test_signed_diverging(void) {
    /* 2 x 2: v = 0 row is (-1, 0), v = 1 row is (0, 2) */
    const float v[4] = {-1.0f, 0.0f, 0.0f, 2.0f};
    HemSliceStyle st = {HEM_IMAGE_CMAP_AUTO, 1, 0.0f, 0.0f, 1};
    uint8_t *img = NULL;
    const float range = hem_slice_to_rgba(v, 2, 2, &st, &img);
    CHECK_NEAR(range, 2.0, 0.0);
    CHECK(img != NULL);
    if (!img) {
        return;
    }
    /* +v is up: value 2 (amber, full scale) is the top-right pixel */
    const uint8_t *top_right = px(img, 2, 1, 0);
    CHECK(top_right[0] == 255 && top_right[1] == 176 && top_right[2] == 0 && top_right[3] == 255);
    /* value -1 (cyan side) is bottom-left */
    const uint8_t *bottom_left = px(img, 2, 0, 1);
    CHECK(bottom_left[2] > bottom_left[0] && bottom_left[1] > bottom_left[0]);
    /* zero is the background */
    const uint8_t *zero = px(img, 2, 1, 1);
    CHECK(zero[0] == 7 && zero[1] == 9 && zero[2] == 10);
    free(img);
}

static void test_magnitude_scale_and_range(void) {
    const float v[3] = {0.0f, 0.5f, 1.0f};
    HemSliceStyle st = {HEM_IMAGE_CMAP_NIGHT, 0, 4.0f, 0.0f, 3};
    uint8_t *img = NULL;
    CHECK_NEAR(hem_slice_to_rgba(v, 3, 1, &st, &img), 4.0, 0.0); /* fixed range kept */
    CHECK(img != NULL);
    if (!img) {
        return;
    }
    /* 3x upscale: every pixel of a 3 x 3 block is the same */
    for (int y = 0; y < 3; ++y) {
        for (int x = 3; x < 6; ++x) {
            CHECK(memcmp(px(img, 9, x, y), px(img, 9, 3, 0), 4) == 0);
        }
    }
    /* brighter for larger values */
    CHECK(px(img, 9, 7, 0)[1] > px(img, 9, 4, 0)[1]);
    CHECK(px(img, 9, 4, 0)[1] > px(img, 9, 1, 0)[1]);
    free(img);

    /* logarithmic, 40 dB range: 60 dB down is black, full scale is the top colour */
    const float lv[2] = {1e-3f, 1.0f};
    HemSliceStyle lg = {HEM_IMAGE_CMAP_NIGHT, 0, 0.0f, 40.0f, 1};
    CHECK(hem_slice_to_rgba(lv, 2, 1, &lg, &img) > 0.0f);
    if (img) {
        CHECK(px(img, 2, 0, 0)[1] == 9);
        CHECK(px(img, 2, 1, 0)[1] == 255);
        free(img);
    }
}

static void test_bad_input(void) {
    const float v[1] = {1.0f};
    HemSliceStyle st = {HEM_IMAGE_CMAP_AUTO, 0, 0.0f, 0.0f, 1};
    uint8_t *img = (uint8_t *)1;
    CHECK(hem_slice_to_rgba(v, 0, 1, &st, &img) < 0.0f && img == NULL);
    st.scale = 100000;
    CHECK(hem_slice_to_rgba(v, 1, 1, &st, &img) < 0.0f && img == NULL);
    CHECK(hem_image_cmap_from_name("viridis") == HEM_IMAGE_CMAP_VIRIDIS);
    CHECK(hem_image_cmap_from_name("auto") == HEM_IMAGE_CMAP_AUTO);
    CHECK(hem_image_cmap_from_name("jet") == -1);
    CHECK(hem_image_cmap_from_name(NULL) == -1);
}

static void test_png_in_memory(void) {
    const float v[6] = {0, 1, 2, 3, 4, 5};
    HemSliceStyle st = {HEM_IMAGE_CMAP_VIRIDIS, 0, 0.0f, 0.0f, 2};
    uint8_t *img = NULL;
    CHECK(hem_slice_to_rgba(v, 3, 2, &st, &img) > 0.0f);
    if (!img) {
        return;
    }
    size_t size = 0;
    uint8_t *png = hem_encode_png_rgba8(6, 4, img, 6 * 4, &size);
    CHECK(png != NULL && size > 8);
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    CHECK(png && memcmp(png, sig, 8) == 0);
    /* IHDR carries the size: width 6, height 4 */
    CHECK(png && size > 24 && png[19] == 6 && png[23] == 4);
    free(png);
    free(img);
}

int main(void) {
    RUN_TEST(test_signed_diverging);
    RUN_TEST(test_magnitude_scale_and_range);
    RUN_TEST(test_bad_input);
    RUN_TEST(test_png_in_memory);
    return TEST_EXIT();
}
