/*
 * ABI guard: the size of every public struct must match the committed baseline for this data
 * model (tests/api/abi-lp64.txt on Linux/macOS, abi-llp64.txt on Windows). Within a major
 * version new fields go into the `reserved` arrays, so the sizes never change; this test
 * catches an accidental change. Prints the current table, which is the baseline format.
 *
 * usage: test_abi BASELINE_DIR
 */
#include <hem/hem.h>

#include <stdio.h>
#include <string.h>

#define ENTRY(T)                                                                                   \
    { #T, sizeof(T) }

static const struct {
    const char *name;
    size_t size;
} k_types[] = {
    ENTRY(HemPole),       ENTRY(HemMaterial),      ENTRY(HemShape),      ENTRY(HemWaveform),
    ENTRY(HemSource),     ENTRY(HemPlaneWave),     ENTRY(HemMonitor),    ENTRY(HemFarField),
    ENTRY(HemPort),       ENTRY(HemSParamSweep),   ENTRY(HemProbe),      ENTRY(HemPmlSettings),
    ENTRY(HemScene),      ENTRY(HemSolverOptions), ENTRY(HemSolverInfo), ENTRY(HemMonitorInfo),
    ENTRY(HemDeviceInfo), ENTRY(HemDetectorInfo),
};

int main(int argc, char **argv) {
    const char *model = sizeof(long) == 8 ? "lp64" : "llp64";
    const size_t n = sizeof k_types / sizeof k_types[0];
    printf("# %s\n", model);
    for (size_t i = 0; i < n; ++i) {
        printf("%s %zu\n", k_types[i].name, k_types[i].size);
    }
    if (argc < 2) {
        return 0;
    }
    char path[1024];
    snprintf(path, sizeof path, "%s/abi-%s.txt", argv[1], model);
    FILE *f = fopen(path, "r");
    if (!f) {
        printf("no baseline %s\n", path);
        return 1;
    }
    int fail = 0, seen = 0;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char name[128];
        size_t size;
        if (line[0] == '#' || sscanf(line, "%127s %zu", name, &size) != 2) {
            continue;
        }
        int found = 0;
        for (size_t i = 0; i < n; ++i) {
            if (strcmp(k_types[i].name, name) == 0) {
                found = 1;
                ++seen;
                if (k_types[i].size != size) {
                    printf("FAIL %s: size %zu, baseline %zu\n", name, k_types[i].size, size);
                    fail = 1;
                }
            }
        }
        if (!found) {
            printf("FAIL %s: in the baseline but no longer public\n", name);
            fail = 1;
        }
    }
    fclose(f);
    if (seen != (int)n) {
        printf("FAIL baseline lists %d of %zu public structs\n", seen, n);
        fail = 1;
    }
    printf("%s\n", fail ? "ABI CHECK FAILED" : "ABI CHECK PASSED");
    return fail;
}
