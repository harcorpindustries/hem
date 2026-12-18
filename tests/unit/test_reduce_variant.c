/*
 * The subgroup variant of a reduction shader (gpu_context.c hem_gpu_reduce_variant): with
 * subgroups, the workgroup-memory block is replaced by the subgroup block (its "//| " prefix
 * taken off) and "enable subgroups;" comes first; without, the text stays as it is. Also
 * checks that every shipped reduction shader carries both blocks.
 */
#include "gpu/gpu_context.h"
#include "hem_test.h"

#include "embed/fluid_comp_wgsl.h"
#include "embed/linalg_wgsl.h"
#include "embed/reduce_wgsl.h"

#include <stdlib.h>
#include <string.h>

static const char k_src[] = "head\n"
                            "// @reduce-workgroup-begin\n"
                            "fn sum() { tree(); }\n"
                            "// @reduce-workgroup-end\n"
                            "// @reduce-subgroup-begin\n"
                            "//| fn sum() {\n"
                            "//|     subgroupAdd();\n"
                            "//|\n"
                            "//| }\n"
                            "// @reduce-subgroup-end\n"
                            "tail\n";

static void test_variant(void) {
    HemGpu gpu;
    memset(&gpu, 0, sizeof gpu);
    char *same = hem_gpu_reduce_variant(&gpu, k_src);
    CHECK(same && strcmp(same, k_src) == 0);
    free(same);

    gpu.subgroups = 1; /* wgpu-native's feature: no directive */
    char *n1 = hem_gpu_reduce_variant(&gpu, k_src);
    CHECK(n1 && strncmp(n1, "head\n", 5) == 0 && strstr(n1, "subgroupAdd") != NULL);
    free(n1);

    gpu.subgroups = 2; /* the WebGPU feature: "enable subgroups;" first */
    char *v = hem_gpu_reduce_variant(&gpu, k_src);
    CHECK(v != NULL);
    if (v) {
        CHECK(strncmp(v, "enable subgroups;\nhead\n", 23) == 0);
        CHECK(strstr(v, "tree()") == NULL);
        CHECK(strstr(v, "fn sum() {\n    subgroupAdd();\n\n}\n") != NULL);
        CHECK(strstr(v, "//|") == NULL || strstr(v, "//|") > strstr(v, "@reduce-subgroup-begin"));
        CHECK(strstr(v, "tail\n") != NULL);
        /* the subgroup block's own (commented) copy stays after the end marker */
        CHECK(strstr(v, "// @reduce-workgroup-end") != NULL);
    }
    free(v);

    /* no markers: the text as it is, without the enable */
    char *plain = hem_gpu_reduce_variant(&gpu, "fn f() {}\n");
    CHECK(plain && strcmp(plain, "fn f() {}\n") == 0);
    free(plain);
}

static void test_shaders_have_both_paths(void) {
    const char *const src[] = {hem_embed_reduce_wgsl, hem_embed_linalg_wgsl,
                               hem_embed_fluid_comp_wgsl};
    for (int i = 0; i < 3; ++i) {
        CHECK(strstr(src[i], "// @reduce-workgroup-begin") != NULL);
        CHECK(strstr(src[i], "// @reduce-workgroup-end") != NULL);
        CHECK(strstr(src[i], "// @reduce-subgroup-begin") != NULL);
        CHECK(strstr(src[i], "// @reduce-subgroup-end") != NULL);
    }
}

int main(void) {
    RUN_TEST(test_variant);
    RUN_TEST(test_shaders_have_both_paths);
    return TEST_EXIT();
}
