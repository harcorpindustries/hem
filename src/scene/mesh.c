/*
 * Triangle meshes for STL geometry. Inside tests cast a ray along +x and count crossings
 * (even-odd rule), so meshes should be closed; separate closed parts may not overlap.
 * Triangles are binned on a 2D (y, z) grid, and the sorted crossings of the last few
 * grid lines are cached, so voxelising a row of nodes costs one ray.
 */
#include "hem/scene.h"

#include "scene/mesh_gate.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LINE_CACHE 8

typedef struct LineCache {
    int valid;
    double y, z;
    int n, cap;
    double *x; /* sorted crossings */
} LineCache;

struct HemMesh {
    int refs;
    char path[4096];
    uint32_t ntri;
    float *raw; /* [ntri][3 vertices][xyz], file units */
    double raw_min[3], raw_max[3];

    /* transformed copy and acceleration grid for the current (scale, translate) */
    int built;
    double scale, tr[3];
    double *tri; /* [ntri][9], metres */
    double bmin[3], bmax[3];
    int nb_y, nb_z;
    double by0, bz0, bdy, bdz;
    uint32_t *bin_start; /* CSR: [nb_y * nb_z + 1] */
    uint32_t *bin_tri;

    LineCache lines[LINE_CACHE];
    int next_line;
};

static void set_err(char *err, size_t n, const char *msg, const char *path) {
    if (err && n) {
        snprintf(err, n, "%s '%s'", msg, path);
    }
}

static HemMesh *mesh_new(const float *tri, uint32_t ntri) {
    HemMesh *m = (HemMesh *)calloc(1, sizeof *m);
    if (!m) {
        return NULL;
    }
    m->refs = 1;
    m->ntri = ntri;
    m->raw = (float *)malloc((size_t)ntri * 9 * sizeof(float));
    if (!m->raw) {
        free(m);
        return NULL;
    }
    memcpy(m->raw, tri, (size_t)ntri * 9 * sizeof(float));
    for (int a = 0; a < 3; ++a) {
        m->raw_min[a] = 1e300;
        m->raw_max[a] = -1e300;
    }
    for (size_t i = 0; i < (size_t)ntri * 3; ++i) {
        for (int a = 0; a < 3; ++a) {
            const double v = m->raw[i * 3 + (size_t)a];
            m->raw_min[a] = v < m->raw_min[a] ? v : m->raw_min[a];
            m->raw_max[a] = v > m->raw_max[a] ? v : m->raw_max[a];
        }
    }
    return m;
}

HemMesh *hem_mesh_from_triangles(const float *xyz, unsigned ntri) {
    return ntri ? mesh_new(xyz, ntri) : NULL;
}

/* ------------------------------------------------------------------ STL */

static uint32_t rd_u32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static float rd_f32(const unsigned char *p) {
    const uint32_t u = rd_u32(p);
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static HemMesh *parse_ascii(const char *text, size_t len) {
    size_t cap = 1024, n = 0; /* vertices */
    float *v = (float *)malloc(cap * 3 * sizeof(float));
    if (!v) {
        return NULL;
    }
    const char *p = text, *end = text + len;
    while (p < end) {
        const char *hit = strstr(p, "vertex");
        if (!hit) {
            break;
        }
        p = hit + 6;
        char *q;
        double c[3];
        int ok = 1;
        for (int a = 0; a < 3 && ok; ++a) {
            c[a] = strtod(p, &q);
            ok = q != p;
            p = q;
        }
        if (!ok) {
            free(v);
            return NULL;
        }
        if (n == cap) {
            cap *= 2;
            float *nv = (float *)realloc(v, cap * 3 * sizeof(float));
            if (!nv) {
                free(v);
                return NULL;
            }
            v = nv;
        }
        for (int a = 0; a < 3; ++a) {
            v[n * 3 + (size_t)a] = (float)c[a];
        }
        ++n;
    }
    HemMesh *m = (n >= 3 && n % 3 == 0) ? mesh_new(v, (uint32_t)(n / 3)) : NULL;
    free(v);
    return m;
}

HemMesh *hem_mesh_load_stl(const char *path, char *err, size_t err_size) {
    /* a regular file only: never a device (/dev/zero, NUL), a pipe or a folder */
    char why[64];
    FILE *f = hem_open_regular(path, why, sizeof why);
    if (!f) {
        set_err(err, err_size,
                strcmp(why, "not a regular file") == 0 ? "mesh is not a regular file"
                                                       : "cannot open mesh",
                path);
        return NULL;
    }
    long len = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (len >= 0 && fseek(f, 0, SEEK_SET) != 0) {
        len = -1;
    }
    if (len < 84 || len > (1L << 30)) {
        (void)fclose(f); /* read only */
        set_err(err, err_size, "not a valid STL file", path);
        return NULL;
    }
    unsigned char *buf = (unsigned char *)malloc((size_t)len + 1);
    if (!buf || fread(buf, 1, (size_t)len, f) != (size_t)len) {
        (void)fclose(f); /* read only */
        free(buf);
        set_err(err, err_size, "cannot read mesh", path);
        return NULL;
    }
    (void)fclose(f); /* read only */
    buf[len] = 0;
    HemMesh *m = NULL;
    const uint32_t count = rd_u32(buf + 80);
    if ((uint64_t)84 + (uint64_t)count * 50u == (uint64_t)len) {
        /* binary: 80-byte header, count, then normal + 3 vertices + attribute per facet */
        float *tri = (float *)malloc((size_t)count * 9 * sizeof(float));
        if (tri) {
            for (uint32_t t = 0; t < count; ++t) {
                const unsigned char *rec = buf + 84 + (size_t)t * 50 + 12;
                for (int k = 0; k < 9; ++k) {
                    tri[(size_t)t * 9 + (size_t)k] = rd_f32(rec + 4 * k);
                }
            }
            m = hem_mesh_from_triangles(tri, count);
            free(tri);
        }
    } else if (len >= 5 && memcmp(buf, "solid", 5) == 0) {
        m = parse_ascii((const char *)buf, (size_t)len);
    }
    free(buf);
    if (!m) {
        set_err(err, err_size, "not a valid STL file (or empty)", path);
        return NULL;
    }
    /* remember the resolved path, so saved scenes keep working from any directory and a
     * project may embed this file (mesh_gate.h) */
    if (hem_path_resolve(path, m->path, sizeof m->path) != 0) {
#if defined(_WIN32)
        if (!_fullpath(m->path, path, sizeof m->path)) {
            snprintf(m->path, sizeof m->path, "%s", path);
        }
#else
        snprintf(m->path, sizeof m->path, "%s", path);
#endif
    }
    hem_mesh_mark_loaded(m->path);
    return m;
}

/* ------------------------------------------------------------------ lifetime */

void hem_mesh_retain(HemMesh *m) {
    if (m) {
        m->refs++;
    }
}

/* Triangle references kept in the y-z bins (4 bytes each: 1 GiB at most). */
#define MAX_BIN_ENTRIES ((uint64_t)1 << 28)

/* Bin of a coordinate already divided by the bin size, clamped to [0, nb) (NaN goes to 0). */
static int bin_index(double t, int nb) {
    if (!(t >= 0.0)) {
        return 0;
    }
    return t >= (double)nb ? nb - 1 : (int)t;
}

static void drop_accel(HemMesh *m) {
    free(m->tri);
    free(m->bin_start);
    free(m->bin_tri);
    m->tri = NULL;
    m->bin_start = m->bin_tri = NULL;
    m->built = 0;
    for (int i = 0; i < LINE_CACHE; ++i) {
        free(m->lines[i].x);
        memset(&m->lines[i], 0, sizeof m->lines[i]);
    }
}

void hem_mesh_release(HemMesh *m) {
    if (m && --m->refs <= 0) {
        drop_accel(m);
        free(m->raw);
        free(m);
    }
}

unsigned hem_mesh_triangle_count(const HemMesh *m) {
    return m ? m->ntri : 0u;
}

const char *hem_mesh_path(const HemMesh *m) {
    return m ? m->path : "";
}

void hem_mesh_set_path(HemMesh *m, const char *path) {
    if (m) {
        snprintf(m->path, sizeof m->path, "%s", path);
    }
}

void hem_mesh_raw_bounds(const HemMesh *m, double mn[3], double mx[3]) {
    for (int a = 0; a < 3; ++a) {
        mn[a] = m ? m->raw_min[a] : 0.0;
        mx[a] = m ? m->raw_max[a] : 0.0;
    }
}

/* ------------------------------------------------------------------ acceleration */

static int build(HemMesh *m, double scale, const double tr[3]) {
    if (m->built && m->scale == scale && m->tr[0] == tr[0] && m->tr[1] == tr[1] &&
        m->tr[2] == tr[2]) {
        return 0;
    }
    drop_accel(m);
    m->tri = (double *)malloc((size_t)m->ntri * 9 * sizeof(double));
    if (!m->tri) {
        return -1;
    }
    for (int a = 0; a < 3; ++a) {
        m->bmin[a] = m->raw_min[a] * scale + tr[a];
        m->bmax[a] = m->raw_max[a] * scale + tr[a];
        if (scale < 0.0) {
            const double t = m->bmin[a];
            m->bmin[a] = m->bmax[a];
            m->bmax[a] = t;
        }
    }
    for (size_t i = 0; i < (size_t)m->ntri * 9; ++i) {
        m->tri[i] = m->raw[i] * scale + tr[i % 3];
    }
    int nb = (int)sqrt((double)m->ntri / 4.0);
    nb = nb < 1 ? 1 : (nb > 256 ? 256 : nb);
    m->nb_y = m->nb_z = nb;
    m->by0 = m->bmin[1];
    m->bz0 = m->bmin[2];
    m->bdy = (m->bmax[1] - m->bmin[1]) / nb;
    m->bdz = (m->bmax[2] - m->bmin[2]) / nb;
    if (m->bdy <= 0.0) {
        m->bdy = 1.0;
    }
    if (m->bdz <= 0.0) {
        m->bdz = 1.0;
    }
    const size_t nbins = (size_t)nb * (size_t)nb;
    m->bin_start = (uint32_t *)calloc(nbins + 1, sizeof(uint32_t));
    if (!m->bin_start) {
        drop_accel(m);
        return -1;
    }
    /* two passes: count, then fill */
    for (int pass = 0; pass < 2; ++pass) {
        uint32_t *fill = NULL;
        if (pass == 1) {
            /* the counts are 32-bit: a mesh whose triangles overlap many bins could wrap the
             * total, so add up in 64 bits and refuse past a limit */
            uint64_t total = 0;
            for (size_t b = 0; b < nbins; ++b) {
                total += m->bin_start[b + 1];
            }
            if (total > MAX_BIN_ENTRIES) {
                drop_accel(m);
                return -1;
            }
            for (size_t b = 0; b < nbins; ++b) {
                m->bin_start[b + 1] += m->bin_start[b];
            }
            m->bin_tri = (uint32_t *)malloc((size_t)m->bin_start[nbins] * sizeof(uint32_t) + 4);
            fill = (uint32_t *)calloc(nbins, sizeof(uint32_t));
            if (!m->bin_tri || !fill) {
                free(fill);
                drop_accel(m);
                return -1;
            }
        }
        for (uint32_t t = 0; t < m->ntri; ++t) {
            const double *v = &m->tri[(size_t)t * 9];
            double y0 = v[1], y1 = v[1], z0 = v[2], z1 = v[2];
            for (int k = 1; k < 3; ++k) {
                y0 = v[3 * k + 1] < y0 ? v[3 * k + 1] : y0;
                y1 = v[3 * k + 1] > y1 ? v[3 * k + 1] : y1;
                z0 = v[3 * k + 2] < z0 ? v[3 * k + 2] : z0;
                z1 = v[3 * k + 2] > z1 ? v[3 * k + 2] : z1;
            }
            const int iy0 = bin_index((y0 - m->by0) / m->bdy, nb);
            const int iy1 = bin_index((y1 - m->by0) / m->bdy, nb);
            const int iz0 = bin_index((z0 - m->bz0) / m->bdz, nb);
            const int iz1 = bin_index((z1 - m->bz0) / m->bdz, nb);
            for (int iz = iz0; iz <= iz1; ++iz) {
                for (int iy = iy0; iy <= iy1; ++iy) {
                    const size_t b = (size_t)iz * (size_t)nb + (size_t)iy;
                    if (pass == 0) {
                        m->bin_start[b + 1]++;
                    } else {
                        m->bin_tri[m->bin_start[b] + fill[b]++] = t;
                    }
                }
            }
        }
        free(fill);
    }
    m->scale = scale;
    memcpy(m->tr, tr, sizeof m->tr);
    m->built = 1;
    return 0;
}

static int cmp_double(const void *a, const void *b) {
    const double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

/* Sorted x coordinates where the line (y, z) crosses the mesh surface. */
static LineCache *line_for(HemMesh *m, double y, double z) {
    for (int i = 0; i < LINE_CACHE; ++i) {
        if (m->lines[i].valid && m->lines[i].y == y && m->lines[i].z == z) {
            return &m->lines[i];
        }
    }
    LineCache *L = &m->lines[m->next_line];
    m->next_line = (m->next_line + 1) % LINE_CACHE;
    L->valid = 1;
    L->y = y;
    L->z = z;
    L->n = 0;
    /* the bin of the line, checked before the conversion: a ray off the grid, or at an
     * infinite or NaN coordinate (a mesh with such vertices), crosses nothing */
    const double ty = (y - m->by0) / m->bdy, tz = (z - m->bz0) / m->bdz;
    if (!(ty >= 0.0 && ty < (double)m->nb_y && tz >= 0.0 && tz < (double)m->nb_z)) {
        return L;
    }
    const int iy = (int)ty, iz = (int)tz;
    const size_t b = (size_t)iz * (size_t)m->nb_y + (size_t)iy;
    for (uint32_t k = m->bin_start[b]; k < m->bin_start[b + 1]; ++k) {
        const double *v = &m->tri[(size_t)m->bin_tri[k] * 9];
        /* 2D barycentric test in (y, z) */
        const double y0 = v[1], z0 = v[2], y1 = v[4], z1 = v[5], y2 = v[7], z2 = v[8];
        const double det = (y1 - y0) * (z2 - z0) - (y2 - y0) * (z1 - z0);
        if (det == 0.0) {
            continue; /* edge-on to the ray */
        }
        const double u = ((y - y0) * (z2 - z0) - (y2 - y0) * (z - z0)) / det;
        const double w = ((y1 - y0) * (z - z0) - (y - y0) * (z1 - z0)) / det;
        if (u < 0.0 || w < 0.0 || u + w > 1.0) {
            continue;
        }
        if (L->n == L->cap) {
            const int nc = L->cap ? 2 * L->cap : 16;
            double *nx = (double *)realloc(L->x, (size_t)nc * sizeof(double));
            if (!nx) {
                break;
            }
            L->x = nx;
            L->cap = nc;
        }
        L->x[L->n++] = v[0] + u * (v[3] - v[0]) + w * (v[6] - v[0]);
    }
    if (L->n > 1) {
        qsort(L->x, (size_t)L->n, sizeof(double), cmp_double);
    }
    return L;
}

int hem_mesh_contains(HemMesh *m, double scale, const double tr[3], const double p[3]) {
    if (!m || build(m, scale, tr) != 0) {
        return 0;
    }
    if (p[0] < m->bmin[0] || p[0] > m->bmax[0] || p[1] < m->bmin[1] || p[1] > m->bmax[1] ||
        p[2] < m->bmin[2] || p[2] > m->bmax[2]) {
        return 0;
    }
    /* nudge the ray off grid-aligned edges and vertices by a tiny irrational offset */
    const double ext = (m->bmax[1] - m->bmin[1]) + (m->bmax[2] - m->bmin[2]) + 1e-30;
    const double y = p[1] + 1.2345678912e-7 * ext, z = p[2] + 2.7182818284e-7 * ext;
    const LineCache *L = line_for(m, y, z);
    /* crossings to the right of the point */
    int lo = 0, hi = L->n;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (L->x[mid] <= p[0]) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return ((L->n - lo) & 1) != 0;
}

const float *hem_mesh_raw_triangles(const HemMesh *m, unsigned *ntri) {
    if (ntri) {
        *ntri = m ? m->ntri : 0;
    }
    return m ? m->raw : NULL;
}
