#include "fdtd/fdtd.h"

#include "fdtd/dft_decim.h"
#include "fdtd/pic.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* staggering offsets (in cells) per component and axis */
static const double k_half[6][3] = {
    {0.5, 0.0, 0.0}, /* Ex */
    {0.0, 0.5, 0.0}, /* Ey */
    {0.0, 0.0, 0.5}, /* Ez */
    {0.0, 0.5, 0.5}, /* Hx */
    {0.5, 0.0, 0.5}, /* Hy */
    {0.5, 0.5, 0.0}, /* Hz */
};

static void set_err(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

void hem_fdtd_node_pos(const HemFdtdSetup *s, HemComponent comp, uint32_t i, uint32_t j, uint32_t k,
                       double pos[3]) {
    pos[0] = s->origin[0] + ((double)i + k_half[comp][0]) * s->dx;
    pos[1] = s->origin[1] + ((double)j + k_half[comp][1]) * s->dy;
    pos[2] = s->origin[2] + ((double)k + k_half[comp][2]) * s->dz;
}

void hem_fdtd_node_for(const HemFdtdSetup *s, HemComponent comp, const double pos[3],
                       uint32_t ijk[3]) {
    const double d[3] = {s->dx, s->dy, s->dz};
    const uint32_t nmax[3] = {s->nx, s->ny, s->nz};
    for (int a = 0; a < 3; ++a) {
        double f = (pos[a] - s->origin[a]) / d[a] - k_half[comp][a];
        /* round half up with a small bias so exact ties resolve identically regardless of
         * floating-point noise in the origin */
        long v = (long)floor(f + 0.5 + 1e-6);
        /* staggered components exist up to n-2 along their staggered axis */
        long hi = (long)nmax[a] - 1 - (k_half[comp][a] > 0.0 ? 1 : 0);
        if (v < 0) {
            v = 0;
        }
        if (v > hi) {
            v = hi;
        }
        ijk[a] = (uint32_t)v;
    }
}

uint32_t hem_fdtd_material_at(const HemScene *scene, const double p[3]) {
    int m = HEM_MATERIAL_VACUUM;
    for (int i = 0; i < scene->n_shapes; ++i) { /* painter's order: later wins */
        if (hem_shape_contains(&scene->shapes[i], p)) {
            m = scene->shapes[i].material;
        }
    }
    return (uint32_t)m;
}

void hem_fdtd_material_coefficients(const HemMaterial *m, double dt, float out[4]) {
    if (m->pec) {
        out[0] = 0.0f;
        out[1] = 0.0f;
    } else {
        double eps = m->eps_r * HEM_EPS0;
        double le = m->sigma * dt / (2.0 * eps);
        out[0] = (float)((1.0 - le) / (1.0 + le));
        out[1] = (float)((dt / eps) / (1.0 + le));
    }
    double mu = (m->pec ? 1.0 : m->mu_r) * HEM_MU0;
    double lm = (m->pec ? 0.0 : m->sigma_m) * dt / (2.0 * mu);
    out[2] = (float)((1.0 - lm) / (1.0 + lm));
    out[3] = (float)((dt / mu) / (1.0 + lm));
}

/* CPML profiles: grading d^m from the inner interface (d = 0) to the outer wall (d = 1). */
static void pml_profile(const HemPmlSettings *pm, double depth, double delta, double dt,
                        float out[4]) {
    const double eta0 = HEM_MU0 * HEM_C0;
    double sigma = 0.0, kappa = 1.0, alpha = 0.0;
    if (depth > 0.0) {
        if (depth > 1.0) {
            depth = 1.0;
        }
        double g = pow(depth, pm->order);
        double sigma_max = pm->sigma_factor * 0.8 * (pm->order + 1.0) / (eta0 * delta);
        sigma = sigma_max * g;
        kappa = 1.0 + (pm->kappa_max - 1.0) * g;
        alpha = pm->alpha_max * (1.0 - depth);
    }
    double b = exp(-(sigma / kappa + alpha) * dt / HEM_EPS0);
    double a = 0.0;
    if (sigma > 0.0) {
        a = sigma / (sigma * kappa + kappa * kappa * alpha) * (b - 1.0);
    }
    out[0] = (float)b;
    out[1] = (float)a;
    out[2] = (float)(1.0 / kappa);
    out[3] = 0.0f;
}

static int build_pml(const HemScene *scene, HemFdtdSetup *o) {
    const uint32_t n[3] = {o->nx, o->ny, o->nz};
    const double d[3] = {o->dx, o->dy, o->dz};
    for (int a = 0; a < 3; ++a) {
        uint64_t w = o->np[a] ? 2ull * o->np[a] + 1ull : 0ull;
        uint64_t other = 1;
        for (int b = 0; b < 3; ++b) {
            if (b != a) {
                other *= n[b];
            }
        }
        o->slab[a] = w * other;
    }
    o->psi_count = 2ull * (o->slab[0] + o->slab[1] + o->slab[2]);
    size_t total = 2u * ((size_t)o->nx + o->ny + o->nz);
    o->pml_prof = (float *)calloc(total * 4, sizeof(float));
    if (!o->pml_prof) {
        return -1;
    }
    size_t off = 0;
    for (int kind = 0; kind < 2; ++kind) { /* 0: integer positions, 1: half positions */
        for (int a = 0; a < 3; ++a) {
            for (uint32_t i = 0; i < n[a]; ++i) {
                double x = (double)i + (kind ? 0.5 : 0.0);
                double depth = 0.0;
                double lo = (double)o->pml_lo[a], hi = (double)o->pml_hi[a];
                if (lo > 0.0 && x < lo) {
                    depth = (lo - x) / lo;
                }
                double hi_start = (double)(n[a] - 1) - hi;
                if (hi > 0.0 && x > hi_start) {
                    depth = (x - hi_start) / hi;
                }
                pml_profile(&scene->pml, depth, d[a], o->dt, &o->pml_prof[(off + i) * 4]);
            }
            off += n[a];
        }
    }
    return 0;
}

uint64_t hem_fdtd_setup_gpu_bytes(const HemFdtdSetup *s) {
    const uint64_t mat_words = hem_mat_pack_words(hem_fdtd_mat_pack(s), s->n);
    uint64_t b = 6ull * s->n * sizeof(float);     /* fields */
    b += 2ull * mat_words * sizeof(uint32_t);     /* materials, packed (mat_pack.c) */
    b += (uint64_t)s->n_coef * 4 * sizeof(float); /* coefficients */
    b += (uint64_t)s->steps * s->nsrc * sizeof(float);
    b += (uint64_t)s->steps * s->nprobe * sizeof(float);
    b += 2ull * s->psi_count * sizeof(float);
    b += 2ull * s->inc_len * sizeof(float) + (uint64_t)s->steps * sizeof(float);
    b += s->dft_count * sizeof(float);
    b += (uint64_t)s->ndisp * (2u * sizeof(uint32_t) + (2u * HEM_MAX_POLES + 1u) * sizeof(float));
    b += (uint64_t)s->nport_edge * sizeof(uint32_t) + (uint64_t)s->steps * s->nport * sizeof(float);
    b += (uint64_t)s->nconf * HEM_CONF_STRIDE * sizeof(uint32_t);
    return b;
}

/* Levi-Civita sign of an axis permutation. */
static int levi(int a, int b, int c) {
    if ((a == 0 && b == 1 && c == 2) || (a == 1 && b == 2 && c == 0) ||
        (a == 2 && b == 0 && c == 1)) {
        return 1;
    }
    return -1;
}

#define HEM_TF_INF 0x3FFFFFFF

static int build_plane_wave(const HemScene *scene, HemFdtdSetup *o, char *err, size_t err_size) {
    const HemPlaneWave *pw = &scene->plane_wave;
    for (int a = 0; a < 3; ++a) {
        o->tf_lo2[a] = -HEM_TF_INF;
        o->tf_hi2[a] = HEM_TF_INF;
        o->tf_face_lo[a] = o->tf_face_hi[a] = -1;
    }
    if (!pw->enabled) {
        return 0;
    }
    const uint32_t n[3] = {o->nx, o->ny, o->nz};
    const double d[3] = {o->dx, o->dy, o->dz};
    o->tfsf = 1;
    o->pw_axis = (uint32_t)pw->axis;
    o->pw_e = (uint32_t)pw->polarization;
    o->pw_h = 3u - o->pw_axis - o->pw_e;
    o->pw_dir = pw->direction;
    o->pw_hsign = (float)(pw->direction * levi(pw->axis, pw->polarization, (int)o->pw_h));

    for (int a = 0; a < 3; ++a) {
        if (o->periodic[a]) {
            o->tf_rlo[a] = 0;
            o->tf_rhi[a] = n[a] - 1;
            continue;
        }
        /* interior (non-PML) node range */
        const long in_lo = (long)o->pml_lo[a], in_hi = (long)n[a] - 1 - (long)o->pml_hi[a];
        double bmin, bmax;
        if (pw->has_box) {
            bmin = pw->box_min[a];
            bmax = pw->box_max[a];
        } else {
            bmin = scene->domain_min[a] + 4.0 * d[a];
            bmax = scene->domain_max[a] - 4.0 * d[a];
        }
        const long lo = (long)floor((bmin - o->origin[a]) / d[a] + 0.5 + 1e-6);
        const long hi = (long)floor((bmax - o->origin[a]) / d[a] + 0.5 + 1e-6);
        /* a face beyond the physical domain is absent (one-sided injection) */
        const int has_lo = bmin >= scene->domain_min[a];
        const int has_hi = bmax <= scene->domain_max[a];
        if ((has_lo && lo < in_lo + 1) || (has_hi && hi > in_hi - 1)) {
            set_err(err, err_size,
                    "plane_wave: box faces on %c must lie inside the domain, at least one cell "
                    "away from the boundary/PML",
                    "xyz"[a]);
            return -1;
        }
        if (has_lo && has_hi && hi <= lo) {
            set_err(err, err_size, "plane_wave: box is empty along %c", "xyz"[a]);
            return -1;
        }
        if (has_lo) {
            o->tf_lo2[a] = (int32_t)(2 * lo);
            o->tf_face_lo[a] = (int32_t)lo;
        }
        if (has_hi) {
            o->tf_hi2[a] = (int32_t)(2 * hi);
            o->tf_face_hi[a] = (int32_t)hi;
        }
        if (has_lo && has_hi) {
            o->tf_rlo[a] = (uint32_t)(lo - 1);
            o->tf_rhi[a] = (uint32_t)(hi + 1);
        } else if (has_lo) {
            o->tf_rlo[a] = (uint32_t)(lo - 1);
            o->tf_rhi[a] = (uint32_t)(lo + 1);
        } else if (has_hi) {
            o->tf_rlo[a] = (uint32_t)(hi - 1);
            o->tf_rhi[a] = (uint32_t)(hi + 1);
        } else {
            o->tf_rlo[a] = 0;
            o->tf_rhi[a] = n[a] - 1;
        }
    }
    const int p = pw->axis;
    if (o->tf_face_lo[p] < 0 && o->tf_face_hi[p] < 0) {
        set_err(err, err_size,
                "plane_wave: the box needs at least one face across the "
                "propagation axis inside the domain");
        return -1;
    }

    /* 1-D incident grid along the propagation axis; long enough that the backward wave of
     * the hard source and the far end never reflect back into the 3-D region in time. */
    const double ratio = HEM_C0 * o->dt / d[p];
    const uint32_t travel = (uint32_t)ceil(ratio * (double)o->steps) + 60u;
    o->inc_off = travel;
    o->inc_src = travel - 20u;
    o->inc_len = travel + n[p] + travel;
    o->inc_ce = (float)(o->dt / (HEM_EPS0 * d[p]));
    o->inc_ch = (float)(o->dt / (HEM_MU0 * d[p]));
    o->inc_wave = (float *)calloc(o->steps, sizeof(float));
    if (!o->inc_wave) {
        set_err(err, err_size, "out of memory (plane wave)");
        return -1;
    }
    for (uint32_t s = 0; s < o->steps; ++s) {
        o->inc_wave[s] = (float)hem_waveform_eval(&pw->wave, (double)(s + 1) * o->dt);
    }
    return 0;
}

static void pole_coefficients(const HemPole *q, double dt, float out[4]) {
    double c1 = 0.0, c2 = 0.0, c3 = 0.0;
    if (q->type == HEM_POLE_DEBYE) {
        /* exponential integrator: exact for E held constant over the step */
        const double e = exp(-dt / q->tau);
        c1 = e;
        c3 = HEM_EPS0 * q->delta_eps * (1.0 - e);
    } else {
        double w0 = 0.0, a;
        if (q->type == HEM_POLE_DRUDE) {
            const double wp = 2.0 * 3.14159265358979323846 * q->fp;
            a = wp * wp;
        } else {
            w0 = 2.0 * 3.14159265358979323846 * q->f0;
            a = q->delta_eps * w0 * w0;
        }
        /* central differences of P'' + gamma P' + w0^2 P = eps0 a E at step n */
        const double den = 1.0 + 0.5 * q->gamma * dt;
        c1 = (2.0 - w0 * w0 * dt * dt) / den;
        c2 = -(1.0 - 0.5 * q->gamma * dt) / den;
        c3 = HEM_EPS0 * a * dt * dt / den;
    }
    out[0] = (float)c1;
    out[1] = (float)c2;
    out[2] = (float)c3;
    out[3] = 0.0f;
}

static int build_ports(const HemScene *scene, HemFdtdSetup *o, char *err, size_t err_size) {
    o->nport = (uint32_t)scene->n_ports;
    if (!o->nport) {
        return 0;
    }
    if (o->n_coef + o->nport > 256u) {
        set_err(err, err_size, "ports: too many materials + ports (max 256)");
        return -1;
    }
    const uint32_t n[3] = {o->nx, o->ny, o->nz};
    const double d[3] = {o->dx, o->dy, o->dz};
    /* node ranges and edge counts */
    long lo[HEM_MAX_PORTS][3], hi[HEM_MAX_PORTS][3];
    uint32_t total = 0;
    uint32_t cols[HEM_MAX_PORTS], nedge_axis[HEM_MAX_PORTS];
    for (uint32_t p = 0; p < o->nport; ++p) {
        const HemPort *pt = &scene->ports[p];
        uint32_t m = 1;
        for (int a = 0; a < 3; ++a) {
            lo[p][a] = (long)floor((pt->min[a] - o->origin[a]) / d[a] + 0.5 + 1e-6);
            hi[p][a] = (long)floor((pt->max[a] - o->origin[a]) / d[a] + 0.5 + 1e-6);
            if (a != pt->axis) {
                long top = hi[p][a];
                if (o->periodic[a] && top >= (long)n[a] - 1) {
                    /* node n-1 duplicates node 0 */
                    if (lo[p][a] >= (long)n[a] - 1) {
                        lo[p][a] = 0; /* a port lying on the high face: use its twin */
                        top = 0;
                    } else {
                        top = (long)n[a] - 2;
                    }
                }
                hi[p][a] = top;
                if (lo[p][a] < 0 || top < lo[p][a] || top >= (long)n[a]) {
                    set_err(err, err_size, "port '%s': outside the grid", pt->name);
                    return -1;
                }
                m *= (uint32_t)(top - lo[p][a] + 1);
            }
        }
        const long na = hi[p][pt->axis] - lo[p][pt->axis];
        if (lo[p][pt->axis] < 0 || hi[p][pt->axis] >= (long)n[pt->axis]) {
            set_err(err, err_size, "port '%s': outside the grid", pt->name);
            return -1;
        }
        if (na < 1) {
            set_err(err, err_size, "port '%s': shorter than one cell", pt->name);
            return -1;
        }
        cols[p] = m;
        nedge_axis[p] = (uint32_t)na;
        total += m * (uint32_t)na;
    }
    float *grown = (float *)realloc(o->coef, (size_t)(o->n_coef + o->nport) * 4 * sizeof(float));
    if (grown) {
        o->coef = grown; /* the old block is gone once realloc succeeds */
    }
    o->port_edge = (uint32_t *)calloc(total, sizeof(uint32_t));
    if (!o->port_edge || !grown) {
        set_err(err, err_size, "out of memory (ports)");
        return -1;
    }
    o->nport_edge = total;

    /* count source entries to append */
    uint32_t extra = 0;
    for (uint32_t p = 0; p < o->nport; ++p) {
        if (scene->ports[p].excite) {
            extra += cols[p] * nedge_axis[p];
        }
    }
    if (extra) {
        uint32_t *si =
            (uint32_t *)realloc(o->src_idx, (size_t)(o->nsrc + extra) * sizeof(uint32_t));
        if (si) {
            o->src_idx = si;
        }
        float *sw = (float *)calloc((size_t)o->steps * (o->nsrc + extra), sizeof(float));
        if (!si || !sw) {
            free(sw);
            set_err(err, err_size, "out of memory (port sources)");
            return -1;
        }
        /* re-layout existing source table [step][src] for the wider row */
        for (uint32_t st = 0; st < o->steps; ++st) {
            for (uint32_t q = 0; q < o->nsrc; ++q) {
                sw[(size_t)st * (o->nsrc + extra) + q] = o->src_wave[(size_t)st * o->nsrc + q];
            }
        }
        free(o->src_wave);
        o->src_wave = sw;
    }
    const uint32_t row = o->nsrc + extra;
    uint32_t next_src = o->nsrc;

    uint32_t k = 0;
    for (uint32_t p = 0; p < o->nport; ++p) {
        const HemPort *pt = &scene->ports[p];
        const int a = pt->axis, b = (a + 1) % 3, c = (a + 2) % 3;
        const uint32_t m = cols[p], na = nedge_axis[p];
        /* edge resistance: na edges in series per column, m columns in parallel */
        const double re = pt->impedance * (double)m / (double)na;
        const double area = d[b] * d[c];
        HemMaterial pm;
        memset(&pm, 0, sizeof pm);
        pm.eps_r = 1.0;
        pm.mu_r = 1.0;
        pm.sigma = d[a] / (re * area);
        const uint32_t mi = o->n_coef + p;
        hem_fdtd_material_coefficients(&pm, o->dt, &o->coef[mi * 4]);
        o->port_mat[p] = mi;
        o->port_off[p] = k;
        o->port_cnt[p] = m * na;
        o->port_scale[p] = (float)(d[a] / (double)m);
        o->port_z[p] = pt->impedance;
        o->port_excited[p] = pt->excite;
        snprintf(o->port_name[p], HEM_NAME_MAX, "%s", pt->name);
        const float cb = o->coef[mi * 4 + 1];
        for (long ia = lo[p][a]; ia < hi[p][a]; ++ia) {
            for (long ib = lo[p][b]; ib <= hi[p][b]; ++ib) {
                for (long ic = lo[p][c]; ic <= hi[p][c]; ++ic) {
                    uint32_t q[3];
                    q[a] = (uint32_t)ia;
                    q[b] = (uint32_t)ib;
                    q[c] = (uint32_t)ic;
                    const uint64_t node = q[0] + (uint64_t)o->nx * (q[1] + (uint64_t)o->ny * q[2]);
                    o->mat_e[node] = (o->mat_e[node] & ~(0xFFu << (8 * a))) | (mi << (8 * a));
                    const uint32_t eidx = (uint32_t)((uint64_t)a * o->n + node);
                    o->port_edge[k++] = eidx;
                    if (pt->excite) {
                        o->src_idx[next_src] = eidx;
                        /* E += Cb * Vs / (R m A): Thevenin source split over the edges */
                        for (uint32_t st = 0; st < o->steps; ++st) {
                            const double t = ((double)st + 0.5) * o->dt;
                            o->src_wave[(size_t)st * row + next_src] =
                                (float)(cb * hem_waveform_eval(&pt->wave, t) /
                                        (pt->impedance * (double)m * area));
                        }
                        ++next_src;
                    }
                }
            }
        }
    }
    o->nsrc = row;
    o->n_coef += o->nport;
    return 0;
}

static int build_dispersion(const HemScene *scene, HemFdtdSetup *o, char *err, size_t err_size) {
    int any = 0;
    for (int m = 0; m < scene->n_materials; ++m) {
        if (scene->materials[m].npoles > 0 && !scene->materials[m].pec) {
            any = 1;
        }
    }
    if (!any) {
        return 0;
    }
    o->pole_tab = (float *)calloc((size_t)o->n_coef * HEM_MAX_POLES * 4, sizeof(float));
    if (!o->pole_tab) {
        set_err(err, err_size, "out of memory (dispersion)");
        return -1;
    }
    for (int m = 0; m < scene->n_materials; ++m) {
        const HemMaterial *mat = &scene->materials[m];
        for (int p = 0; p < mat->npoles && !mat->pec; ++p) {
            /* the second-order ADE update is unstable once w dt reaches 2 */
            const HemPole *q = &mat->poles[p];
            const double w = 2.0 * 3.14159265358979323846 *
                             (q->type == HEM_POLE_LORENTZ ? q->f0
                              : q->type == HEM_POLE_DRUDE ? q->fp
                                                          : 0.0);
            if (w * o->dt >= 2.0) {
                set_err(err, err_size,
                        "material '%s': %s pole at %.4g Hz is too fast for the time step "
                        "(%.4g s; it needs 2 pi f dt < 2): use smaller cells",
                        mat->name, q->type == HEM_POLE_LORENTZ ? "Lorentz" : "Drude",
                        w / (2.0 * 3.14159265358979323846), o->dt);
                return -1;
            }
            pole_coefficients(&mat->poles[p], o->dt,
                              &o->pole_tab[((size_t)m * HEM_MAX_POLES + (size_t)p) * 4]);
        }
    }
    /* count, then fill the entries */
    for (int pass = 0; pass < 2; ++pass) {
        uint32_t k = 0;
        for (uint64_t c = 0; c < o->n; ++c) {
            for (uint32_t comp = 0; comp < 3; ++comp) {
                const uint32_t m = (o->mat_e[c] >> (8 * comp)) & 0xFFu;
                if (m < (uint32_t)scene->n_materials && scene->materials[m].npoles > 0 &&
                    !scene->materials[m].pec) {
                    if (pass == 1) {
                        o->disp_idx[k] = (uint32_t)((uint64_t)comp * o->n + c);
                        o->disp_mat[k] = m;
                    }
                    ++k;
                }
            }
        }
        if (pass == 0) {
            o->ndisp = k;
            if (!k) {
                return 0;
            }
            o->disp_idx = (uint32_t *)calloc(k, sizeof(uint32_t));
            o->disp_mat = (uint32_t *)calloc(k, sizeof(uint32_t));
            if (!o->disp_idx || !o->disp_mat) {
                set_err(err, err_size, "out of memory (dispersion)");
                return -1;
            }
        }
    }
    return 0;
}

static void plane_dims(const HemFdtdSetup *o, uint32_t axis, uint32_t *w, uint32_t *h) {
    if (axis == 0) {
        *w = o->ny;
        *h = o->nz;
    } else if (axis == 1) {
        *w = o->nx;
        *h = o->nz;
    } else {
        *w = o->nx;
        *h = o->ny;
    }
}

static void set_freqs(HemFdtdMonitor *g, const HemFdtdSetup *o, int nfreq, const double *freq) {
    (void)o;
    g->nfreq = (uint32_t)nfreq;
    for (int f = 0; f < nfreq; ++f) {
        g->freq[f] = freq[f];
    }
}

/* Photon detector: tangential E on the plane and tangential H on the planes half a cell on
 * either side (the NF2FF face layout), over the rectangle asked for or the plane inside the
 * PML. The flux is formed from them when the detector is read (photons.c). */
static int setup_detector(const HemMonitor *m, const HemFdtdSetup *o, HemFdtdMonitor *g, char *err,
                          size_t err_size) {
    const uint32_t n[3] = {o->nx, o->ny, o->nz};
    const double d[3] = {o->dx, o->dy, o->dz};
    const uint32_t a = g->axis, ua = a == 0 ? 1u : 0u, va = a == 2 ? 1u : 2u;
    if (n[a] < 3) {
        set_err(err, err_size, "detector '%s': the grid is too thin along its normal", m->name);
        return -1;
    }
    /* H is averaged from the planes on either side: keep one node off the faces */
    if (g->index < 1) {
        g->index = 1;
    }
    if (g->index > n[a] - 2) {
        g->index = n[a] - 2;
    }
    long lo[2], hi[2];
    const uint32_t ax[2] = {ua, va};
    for (int t = 0; t < 2; ++t) {
        const uint32_t b = ax[t];
        lo[t] = (long)o->pml_lo[b];
        hi[t] = (long)n[b] - 1 - (long)o->pml_hi[b];
        if (m->has_rect) {
            const double r0 = m->rect[2 * t], r1 = m->rect[2 * t + 1];
            const long l = (long)floor((r0 - o->origin[b]) / d[b] + 1e-6);
            const long h = (long)ceil((r1 - o->origin[b]) / d[b] - 1e-6);
            lo[t] = l > lo[t] ? l : lo[t];
            hi[t] = h < hi[t] ? h : hi[t];
        }
        if (hi[t] - lo[t] < 1) {
            set_err(err, err_size, "detector '%s': its rectangle is outside the domain", m->name);
            return -1;
        }
    }
    g->u0 = (uint32_t)lo[0];
    g->v0 = (uint32_t)lo[1];
    g->w = (uint32_t)(hi[0] - lo[0] + 1);
    g->h = (uint32_t)(hi[1] - lo[1] + 1);
    g->photon = 1;
    g->photons = m->photons;
    g->seed = m->seed;
    g->ncomp = 6;
    g->code[0] = ua;
    g->code[1] = va;
    g->code[2] = 3u + ua;
    g->code[3] = 3u + va;
    g->code[4] = (3u + ua) | HEM_MON_CODE_PREV;
    g->code[5] = (3u + va) | HEM_MON_CODE_PREV;
    set_freqs(g, o, 1, m->freq);
    return 0;
}

static int build_monitors(const HemScene *scene, HemFdtdSetup *o, char *err, size_t err_size) {
    const uint32_t nuser = (uint32_t)scene->n_monitors;
    const uint32_t nff = scene->far_field.enabled ? 6u : 0u;
    o->nmon = nuser + nff;
    if (!o->nmon) {
        return 0;
    }
    o->mon = (HemFdtdMonitor *)calloc(o->nmon, sizeof(HemFdtdMonitor));
    if (!o->mon) {
        set_err(err, err_size, "out of memory (monitors)");
        return -1;
    }
    const uint32_t n[3] = {o->nx, o->ny, o->nz};
    const double d[3] = {o->dx, o->dy, o->dz};
    for (uint32_t i = 0; i < nuser; ++i) {
        const HemMonitor *m = &scene->monitors[i];
        HemFdtdMonitor *g = &o->mon[i];
        snprintf(g->name, sizeof g->name, "%s", m->name);
        g->axis = (uint32_t)m->axis;
        long idx = (long)floor((m->position - o->origin[m->axis]) / d[m->axis] + 0.5 + 1e-6);
        if (idx < 0) {
            idx = 0;
        }
        if (idx >= (long)n[m->axis]) {
            idx = (long)n[m->axis] - 1;
        }
        g->index = (uint32_t)idx;
        plane_dims(o, g->axis, &g->w, &g->h);
        if (m->type == HEM_MONITOR_PHOTON_DETECTOR) {
            if (setup_detector(m, o, g, err, err_size) != 0) {
                return -1;
            }
            continue;
        }
        g->ncomp = 3;
        for (uint32_t c = 0; c < 3; ++c) {
            g->code[c] = c;
        }
        set_freqs(g, o, m->nfreq, m->freq);
    }
    if (nff) {
        const HemFarField *ff = &scene->far_field;
        for (int a = 0; a < 3; ++a) {
            const long lo = (long)floor((ff->box_min[a] - o->origin[a]) / d[a] + 0.5 + 1e-6);
            const long hi = (long)floor((ff->box_max[a] - o->origin[a]) / d[a] + 0.5 + 1e-6);
            const long in_lo = (long)o->pml_lo[a], in_hi = (long)n[a] - 1 - (long)o->pml_hi[a];
            if (o->periodic[a] || lo < in_lo + 2 || hi > in_hi - 2 || hi - lo < 2) {
                set_err(err, err_size,
                        "far_field: box must lie inside the domain on %c (not periodic), at "
                        "least two cells away from the boundary/PML",
                        "xyz"[a]);
                return -1;
            }
            if (2 * lo >= o->tf_lo2[a] || 2 * hi <= o->tf_hi2[a]) {
                set_err(err, err_size,
                        "far_field: box must strictly enclose the plane-wave TF/SF box on %c",
                        "xyz"[a]);
                return -1;
            }
            o->ff_lo[a] = (int32_t)lo;
            o->ff_hi[a] = (int32_t)hi;
        }
        o->nf2ff = 1;
        static const char *const fname[6] = {"_ff_x-", "_ff_x+", "_ff_y-",
                                             "_ff_y+", "_ff_z-", "_ff_z+"};
        for (uint32_t face = 0; face < 6; ++face) {
            HemFdtdMonitor *g = &o->mon[nuser + face];
            const uint32_t a = face / 2;
            const uint32_t ua = a == 0 ? 1u : 0u, va = a == 2 ? 1u : 2u;
            snprintf(g->name, sizeof g->name, "%s", fname[face]);
            g->internal = 1;
            g->axis = a;
            g->index = (uint32_t)((face & 1) ? o->ff_hi[a] : o->ff_lo[a]);
            g->u0 = (uint32_t)o->ff_lo[ua];
            g->v0 = (uint32_t)o->ff_lo[va];
            g->w = (uint32_t)(o->ff_hi[ua] - o->ff_lo[ua] + 1);
            g->h = (uint32_t)(o->ff_hi[va] - o->ff_lo[va] + 1);
            g->ncomp = 6;
            g->code[0] = ua;                            /* E tangential u */
            g->code[1] = va;                            /* E tangential v */
            g->code[2] = 3u + ua;                       /* H tangential u, plane k (k + 1/2) */
            g->code[3] = 3u + va;                       /* H tangential v, plane k */
            g->code[4] = (3u + ua) | HEM_MON_CODE_PREV; /* plane k - 1 (k - 1/2) */
            g->code[5] = (3u + va) | HEM_MON_CODE_PREV;
            set_freqs(g, o, ff->nfreq, ff->freq);
            o->ff_mon[face] = nuser + face;
        }
    }
    uint64_t off = 0;
    for (uint32_t i = 0; i < o->nmon; ++i) {
        o->mon[i].offset = off;
        off += (uint64_t)o->mon[i].nfreq * o->mon[i].ncomp * 2u * o->mon[i].w * o->mon[i].h;
    }
    o->dft_count = off;
    return 0;
}

int hem_fdtd_setup_build(const HemScene *scene, HemFdtdSetup *o, char *err, size_t err_size) {
    memset(o, 0, sizeof *o);
    if (hem_scene_validate(scene, err, err_size) != 0) {
        return -1;
    }
    int nodes[3];
    hem_scene_grid_nodes(scene, nodes);
    for (int a = 0; a < 3; ++a) {
        o->pml_lo[a] = scene->boundary[2 * a] == HEM_BC_CPML ? (uint32_t)scene->pml.cells : 0u;
        o->pml_hi[a] = scene->boundary[2 * a + 1] == HEM_BC_CPML ? (uint32_t)scene->pml.cells : 0u;
        o->np[a] = o->pml_lo[a] > o->pml_hi[a] ? o->pml_lo[a] : o->pml_hi[a];
        o->periodic[a] = scene->boundary[2 * a] == HEM_BC_PERIODIC ? 1u : 0u;
        nodes[a] += (int)(o->pml_lo[a] + o->pml_hi[a]);
    }
    o->nx = (uint32_t)nodes[0];
    o->ny = (uint32_t)nodes[1];
    o->nz = (uint32_t)nodes[2];
    o->n = (uint64_t)o->nx * o->ny * o->nz;
    if (3ull * o->n >= (uint64_t)HEM_PROBE_H_FLAG) {
        set_err(err, err_size, "grid too large (%llu nodes)", (unsigned long long)o->n);
        return -1;
    }
    o->dx = scene->cell[0];
    o->dy = scene->cell[1];
    o->dz = scene->cell[2];
    o->dt = hem_scene_dt(scene);
    {
        const double d[3] = {o->dx, o->dy, o->dz};
        for (int a = 0; a < 3; ++a) {
            o->origin[a] = scene->domain_min[a] - (double)o->pml_lo[a] * d[a];
        }
    }
    long steps = hem_scene_step_count(scene);
    o->courant = scene->courant;
    {
        /* thin wires need a smaller time step; keep the simulated time */
        const double lim = hem_fdtd_thin_courant_limit(scene);
        if (lim < scene->courant) {
            const double f = lim / scene->courant;
            o->dt *= f;
            o->courant = lim;
            steps = (long)ceil((double)steps / f);
        }
    }
    if (steps <= 0 || steps > 100000000L) {
        set_err(err, err_size, "time: step count out of range (%ld)", steps);
        return -1;
    }
    o->steps = (uint32_t)steps;

    if (build_pml(scene, o) != 0) {
        set_err(err, err_size, "out of memory (pml)");
        hem_fdtd_setup_free(o);
        return -1;
    }

    /* materials */
    o->n_coef = (uint32_t)scene->n_materials;
    o->coef = (float *)calloc((size_t)o->n_coef * 4, sizeof(float));
    o->mat_e = (uint32_t *)calloc((size_t)o->n, sizeof(uint32_t));
    o->mat_h = (uint32_t *)calloc((size_t)o->n, sizeof(uint32_t));
    if (!o->coef || !o->mat_e || !o->mat_h) {
        set_err(err, err_size, "out of memory (grid %ux%ux%u)", o->nx, o->ny, o->nz);
        hem_fdtd_setup_free(o);
        return -1;
    }
    for (uint32_t m = 0; m < o->n_coef; ++m) {
        hem_fdtd_material_coefficients(&scene->materials[m], o->dt, &o->coef[m * 4]);
    }
    if (scene->n_shapes > 0) {
        double p[3];
        for (uint32_t k = 0; k < o->nz; ++k) {
            for (uint32_t j = 0; j < o->ny; ++j) {
                for (uint32_t i = 0; i < o->nx; ++i) {
                    uint64_t c = i + (uint64_t)o->nx * (j + (uint64_t)o->ny * k);
                    uint32_t pe = 0, ph = 0;
                    for (int comp = 0; comp < 3; ++comp) {
                        hem_fdtd_node_pos(o, (HemComponent)comp, i, j, k, p);
                        pe |= hem_fdtd_material_at(scene, p) << (8 * comp);
                        hem_fdtd_node_pos(o, (HemComponent)(comp + 3), i, j, k, p);
                        ph |= hem_fdtd_material_at(scene, p) << (8 * comp);
                    }
                    o->mat_e[c] = pe;
                    o->mat_h[c] = ph;
                }
            }
        }
    }
    if (hem_fdtd_build_conformal(scene, o, err, err_size) != 0 ||
        hem_fdtd_build_thin(scene, o, err, err_size) != 0) {
        hem_fdtd_setup_free(o);
        return -1;
    }

    /* sources: E += -Cb * I(t) / (cell area normal to the component) at t = (n + 1/2) dt */
    o->nsrc = (uint32_t)scene->n_sources;
    if (o->nsrc) {
        o->src_idx = (uint32_t *)calloc(o->nsrc, sizeof(uint32_t));
        o->src_wave = (float *)calloc((size_t)o->steps * o->nsrc, sizeof(float));
        if (!o->src_idx || !o->src_wave) {
            set_err(err, err_size, "out of memory (source table)");
            hem_fdtd_setup_free(o);
            return -1;
        }
        const double d[3] = {o->dx, o->dy, o->dz};
        for (uint32_t s = 0; s < o->nsrc; ++s) {
            const HemSource *src = &scene->sources[s];
            uint32_t ijk[3];
            hem_fdtd_node_for(o, src->component, src->position, ijk);
            uint64_t c = ijk[0] + (uint64_t)o->nx * (ijk[1] + (uint64_t)o->ny * ijk[2]);
            o->src_idx[s] = (uint32_t)((uint64_t)src->component * o->n + c);
            uint32_t mat = (o->mat_e[c] >> (8 * src->component)) & 0xFFu;
            double cb = o->coef[mat * 4 + 1];
            int a = (int)src->component;
            double area = d[(a + 1) % 3] * d[(a + 2) % 3];
            for (uint32_t n = 0; n < o->steps; ++n) {
                double t = ((double)n + 0.5) * o->dt;
                o->src_wave[(size_t)n * o->nsrc + s] =
                    (float)(-cb * hem_waveform_eval(&src->wave, t) / area);
            }
        }
    }

    /* probes */
    o->nprobe = (uint32_t)scene->n_probes;
    if (o->nprobe) {
        o->probe_idx = (uint32_t *)calloc(o->nprobe, sizeof(uint32_t));
        o->probe_comp = (HemComponent *)calloc(o->nprobe, sizeof(HemComponent));
        o->probe_name = calloc(o->nprobe, sizeof *o->probe_name);
        if (!o->probe_idx || !o->probe_comp || !o->probe_name) {
            set_err(err, err_size, "out of memory (probes)");
            hem_fdtd_setup_free(o);
            return -1;
        }
        for (uint32_t p = 0; p < o->nprobe; ++p) {
            const HemProbe *pr = &scene->probes[p];
            uint32_t ijk[3];
            hem_fdtd_node_for(o, pr->component, pr->position, ijk);
            uint64_t c = ijk[0] + (uint64_t)o->nx * (ijk[1] + (uint64_t)o->ny * ijk[2]);
            uint32_t block = (uint32_t)pr->component % 3u;
            uint32_t idx = (uint32_t)((uint64_t)block * o->n + c);
            if (pr->component >= HEM_HX) {
                idx |= HEM_PROBE_H_FLAG;
            }
            o->probe_idx[p] = idx;
            o->probe_comp[p] = pr->component;
            snprintf(o->probe_name[p], HEM_NAME_MAX, "%s", pr->name);
        }
    }

    if (build_ports(scene, o, err, err_size) != 0 ||
        build_plane_wave(scene, o, err, err_size) != 0 || build_monitors(scene, o, err, err_size) ||
        build_dispersion(scene, o, err, err_size) != 0) {
        hem_fdtd_setup_free(o);
        return -1;
    }
    if (hem_scene_has_particles(scene) && hem_pic_setup_build(scene, o, err, err_size) != 0) {
        hem_fdtd_setup_free(o);
        return -1;
    }
    /* DFT decimation: as asked, or from the measured spectrum of the excitation */
    o->preview = scene->field_precision == HEM_PRECISION_PREVIEW;
    o->dft_every =
        scene->dft_decimation > 0 ? (uint32_t)scene->dft_decimation : hem_dft_decimation_auto(o);
    if (o->steps < hem_dft_min_steps(o->dft_every)) {
        o->dft_every = 1u; /* too short for the hand-over at the end (dft_decim.h) */
    }
    return 0;
}

void hem_fdtd_setup_free(HemFdtdSetup *s) {
    free(s->mat_e);
    free(s->mat_h);
    free(s->coef);
    free(s->src_idx);
    free(s->src_wave);
    free(s->probe_idx);
    free(s->probe_comp);
    free(s->probe_name);
    free(s->pml_prof);
    free(s->inc_wave);
    free(s->mon);
    free(s->disp_idx);
    free(s->disp_mat);
    free(s->pole_tab);
    free(s->port_edge);
    free(s->conf);
    hem_pic_setup_free(s->pic);
    memset(s, 0, sizeof *s);
}
