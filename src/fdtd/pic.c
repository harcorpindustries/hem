/*
 * Charged particles (particle-in-cell), CPU reference. See pic.h for the time staggering.
 */
#include "fdtd/pic.h"

#include "fdtd/fdtd.h"
#include "fdtd/pic_id.h"
#include "io/run_state.h"
#include "pic/mcc_setup.h"
#include "pic/see.h"
#include "platform/pool.h"

#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PIC_PI 3.14159265358979323846

/* collisions with the gas: the pairs ionisation makes in one part of the threaded test */
typedef struct HemPicPair {
    long parent;
    uint32_t parent_id;
    double v_new[3], v_ion[3]; /* m/s */
} HemPicPair;

typedef struct HemPicCollPart {
    HemPicPair *pairs;
    long n, cap;
    HemPicCollisions sum;
} HemPicCollPart;

/* hit[] value: absorbed() still to be evaluated (serially) */
#define PIC_HIT_LATER (-3)
/* below this many particles the push stays on one thread (unless HEM_THREADS is set) */
#define PIC_THREAD_MIN 2048
/* private current buffers are not allocated past this many bytes in all */
#define PIC_JT_MAX_BYTES ((uint64_t)512 << 20)

static void set_err(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

/* ------------------------------------------------------------------ random numbers */

static uint64_t rng_next(uint64_t *s) {
    uint64_t x = *s;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    *s = x;
    return x * 0x2545F4914F6CDD1DULL;
}

/* Uniform in [0, 1). */
static double rng_unit(uint64_t *s) {
    return (double)(rng_next(s) >> 11) * (1.0 / 9007199254740992.0);
}

/* Standard normal (Box-Muller). */
static double rng_gauss(uint64_t *s) {
    const double u1 = 1.0 - rng_unit(s); /* (0, 1] */
    const double u2 = rng_unit(s);
    return sqrt(-2.0 * log(u1)) * cos(2.0 * PIC_PI * u2);
}

static uint64_t rng_seed(unsigned seed) {
    uint64_t z = (uint64_t)seed + 0x9E3779B97F4A7C15ULL; /* splitmix64 */
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    z ^= z >> 31;
    return z ? z : 0x2545F4914F6CDD1DULL;
}

/* ------------------------------------------------------------------ setup */

void hem_pic_setup_free(HemPicSetup *ps) {
    if (!ps) {
        return;
    }
    for (int i = 0; i < ps->npec; ++i) {
        hem_mesh_release(ps->pec_shape[i].mesh);
    }
    free(ps->pec_shape);
    free(ps->pec_index);
    free(ps->pec);
    free(ps->src);
    free(ps->emit);
    mcc_setup_free(ps->mcc);
    see_setup_free(ps->see);
    free(ps);
}

/* Space-charge-limited emitters: the node plane and the cells across it. */
static int build_emitters(HemPicSetup *ps, char *err, size_t err_size) {
    for (int k = 0; k < ps->nsrc; ++k) {
        ps->nemit += ps->src[k].type == HEM_PSRC_EMISSION;
    }
    if (ps->nemit == 0) {
        return 0;
    }
    ps->emit = (HemPicEmitter *)calloc((size_t)ps->nemit, sizeof *ps->emit);
    if (!ps->emit) {
        set_err(err, err_size, "out of memory (emitters)");
        return -1;
    }
    int e = 0;
    for (int k = 0; k < ps->nsrc; ++k) {
        const HemParticleSource *src = &ps->src[k];
        if (src->type != HEM_PSRC_EMISSION) {
            continue;
        }
        HemPicEmitter *em = &ps->emit[e++];
        const int a = src->axis, b = (a + 1) % 3, c = (a + 2) % 3;
        em->species = src->species;
        em->axis = a;
        em->dir = src->direction;
        const double pg = (src->center[a] - ps->origin[a]) / ps->d[a];
        const double pl = floor(pg + 0.5);
        /* the cathode edge is one cell behind the plane and particles leave one cell in front:
         * both must exist on every axis, periodic ones included (plane - 1 at node 0 would
         * index outside the grid; the GPU kernel uses the same plane) */
        const int front_ok = pl >= 1.0 && pl + 1.0 < (double)ps->n[a];
        if (!(pl >= 0.0) || !front_ok || (!ps->periodic[a] && (pl < ps->lo[a] || pl > ps->hi[a]))) {
            set_err(err, err_size,
                    "particle source '%s': the emitting plane must lie where particles may be "
                    "(half a cell or more from metal walls, outside the PML)",
                    src->name);
            return -1;
        }
        em->plane = (uint32_t)pl;
        const int t[2] = {b, c};
        for (int q = 0; q < 2; ++q) {
            const int ax = t[q];
            double lo = ceil((src->box_min[ax] - ps->origin[ax]) / ps->d[ax] - 1e-6);
            double hi = floor((src->box_max[ax] - ps->origin[ax]) / ps->d[ax] + 1e-6);
            lo = lo < 0.0 ? 0.0 : lo;
            hi = hi > (double)(ps->n[ax] - 1u) ? (double)(ps->n[ax] - 1u) : hi;
            if (!(hi - lo >= 1.0)) {
                set_err(err, err_size, "particle source '%s': the emitting box covers no cell",
                        src->name);
                return -1;
            }
            em->lo[q] = (uint32_t)lo;
            em->n[q] = (uint32_t)(hi - lo);
        }
        const int s = em->species;
        em->per_field = HEM_EPS0 * ps->d[b] * ps->d[c] / (fabs(ps->q[s]) * ps->w[s]);
        const double gam = 1.0 + src->energy_ev * HEM_QE / (ps->m[s] * HEM_C0 * HEM_C0);
        em->u0 = HEM_C0 * sqrt(gam * gam - 1.0);
        em->off = ps->emit_cells;
        ps->emit_cells += (uint64_t)em->n[0] * em->n[1];
    }
    return 0;
}

int hem_pic_setup_build(const HemScene *scene, HemFdtdSetup *o, char *err, size_t err_size) {
    const HemParticles *pp = scene->particles;
    HemPicSetup *ps = (HemPicSetup *)calloc(1, sizeof *ps);
    if (!ps) {
        set_err(err, err_size, "out of memory (particles)");
        return -1;
    }
    ps->nspecies = pp->n_species;
    for (int i = 0; i < pp->n_species; ++i) {
        ps->q[i] = pp->species[i].charge;
        ps->m[i] = pp->species[i].mass;
        ps->w[i] = pp->species[i].weight;
    }
    ps->nsrc = pp->n_sources;
    if (pp->n_sources > 0) {
        ps->src = (HemParticleSource *)malloc((size_t)pp->n_sources * sizeof *ps->src);
        if (!ps->src) {
            hem_pic_setup_free(ps);
            set_err(err, err_size, "out of memory (particles)");
            return -1;
        }
        memcpy(ps->src, pp->sources, (size_t)pp->n_sources * sizeof *ps->src);
    }
    ps->max = pp->max;
    ps->seed = pp->seed;
    for (int a = 0; a < 3; ++a) {
        ps->static_e[a] = pp->static_e[a];
        ps->static_b[a] = pp->static_b[a];
        ps->origin[a] = o->origin[a];
        ps->dom_min[a] = scene->domain_min[a];
        ps->dom_max[a] = scene->domain_max[a];
        ps->periodic[a] = o->periodic[a];
    }
    ps->n[0] = o->nx;
    ps->n[1] = o->ny;
    ps->n[2] = o->nz;
    ps->nn = o->n;
    ps->d[0] = o->dx;
    ps->d[1] = o->dy;
    ps->d[2] = o->dz;
    ps->dt = o->dt;
    for (int a = 0; a < 3; ++a) {
        /* the scene's domain: particles entering the PML, or within half a cell of a metal
         * wall, leave the simulation */
        const double top = (double)(ps->n[a] - 1u);
        ps->lo[a] = o->pml_lo[a] > 0 ? (double)o->pml_lo[a] : 0.5;
        ps->hi[a] = o->pml_hi[a] > 0 ? top - (double)o->pml_hi[a] : top - 0.5;
        ps->wall_lo[a] = !o->periodic[a] && o->pml_lo[a] == 0;
        ps->hold_axis = -1;
        ps->wall_hi[a] = !o->periodic[a] && o->pml_hi[a] == 0;
    }

    /* metal objects: a node mask for the bulk, exact shape tests near surfaces */
    ps->nshapes = scene->n_shapes;
    int *map = scene->n_shapes ? (int *)malloc((size_t)scene->n_shapes * sizeof(int)) : NULL;
    if (scene->n_shapes && !map) {
        hem_pic_setup_free(ps);
        set_err(err, err_size, "out of memory (particles)");
        return -1;
    }
    for (int i = 0; i < scene->n_shapes; ++i) {
        const HemShape *sh = &scene->shapes[i];
        map[i] = -1;
        if (sh->material >= 0 && sh->material < scene->n_materials &&
            scene->materials[sh->material].pec && ps->npec < 65534) {
            map[i] = ps->npec++;
        }
    }
    if (ps->npec > 0) {
        ps->pec_shape = (HemShape *)calloc((size_t)ps->npec, sizeof *ps->pec_shape);
        ps->pec_index = (int *)calloc((size_t)ps->npec, sizeof(int));
        ps->pec = (uint16_t *)calloc((size_t)ps->nn, sizeof(uint16_t));
        if (!ps->pec_shape || !ps->pec_index || !ps->pec) {
            free(map);
            ps->npec = 0; /* nothing retained yet */
            hem_pic_setup_free(ps);
            set_err(err, err_size, "out of memory (particle metal map)");
            return -1;
        }
        for (int i = 0; i < scene->n_shapes; ++i) {
            if (map[i] >= 0) {
                ps->pec_shape[map[i]] = scene->shapes[i];
                hem_mesh_retain(scene->shapes[i].mesh);
                ps->pec_index[map[i]] = i;
            }
        }
        for (uint32_t k = 0; k < ps->n[2]; ++k) {
            for (uint32_t j = 0; j < ps->n[1]; ++j) {
                for (uint32_t i = 0; i < ps->n[0]; ++i) {
                    const double p[3] = {ps->origin[0] + i * ps->d[0], ps->origin[1] + j * ps->d[1],
                                         ps->origin[2] + k * ps->d[2]};
                    /* painter's order: the last object containing the node decides */
                    for (int sidx = scene->n_shapes - 1; sidx >= 0; --sidx) {
                        if (hem_shape_contains(&scene->shapes[sidx], p)) {
                            if (map[sidx] >= 0) {
                                ps->pec[i + (uint64_t)ps->n[0] * (j + (uint64_t)ps->n[1] * k)] =
                                    (uint16_t)(map[sidx] + 1);
                            }
                            break;
                        }
                    }
                }
            }
        }
    }
    free(map);
    if (pp->hold_voltage) {
        int ax = 0;
        for (int a = 1; a < 3; ++a) {
            ax = fabs(pp->static_e[a]) > fabs(pp->static_e[ax]) ? a : ax;
        }
        ps->hold_axis = ax;
        ps->hold_count = (double)(ps->n[ax] - 1u);
        for (int b = 0; b < 3; ++b) {
            if (b != ax) {
                ps->hold_count *= (double)(ps->n[b] - ps->periodic[b]);
            }
        }
    }
    if (build_emitters(ps, err, err_size) != 0 ||
        mcc_setup_build(scene, ps->dt, &ps->mcc, err, err_size) != 0 ||
        see_setup_build(scene, ps->npec, ps->pec_index, &ps->see, err, err_size) != 0) {
        hem_pic_setup_free(ps);
        return -1;
    }
    o->pic = ps;
    return 0;
}

/* ------------------------------------------------------------------ grid helpers */

/* Node index along axis a: wraps on periodic axes, -1 outside otherwise. */
static long map_node(const HemPicSetup *ps, int a, long v) {
    const long n = (long)ps->n[a];
    if (ps->periodic[a]) {
        const long m = n - 1;
        v %= m;
        return v < 0 ? v + m : v;
    }
    return v < 0 || v >= n ? -1 : v;
}

static long clamp_node(const HemPicSetup *ps, int a, long v) {
    if (ps->periodic[a]) {
        return map_node(ps, a, v);
    }
    const long n = (long)ps->n[a];
    return v < 0 ? 0 : (v >= n ? n - 1 : v);
}

/* Trilinear interpolation of a field block at grid position g, for a component located at
 * node + sh (sh = 0 or 1/2 per axis). */
static double interp(const HemPicSetup *ps, const float *F, const double g[3], const double sh[3]) {
    long i0[3];
    double f[3];
    for (int a = 0; a < 3; ++a) {
        const double t = g[a] - sh[a];
        const double fl = floor(t);
        i0[a] = (long)fl;
        f[a] = t - fl;
    }
    double acc = 0.0;
    for (int c = 0; c < 8; ++c) {
        double w = 1.0;
        long q[3];
        for (int a = 0; a < 3; ++a) {
            const int b = (c >> a) & 1;
            w *= b ? f[a] : 1.0 - f[a];
            q[a] = clamp_node(ps, a, i0[a] + b);
        }
        if (w != 0.0) {
            acc += w * F[q[0] + (uint64_t)ps->n[0] * ((uint64_t)q[1] + (uint64_t)ps->n[1] * q[2])];
        }
    }
    return acc;
}

static const double k_sh_e[3][3] = {{0.5, 0.0, 0.0}, {0.0, 0.5, 0.0}, {0.0, 0.0, 0.5}};
static const double k_sh_h[3][3] = {{0.0, 0.5, 0.5}, {0.5, 0.0, 0.5}, {0.5, 0.5, 0.0}};

/* Add `v` to the current on the edge along axis a starting at node q. */
static void add_edge(const HemPicSetup *ps, float *J, int a, const long q[3], double v) {
    long m[3];
    for (int b = 0; b < 3; ++b) {
        m[b] = map_node(ps, b, q[b]);
        if (m[b] < 0) {
            return;
        }
    }
    if (!ps->periodic[a] && m[a] + 1 >= (long)ps->n[a]) {
        return; /* no edge beyond the last node */
    }
    const uint64_t c =
        (uint64_t)m[0] + (uint64_t)ps->n[0] * ((uint64_t)m[1] + (uint64_t)ps->n[1] * m[2]);
    J[(uint64_t)a * ps->nn + c] += (float)v;
}

/* Linear (cloud-in-cell) weight of a particle at x for node `node`. */
static double shape1(double x, double node) {
    const double w = 1.0 - fabs(x - node);
    return w > 0.0 ? w : 0.0;
}

/* Esirkepov charge-conserving current of a particle of charge qw moving from xo to xn
 * (grid units, less than one cell per axis): J on the edges so that
 * (rho^{n+1} - rho^n) / dt + div J = 0 holds node by node. */
static void deposit(const HemPicSetup *ps, float *J, const double xo[3], const double xn[3],
                    double qw) {
    long base[3];
    double s0[3][4], ds[3][4];
    for (int a = 0; a < 3; ++a) {
        base[a] = (long)floor(xo[a] < xn[a] ? xo[a] : xn[a]);
        for (int i = 0; i < 4; ++i) {
            const double node = (double)(base[a] + i);
            s0[a][i] = shape1(xo[a], node);
            ds[a][i] = shape1(xn[a], node) - s0[a][i];
        }
    }
    const double f[3] = {-qw / (ps->d[1] * ps->d[2] * ps->dt), -qw / (ps->d[0] * ps->d[2] * ps->dt),
                         -qw / (ps->d[0] * ps->d[1] * ps->dt)};
    for (int a = 0; a < 3; ++a) {
        const int b = (a + 1) % 3, c = (a + 2) % 3;
        for (int jb = 0; jb < 4; ++jb) {
            for (int jc = 0; jc < 4; ++jc) {
                const double t0 = s0[b][jb] * s0[c][jc], tb = ds[b][jb] * s0[c][jc];
                const double tc = s0[b][jb] * ds[c][jc], tbc = ds[b][jb] * ds[c][jc];
                const double cross = t0 + 0.5 * tb + 0.5 * tc + tbc / 3.0;
                if (cross == 0.0) {
                    continue;
                }
                double acc = 0.0;
                for (int ia = 0; ia < 3; ++ia) {
                    acc += ds[a][ia] * cross;
                    if (acc != 0.0) {
                        long q[3];
                        q[a] = base[a] + ia;
                        q[b] = base[b] + jb;
                        q[c] = base[c] + jc;
                        add_edge(ps, J, a, q, f[a] * acc);
                    }
                }
            }
        }
    }
}

/* Where a particle at grid position x ends: -1 free, -2 outside the domain, else the index of
 * the metal object (into pec_shape) it is in. */
static int absorbed(const HemPicSetup *ps, const double x[3]) {
    for (int a = 0; a < 3; ++a) {
        if (!ps->periodic[a] && (x[a] < ps->lo[a] || x[a] > ps->hi[a])) {
            return -2;
        }
    }
    if (ps->npec == 0) {
        return -1;
    }
    long i0[3];
    for (int a = 0; a < 3; ++a) {
        i0[a] = (long)floor(x[a]);
    }
    int corner[8], ncorner = 0, all = 1;
    for (int c = 0; c < 8; ++c) {
        long q[3];
        for (int a = 0; a < 3; ++a) {
            q[a] = clamp_node(ps, a, i0[a] + ((c >> a) & 1));
        }
        const int m =
            ps->pec[q[0] + (uint64_t)ps->n[0] * ((uint64_t)q[1] + (uint64_t)ps->n[1] * q[2])];
        if (m == 0) {
            all = 0;
            continue;
        }
        int seen = 0;
        for (int t = 0; t < ncorner; ++t) {
            seen |= corner[t] == m - 1;
        }
        if (!seen) {
            corner[ncorner++] = m - 1;
        }
    }
    if (ncorner == 0) {
        return -1;
    }
    if (all) {
        return corner[0]; /* a cell inside metal */
    }
    /* a cell cut by a metal surface: test the shapes themselves */
    double p[3];
    for (int a = 0; a < 3; ++a) {
        p[a] = ps->origin[a] + x[a] * ps->d[a];
    }
    for (int t = 0; t < ncorner; ++t) {
        if (hem_shape_contains(&ps->pec_shape[corner[t]], p)) {
            return corner[t];
        }
    }
    return -1;
}

/* ------------------------------------------------------------------ the particle store */

static int grow(HemPic *p) {
    if (p->cap >= p->ps->max) {
        return -1;
    }
    long cap = p->cap ? p->cap * 2 : 1024;
    if (cap > p->ps->max) {
        cap = p->ps->max;
    }
    double *x = (double *)realloc(p->x, (size_t)cap * 3 * sizeof(double));
    if (x) {
        p->x = x;
    }
    double *u = (double *)realloc(p->u, (size_t)cap * 3 * sizeof(double));
    if (u) {
        p->u = u;
    }
    float *h = (float *)realloc(p->hold, (size_t)cap * 3 * sizeof(float));
    if (h) {
        p->hold = h;
    }
    uint8_t *sp = (uint8_t *)realloc(p->sp, (size_t)cap);
    if (sp) {
        p->sp = sp;
    }
    uint32_t *id = (uint32_t *)realloc(p->id, (size_t)cap * sizeof(uint32_t));
    if (id) {
        p->id = id;
    }
    if (!x || !u || !h || !sp || !id) {
        return -1; /* arrays that grew are kept; the capacity stays */
    }
    p->cap = cap;
    return 0;
}

/* Append a particle at grid position g; 0 when added. */
static int push_back(HemPic *p, int species, const double g[3], const double u[3], uint32_t id) {
    if (p->n == p->cap && grow(p) != 0) {
        p->dropped++;
        return -1;
    }
    const long i = p->n++;
    for (int a = 0; a < 3; ++a) {
        p->x[3 * i + a] = g[a];
        p->u[3 * i + a] = u[a];
        p->hold[3 * i + a] = 0.0f;
    }
    p->sp[i] = (uint8_t)species;
    p->id[i] = id;
    p->injected++;
    return 0;
}

/* A new particle: the next id of the counter (fdtd/pic_id.h), taken even when the store is
 * full, so the CPU and the GPU count alike. */
static int take_id(HemPic *p, uint32_t *id) {
    if (p->next_id >= HEM_PIC_ID_LIMIT) {
        p->ids_exhausted = 1; /* the solver stops the run (no id is ever reused) */
        return -1;
    }
    *id = (uint32_t)p->next_id++;
    return 0;
}

static int push_new(HemPic *p, int species, const double g[3], const double u[3]) {
    uint32_t id;
    if (take_id(p, &id) != 0) {
        p->dropped++;
        return -1;
    }
    return push_back(p, species, g, u, id);
}

static void remove_at(HemPic *p, long i) {
    const long last = --p->n;
    if (i != last) {
        memcpy(&p->x[3 * i], &p->x[3 * last], 3 * sizeof(double));
        memcpy(&p->u[3 * i], &p->u[3 * last], 3 * sizeof(double));
        memcpy(&p->hold[3 * i], &p->hold[3 * last], 3 * sizeof(float));
        p->sp[i] = p->sp[last];
        p->id[i] = p->id[last];
    }
}

/* Physical position -> grid units, wrapped on periodic axes. */
static void to_grid(const HemPicSetup *ps, const double pos[3], double g[3]) {
    for (int a = 0; a < 3; ++a) {
        g[a] = (pos[a] - ps->origin[a]) / ps->d[a];
        if (ps->periodic[a]) {
            const double m = (double)(ps->n[a] - 1u);
            g[a] -= m * floor(g[a] / m);
        }
    }
}

int hem_pic_add(HemPic *p, int species, const double pos[3], const double u[3]) {
    const HemPicSetup *ps = p->ps;
    if (species < 0 || species >= ps->nspecies) {
        return -1;
    }
    for (int a = 0; a < 3; ++a) {
        /* a NaN position passes every bounds test and would spread NaN through J */
        if (!isfinite(pos[a]) || !isfinite(u[a])) {
            return -1;
        }
    }
    double g[3];
    to_grid(ps, pos, g);
    if (absorbed(ps, g) != -1) {
        return -1;
    }
    return push_new(p, species, g, u);
}

/* gamma v -> u for a velocity below c. */
static void velocity_to_u(const double v[3], double u[3]) {
    const double b2 = (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) / (HEM_C0 * HEM_C0);
    const double g = 1.0 / sqrt(1.0 - b2);
    for (int a = 0; a < 3; ++a) {
        u[a] = g * v[a];
    }
}

static void load_plasma(HemPic *p, const HemParticleSource *src) {
    const HemPicSetup *ps = p->ps;
    double lo[3], hi[3], vol = 1.0;
    for (int a = 0; a < 3; ++a) {
        lo[a] = src->box_min[a] > ps->dom_min[a] ? src->box_min[a] : ps->dom_min[a];
        hi[a] = src->box_max[a] < ps->dom_max[a] ? src->box_max[a] : ps->dom_max[a];
        if (!(hi[a] > lo[a])) {
            return;
        }
        vol *= hi[a] - lo[a];
    }
    const int s = src->species;
    const double want = src->density * vol / ps->w[s];
    const double room = (double)(ps->max - p->n);
    long count = (long)(want < room ? floor(want + 0.5) : room);
    if (want > room) {
        p->dropped += (long)(want - room < 1e15 ? want - room : 1e15);
    }
    const double vth = sqrt(src->temperature_ev * HEM_QE / ps->m[s]);
    for (long k = 0; k < count; ++k) {
        double pos[3], v[3], u[3], g[3];
        for (int a = 0; a < 3; ++a) {
            pos[a] = lo[a] + (hi[a] - lo[a]) * rng_unit(&p->rng);
        }
        for (int tries = 0; tries < 16; ++tries) {
            double v2 = 0.0;
            for (int a = 0; a < 3; ++a) {
                v[a] = src->drift[a] + vth * rng_gauss(&p->rng);
                v2 += v[a] * v[a];
            }
            if (v2 < 0.99 * HEM_C0 * HEM_C0) {
                break;
            }
            v[0] = src->drift[0];
            v[1] = src->drift[1];
            v[2] = src->drift[2];
        }
        velocity_to_u(v, u);
        to_grid(ps, pos, g);
        if (absorbed(ps, g) == -1) {
            push_new(p, s, g, u);
        }
    }
}

static void inject_beams(HemPic *p, uint32_t step) {
    const HemPicSetup *ps = p->ps;
    const double t = ((double)step + 0.5) * ps->dt;
    for (int k = 0; k < ps->nsrc; ++k) {
        const HemParticleSource *src = &ps->src[k];
        if (src->type != HEM_PSRC_BEAM) {
            continue;
        }
        const double shape = src->has_waveform ? hem_waveform_eval(&src->wave, t) : 1.0;
        const double I = src->current * shape;
        if (!(I > 0.0)) {
            continue;
        }
        const int s = src->species;
        double want = I * ps->dt / (fabs(ps->q[s]) * ps->w[s]) + p->carry[k];
        if (want > (double)ps->max) {
            p->dropped += (long)(want - (double)ps->max);
            want = (double)ps->max;
        }
        const long count = (long)floor(want);
        p->carry[k] = want - (double)count;
        const double gam = 1.0 + src->energy_ev * HEM_QE / (ps->m[s] * HEM_C0 * HEM_C0);
        const double umag = HEM_C0 * sqrt(gam * gam - 1.0);
        const double vmag = umag / gam;
        const int a = src->axis, b = (a + 1) % 3, c = (a + 2) % 3;
        for (long i = 0; i < count; ++i) {
            const double r = src->radius * sqrt(rng_unit(&p->rng));
            const double th = 2.0 * PIC_PI * rng_unit(&p->rng);
            double pos[3], u[3] = {0.0, 0.0, 0.0}, g[3];
            pos[a] = src->center[a] + src->direction * vmag * ps->dt * rng_unit(&p->rng);
            pos[b] = src->center[b] + r * cos(th);
            pos[c] = src->center[c] + r * sin(th);
            u[a] = src->direction * umag;
            to_grid(ps, pos, g);
            if (absorbed(ps, g) == -1) {
                push_new(p, s, g, u);
            }
        }
    }
}

int hem_pic_init(HemPic *p, const HemPicSetup *ps) {
    memset(p, 0, sizeof *p);
    p->ps = ps;
    p->rng = rng_seed(ps->seed);
    p->carry = (double *)calloc((size_t)(ps->nsrc > 0 ? ps->nsrc : 1), sizeof(double));
    p->ecarry = (double *)calloc((size_t)(ps->emit_cells > 0 ? ps->emit_cells : 1), sizeof(double));
    p->collected = (double *)calloc((size_t)(ps->nshapes > 0 ? ps->nshapes : 1), sizeof(double));
    p->wall_heat = (double *)calloc((size_t)(ps->nn > 0 ? ps->nn : 1), sizeof(double));
    if (!p->carry || !p->ecarry || !p->collected || !p->wall_heat || grow(p) != 0 ||
        (ps->see && hem_pic_see_tally_init(&p->see, ps) != 0)) {
        hem_pic_free(p);
        return -1;
    }
    for (int k = 0; k < ps->nsrc; ++k) {
        if (ps->src[k].type == HEM_PSRC_PLASMA) {
            load_plasma(p, &ps->src[k]);
        }
    }
    p->injected = 0; /* the loaded plasma is the starting state, not an injection */
    p->force_threads = hem_threads_forced();
    for (int k = 0; k < ps->npec; ++k) {
        p->exact_serial |= ps->pec_shape[k].type == HEM_SHAPE_MESH;
    }
    return 0;
}

void hem_pic_free(HemPic *p) {
    free(p->x);
    free(p->u);
    free(p->sp);
    free(p->id);
    free(p->hold);
    free(p->carry);
    free(p->ecarry);
    free(p->collected);
    free(p->wall_heat);
    free(p->xn);
    free(p->hit);
    for (int t = 0; t < p->njt; ++t) {
        free(p->jt[t]);
    }
    free(p->jt);
    for (int t = 0; t < p->ncpart; ++t) {
        free(p->cpart[t].pairs);
    }
    free(p->cpart);
    hem_pic_see_tally_free(&p->see);
    free(p->see_pend);
    memset(p, 0, sizeof *p);
}

/* ------------------------------------------------------------------ run state */

static size_t at_least1(uint64_t n) {
    return n > 0 ? (size_t)n : 1u;
}

int hem_pic_state_get(const HemPic *p, HemState *st, const char *prefix) {
    const HemPicSetup *ps = p->ps;
    const uint64_t counts[5] = {(uint64_t)p->n, (uint64_t)p->injected, (uint64_t)p->removed,
                                (uint64_t)p->dropped, p->rng};
    const size_t n = (size_t)p->n;
    hem_state_put_u64(st, prefix, "counts", counts, 5);
    hem_state_put_f64(st, prefix, "x", p->x, 3 * n);
    hem_state_put_f64(st, prefix, "u", p->u, 3 * n);
    hem_state_put(st, prefix, "species", 0, p->sp, n);
    hem_state_put(st, prefix, "ids", 0, p->id, 4 * n);
    hem_state_put_u64(st, prefix, "next_id", &p->next_id, 1);
    hem_state_put_f32(st, prefix, "hold", p->hold, 3 * n);
    hem_state_put_f64(st, prefix, "carry", p->carry, at_least1((uint64_t)ps->nsrc));
    hem_state_put_f64(st, prefix, "emit_carry", p->ecarry, at_least1(ps->emit_cells));
    hem_state_put_f64(st, prefix, "collected", p->collected, at_least1((uint64_t)ps->nshapes));
    hem_state_put_f64(st, prefix, "escaped", &p->escaped, 1);
    hem_state_put_f64(st, prefix, "wall_heat", p->wall_heat, at_least1(ps->nn));
    if (ps->mcc) {
        hem_state_put_f64(st, prefix, "collisions", (const double *)&p->coll,
                          sizeof p->coll / sizeof(double));
    }
    if (ps->see) {
        const size_t k = (size_t)ps->see->nsurf * (size_t)ps->see->nspecies;
        hem_state_put_f64(st, prefix, "see_imp", p->see.imp, k);
        hem_state_put_f64(st, prefix, "see_emi", p->see.emi, k);
        hem_state_put_f64(st, prefix, "see_extra", &p->see.extra, 1);
    }
    return st->oom ? -1 : 0;
}

int hem_pic_state_set(HemPic *p, const HemState *st, const char *prefix, char *err, size_t en) {
    const HemPicSetup *ps = p->ps;
    uint64_t counts[5];
    if (hem_state_get_u64(st, prefix, "counts", counts, 5, err, en) != 0) {
        return -1;
    }
    if (counts[0] > (uint64_t)ps->max || counts[1] > (uint64_t)LONG_MAX ||
        counts[2] > (uint64_t)LONG_MAX || counts[3] > (uint64_t)LONG_MAX) {
        snprintf(err, en, "the saved run has more particles than this scene's store holds");
        return -1;
    }
    const size_t n = (size_t)counts[0];
    /* every part checked before anything changes */
    if (hem_state_check(st, prefix, "x", 0, 24 * n, err, en) != 0 ||
        hem_state_check(st, prefix, "u", 0, 24 * n, err, en) != 0 ||
        hem_state_check(st, prefix, "species", 0, n, err, en) != 0 ||
        hem_state_check(st, prefix, "hold", 1, 12 * n, err, en) != 0 ||
        hem_state_check(st, prefix, "carry", 0, 8 * at_least1((uint64_t)ps->nsrc), err, en) != 0 ||
        hem_state_check(st, prefix, "emit_carry", 0, 8 * at_least1(ps->emit_cells), err, en) != 0 ||
        hem_state_check(st, prefix, "collected", 0, 8 * at_least1((uint64_t)ps->nshapes), err,
                        en) != 0 ||
        hem_state_check(st, prefix, "escaped", 0, 8, err, en) != 0 ||
        hem_state_check(st, prefix, "wall_heat", 0, 8 * at_least1(ps->nn), err, en) != 0) {
        return -1;
    }
    /* ids: absent in a run saved before particles had ids (each gets its index then) */
    const int has_ids = hem_state_find(st, prefix, "ids") != NULL;
    if (has_ids && (hem_state_check(st, prefix, "ids", 0, 4 * n, err, en) != 0 ||
                    hem_state_check(st, prefix, "next_id", 0, 8, err, en) != 0)) {
        return -1;
    }
    /* collision totals: absent in a run saved without collisions (they start at zero) */
    const int has_coll = hem_state_find(st, prefix, "collisions") != NULL;
    if (has_coll && hem_state_check(st, prefix, "collisions", 0, sizeof p->coll, err, en) != 0) {
        return -1;
    }
    /* emission tallies: absent in a run saved without emission (they start at zero) */
    const size_t nsee = ps->see ? (size_t)ps->see->nsurf * (size_t)ps->see->nspecies : 0;
    const int has_see = nsee && hem_state_find(st, prefix, "see_imp") != NULL;
    if (has_see && (hem_state_check(st, prefix, "see_imp", 0, 8 * nsee, err, en) != 0 ||
                    hem_state_check(st, prefix, "see_emi", 0, 8 * nsee, err, en) != 0 ||
                    hem_state_check(st, prefix, "see_extra", 0, 8, err, en) != 0)) {
        return -1;
    }
    double *x = (double *)malloc(24 * (n ? n : 1)), *u = (double *)malloc(24 * (n ? n : 1));
    if (!x || !u) {
        free(x);
        free(u);
        snprintf(err, en, "out of memory");
        return -1;
    }
    (void)hem_state_get_f64(st, prefix, "x", x, 3 * n, err, en);
    (void)hem_state_get_f64(st, prefix, "u", u, 3 * n, err, en);
    const unsigned char *sp = (const unsigned char *)hem_state_find(st, prefix, "species")->data;
    for (size_t i = 0; i < n; ++i) {
        /* a particle where none may be would index outside the grid: the same test as a
         * particle added (hem_pic_add) */
        int ok = sp[i] < (unsigned)ps->nspecies;
        for (int a = 0; a < 3 && ok; ++a) {
            ok = isfinite(x[3 * i + (size_t)a]) && isfinite(u[3 * i + (size_t)a]);
        }
        if (!ok || absorbed(ps, &x[3 * i]) != -1) {
            free(x);
            free(u);
            snprintf(err, en, "the saved run has a particle outside where particles may be");
            return -1;
        }
    }
    while (p->cap < (long)n) {
        if (grow(p) != 0) {
            free(x);
            free(u);
            snprintf(err, en, "out of memory for the saved particles");
            return -1;
        }
    }
    if (n > 0) { /* no particles: the arrays may not exist yet */
        memcpy(p->x, x, 24 * n);
        memcpy(p->u, u, 24 * n);
        memcpy(p->sp, sp, n);
        if (has_ids) {
            memcpy(p->id, hem_state_find(st, prefix, "ids")->data, 4 * n);
        } else {
            for (size_t i = 0; i < n; ++i) {
                p->id[i] = (uint32_t)i;
            }
        }
    }
    free(x);
    free(u);
    (void)hem_state_get_f32(st, prefix, "hold", p->hold, 3 * n, err, en);
    (void)hem_state_get_f64(st, prefix, "carry", p->carry, at_least1((uint64_t)ps->nsrc), err, en);
    (void)hem_state_get_f64(st, prefix, "emit_carry", p->ecarry, at_least1(ps->emit_cells), err,
                            en);
    (void)hem_state_get_f64(st, prefix, "collected", p->collected, at_least1((uint64_t)ps->nshapes),
                            err, en);
    (void)hem_state_get_f64(st, prefix, "escaped", &p->escaped, 1, err, en);
    (void)hem_state_get_f64(st, prefix, "wall_heat", p->wall_heat, at_least1(ps->nn), err, en);
    memset(&p->coll, 0, sizeof p->coll);
    if (has_coll) {
        (void)hem_state_get_f64(st, prefix, "collisions", (double *)&p->coll,
                                sizeof p->coll / sizeof(double), err, en);
    }
    if (nsee) {
        memset(p->see.imp, 0, nsee * sizeof(double));
        memset(p->see.emi, 0, nsee * sizeof(double));
        p->see.extra = 0.0;
    }
    if (has_see) {
        (void)hem_state_get_f64(st, prefix, "see_imp", p->see.imp, nsee, err, en);
        (void)hem_state_get_f64(st, prefix, "see_emi", p->see.emi, nsee, err, en);
        (void)hem_state_get_f64(st, prefix, "see_extra", &p->see.extra, 1, err, en);
    }
    p->n = (long)n;
    p->injected = (long)counts[1];
    p->removed = (long)counts[2];
    p->dropped = (long)counts[3];
    p->rng = counts[4];
    p->next_id = n;
    if (has_ids) {
        (void)hem_state_get_u64(st, prefix, "next_id", &p->next_id, 1, err, en);
    }
    return 0;
}

void hem_pic_inject_beams(HemPic *p, uint32_t step) {
    inject_beams(p, step);
}

double hem_pic_emit_count(const HemPicSetup *ps, const HemPicEmitter *em, const float *E,
                          uint64_t cell, double *carry) {
    const int a = em->axis, b = (a + 1) % 3, c = (a + 2) % 3;
    const long ib = (long)em->lo[0] + (long)(cell % em->n[0]);
    const long ic = (long)em->lo[1] + (long)(cell / em->n[0]);
    long q[3];
    /* the edge between the cathode (one cell behind) and the plane: the emitted charge,
     * drawn across it, cancels exactly this field in the same step */
    q[a] = em->dir > 0 ? (long)em->plane - 1 : (long)em->plane;
    double en = 0.0;
    for (int k = 0; k < 4; ++k) {
        q[b] = map_node(ps, b, ib + (k & 1));
        q[c] = map_node(ps, c, ic + (k >> 1));
        en += 0.25 * E[(uint64_t)a * ps->nn + (uint64_t)q[0] +
                       (uint64_t)ps->n[0] * ((uint64_t)q[1] + (uint64_t)ps->n[1] * q[2])];
    }
    en += ps->static_e[a];
    if (!(ps->q[em->species] * en * em->dir > 0.0)) {
        return 0.0; /* the field holds the charge on the surface */
    }
    double want = em->per_field * fabs(en) + *carry;
    if (want > (double)HEM_PIC_EMIT_CELL_MAX) {
        want = (double)HEM_PIC_EMIT_CELL_MAX;
    }
    const double count = floor(want);
    *carry = want - count;
    return count;
}

uint64_t hem_pic_heat_node(const HemPicSetup *ps, const double x[3]) {
    uint64_t idx[3];
    for (int a = 0; a < 3; ++a) {
        const double r = floor(x[a] + 0.5), top = (double)(ps->n[a] - 1u);
        idx[a] = (uint64_t)(r < 0.0 ? 0.0 : (r > top ? top : r));
    }
    return idx[0] + (uint64_t)ps->n[0] * (idx[1] + (uint64_t)ps->n[1] * idx[2]);
}

int hem_pic_into_wall(const HemPicSetup *ps, const double x[3]) {
    for (int a = 0; a < 3; ++a) {
        if ((ps->wall_lo[a] && x[a] < ps->lo[a]) || (ps->wall_hi[a] && x[a] > ps->hi[a])) {
            return 1;
        }
    }
    return 0;
}

/* A particle went into metal at xn with momentum u: its kinetic energy becomes heat there. */
static void heat_hit(HemPic *p, int s, const double u[3], const double xn[3]) {
    const HemPicSetup *ps = p->ps;
    const double c2 = HEM_C0 * HEM_C0;
    const double b2 = (u[0] * u[0] + u[1] * u[1] + u[2] * u[2]) / c2;
    /* w m c^2 (gamma - 1), without cancellation at low speed */
    p->wall_heat[hem_pic_heat_node(ps, xn)] +=
        ps->w[s] * ps->m[s] * c2 * (b2 / (sqrt(1.0 + b2) + 1.0));
}

/* A particle that left through a PEC wall: carry its charge the rest of the way onto the wall
 * (at most half a cell), so the wall holds it as surface charge instead of the grid keeping
 * the field of a charge that vanished in front of the wall. */
static void to_wall(const HemPicSetup *ps, float *J, const double xn[3], double qw) {
    double xw[3];
    int moved = 0;
    for (int a = 0; a < 3; ++a) {
        xw[a] = xn[a];
        if (ps->wall_lo[a] && xn[a] < ps->lo[a]) {
            xw[a] = 0.0;
            moved = 1;
        } else if (ps->wall_hi[a] && xn[a] > ps->hi[a]) {
            xw[a] = (double)(ps->n[a] - 1u);
            moved = 1;
        }
    }
    if (moved) {
        deposit(ps, J, xn, xw, qw);
    }
}

/* Space-charge-limited emission: each cell of each emitter releases the charge that cancels
 * the normal field at the cathode surface. The charge comes from one cell behind the plane (the
 * cathode surface): its current is deposited as a one-cell move onto the plane, which leaves
 * the opposite charge on the cathode. */
static void emit(HemPic *p, const float *E, float *J) {
    const HemPicSetup *ps = p->ps;
    for (int e = 0; e < ps->nemit; ++e) {
        const HemPicEmitter *em = &ps->emit[e];
        const int a = em->axis, b = (a + 1) % 3, c = (a + 2) % 3;
        const uint64_t ncell = (uint64_t)em->n[0] * em->n[1];
        for (uint64_t cell = 0; cell < ncell; ++cell) {
            const long count =
                (long)hem_pic_emit_count(ps, em, E, cell, &p->ecarry[em->off + cell]);
            const double ib = (double)em->lo[0] + (double)(cell % em->n[0]);
            const double ic = (double)em->lo[1] + (double)(cell / em->n[0]);
            for (long k = 0; k < count; ++k) {
                double g[3], u[3] = {0.0, 0.0, 0.0};
                g[a] = (double)em->plane;
                g[b] = ib + rng_unit(&p->rng);
                g[c] = ic + rng_unit(&p->rng);
                for (int t = 0; t < 3; ++t) {
                    const double m = (double)(ps->n[t] - 1u);
                    if (ps->periodic[t] && g[t] >= m) {
                        g[t] -= m;
                    }
                }
                u[a] = em->dir * em->u0;
                /* ids in cell and release order, as the GPU (pic_emit_scan), also for a
                 * particle that lands in metal */
                uint32_t id;
                if (take_id(p, &id) != 0) {
                    p->dropped++;
                    continue;
                }
                if (absorbed(ps, g) == -1 && push_back(p, em->species, g, u, id) == 0) {
                    double gb[3] = {g[0], g[1], g[2]};
                    gb[a] -= em->dir;
                    deposit(ps, J, gb, g, ps->q[em->species] * ps->w[em->species]);
                }
            }
        }
    }
}

/* particles.hold_voltage: the ideal source between the end walls carries the mean particle
 * current along the held axis back, so the line integral of E across the gap (the voltage)
 * does not change; the particle current minus its mean is what the fields see. */
static void hold_voltage(const HemPicSetup *ps, float *J) {
    const int a = ps->hold_axis;
    if (a < 0) {
        return;
    }
    const uint32_t lim[3] = {a == 0 ? ps->n[0] - 1u : ps->n[0] - ps->periodic[0],
                             a == 1 ? ps->n[1] - 1u : ps->n[1] - ps->periodic[1],
                             a == 2 ? ps->n[2] - 1u : ps->n[2] - ps->periodic[2]};
    float *Ja = J + (uint64_t)a * ps->nn;
    double sum = 0.0;
    for (uint32_t k = 0; k < lim[2]; ++k) {
        for (uint32_t j = 0; j < lim[1]; ++j) {
            for (uint32_t i = 0; i < lim[0]; ++i) {
                sum += Ja[i + (uint64_t)ps->n[0] * (j + (uint64_t)ps->n[1] * k)];
            }
        }
    }
    const float mean = (float)(sum / ps->hold_count);
    for (uint32_t k = 0; k < lim[2]; ++k) {
        for (uint32_t j = 0; j < lim[1]; ++j) {
            for (uint32_t i = 0; i < lim[0]; ++i) {
                Ja[i + (uint64_t)ps->n[0] * (j + (uint64_t)ps->n[1] * k)] -= mean;
            }
        }
    }
}

/* ------------------------------------------------------------------ the step */

/* The pool to use for this many particles (NULL: serial). */
static struct HemPool *pool_for(const HemPic *p) {
    return p->pool && (p->force_threads || p->n >= PIC_THREAD_MIN) ? p->pool : NULL;
}

/* Particles [lo, hi) of part `part` of `parts`. */
static void part_range(long n, int part, int parts, long *lo, long *hi) {
    *lo = (long)((int64_t)n * part / parts);
    *hi = (long)((int64_t)n * (part + 1) / parts);
}

typedef struct GatherWork {
    HemPic *p;
    const float *H;
} GatherWork;

static void gather_part(void *arg, int part, int parts) {
    const GatherWork *w = (const GatherWork *)arg;
    HemPic *p = w->p;
    const HemPicSetup *ps = p->ps;
    long lo, hi;
    part_range(p->n, part, parts, &lo, &hi);
    for (long i = lo; i < hi; ++i) {
        for (int a = 0; a < 3; ++a) {
            p->hold[3 * i + a] =
                (float)interp(ps, w->H + (uint64_t)a * ps->nn, &p->x[3 * i], k_sh_h[a]);
        }
    }
}

void hem_pic_gather_h(HemPic *p, const float *H) {
    GatherWork w = {p, H};
    hem_pool_run(pool_for(p), gather_part, &w);
}

/* Relativistic Boris push of u = gamma v over dt with E (V/m) and B (T). */
static void boris(double u[3], const double e[3], const double b[3], double qm, double dt) {
    const double h = 0.5 * qm * dt;
    double um[3], t[3], up[3];
    for (int a = 0; a < 3; ++a) {
        um[a] = u[a] + h * e[a];
    }
    const double g =
        sqrt(1.0 + (um[0] * um[0] + um[1] * um[1] + um[2] * um[2]) / (HEM_C0 * HEM_C0));
    for (int a = 0; a < 3; ++a) {
        t[a] = h * b[a] / g;
    }
    const double t2 = t[0] * t[0] + t[1] * t[1] + t[2] * t[2];
    up[0] = um[0] + um[1] * t[2] - um[2] * t[1];
    up[1] = um[1] + um[2] * t[0] - um[0] * t[2];
    up[2] = um[2] + um[0] * t[1] - um[1] * t[0];
    const double f = 2.0 / (1.0 + t2);
    double pl[3];
    pl[0] = um[0] + f * (up[1] * t[2] - up[2] * t[1]);
    pl[1] = um[1] + f * (up[2] * t[0] - up[0] * t[2]);
    pl[2] = um[2] + f * (up[0] * t[1] - up[1] * t[0]);
    for (int a = 0; a < 3; ++a) {
        u[a] = pl[a] + h * e[a];
    }
}

/* Boris push of particle i from E^n and B^n: new momentum in u, new position (unwrapped) in xn. */
static void push_one(const HemPic *p, const float *E, const float *H, long i, double xn[3]) {
    const HemPicSetup *ps = p->ps;
    const double *x = &p->x[3 * i];
    double *u = &p->u[3 * i];
    const int s = p->sp[i];
    double e[3], b[3];
    for (int a = 0; a < 3; ++a) {
        e[a] = interp(ps, E + (uint64_t)a * ps->nn, x, k_sh_e[a]) + ps->static_e[a];
        const double hn = interp(ps, H + (uint64_t)a * ps->nn, x, k_sh_h[a]);
        b[a] = HEM_MU0 * 0.5 * ((double)p->hold[3 * i + a] + hn) + ps->static_b[a];
    }
    boris(u, e, b, ps->q[s] / ps->m[s], ps->dt);
    const double g = sqrt(1.0 + (u[0] * u[0] + u[1] * u[1] + u[2] * u[2]) / (HEM_C0 * HEM_C0));
    for (int a = 0; a < 3; ++a) {
        xn[a] = x[a] + u[a] / g * ps->dt / ps->d[a];
    }
}

/* ---- the threaded step: push (and deposit) in parallel, then remove and compact serially */

typedef struct PushWork {
    HemPic *p;
    const float *E, *H;
    float *J;
    int par_dep; /* deposit in phase A into J (part 0) or the private buffers */
} PushWork;

static void push_part(void *arg, int part, int parts) {
    const PushWork *w = (const PushWork *)arg;
    HemPic *p = w->p;
    const HemPicSetup *ps = p->ps;
    float *Jt = NULL;
    if (w->par_dep) {
        Jt = part == 0 ? w->J : p->jt[part - 1];
        if (part > 0) {
            memset(Jt, 0, (size_t)(3u * ps->nn) * sizeof(float));
        }
    }
    long lo, hi;
    part_range(p->n, part, parts, &lo, &hi);
    for (long i = lo; i < hi; ++i) {
        double *xn = &p->xn[3 * i];
        push_one(p, w->E, w->H, i, xn);
        if (Jt) {
            const int s = p->sp[i];
            deposit(ps, Jt, &p->x[3 * i], xn, ps->q[s] * ps->w[s]);
        }
        p->hit[i] = p->exact_serial ? PIC_HIT_LATER : absorbed(ps, xn);
    }
}

typedef struct ReduceWork {
    HemPic *p;
    float *J;
    int nbuf;
} ReduceWork;

/* J += the private buffers, element by element in a fixed order. */
static void reduce_part(void *arg, int part, int parts) {
    const ReduceWork *w = (const ReduceWork *)arg;
    const uint64_t total = 3u * w->p->ps->nn;
    const uint64_t lo = total * (uint64_t)part / (uint64_t)parts;
    const uint64_t hi = total * (uint64_t)(part + 1) / (uint64_t)parts;
    for (int t = 0; t < w->nbuf; ++t) {
        const float *src = w->p->jt[t];
        for (uint64_t c = lo; c < hi; ++c) {
            w->J[c] += src[c];
        }
    }
}

/* The private current buffers for `threads` threads; 0 when they exist. */
static int ensure_jt(HemPic *p, int threads) {
    if (p->njt >= threads - 1) {
        return 0;
    }
    const uint64_t bytes = (uint64_t)(threads - 1) * 3u * p->ps->nn * sizeof(float);
    if (p->jt_failed || bytes > PIC_JT_MAX_BYTES) {
        p->jt_failed = 1;
        return -1;
    }
    float **jt = (float **)realloc(p->jt, (size_t)(threads - 1) * sizeof *jt);
    if (!jt) {
        p->jt_failed = 1;
        return -1;
    }
    p->jt = jt;
    while (p->njt < threads - 1) {
        float *b = (float *)malloc((size_t)(3u * p->ps->nn) * sizeof(float));
        if (!b) {
            p->jt_failed = 1;
            return -1;
        }
        p->jt[p->njt++] = b;
    }
    return 0;
}

/* Room for the per-particle scratch (xn, hit). 0 on success. */
static int ensure_scratch(HemPic *p) {
    if (p->scratch_cap >= p->n) {
        return 0;
    }
    const long cap = p->cap > p->n ? p->cap : p->n;
    double *xn = (double *)realloc(p->xn, (size_t)cap * 3 * sizeof(double));
    if (xn) {
        p->xn = xn;
    }
    int *hit = (int *)realloc(p->hit, (size_t)cap * sizeof(int));
    if (hit) {
        p->hit = hit;
    }
    if (!xn || !hit) {
        return -1;
    }
    p->scratch_cap = cap;
    return 0;
}

/* Phase A in parallel, phase B (deposit if not done, removal, compaction) in order. Returns
 * -1 when the scratch arrays cannot be had (the caller then steps the serial way). */
static int advance_threaded(HemPic *p, const float *E, const float *H, float *J, uint32_t step) {
    const HemPicSetup *ps = p->ps;
    struct HemPool *pool = pool_for(p);
    if (ensure_scratch(p) != 0) {
        return -1;
    }
    const int threads = hem_pool_size(pool);
    /* the private buffers pay off when the particles' deposit outweighs clearing and adding
     * the buffers (about 3 nn work per thread) */
    const int par_dep =
        threads > 1 && (double)p->n * 64.0 >= 3.0 * (double)ps->nn && ensure_jt(p, threads) == 0;
    PushWork pw = {p, E, H, J, par_dep};
    hem_pool_run(pool, push_part, &pw);
    if (par_dep) {
        ReduceWork rw = {p, J, threads - 1};
        hem_pool_run(pool, reduce_part, &rw);
    }
    long kept = 0;
    for (long i = 0; i < p->n; ++i) {
        double *xn = &p->xn[3 * i];
        const int s = p->sp[i];
        const double qw = ps->q[s] * ps->w[s];
        if (!par_dep) {
            deposit(ps, J, &p->x[3 * i], xn, qw);
        }
        int hit = p->hit[i];
        if (hit == PIC_HIT_LATER) {
            hit = absorbed(ps, xn);
        }
        if (hit != -1) {
            if (hit == -2) {
                to_wall(ps, J, xn, qw);
            }
            if (hit >= 0 || hem_pic_into_wall(ps, xn)) {
                heat_hit(p, s, &p->u[3 * i], xn);
            }
            if (ps->see) {
                hem_pic_see_impact(p, s, p->id[i], &p->x[3 * i], xn, &p->u[3 * i], hit, step);
            }
            if (hit >= 0) {
                p->collected[ps->pec_index[hit]] += qw;
            } else {
                p->escaped += qw;
            }
            p->removed++;
            continue;
        }
        for (int a = 0; a < 3; ++a) {
            if (ps->periodic[a]) {
                const double m = (double)(ps->n[a] - 1u);
                xn[a] -= m * floor(xn[a] / m);
            }
            p->x[3 * kept + a] = xn[a];
        }
        if (kept != i) {
            memcpy(&p->u[3 * kept], &p->u[3 * i], 3 * sizeof(double));
            memcpy(&p->hold[3 * kept], &p->hold[3 * i], 3 * sizeof(float));
            p->sp[kept] = p->sp[i];
            p->id[kept] = p->id[i];
        }
        ++kept;
    }
    p->n = kept;
    return 0;
}

/* ---- collisions with the gas (pic/mcc_setup.h): the test of each particle in parallel, the
 * pairs ionisation makes added afterwards in particle order, so the store's order and the
 * random numbers (keyed by index and step) do not depend on the thread count */

static int pair_cmp(const void *a, const void *b) {
    const uint32_t x = ((const HemPicPair *)a)->parent_id, y = ((const HemPicPair *)b)->parent_id;
    return x < y ? -1 : x > y;
}

typedef struct CollideWork {
    HemPic *p;
    uint32_t step;
} CollideWork;

static double kinetic(double m, const double v[3]) {
    return 0.5 * m * (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

static void collide_part(void *arg, int part, int parts) {
    const CollideWork *w = (const CollideWork *)arg;
    HemPic *p = w->p;
    const HemPicSetup *ps = p->ps;
    const MccSetup *m = ps->mcc;
    HemPicCollPart *out = &p->cpart[part];
    long lo, hi;
    part_range(p->n, part, parts, &lo, &hi);
    for (long i = lo; i < hi; ++i) {
        const int s = p->sp[i];
        const MccSpecies *ms = m->sp[s];
        if (!ms) {
            continue;
        }
        float r[12];
        const uint32_t pid = p->id[i];
        mcc_randoms(m->seed, pid, w->step, 0u, r);
        if (!((double)r[0] < m->prob[s])) {
            continue;
        }
        mcc_randoms(m->seed, pid, w->step, 1u, r + 4);
        mcc_randoms(m->seed, pid, w->step, 2u, r + 8);
        double *u = &p->u[3 * i];
        const double g = sqrt(1.0 + (u[0] * u[0] + u[1] * u[1] + u[2] * u[2]) / (HEM_C0 * HEM_C0));
        const double v[3] = {u[0] / g, u[1] / g, u[2] / g};
        MccResult res;
        mcc_collide(ms, &m->gas, ps->dt, v, r, &res);
        if (res.process < 0) {
            continue;
        }
        velocity_to_u(res.v, u);
        const MccKind kind = ms->proc[res.process].kind;
        out->sum.count[s][res.process] += 1.0;
        const double wt = m->weight[s];
        if (kind == MCC_EXCITATION || kind == MCC_IONISATION) {
            out->sum.inelastic[s] += wt * res.lost;
        } else {
            out->sum.heat[s] += wt * res.lost;
        }
        if (res.made_pair) {
            /* the ion was a gas atom: the gas gives up its kinetic energy */
            out->sum.heat[s] -= wt * kinetic(m->gas.mass, res.v_ion);
            if (out->n == out->cap) {
                const long cap = out->cap ? 2 * out->cap : 256;
                HemPicPair *np = (HemPicPair *)realloc(out->pairs, (size_t)cap * sizeof *np);
                if (!np) {
                    continue; /* out of memory: the pair is not made (the test still counts) */
                }
                out->pairs = np;
                out->cap = cap;
            }
            HemPicPair *pr = &out->pairs[out->n++];
            pr->parent = i;
            memcpy(pr->v_new, res.v_new, sizeof pr->v_new);
            memcpy(pr->v_ion, res.v_ion, sizeof pr->v_ion);
        }
    }
}

void hem_pic_collide(HemPic *p, uint32_t step) {
    const HemPicSetup *ps = p->ps;
    const MccSetup *m = ps->mcc;
    if (!m || p->n == 0) {
        return;
    }
    struct HemPool *pool = pool_for(p);
    const int parts = hem_pool_size(pool);
    if (p->ncpart < parts) {
        HemPicCollPart *np = (HemPicCollPart *)realloc(p->cpart, (size_t)parts * sizeof *np);
        if (!np) {
            return; /* out of memory: no collisions this step */
        }
        memset(np + p->ncpart, 0, (size_t)(parts - p->ncpart) * sizeof *np);
        p->cpart = np;
        p->ncpart = parts;
    }
    for (int t = 0; t < parts; ++t) {
        p->cpart[t].n = 0;
        memset(&p->cpart[t].sum, 0, sizeof p->cpart[t].sum);
    }
    CollideWork w = {p, step};
    hem_pool_run(pool, collide_part, &w);
    /* totals in part order; the pairs in the order of their parents' ids (fdtd/pic_id.h), the
     * GPU's order, so both devices give the new particles the same ids */
    long npairs = 0;
    for (int t = 0; t < parts; ++t) {
        const HemPicCollPart *cp = &p->cpart[t];
        for (int s = 0; s < ps->nspecies; ++s) {
            for (int k = 0; k < MCC_MAX_PROCESSES; ++k) {
                p->coll.count[s][k] += cp->sum.count[s][k];
            }
            p->coll.heat[s] += cp->sum.heat[s];
            p->coll.inelastic[s] += cp->sum.inelastic[s];
        }
        npairs += cp->n;
    }
    if (npairs == 0) {
        return;
    }
    /* gather into part 0's list (it has room for its own; grow it for the rest) */
    HemPicCollPart *all = &p->cpart[0];
    if (all->cap < npairs) {
        HemPicPair *np = (HemPicPair *)realloc(all->pairs, (size_t)npairs * sizeof *np);
        if (!np) {
            return; /* out of memory: no pairs this step */
        }
        all->pairs = np;
        all->cap = npairs;
    }
    for (int t = 1; t < parts; ++t) {
        if (p->cpart[t].n == 0) {
            continue; /* a part with no pairs may have no buffer */
        }
        memcpy(&all->pairs[all->n], p->cpart[t].pairs, (size_t)p->cpart[t].n * sizeof *all->pairs);
        all->n += p->cpart[t].n;
    }
    for (long k = 0; k < all->n; ++k) {
        all->pairs[k].parent_id = p->id[all->pairs[k].parent];
    }
    qsort(all->pairs, (size_t)all->n, sizeof *all->pairs, pair_cmp);
    for (long k = 0; k < all->n; ++k) {
        const HemPicPair *pr = &all->pairs[k];
        const int s = p->sp[pr->parent];
        double x[3], un[3], ui[3];
        memcpy(x, &p->x[3 * pr->parent], sizeof x); /* push_back may move the arrays */
        velocity_to_u(pr->v_new, un);
        velocity_to_u(pr->v_ion, ui);
        (void)push_new(p, s, x, un);
        (void)push_new(p, m->ion_of[s], x, ui);
    }
}

void hem_pic_advance(HemPic *p, const float *E, const float *H, float *J, uint32_t step) {
    const HemPicSetup *ps = p->ps;
    memset(J, 0, (size_t)(3u * ps->nn) * sizeof(float));
    if (advance_threaded(p, E, H, J, step) == 0) {
        hem_pic_see_flush(p, J);
        hem_pic_collide(p, step);
        inject_beams(p, step);
        emit(p, E, J);
        hold_voltage(ps, J);
        return;
    }
    /* out of memory for the scratch: one particle at a time, in place */
    long i = 0;
    while (i < p->n) {
        double *x = &p->x[3 * i], *u = &p->u[3 * i];
        const int s = p->sp[i];
        double e[3], b[3];
        for (int a = 0; a < 3; ++a) {
            e[a] = interp(ps, E + (uint64_t)a * ps->nn, x, k_sh_e[a]) + ps->static_e[a];
            const double hn = interp(ps, H + (uint64_t)a * ps->nn, x, k_sh_h[a]);
            b[a] = HEM_MU0 * 0.5 * ((double)p->hold[3 * i + a] + hn) + ps->static_b[a];
        }
        boris(u, e, b, ps->q[s] / ps->m[s], ps->dt);
        const double g = sqrt(1.0 + (u[0] * u[0] + u[1] * u[1] + u[2] * u[2]) / (HEM_C0 * HEM_C0));
        double xn[3];
        for (int a = 0; a < 3; ++a) {
            xn[a] = x[a] + u[a] / g * ps->dt / ps->d[a];
        }
        const double qw = ps->q[s] * ps->w[s];
        deposit(ps, J, x, xn, qw);
        const int hit = absorbed(ps, xn);
        if (hit != -1) {
            if (hit == -2) {
                to_wall(ps, J, xn, qw);
            }
            if (hit >= 0 || hem_pic_into_wall(ps, xn)) {
                heat_hit(p, s, u, xn);
            }
            if (ps->see) {
                hem_pic_see_impact(p, s, p->id[i], x, xn, u, hit, step);
            }
            if (hit >= 0) {
                p->collected[ps->pec_index[hit]] += qw;
            } else {
                p->escaped += qw;
            }
            p->removed++;
            remove_at(p, i);
            continue;
        }
        for (int a = 0; a < 3; ++a) {
            if (ps->periodic[a]) {
                const double m = (double)(ps->n[a] - 1u);
                xn[a] -= m * floor(xn[a] / m);
            }
            x[a] = xn[a];
        }
        ++i;
    }
    hem_pic_see_flush(p, J);
    hem_pic_collide(p, step);
    inject_beams(p, step);
    emit(p, E, J);
    hold_voltage(ps, J);
}

void hem_pic_charge_density(const HemPic *p, double *rho) {
    const HemPicSetup *ps = p->ps;
    memset(rho, 0, (size_t)ps->nn * sizeof(double));
    const double inv_v = 1.0 / (ps->d[0] * ps->d[1] * ps->d[2]);
    for (long i = 0; i < p->n; ++i) {
        const double *x = &p->x[3 * i];
        const int s = p->sp[i];
        long i0[3];
        double f[3];
        for (int a = 0; a < 3; ++a) {
            const double fl = floor(x[a]);
            i0[a] = (long)fl;
            f[a] = x[a] - fl;
        }
        for (int c = 0; c < 8; ++c) {
            double w = ps->q[s] * ps->w[s] * inv_v;
            long q[3];
            int ok = 1;
            for (int a = 0; a < 3; ++a) {
                const int b = (c >> a) & 1;
                w *= b ? f[a] : 1.0 - f[a];
                q[a] = map_node(ps, a, i0[a] + b);
                ok &= q[a] >= 0;
            }
            if (ok && w != 0.0) {
                rho[q[0] + (uint64_t)ps->n[0] * ((uint64_t)q[1] + (uint64_t)ps->n[1] * q[2])] += w;
            }
        }
    }
}

double hem_pic_kinetic_energy(const HemPic *p) {
    const HemPicSetup *ps = p->ps;
    double sum = 0.0;
    for (long i = 0; i < p->n; ++i) {
        const double *u = &p->u[3 * i];
        const int s = p->sp[i];
        const double b2 = (u[0] * u[0] + u[1] * u[1] + u[2] * u[2]) / (HEM_C0 * HEM_C0);
        const double gm1 = b2 / (sqrt(1.0 + b2) + 1.0); /* gamma - 1 without cancellation */
        sum += ps->w[s] * ps->m[s] * HEM_C0 * HEM_C0 * gm1;
    }
    return sum;
}

/* ------------------------------------------------------------------ secondary emission */

/* An electron waiting to be added: where it starts, its momentum, where its charge comes from
 * (the impact's charge on the surface), and the impacting particle's id and the electron's
 * number among its electrons (the order the electrons take their ids in) */
typedef struct HemPicSeePend {
    double x[3], u[3], from[3];
    int species, surface;
    uint32_t parent, k;
} HemPicSeePend;

static int see_pend_cmp(const void *a, const void *b) {
    const HemPicSeePend *p = (const HemPicSeePend *)a, *q = (const HemPicSeePend *)b;
    if (p->parent != q->parent) {
        return p->parent < q->parent ? -1 : 1;
    }
    return p->k < q->k ? -1 : (p->k > q->k ? 1 : 0);
}

int hem_pic_see_tally_init(HemPicSeeTally *t, const HemPicSetup *ps) {
    const size_t k = (size_t)ps->see->nsurf * (size_t)ps->see->nspecies;
    t->imp = (double *)calloc(k ? k : 1, sizeof(double));
    t->emi = (double *)calloc(k ? k : 1, sizeof(double));
    t->extra = 0.0;
    return t->imp && t->emi ? 0 : -1;
}

void hem_pic_see_tally_free(HemPicSeeTally *t) {
    free(t->imp);
    free(t->emi);
    t->imp = t->emi = NULL;
}

int hem_pic_see_surface(const HemPicSetup *ps, const double xn[3], int hit) {
    if (hit >= 0) {
        return hit;
    }
    for (int a = 0; a < 3; ++a) {
        if (ps->wall_lo[a] && xn[a] < ps->lo[a]) {
            return ps->npec + 2 * a;
        }
        if (ps->wall_hi[a] && xn[a] > ps->hi[a]) {
            return ps->npec + 2 * a + 1;
        }
    }
    return -1;
}

void hem_pic_see_normal(const HemPicSetup *ps, const double x_old[3], const double xn[3], int hit,
                        double n[3]) {
    int best = -1;
    double big = 0.0;
    for (int a = 0; a < 3; ++a) {
        n[a] = 0.0;
        const double d = xn[a] - x_old[a];
        if (!(fabs(d) > big)) {
            continue;
        }
        double q[3] = {x_old[0], x_old[1], x_old[2]};
        q[a] = xn[a];
        const int h = absorbed(ps, q);
        if (h != -1 && (hit < 0 ? h < 0 : h == hit)) {
            best = a;
            big = fabs(d);
        }
    }
    if (best >= 0) {
        n[best] = xn[best] > x_old[best] ? -1.0 : 1.0;
        return;
    }
    double l = 0.0;
    for (int a = 0; a < 3; ++a) {
        n[a] = x_old[a] - xn[a];
        l += n[a] * n[a];
    }
    l = sqrt(l);
    for (int a = 0; a < 3; ++a) {
        n[a] = l > 0.0 ? n[a] / l : (a == 2 ? 1.0 : 0.0);
    }
}

void hem_pic_see_impact(HemPic *p, int s, uint32_t pid, const double x_old[3], const double xn[3],
                        const double u[3], int hit, uint32_t step) {
    const HemPicSetup *ps = p->ps;
    const SeeSetup *m = ps->see;
    const int f = hem_pic_see_surface(ps, xn, hit);
    if (f < 0) {
        return; /* out through an open boundary */
    }
    p->see.imp[(size_t)f * (size_t)m->nspecies + (size_t)s] += 1.0;
    const int ri = m->rule_of[s * m->nsurf + f];
    if (ri < 0) {
        return;
    }
    const SeeRule *r = &m->rule[ri];
    const double b2 = (u[0] * u[0] + u[1] * u[1] + u[2] * u[2]) / (HEM_C0 * HEM_C0);
    const double e_ev = ps->m[s] * HEM_C0 * HEM_C0 * (b2 / (sqrt(1.0 + b2) + 1.0)) / HEM_QE;
    const uint32_t impact = pid; /* the impacting particle's id: any order, either device */
    float rr[4];
    see_randoms(m->seed, impact, step, 0u, rr);
    const int count = see_count(m, s, r, e_ev, rr[0]);
    if (count == 0) {
        return;
    }
    double nrm[3], from[3];
    hem_pic_see_normal(ps, x_old, xn, hit, nrm);
    /* the impact's charge sits at xn in an object, or was carried onto the PEC wall */
    for (int a = 0; a < 3; ++a) {
        from[a] = xn[a];
        if (hit < 0 && ps->wall_lo[a] && xn[a] < ps->lo[a]) {
            from[a] = 0.0;
        } else if (hit < 0 && ps->wall_hi[a] && xn[a] > ps->hi[a]) {
            from[a] = (double)(ps->n[a] - 1u);
        }
    }
    const int es = r->electrons;
    for (int k = 0; k < count; ++k) {
        float rk[4];
        see_randoms(m->seed, impact, step, 1u + (uint32_t)k, rk);
        const double e = see_energy(r, rk[0], rk[1]);
        double dir[3], v[3];
        see_direction(nrm, rk[2], rk[3], dir);
        const double speed = sqrt(2.0 * e * HEM_QE / ps->m[es]);
        if (p->see_n == p->see_cap) {
            const long cap = p->see_cap ? 2 * p->see_cap : 256;
            HemPicSeePend *np = (HemPicSeePend *)realloc(p->see_pend, (size_t)cap * sizeof *np);
            if (!np) {
                p->see.extra += 1.0;
                continue;
            }
            p->see_pend = np;
            p->see_cap = cap;
        }
        HemPicSeePend *q = &p->see_pend[p->see_n++];
        for (int a = 0; a < 3; ++a) {
            v[a] = speed * dir[a];
            q->x[a] = x_old[a];
            q->from[a] = from[a];
        }
        velocity_to_u(v, q->u);
        q->species = es;
        q->surface = f;
        q->parent = pid;
        q->k = (uint32_t)k;
    }
}

void hem_pic_see_flush(HemPic *p, float *J) {
    const HemPicSetup *ps = p->ps;
    if (!ps->see) {
        return;
    }
    /* ids in the order of the impacting particles' ids (fdtd/pic_id.h), as the GPU */
    if (p->see_n > 1) {
        qsort(p->see_pend, (size_t)p->see_n, sizeof *p->see_pend, see_pend_cmp);
    }
    for (long k = 0; k < p->see_n; ++k) {
        const HemPicSeePend *q = &p->see_pend[k];
        const int es = q->species;
        if (push_new(p, es, q->x, q->u) != 0) {
            p->see.extra += 1.0;
            continue;
        }
        /* the electron leaves the surface: its current from the impact's charge to where it
         * starts keeps the discrete Gauss law */
        deposit(ps, J, q->from, q->x, ps->q[es] * ps->w[es]);
        p->see.emi[(size_t)q->surface * (size_t)ps->see->nspecies + (size_t)es] += 1.0;
    }
    p->see_n = 0;
}
