#include "io/out_csv.h"

#include <stdio.h>
#include <string.h>

/* One header cell "name[comp]", quoted (RFC 4180) when the name holds a comma, quote or line
 * break so the columns stay aligned. */
static void header_cell(FILE *f, const char *name, const char *comp) {
    if (!strpbrk(name, ",\"\r\n")) {
        fprintf(f, ",%s[%s]", name, comp);
        return;
    }
    fputs(",\"", f);
    for (const char *p = name; *p; ++p) {
        if (*p == '"') {
            fputc('"', f);
        }
        fputc(*p, f);
    }
    fprintf(f, "[%s]\"", comp);
}

int hem_write_probes_csv(const char *path, const HemFdtdSetup *s, const float *probe_out,
                         uint32_t steps) {
    FILE *f = fopen(path, "w");
    if (!f) {
        return -1;
    }
    fprintf(f, "step,time_s");
    for (uint32_t p = 0; p < s->nprobe; ++p) {
        header_cell(f, s->probe_name[p], hem_component_name(s->probe_comp[p]));
    }
    fputc('\n', f);
    for (uint32_t n = 0; n < steps; ++n) {
        /* E samples at (n+1) dt, H samples at (n+1/2) dt; time column refers to E */
        fprintf(f, "%u,%.9e", n, (double)(n + 1) * s->dt);
        for (uint32_t p = 0; p < s->nprobe; ++p) {
            fprintf(f, ",%.7e", (double)probe_out[(size_t)n * s->nprobe + p]);
        }
        fputc('\n', f);
    }
    int rc = ferror(f) ? -1 : 0;
    if (fclose(f) != 0) {
        rc = -1;
    }
    return rc;
}
