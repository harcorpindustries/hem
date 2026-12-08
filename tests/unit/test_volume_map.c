/* Volume view helpers: which nodes the 3D texture samples and the opacity transfer function. */
#include "hem_test.h"

#include "io/volume_map.h"

static void test_map_small(void) {
    const uint32_t n[3] = {61, 61, 101}, lo[3] = {10, 10, 10}, hi[3] = {10, 10, 10};
    HemVolumeMap m;
    CHECK(hem_volume_map(n, lo, hi, 0, 256, 8u << 20, &m) == 0);
    /* PML left out, every node kept */
    CHECK(m.lo[0] == 10 && m.count[0] == 41 && m.count[2] == 81);
    CHECK(m.stride[0] == 1 && m.dim[0] == 41 && m.dim[2] == 81);
    CHECK(hem_volume_node(&m, 2, 0) == 10 && hem_volume_node(&m, 2, 80) == 90);
    /* with the PML the whole grid */
    CHECK(hem_volume_map(n, lo, hi, 1, 256, 8u << 20, &m) == 0);
    CHECK(m.lo[0] == 0 && m.dim[0] == 61 && m.dim[2] == 101);
}

static void test_map_large(void) {
    /* 600 nodes along x: stride 3 fits 256 texels, applied to every axis */
    const uint32_t n[3] = {600, 300, 120}, z[3] = {0, 0, 0};
    HemVolumeMap m;
    CHECK(hem_volume_map(n, z, z, 1, 256, 8u << 20, &m) == 0);
    CHECK(m.stride[0] == 3 && m.stride[1] == 3 && m.stride[2] == 3);
    CHECK(m.dim[0] == 200 && m.dim[1] == 100 && m.dim[2] == 40);
    CHECK(hem_volume_node(&m, 0, 199) == 597);
    /* a total cap forces a larger stride */
    CHECK(hem_volume_map(n, z, z, 1, 256, 100000u, &m) == 0);
    CHECK((uint64_t)m.dim[0] * m.dim[1] * m.dim[2] <= 100000u);
    CHECK(m.stride[0] > 3);
    /* the last texel never runs past the covered range */
    for (int a = 0; a < 3; ++a) {
        CHECK(hem_volume_node(&m, a, m.dim[a] - 1) < n[a]);
    }
    /* nothing left once the PML takes the whole axis */
    const uint32_t thick[3] = {60, 200, 60};
    CHECK(hem_volume_map(n, thick, thick, 0, 256, 8u << 20, &m) == -1);
}

static void test_transfer(void) {
    /* the same curve as the slice view */
    CHECK_NEAR(hem_volume_shape(1.0f, 0.0f), 1.0, 1e-6);
    CHECK_NEAR(hem_volume_shape(0.1f, 40.0f), 0.5, 1e-5);
    CHECK_NEAR(hem_volume_shape(0.001f, 40.0f), 0.0, 1e-6);
    CHECK_NEAR(hem_volume_shape(0.5f, 0.0f), 0.659754, 1e-5);
    CHECK_NEAR(hem_volume_shape(-1.0f, 40.0f), 0.0, 1e-9);
    /* nothing below the threshold, full opacity per texel well above it */
    CHECK_NEAR(hem_volume_alpha(0.2f, 0.3f, 0.5f, 1.0f), 0.0, 1e-9);
    CHECK_NEAR(hem_volume_alpha(0.9f, 0.3f, 0.5f, 1.0f), 0.5, 1e-6);
    /* two half steps let as much light through as one full step */
    const float half = hem_volume_alpha(0.9f, 0.3f, 0.5f, 0.5f);
    CHECK_NEAR(1.0 - (1.0 - half) * (1.0 - half), 0.5, 1e-5);
    /* iso level: -20 dB on a 40 dB log scale sits half way */
    CHECK_NEAR(hem_volume_iso_level(20.0f, 40.0f), 0.5, 1e-5);
    CHECK_NEAR(hem_volume_iso_level(-20.0f, 40.0f), 0.5, 1e-5);
    CHECK_NEAR(hem_volume_iso_level(0.0f, 0.0f), 1.0, 1e-6);
}

int main(void) {
    RUN_TEST(test_map_small);
    RUN_TEST(test_map_large);
    RUN_TEST(test_transfer);
    return TEST_EXIT();
}
