/*
 * Sub-cell thin structures: thin PEC wires and zero-thickness sheets.
 *
 * Thin wire: a PEC wire of radius r < d/2 along a grid axis, its edges PEC. Near the wire the
 * fields fall off as 1/rho, which the cells next to it cannot resolve. Integrating that law
 * over the first cell (rho from r to d_p) gives the effective-medium thin-wire model
 * (a generalisation of Umashankar-Taflove, which only covers the E_par term below):
 *
 *   H circulating round the wire (the four faces along each segment): mu_eff = mu / w
 *   E radial from the wire (the edges leaving each wire node):          eps_eff = eps w
 *   w = (pi / 2) / (ln(d_p / r) + 0.05),  d_p: cell size away from the wire
 *
 * so the per-unit-length inductance and capacitance next to the wire are those of a wire of
 * radius r. The constants are calibrated against the exact impedance of a wire in a square
 * tube (validation.thinwire): a node line in the Yee lattice adds pi/2 / w - 0.05 to
 * Z0 / 60 beyond the first cell (the continuum 1/rho integral alone would give 2 / ln(d/r)).
 * The wave speed is unchanged, but the modified cells couple to unmodified neighbours, which
 * limits the Courant factor to 0.95 / sqrt(max(w, 1/w)); the setup lowers the time step
 * automatically (hem_fdtd_thin_courant_limit). The H part
 * goes through the sparse face-correction table shared with conformal PEC (conformal.c),
 * the E part through extra coefficient entries.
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

#define HEM_PI 3.14159265358979323846

static void set_err(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

static double wire_weight(double d, double r) {
    return 0.5 * HEM_PI / (log(d / r) + 0.05);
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

typedef struct RadialCache {
    uint32_t base[64];
    double w[64];
    uint32_t idx[64];
    int n;
} RadialCache;

/* Coefficient entry for scene material `base` with eps and sigma scaled by w. */
static int radial_material(const HemScene *scene, HemFdtdSetup *o, RadialCache *rc, uint32_t base,
                           double w, uint32_t *out) {
    for (int i = 0; i < rc->n; ++i) {
        if (rc->base[i] == base && rc->w[i] == w) {
            *out = rc->idx[i];
            return 0;
        }
    }
    if (o->n_coef + 1u > 256u) {
        return -1;
    }
    float *grown = (float *)realloc(o->coef, (size_t)(o->n_coef + 1u) * 4 * sizeof(float));
    if (!grown) {
        return -1;
    }
    o->coef = grown;
    HemMaterial m = scene->materials[base];
    m.eps_r *= w;
    m.sigma *= w;
    hem_fdtd_material_coefficients(&m, o->dt, &o->coef[o->n_coef * 4]);
    *out = o->n_coef++;
    if (rc->n < 64) {
        rc->base[rc->n] = base;
        rc->w[rc->n] = w;
        rc->idx[rc->n] = *out;
        rc->n++;
    }
    return 0;
}

static int wire_axis(const HemShape *sh) {
    int w = -1;
    for (int a = 0; a < 3; ++a) {
        if (sh->min[a] != sh->max[a]) {
            w = a;
        }
    }
    return w;
}

/* Node range of a wire: fixed node q0 off-axis, [k0, k1] along it. -1 if degenerate. */
static int wire_nodes(const HemShape *sh, const HemFdtdSetup *o, long q0[3], long *k0, long *k1) {
    const uint32_t n[3] = {o->nx, o->ny, o->nz};
    const int w = wire_axis(sh);
    for (int a = 0; a < 3; ++a) {
        q0[a] = clampl(node_index(o, a, sh->min[a]), 0, (long)n[a] - 1);
    }
    *k0 = q0[w];
    *k1 = clampl(node_index(o, w, sh->max[w]), 0, (long)n[w] - 1);
    if (*k1 < *k0) {
        long t = *k0;
        *k0 = *k1;
        *k1 = t;
    }
    return *k1 > *k0 ? 0 : -1;
}

/* Pass 1: every wire's own edges become PEC (before any wire touches its neighbours). */
static int mark_wire(const HemShape *sh, HemFdtdSetup *o, char *err, size_t err_size) {
    const uint64_t stride[3] = {1, o->nx, (uint64_t)o->nx * o->ny};
    const int w = wire_axis(sh);
    long q0[3], k0, k1;
    if (wire_nodes(sh, o, q0, &k0, &k1) != 0) {
        set_err(err, err_size, "wire '%s': shorter than one cell", sh->name);
        return -1;
    }
    for (long k = k0; k < k1; ++k) {
        uint64_t node = 0;
        for (int a = 0; a < 3; ++a) {
            node += stride[a] * (uint64_t)(a == w ? k : q0[a]);
        }
        set_mat(o, node, w, (uint32_t)sh->material);
    }
    return 0;
}

/* Radial E edges leaving each wire node get eps * w (unless they are PEC, ports, sheets or
 * already handled by another wire). */
static int wire_radial(const HemScene *scene, const HemShape *sh, HemFdtdSetup *o, RadialCache *rc,
                       char *err, size_t err_size) {
    const uint32_t n[3] = {o->nx, o->ny, o->nz};
    const double d[3] = {o->dx, o->dy, o->dz};
    const uint64_t stride[3] = {1, o->nx, (uint64_t)o->nx * o->ny};
    const int w = wire_axis(sh);
    long q0[3], k0, k1;
    wire_nodes(sh, o, q0, &k0, &k1);
    for (long k = k0; k <= k1; ++k) {
        long q[3] = {q0[0], q0[1], q0[2]};
        q[w] = k;
        const uint64_t node =
            (uint64_t)q[0] + stride[1] * (uint64_t)q[1] + stride[2] * (uint64_t)q[2];
        for (int p = 0; p < 3; ++p) {
            if (p == w) {
                continue;
            }
            const double wf = wire_weight(d[p], sh->radius);
            for (int s = -1; s <= 1; s += 2) {
                if ((s > 0 && q[p] + 1 >= (long)n[p]) || (s < 0 && q[p] < 1)) {
                    continue;
                }
                const uint64_t en = s > 0 ? node : node - stride[p];
                const uint32_t m = (o->mat_e[en] >> (8 * p)) & 0xFFu;
                if ((int)m >= scene->n_materials || scene->materials[m].pec) {
                    continue;
                }
                uint32_t idx;
                if (radial_material(scene, o, rc, m, wf, &idx) != 0) {
                    set_err(err, err_size, "wire '%s': too many materials (max 256)", sh->name);
                    return -1;
                }
                set_mat(o, en, p, idx);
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
    const int w = wire_axis(sh);
    long q0[3], k0, k1;
    if (wire_nodes(sh, o, q0, &k0, &k1) != 0) {
        set_err(err, err_size, "wire '%s': shorter than one cell", sh->name);
        return -1;
    }
    for (long k = k0; k < k1; ++k) {
        uint32_t q[3] = {(uint32_t)q0[0], (uint32_t)q0[1], (uint32_t)q0[2]};
        q[w] = (uint32_t)k;
        /* the four faces around this segment: perpendicular axis p, side s */
        for (int p = 0; p < 3; ++p) {
            if (p == w) {
                continue;
            }
            const double wf = wire_weight(d[p], sh->radius);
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
                const uint32_t mh = (o->mat_h[fn] >> (8 * a)) & 0xFFu;
                const double db = o->coef[mh * 4 + 3];
                float c[4];
                for (int t = 0; t < 4; ++t) { /* H += Db (1 - w) curl: Db -> w Db */
                    c[t] = (float)(db * sg[t] * (1.0 - wf));
                }
                if (push_face(o, cap, (uint32_t)((uint64_t)a * o->n + fn), e, c) != 0) {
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
    RadialCache rc;
    memset(&rc, 0, sizeof rc);
    for (int i = 0; i < scene->n_shapes; ++i) {
        const HemShape *sh = &scene->shapes[i];
        if (sh->type == HEM_SHAPE_SHEET && build_sheet(scene, sh, o, err, err_size) != 0) {
            return -1;
        }
        if (sh->type == HEM_SHAPE_WIRE && mark_wire(sh, o, err, err_size) != 0) {
            return -1;
        }
    }
    for (int i = 0; i < scene->n_shapes; ++i) {
        const HemShape *sh = &scene->shapes[i];
        if (sh->type == HEM_SHAPE_WIRE) {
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
            if (build_wire(sh, o, &cap, err, err_size) != 0 ||
                wire_radial(scene, sh, o, &rc, err, err_size) != 0) {
                return -1;
            }
            any_wire = 1;
            o->nwire++;
        }
    }
    return any_wire ? merge_faces(o, err, err_size) : 0;
}

double hem_fdtd_thin_courant_limit(const HemScene *scene) {
    double lim = 1.0;
    for (int i = 0; i < scene->n_shapes; ++i) {
        const HemShape *sh = &scene->shapes[i];
        if (sh->type != HEM_SHAPE_WIRE || !(sh->radius > 0.0)) {
            continue;
        }
        for (int a = 0; a < 3; ++a) {
            if (sh->min[a] != sh->max[a] || !(sh->radius < 0.5 * scene->cell[a])) {
                continue; /* the wire axis, or an invalid radius reported by the setup */
            }
            const double w = wire_weight(scene->cell[a], sh->radius);
            const double s = 0.95 / sqrt(w > 1.0 ? w : 1.0 / w);
            lim = s < lim ? s : lim;
        }
    }
    return lim;
}
