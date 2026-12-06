/*
 * Sub-cell thin structures: thin PEC wires and zero-thickness sheets.
 *
 * Thin wire (Umashankar-Taflove): a PEC wire of radius r < d/2 along a grid axis. Its edges
 * are PEC. Near the wire E and H fall off as 1/rho, so Faraday's law on each of the four H
 * faces that touch a wire segment gives
 *
 *   H += Db * [ 2 / (d_p ln(d_p / r)) ] E_par  instead of  Db / d_p * E_par
 *
 * for the E edge E_par parallel to the wire one cell away (d_p: spacing towards it); the
 * other terms are unchanged. The difference is added through the sparse face-correction
 * table used by conformal PEC (see conformal.c).
 *
 * Sheet: a zero-thickness rectangle on the grid plane nearest to it. Its tangential edges
 * become PEC, or for a resistive sheet (sheet resistance Rs, ohm/sq) get the conductivity
 * sigma = 1 / (Rs d_n) of a one-cell layer carrying the same sheet current, in vacuum.
 */
#include "fdtd/fdtd.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_err(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

static long node_index(const HemFdtdSetup *o, int a, double x) {
    const double d[3] = {o->dx, o->dy, o->dz};
    return (long)floor((x - o->origin[a]) / d[a] + 0.5 + 1e-6);
}

static long clampl(long v, long lo, long hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static void set_mat(HemFdtdSetup *o, uint64_t node, int comp, uint32_t m) {
    o->mat_e[node] = (o->mat_e[node] & ~(0xFFu << (8 * comp))) | (m << (8 * comp));
}

static int push_face(HemFdtdSetup *o, size_t *cap, uint32_t h, const uint32_t e[4],
                     const float c[4]) {
    if ((size_t)o->nconf >= *cap) {
        size_t nc = 2 * (size_t)o->nconf + 1024;
        uint32_t *g = (uint32_t *)realloc(o->conf, nc * HEM_CONF_STRIDE * 4u);
        if (!g) {
            return -1;
        }
        o->conf = g;
        *cap = nc;
    }
    uint32_t *f = &o->conf[(size_t)o->nconf * HEM_CONF_STRIDE];
    f[0] = h;
    for (int t = 0; t < 4; ++t) {
        f[1 + t] = e[t];
        memcpy(&f[5 + t], &c[t], sizeof(float));
    }
    o->nconf++;
    return 0;
}

static int build_sheet(const HemScene *scene, const HemShape *sh, HemFdtdSetup *o, char *err,
                       size_t err_size) {
    const uint32_t n[3] = {o->nx, o->ny, o->nz};
    const double d[3] = {o->dx, o->dy, o->dz};
    int na = -1;
    for (int a = 0; a < 3; ++a) {
        if (sh->min[a] == sh->max[a]) {
            na = a;
        }
    }
    uint32_t mat = (uint32_t)sh->material;
    if (sh->sheet_resistance > 0.0) {
        if (o->n_coef + 1u > 256u) {
            set_err(err, err_size, "sheet '%s': too many materials (max 256)", sh->name);
            return -1;
        }
        float *grown = (float *)realloc(o->coef, (size_t)(o->n_coef + 1u) * 4 * sizeof(float));
        if (!grown) {
            set_err(err, err_size, "out of memory (sheet)");
            return -1;
        }
        o->coef = grown;
        HemMaterial rm;
        memset(&rm, 0, sizeof rm);
        rm.eps_r = 1.0;
        rm.mu_r = 1.0;
        rm.sigma = 1.0 / (sh->sheet_resistance * d[na]);
        hem_fdtd_material_coefficients(&rm, o->dt, &o->coef[o->n_coef * 4]);
        mat = o->n_coef++;
    } else if (!scene->materials[sh->material].pec) {
        set_err(err, err_size, "sheet '%s': needs a PEC material or a sheet resistance", sh->name);
        return -1;
    }
    long lo[3], hi[3];
    for (int a = 0; a < 3; ++a) {
        lo[a] = clampl(node_index(o, a, sh->min[a]), 0, (long)n[a] - 1);
        hi[a] = clampl(node_index(o, a, sh->max[a]), 0, (long)n[a] - 1);
    }
    for (int t = 0; t < 3; ++t) {
        if (t == na) {
            continue;
        }
        const int u = 3 - na - t; /* the other tangential axis */
        for (long it = lo[t]; it < hi[t]; ++it) {
            for (long iu = lo[u]; iu <= hi[u]; ++iu) {
                uint32_t q[3];
                q[na] = (uint32_t)lo[na];
                q[t] = (uint32_t)it;
                q[u] = (uint32_t)iu;
                set_mat(o, q[0] + (uint64_t)o->nx * (q[1] + (uint64_t)o->ny * q[2]), t, mat);
            }
        }
    }
    return 0;
}

static int build_wire(const HemShape *sh, HemFdtdSetup *o, size_t *cap, char *err,
                      size_t err_size) {
    const uint32_t n[3] = {o->nx, o->ny, o->nz};
    const double d[3] = {o->dx, o->dy, o->dz};
    const uint64_t stride[3] = {1, o->nx, (uint64_t)o->nx * o->ny};
    int w = -1;
    for (int a = 0; a < 3; ++a) {
        if (sh->min[a] != sh->max[a]) {
            w = a;
        }
    }
    long q0[3];
    for (int a = 0; a < 3; ++a) {
        q0[a] = clampl(node_index(o, a, sh->min[a]), 0, (long)n[a] - 1);
    }
    long k0 = q0[w];
    long k1 = clampl(node_index(o, w, sh->max[w]), 0, (long)n[w] - 1);
    if (k1 < k0) {
        long t = k0;
        k0 = k1;
        k1 = t;
    }
    if (k1 == k0) {
        set_err(err, err_size, "wire '%s': shorter than one cell", sh->name);
        return -1;
    }
    for (long k = k0; k < k1; ++k) {
        uint32_t q[3] = {(uint32_t)q0[0], (uint32_t)q0[1], (uint32_t)q0[2]};
        q[w] = (uint32_t)k;
        const uint64_t node = q[0] + stride[1] * q[1] + stride[2] * q[2];
        set_mat(o, node, w, (uint32_t)sh->material);
        /* the four faces around this segment: perpendicular axis p, side s */
        for (int p = 0; p < 3; ++p) {
            if (p == w) {
                continue;
            }
            const double wf = 2.0 / log(d[p] / sh->radius);
            for (int s = -1; s <= 1; s += 2) {
                const long far = (long)q[p] + s;
                if (far < 0 || far >= (long)n[p]) {
                    continue;
                }
                const int a = 3 - w - p; /* H component normal to the face */
                const int b = (a + 1) % 3, cc = (a + 2) % 3;
                uint32_t f[3] = {q[0], q[1], q[2]};
                if (s < 0) {
                    f[p] -= 1u;
                }
                if (hem_pml_slot(f[b], n[b], o->np[b]) >= 0 ||
                    hem_pml_slot(f[cc], n[cc], o->np[cc]) >= 0) {
                    continue;
                }
                const uint64_t fn = f[0] + stride[1] * f[1] + stride[2] * f[2];
                const uint32_t e[4] = {
                    (uint32_t)((uint64_t)b * o->n + fn),
                    (uint32_t)((uint64_t)cc * o->n + fn + stride[b]),
                    (uint32_t)((uint64_t)b * o->n + fn + stride[cc]),
                    (uint32_t)((uint64_t)cc * o->n + fn),
                };
                const double sg[4] = {1.0 / d[cc], 1.0 / d[b], -1.0 / d[cc], -1.0 / d[b]};
                const uint64_t onode = s > 0 ? node + stride[p] : node - stride[p];
                const uint32_t outer = (uint32_t)((uint64_t)w * o->n + onode);
                const uint32_t mh = (o->mat_h[fn] >> (8 * a)) & 0xFFu;
                const double db = o->coef[mh * 4 + 3];
                float c[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                int found = 0;
                for (int t = 0; t < 4; ++t) {
                    if (e[t] == outer) {
                        c[t] = (float)(db * sg[t] * (1.0 - wf));
                        found = 1;
                    }
                }
                if (found && push_face(o, cap, (uint32_t)((uint64_t)a * o->n + fn), e, c) != 0) {
                    set_err(err, err_size, "out of memory (wire)");
                    return -1;
                }
            }
        }
    }
    return 0;
}

static int cmp_face(const void *pa, const void *pb) {
    const uint32_t a = *(const uint32_t *)pa, b = *(const uint32_t *)pb;
    return a < b ? -1 : (a > b ? 1 : 0);
}

/* Combine table entries that update the same H (wire junctions, wires next to conformal
 * metal): the corrections are additive and always refer to the same four face edges. */
static int merge_faces(HemFdtdSetup *o, char *err, size_t err_size) {
    if (o->nconf < 2) {
        return 0;
    }
    qsort(o->conf, o->nconf, HEM_CONF_STRIDE * sizeof(uint32_t), cmp_face);
    uint32_t out = 0;
    for (uint32_t i = 0; i < o->nconf;) {
        uint32_t idx[4];
        float cf[4];
        int cnt = 0;
        uint32_t j = i;
        for (; j < o->nconf &&
               o->conf[(size_t)j * HEM_CONF_STRIDE] == o->conf[(size_t)i * HEM_CONF_STRIDE];
             ++j) {
            const uint32_t *r = &o->conf[(size_t)j * HEM_CONF_STRIDE];
            for (int t = 0; t < 4; ++t) {
                float v;
                memcpy(&v, &r[5 + t], sizeof v);
                int slot = -1;
                for (int u = 0; u < cnt; ++u) {
                    if (idx[u] == r[1 + t]) {
                        slot = u;
                    }
                }
                if (slot < 0) {
                    if (cnt == 4) {
                        set_err(err, err_size, "thin structures: inconsistent face table");
                        return -1;
                    }
                    slot = cnt++;
                    idx[slot] = r[1 + t];
                    cf[slot] = 0.0f;
                }
                cf[slot] += v;
            }
        }
        const uint32_t h = o->conf[(size_t)i * HEM_CONF_STRIDE];
        uint32_t *f = &o->conf[(size_t)out * HEM_CONF_STRIDE];
        f[0] = h;
        for (int t = 0; t < 4; ++t) {
            const float v = t < cnt ? cf[t] : 0.0f;
            f[1 + t] = t < cnt ? idx[t] : idx[0];
            memcpy(&f[5 + t], &v, sizeof v);
        }
        out++;
        i = j;
    }
    o->nconf = out;
    return 0;
}

int hem_fdtd_build_thin(const HemScene *scene, HemFdtdSetup *o, char *err, size_t err_size) {
    size_t cap = o->nconf; /* the table may already hold conformal faces */
    int any_wire = 0;
    for (int i = 0; i < scene->n_shapes; ++i) {
        const HemShape *sh = &scene->shapes[i];
        if (sh->type == HEM_SHAPE_SHEET) {
            if (build_sheet(scene, sh, o, err, err_size) != 0) {
                return -1;
            }
        } else if (sh->type == HEM_SHAPE_WIRE) {
            const double d[3] = {o->dx, o->dy, o->dz};
            for (int a = 0; a < 3; ++a) {
                if (sh->min[a] == sh->max[a] && !(sh->radius < 0.5 * d[a])) {
                    set_err(err, err_size,
                            "wire '%s': radius must be below half a cell (use a cylinder for "
                            "thicker conductors)",
                            sh->name);
                    return -1;
                }
            }
            if (build_wire(sh, o, &cap, err, err_size) != 0) {
                return -1;
            }
            any_wire = 1;
            o->nwire++;
        }
    }
    return any_wire ? merge_faces(o, err, err_size) : 0;
}
