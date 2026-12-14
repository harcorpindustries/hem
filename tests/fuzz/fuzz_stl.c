/*
 * Fuzz target: STL meshes, binary and ASCII (hem_mesh_load_stl, src/scene/mesh.c). The loader
 * takes a path, so the input goes through a temporary file. A mesh that loads is also
 * voxelised at a few points (hem_mesh_contains builds the acceleration grid and casts rays),
 * with the scale and offset a scene could give it.
 */
#include "fuzz.h"

#include "hem/scene.h"

static void probe(HemMesh *m, double scale, const double tr[3]) {
    double lo[3], hi[3];
    hem_mesh_raw_bounds(m, lo, hi);
    static const double k_at[][3] = {
        {0.5, 0.5, 0.5}, {0.0, 0.0, 0.0}, {1.0, 1.0, 1.0}, {0.25, 0.75, 0.5}, {0.9, 0.1, 0.3}};
    for (size_t i = 0; i < sizeof k_at / sizeof k_at[0]; ++i) {
        double p[3];
        for (int a = 0; a < 3; ++a) {
            p[a] = (lo[a] + k_at[i][a] * (hi[a] - lo[a])) * scale + tr[a];
        }
        (void)hem_mesh_contains(m, scale, tr, p);
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    char path[1024];
    fuzz_temp_path(path, sizeof path, "mesh.stl");
    if (fuzz_write_file(path, data, size) != 0) {
        return 0;
    }
    char err[512];
    HemMesh *m = hem_mesh_load_stl(path, err, sizeof err);
    (void)remove(path);
    if (m) {
        unsigned ntri = 0;
        (void)hem_mesh_raw_triangles(m, &ntri);
        if (ntri != hem_mesh_triangle_count(m) || ntri == 0) {
            abort();
        }
        static const double k_zero[3] = {0.0, 0.0, 0.0}, k_shift[3] = {0.01, -0.02, 0.5};
        probe(m, 1.0, k_zero);
        probe(m, 1e-3, k_shift); /* a new transform rebuilds the grid */
        probe(m, -2.0, k_zero);  /* a mirrored mesh */
        hem_mesh_release(m);
    }
    return 0;
}
