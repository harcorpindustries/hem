#include "io/out_vti.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct VtiArray {
    char name[48];
    int ncomp;
    uint64_t offset;
} VtiArray;

static void write_header(FILE *f, const int ext[6], const double origin[3], const double spacing[3],
                         const VtiArray *arr, int narr, const char *field_note) {
    fprintf(f, "<?xml version=\"1.0\"?>\n");
    fprintf(f, "<VTKFile type=\"ImageData\" version=\"1.0\" byte_order=\"LittleEndian\" "
               "header_type=\"UInt64\">\n");
    if (field_note) {
        fprintf(f, "<!-- %s -->\n", field_note);
    }
    fprintf(f,
            "<ImageData WholeExtent=\"%d %d %d %d %d %d\" Origin=\"%.9g %.9g %.9g\" "
            "Spacing=\"%.9g %.9g %.9g\">\n",
            ext[0], ext[1], ext[2], ext[3], ext[4], ext[5], origin[0], origin[1], origin[2],
            spacing[0], spacing[1], spacing[2]);
    fprintf(f, "<Piece Extent=\"%d %d %d %d %d %d\">\n<PointData>\n", ext[0], ext[1], ext[2],
            ext[3], ext[4], ext[5]);
    for (int i = 0; i < narr; ++i) {
        fprintf(f,
                "<DataArray type=\"Float32\" Name=\"%s\" NumberOfComponents=\"%d\" "
                "format=\"appended\" offset=\"%llu\"/>\n",
                arr[i].name, arr[i].ncomp, (unsigned long long)arr[i].offset);
    }
    fprintf(f, "</PointData>\n</Piece>\n</ImageData>\n<AppendedData encoding=\"raw\">\n_");
}

static void write_footer(FILE *f) {
    fprintf(f, "\n</AppendedData>\n</VTKFile>\n");
}

/* Write one appended block: uint64 byte count, then the payload. */
static int write_block(FILE *f, const float *data, uint64_t count) {
    uint64_t bytes = count * sizeof(float);
    if (fwrite(&bytes, sizeof bytes, 1, f) != 1) {
        return -1;
    }
    return fwrite(data, sizeof(float), (size_t)count, f) == (size_t)count ? 0 : -1;
}

/* Interleave three component blocks (stride n) into xyz triplets, streaming in chunks. */
static int write_vector_block(FILE *f, const float *src, uint64_t n) {
    uint64_t bytes = 3u * n * sizeof(float);
    if (fwrite(&bytes, sizeof bytes, 1, f) != 1) {
        return -1;
    }
    enum { CHUNK = 4096 };
    /* on the heap: exports also run on MCP call threads, whose stacks may be small */
    float *buf = (float *)malloc(3 * CHUNK * sizeof(float));
    if (!buf) {
        return -1;
    }
    int rc = 0;
    for (uint64_t i = 0; i < n && rc == 0; i += CHUNK) {
        uint64_t m = n - i < CHUNK ? n - i : CHUNK;
        for (uint64_t k = 0; k < m; ++k) {
            buf[3 * k + 0] = src[i + k];
            buf[3 * k + 1] = src[n + i + k];
            buf[3 * k + 2] = src[2 * n + i + k];
        }
        if (fwrite(buf, sizeof(float), (size_t)(3 * m), f) != (size_t)(3 * m)) {
            rc = -1;
        }
    }
    free(buf);
    return rc;
}

int hem_write_vti_fields(const char *path, const HemFdtdSetup *s, const float *E, const float *H) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        return -1;
    }
    const int ext[6] = {0, (int)s->nx - 1, 0, (int)s->ny - 1, 0, (int)s->nz - 1};
    const double sp[3] = {s->dx, s->dy, s->dz};
    VtiArray arr[2];
    memset(arr, 0, sizeof arr);
    snprintf(arr[0].name, sizeof arr[0].name, "E");
    arr[0].ncomp = 3;
    arr[0].offset = 0;
    snprintf(arr[1].name, sizeof arr[1].name, "H");
    arr[1].ncomp = 3;
    arr[1].offset = 8u + 3u * s->n * sizeof(float);
    write_header(f, ext, s->origin, sp, arr, 2,
                 "HEM field snapshot: Yee components stored at their node index (no "
                 "interpolation); grid includes PML cells");
    int rc = write_vector_block(f, E, s->n);
    if (rc == 0) {
        rc = write_vector_block(f, H, s->n);
    }
    write_footer(f);
    if (fclose(f) != 0) {
        rc = -1;
    }
    return rc;
}

int hem_write_vti_monitor(const char *path, const HemFdtdSetup *s, uint32_t monitor,
                          const float *dft) {
    const HemFdtdMonitor *m = &s->mon[monitor];
    const uint64_t cells = (uint64_t)m->w * m->h;
    const int ua = m->axis == 0 ? 1 : 0, va = m->axis == 2 ? 1 : 2;
    const double d[3] = {s->dx, s->dy, s->dz};
    int ext[6] = {0, 0, 0, 0, 0, 0};
    double origin[3] = {s->origin[0], s->origin[1], s->origin[2]};
    double sp[3] = {s->dx, s->dy, s->dz};
    ext[2 * ua + 1] = (int)m->w - 1;
    ext[2 * va + 1] = (int)m->h - 1;
    origin[m->axis] = s->origin[m->axis] + (double)m->index * d[m->axis];
    sp[m->axis] = 1.0;

    const uint32_t narr = 3u * m->nfreq;
    VtiArray *arr = (VtiArray *)calloc(narr, sizeof(VtiArray));
    float *tmp = (float *)malloc((size_t)(3 * cells) * sizeof(float));
    FILE *f = fopen(path, "wb");
    if (!arr || !tmp || !f) {
        free(arr);
        free(tmp);
        if (f) {
            (void)fclose(f); /* nothing written yet */
        }
        return -1;
    }
    uint64_t off = 0;
    for (uint32_t fi = 0; fi < m->nfreq; ++fi) {
        for (int k = 0; k < 3; ++k) {
            VtiArray *a = &arr[fi * 3u + (uint32_t)k];
            static const char *const suffix[3] = {"re", "im", "abs"};
            if (k < 2) {
                snprintf(a->name, sizeof a->name, "E_%.6gGHz_%s", m->freq[fi] * 1e-9, suffix[k]);
                a->ncomp = 3;
            } else {
                snprintf(a->name, sizeof a->name, "absE_%.6gGHz", m->freq[fi] * 1e-9);
                a->ncomp = 1;
            }
            a->offset = off;
            off += 8u + (uint64_t)a->ncomp * cells * sizeof(float);
        }
    }
    write_header(f, ext, origin, sp, arr, (int)narr,
                 "HEM DFT plane monitor: complex E amplitude, sum over steps of "
                 "E(t) exp(-i w t) dt");
    int rc = 0;
    const float dt = (float)s->dt;
    for (uint32_t fi = 0; fi < m->nfreq && rc == 0; ++fi) {
        const float *base = dft + m->offset + (uint64_t)fi * m->ncomp * 2u * cells;
        for (int part = 0; part < 2 && rc == 0; ++part) { /* re, im */
            for (uint64_t c = 0; c < cells; ++c) {
                for (int comp = 0; comp < 3; ++comp) {
                    tmp[3 * c + (uint64_t)comp] =
                        base[((uint64_t)comp * 2u + (uint64_t)part) * cells + c] * dt;
                }
            }
            rc = write_block(f, tmp, 3 * cells);
        }
        if (rc == 0) {
            for (uint64_t c = 0; c < cells; ++c) {
                double acc = 0.0;
                for (int comp = 0; comp < 3; ++comp) {
                    double re = base[((uint64_t)comp * 2u) * cells + c];
                    double im = base[((uint64_t)comp * 2u + 1u) * cells + c];
                    acc += re * re + im * im;
                }
                tmp[c] = (float)(sqrt(acc) * dt);
            }
            rc = write_block(f, tmp, cells);
        }
    }
    write_footer(f);
    if (fclose(f) != 0) {
        rc = -1;
    }
    free(arr);
    free(tmp);
    return rc;
}
