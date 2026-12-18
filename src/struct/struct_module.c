/*
 * The structures module of the world engine: fields, the choice of CPU or GPU, probes,
 * checkpoints and the energy budget around the steppers in struct_wave.c / struct_gpu.c.
 *
 * Elastodynamics keeps its own fixed time step (the leapfrog scheme's stability limit) and
 * takes as many steps as fit in each window of the world; a step that would cross the window's
 * end waits for the next window, so its time lags the world's by less than one step.
 */
#include "struct/struct.h"

#include "hem/hem.h"
#include "world/world_internal.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GPU_AUTO_CELLS 32768u /* device "auto": the GPU from this many cells on */
#define BLOB_VERSION   1.0
#define BLOB_HEAD      16

typedef struct Series {
    double *x; /* 6 per sample: velocity, displacement */
    size_t count, cap;
} Series;

typedef struct Sm {
    SmSetup *setup; /* owned */
    SmConfig cfg;
    int have_cfg;
    SmModel m;
    int have_model;
    SmState st;
    SmGpu *gpu;
    int synced; /* the CPU state matches the GPU's */
    long steps;
    double e_in;
    double *amp_v_prev, *amp_s_prev; /* the sources' values of the step before */
    double *rec_prev;                /* GPU: the targets' values after the step before (3 each) */
    Series *ser;
    int dropped;
    int self, f_u, f_v, f_s, f_vm, f_yr, f_temp, f_grav;
    HemWorld *w;
    /* static and modal analysis */
    SmFe fe;
    int have_fe;
    SmGpuFe *gfe;
    double *u, *u_prev, *b, *fext, *fext_prev; /* ndof each */
    double *dT, *dT_prev, *g;                  /* ncell, ncell, 3 ncell */
    int dirty;
    long solves;
    double w_ext, w_th;
    HemSolveStats last;
    SmModes modes;
    int have_modes;
} Sm;

static int is_setup(const void *config) {
    const char *c = (const char *)config;
    return c[0] == 'S' && c[1] == 'T' && c[2] == 'R' && c[3] == 'U';
}

void *hem_struct_prepare_config(const HemScene *s, const HemPhysicsSpec *p, const HemGridSpec *g,
                                char *err, size_t err_size) {
    return sm_prepare(s, p, g, err, err_size);
}

void hem_struct_release_config(void *config) {
    sm_setup_free((SmSetup *)config);
}

static void sm_destroy(void *state) {
    Sm *a = (Sm *)state;
    if (!a) {
        return;
    }
    sm_gpu_destroy(a->gpu);
    sm_gpu_fe_destroy(a->gfe);
    if (a->have_fe) {
        sm_fe_free(&a->fe);
    }
    sm_modes_free(&a->modes);
    free(a->u); /* u_prev, b, fext, fext_prev, dT, dT_prev and g live in the same block */
    for (int i = 0; a->ser && i < a->cfg.nprobe; ++i) {
        free(a->ser[i].x);
    }
    free(a->ser);
    free(a->amp_v_prev);
    sm_state_free(&a->st);
    if (a->have_model) {
        sm_model_free(&a->m);
    }
    if (a->have_cfg) {
        sm_config_free(&a->cfg);
    }
    sm_setup_free(a->setup);
    free(a);
}

static int sm_create(HemWorld *w, int self, const void *config, void **state, char *err, size_t n) {
    if (!config) {
        snprintf(err, n, "no configuration");
        return -1;
    }
    Sm *a = (Sm *)calloc(1, sizeof *a);
    if (!a) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    a->w = w;
    a->self = self;
    if (is_setup(config)) {
        a->setup = sm_setup_copy((const SmSetup *)config);
    } else {
        a->setup = (SmSetup *)calloc(1, sizeof *a->setup);
        if (a->setup) {
            const size_t len = strlen((const char *)config);
            a->setup->json = (char *)malloc(len + 1);
            if (a->setup->json) {
                memcpy(a->setup->json, config, len + 1);
            } else {
                sm_setup_free(a->setup);
                a->setup = NULL;
            }
        }
    }
    if (!a->setup) {
        snprintf(err, n, "out of memory");
        sm_destroy(a);
        return -1;
    }
    if (sm_config_parse(a->setup, &a->cfg, err, n) != 0) {
        sm_destroy(a);
        return -1;
    }
    a->have_cfg = 1;
    *state = a;
    return 0;
}

static int sm_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    Sm *a = (Sm *)st;
    a->f_u = hem_world_provide(w, self, "u", "m", HEM_LOC_CELL, 3);
    a->f_v = hem_world_provide(w, self, "v", "m/s", HEM_LOC_CELL, 3);
    a->f_s = hem_world_provide(w, self, "stress", "Pa", HEM_LOC_CELL, 6);
    a->f_vm = hem_world_provide(w, self, "von_mises", "Pa", HEM_LOC_CELL, 1);
    a->f_yr = hem_world_provide(w, self, "yield_ratio", "1", HEM_LOC_CELL, 1);
    a->f_temp = a->f_grav = -1;
    if (a->cfg.analysis == SM_STATIC && a->cfg.temp_source == SM_TEMP_COUPLING) {
        a->f_temp = hem_world_require(w, self, "temperature", "K", HEM_LOC_CELL, 1);
        if (a->f_temp < 0) {
            snprintf(err, n, "cannot require temperature");
            return -1;
        }
    }
    if (a->cfg.analysis == SM_STATIC && a->cfg.gravity == SM_GRAVITY_ENVIRONMENT) {
        a->f_grav = hem_world_require(w, self, "gravity", "m/s^2", HEM_LOC_CELL, 3);
        if (a->f_grav < 0) {
            snprintf(err, n, "cannot require gravity");
            return -1;
        }
    }
    return a->f_u < 0 || a->f_v < 0 || a->f_s < 0 || a->f_vm < 0 || a->f_yr < 0 ? -1 : 0;
}

static int pull_state(Sm *a) {
    if (!a->gpu || a->synced) {
        return 0;
    }
    if (sm_gpu_get_state(a->gpu, &a->m, &a->st) != 0) {
        return -1;
    }
    a->synced = 1;
    return 0;
}

static int write_fields(Sm *a) {
    if (pull_state(a) != 0) {
        return -1;
    }
    const size_t n = a->m.ncell;
    float *u = hem_world_field_data(a->w, a->f_u);
    float *v = hem_world_field_data(a->w, a->f_v);
    float *s = hem_world_field_data(a->w, a->f_s);
    float *vm = hem_world_field_data(a->w, a->f_vm);
    float *yr = hem_world_field_data(a->w, a->f_yr);
    for (size_t q = 0; q < n; ++q) {
        double cu[3], cv[3], cs[6], von;
        sm_cell_values(&a->m, &a->st, q, cu, cv, cs, &von);
        const int mt = a->m.cell_mat[q];
        if (yr) {
            yr[q] = mt >= 0 && a->m.mat[mt].yield > 0.0 ? (float)(von / a->m.mat[mt].yield) : 0.0f;
        }
        for (int k = 0; k < 3; ++k) {
            if (u) {
                u[(size_t)k * n + q] = (float)cu[k];
            }
            if (v) {
                v[(size_t)k * n + q] = (float)cv[k];
            }
        }
        for (int k = 0; s && k < 6; ++k) {
            s[(size_t)k * n + q] = (float)cs[k];
        }
        if (vm) {
            vm[q] = (float)von;
        }
    }
    return 0;
}

static int start_gpu(Sm *a, char *err, size_t n) {
    sm_gpu_destroy(a->gpu);
    a->gpu = NULL;
    const int want = a->cfg.device == SM_DEVICE_GPU ||
                     (a->cfg.device == SM_DEVICE_AUTO && a->m.ncell >= GPU_AUTO_CELLS);
    if (!want) {
        return 0;
    }
    char e2[256] = "";
    a->gpu = sm_gpu_create(&a->m, &a->cfg, e2, sizeof e2);
    if (!a->gpu && a->cfg.device == SM_DEVICE_GPU) {
        snprintf(err, n, "device gpu: %s", e2);
        return -1;
    }
    if (!a->gpu) {
        HEM_INFO("struct: %s; running on the CPU", e2);
        return 0;
    }
    if (sm_gpu_set_state(a->gpu, &a->m, &a->st) != 0) {
        snprintf(err, n, "GPU upload failed");
        return -1;
    }
    a->synced = 1;
    return 0;
}

/* ------------------------------------------------------------------ static and modal */

static void fe_fields(Sm *a, const double *u, const double *dT) {
    const SmFe *fe = &a->fe;
    const size_t n = fe->ncell;
    float *fu = hem_world_field_data(a->w, a->f_u);
    float *fv = hem_world_field_data(a->w, a->f_v);
    float *fs = hem_world_field_data(a->w, a->f_s);
    float *fm = hem_world_field_data(a->w, a->f_vm);
    float *fy = hem_world_field_data(a->w, a->f_yr);
    for (size_t c = 0; c < n; ++c) {
        const int m = fe->emat[c];
        double cu[3] = {0.0, 0.0, 0.0}, cs[6] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0}, von = 0.0;
        if (m >= 0) {
            const size_t i = c % fe->n[0], j = (c / fe->n[0]) % fe->n[1];
            const size_t k = c / ((size_t)fe->n[0] * fe->n[1]);
            for (int e = 0; e < 8; ++e) {
                const size_t p = (i + (size_t)(e & 1)) +
                                 (size_t)fe->s[1] * (j + (size_t)((e >> 1) & 1)) +
                                 (size_t)fe->s[2] * (k + (size_t)(e >> 2));
                for (int q = 0; q < 3; ++q) {
                    cu[q] += 0.125 * u[(size_t)q * fe->np + p];
                }
            }
            sm_fe_cell_stress(fe, u, c, dT ? dT[c] : 0.0, cs);
            const double d1 = cs[0] - cs[1], d2 = cs[1] - cs[2], d3 = cs[2] - cs[0];
            von = sqrt(0.5 * (d1 * d1 + d2 * d2 + d3 * d3) +
                       3.0 * (cs[3] * cs[3] + cs[4] * cs[4] + cs[5] * cs[5]));
        }
        for (int q = 0; q < 3; ++q) {
            if (fu) {
                fu[(size_t)q * n + c] = (float)cu[q];
            }
            if (fv) {
                fv[(size_t)q * n + c] = 0.0f;
            }
        }
        for (int q = 0; fs && q < 6; ++q) {
            fs[(size_t)q * n + c] = (float)cs[q];
        }
        if (fm) {
            fm[c] = (float)von;
        }
        if (fy) {
            fy[c] = m >= 0 && fe->yield[m] > 0.0 ? (float)(von / fe->yield[m]) : 0.0f;
        }
    }
}

/* The temperature rise of each solid cell and the gravity per cell, from the configuration,
 * the coupled field and the environment. */
static void fe_inputs(Sm *a) {
    const SmFe *fe = &a->fe;
    const float *t = a->f_temp >= 0 ? hem_world_field_data(a->w, a->f_temp) : NULL;
    for (size_t c = 0; c < fe->ncell; ++c) {
        double d = 0.0;
        if (fe->emat[c] >= 0) {
            if (a->cfg.temp_source == SM_TEMP_FIXED) {
                d = a->cfg.temperature - a->cfg.t_ref;
            } else if (t && t[c] > 0.0f) {
                d = (double)t[c] - a->cfg.t_ref;
            }
        }
        a->dT[c] = d;
    }
    const float *gf = a->f_grav >= 0 ? hem_world_field_data(a->w, a->f_grav) : NULL;
    for (size_t c = 0; c < fe->ncell; ++c) {
        for (int q = 0; q < 3; ++q) {
            double v = 0.0;
            if (a->cfg.gravity == SM_GRAVITY_STANDARD) {
                v = q == 2 ? -9.80665 : 0.0;
            } else if (gf) {
                v = gf[(size_t)q * fe->ncell + c];
            }
            a->g[(size_t)q * fe->ncell + c] = v;
        }
    }
}

/* Solve for the current loads and temperatures; the energy bookkeeping follows the straight
 * path from the last solution to this one. */
static int fe_solve(Sm *a, char *err, size_t n) {
    SmFe *fe = &a->fe;
    fe_inputs(a);
    const double *g = a->cfg.gravity != SM_GRAVITY_NONE ? a->g : NULL;
    sm_fe_rhs(fe, 1.0, g, NULL, a->fext);
    sm_fe_rhs(fe, 1.0, g, a->dT, a->b);
    const int rc = a->gfe
                       ? sm_gpu_fe_solve(a->gfe, &a->fe, a->b, a->u, a->cfg.tolerance,
                                         a->cfg.max_iter, &a->last)
                       : sm_fe_solve(fe, a->b, a->u, a->cfg.tolerance, a->cfg.max_iter, &a->last);
    if (rc < 0) {
        snprintf(err, n, "struct: the static solve failed");
        return -1;
    }
    if (rc > 0) {
        HEM_WARN("struct: the static solve stopped at relative residual %.3g after %d "
                 "iterations (tolerance %.3g)",
                 a->last.rel_residual, a->last.iterations, a->cfg.tolerance);
    }
    double we = 0.0;
    for (size_t d = 0; d < fe->ndof; ++d) {
        we += 0.5 * (a->fext_prev[d] + a->fext[d]) * (a->u[d] - a->u_prev[d]);
    }
    a->w_ext += we;
    a->w_th += sm_fe_thermal_work(fe, a->u_prev, a->u, a->dT_prev, a->dT);
    memcpy(a->u_prev, a->u, fe->ndof * sizeof(double));
    memcpy(a->fext_prev, a->fext, fe->ndof * sizeof(double));
    memcpy(a->dT_prev, a->dT, fe->ncell * sizeof(double));
    ++a->solves;
    a->dirty = 0;
    fe_fields(a, a->u, a->dT);
    return 0;
}

/* The shown mode's shape, scaled, into the fields. */
static void modal_fields(Sm *a) {
    const SmFe *fe = &a->fe;
    const int i = a->cfg.mode_shown - 1;
    if (!a->have_modes || i < 0 || i >= a->modes.count) {
        return;
    }
    const double *phi = a->modes.shape + (size_t)i * fe->ndof;
    double big = 0.0;
    for (size_t p = 0; p < fe->np; ++p) {
        const double x = phi[p], y = phi[fe->np + p], z = phi[2 * fe->np + p];
        big = fmax(big, sqrt(x * x + y * y + z * z));
    }
    double want = a->cfg.mode_scale;
    if (!(want > 0.0)) {
        want = 0.0;
        for (int q = 0; q < 3; ++q) {
            want = fmax(want, 0.01 * fe->n[q] * fe->h[q]);
        }
    }
    const double sc = big > 0.0 ? want / big : 0.0;
    for (size_t d = 0; d < fe->ndof; ++d) {
        a->u[d] = sc * phi[d];
    }
    fe_fields(a, a->u, NULL);
}

static int fe_setup(Sm *a, char *err, size_t n) {
    if (sm_fe_init(&a->fe, a->setup, &a->cfg, err, n) != 0) {
        return -1;
    }
    a->have_fe = 1;
    const size_t nd = a->fe.ndof, nc = a->fe.ncell;
    a->u = (double *)calloc(5 * nd + 5 * nc + 1, sizeof(double));
    if (!a->u) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    a->u_prev = a->u + nd;
    a->b = a->u_prev + nd;
    a->fext = a->b + nd;
    a->fext_prev = a->fext + nd;
    a->dT = a->fext_prev + nd;
    a->dT_prev = a->dT + nc;
    a->g = a->dT_prev + nc;
    const int want =
        a->cfg.analysis == SM_STATIC && (a->cfg.device == SM_DEVICE_GPU ||
                                         (a->cfg.device == SM_DEVICE_AUTO && nc >= GPU_AUTO_CELLS));
    if (want) {
        char e2[256] = "";
        a->gfe = sm_gpu_fe_create(&a->fe, e2, sizeof e2);
        if (!a->gfe && a->cfg.device == SM_DEVICE_GPU) {
            snprintf(err, n, "device gpu: %s", e2);
            return -1;
        }
        if (!a->gfe) {
            HEM_INFO("struct: %s; solving on the CPU", e2);
        }
    }
    if (a->cfg.analysis == SM_STATIC) {
        int held = 0;
        for (size_t d = 0; d < nd && !held; ++d) {
            held = a->fe.fixed[d] && a->fe.mass[d % a->fe.np] > 0.0;
        }
        if (!held) {
            snprintf(err, n,
                     "struct: a static analysis needs a support (a fixed or symmetry face, or a "
                     "held object): nothing holds the body in place");
            return -1;
        }
    }
    if (a->cfg.analysis == SM_MODAL) {
        if (sm_fe_modes(&a->fe, a->cfg.modes, 1e-9, 200, &a->modes, err, n) != 0) {
            return -1;
        }
        a->have_modes = 1;
        if (!a->modes.converged) {
            HEM_WARN("struct: the modes did not converge in %d iterations", a->modes.iterations);
        }
        modal_fields(a);
        return 0;
    }
    return fe_solve(a, err, n);
}

static int sm_setup_cb(void *st, HemWorld *w, char *err, size_t n) {
    Sm *a = (Sm *)st;
    HemFieldInfo fi;
    if (hem_world_field_info(w, a->f_u, &fi) != 0) {
        snprintf(err, n, "no displacement field");
        return -1;
    }
    double sc[3];
    hem_world_get_unit_scales(w, a->self, sc);
    if (sc[0] != 1.0 || sc[1] != 1.0 || sc[2] != 1.0) {
        snprintf(err, n, "structures work in SI units: leave 'units' out");
        return -1;
    }
    const HemGridSpec *g = hem_world_region_grid(w, fi.region);
    if (!a->setup->cell_mat) {
        SmSetup *s = sm_setup_from_json(a->setup->json, g, err, n);
        if (!s) {
            return -1;
        }
        sm_setup_free(a->setup);
        a->setup = s;
    } else {
        for (int k = 0; k < 3; ++k) {
            if (a->setup->grid.n[k] != g->n[k] ||
                fabs(a->setup->grid.cell[k] - g->cell[k]) > 1e-9 * g->cell[k]) {
                snprintf(err, n, "the prepared grid does not match the region's");
                return -1;
            }
        }
    }
    if (a->cfg.analysis != SM_DYNAMIC) {
        return fe_setup(a, err, n);
    }
    if (sm_model_init(&a->m, a->setup, &a->cfg, err, n) != 0) {
        return -1;
    }
    a->have_model = 1;
    if (sm_state_alloc(&a->st, &a->m) != 0) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    const size_t ns = (size_t)(a->cfg.nsrc ? a->cfg.nsrc : 1);
    a->amp_v_prev = (double *)calloc(2 * ns + 3 * (size_t)(a->m.ntarget + 1), sizeof(double));
    a->ser = (Series *)calloc(a->cfg.nprobe ? (size_t)a->cfg.nprobe : 1, sizeof(Series));
    if (!a->amp_v_prev || !a->ser) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    a->amp_s_prev = a->amp_v_prev + ns;
    a->rec_prev = a->amp_s_prev + ns;
    if (start_gpu(a, err, n) != 0) {
        return -1;
    }
    return write_fields(a);
}

static double sm_stable(void *st) {
    (void)st;
    return 0.0; /* the module sub-steps on its own fixed step */
}

static void append(Sm *a, int i, const double vel[3], const double disp[3]) {
    Series *s = &a->ser[i];
    if ((long)s->count >= a->cfg.max_samples) {
        if (!a->dropped) {
            HEM_WARN("struct: probe '%s' holds max_samples (%ld) samples; later ones are dropped",
                     a->cfg.probe[i].name, a->cfg.max_samples);
            a->dropped = 1;
        }
        return;
    }
    if (s->count == s->cap) {
        const size_t cap = s->cap ? 2 * s->cap : 1024;
        double *nx = (double *)realloc(s->x, 6 * cap * sizeof(double));
        if (!nx) {
            return;
        }
        s->x = nx;
        s->cap = cap;
    }
    memcpy(s->x + 6 * s->count, vel, 3 * sizeof(double));
    memcpy(s->x + 6 * s->count + 3, disp, 3 * sizeof(double));
    ++s->count;
}

static int cpu_steps(Sm *a, long count) {
    const SmModel *m = &a->m;
    const int ns = a->cfg.nsrc;
    double *amp = (double *)calloc(2 * (size_t)(ns ? ns : 1), sizeof(double));
    if (!amp) {
        return -1;
    }
    double *av = amp, *as = amp + (ns ? ns : 1);
    for (long s = 0; s < count; ++s) {
        const double tn = (double)a->steps * m->dt;
        sm_source_values(&a->cfg, tn, m->dt, av, as);
        sm_cpu_step(m, &a->st, av, a->amp_v_prev, as, a->amp_s_prev, &a->e_in);
        memcpy(a->amp_v_prev, av, (size_t)ns * sizeof(double));
        memcpy(a->amp_s_prev, as, (size_t)ns * sizeof(double));
        ++a->steps;
        for (int i = 0; i < a->cfg.nprobe; ++i) {
            double vel[3], disp[3];
            sm_probe_value(m, &a->st, i, vel, disp);
            append(a, i, vel, disp);
        }
    }
    free(amp);
    return 0;
}

/* The energy the sources put in over one GPU step, from the targets' values before (rec_prev)
 * and after (r) and the sources' values (exactly as sm_cpu_step counts it). */
static void gpu_work(Sm *a, const float *r, const double *av, const double *as) {
    const SmModel *m = &a->m;
    for (int t = 0; t < m->ntarget; ++t) {
        const SmTarget *tg = &m->target[t];
        double *prev = a->rec_prev + 3 * (size_t)t;
        const double now[3] = {r[3 * (size_t)t], r[3 * (size_t)t + 1], r[3 * (size_t)t + 2]};
        double inc[3] = {0.0, 0.0, 0.0}, before = 0.0;
        for (uint32_t c = 0; c < tg->count; ++c) {
            const SmContribution *k = &m->contrib[tg->first + c];
            if (tg->comp < 3) {
                inc[0] += k->w[0] * av[k->source];
                before += k->w[0] * a->amp_v_prev[k->source];
            } else {
                const double dM = as[k->source] - a->amp_s_prev[k->source];
                for (int q = 0; q < 3; ++q) {
                    inc[q] += k->w[q] * dM;
                }
            }
        }
        if (tg->comp < 3) {
            a->e_in += 0.5 * m->vol / m->irho[tg->comp][tg->index] * prev[0] * (inc[0] + before);
        } else if (tg->comp == 3) {
            /* 1/2 V inc . S (sigma^(n-1/2) + sigma^(n+1/2)): before is the last record */
            const double lam = m->lam[tg->index], mu = m->mu[tg->index];
            const double E = mu * (3.0 * lam + 2.0 * mu) / (lam + mu);
            const double nu = lam / (2.0 * (lam + mu));
            double w = 0.0;
            for (int q = 0; q < 3; ++q) {
                const double sum = prev[q] + now[q];
                const double oth =
                    prev[(q + 1) % 3] + now[(q + 1) % 3] + prev[(q + 2) % 3] + now[(q + 2) % 3];
                w += inc[q] * (sum - nu * oth) / E;
            }
            a->e_in += 0.5 * m->vol * w;
        } else {
            a->e_in += 0.5 * m->vol * inc[0] * (prev[0] + now[0]) / m->mue[tg->comp - 4][tg->index];
        }
        memcpy(prev, now, sizeof now);
    }
}

static int gpu_steps(Sm *a, long count, char *err, size_t n) {
    const SmModel *m = &a->m;
    const int ns = a->cfg.nsrc;
    const size_t nsz = (size_t)(ns ? ns : 1);
    const uint32_t cap = sm_gpu_steps_cap(a->gpu), stride = sm_gpu_stride(a->gpu);
    float *amp = (float *)calloc((size_t)cap * 2 * nsz, sizeof(float));
    double *av = (double *)calloc(2 * nsz * cap, sizeof(double));
    float *rec = (float *)calloc((size_t)cap * (stride ? stride : 1), sizeof(float));
    int rc = amp && av && rec ? 0 : -1;
    if (rc) {
        snprintf(err, n, "out of memory");
    }
    while (rc == 0 && count > 0) {
        const int steps = count > (long)cap ? (int)cap : (int)count;
        for (int s = 0; s < steps; ++s) {
            const double tn = (double)(a->steps + s) * m->dt;
            double *v = av + (size_t)s * 2 * nsz, *sv = v + nsz;
            sm_source_values(&a->cfg, tn, m->dt, v, sv);
            const double *sp = s > 0 ? sv - 2 * nsz : a->amp_s_prev;
            for (int k = 0; k < ns; ++k) {
                amp[((size_t)s * nsz + (size_t)k) * 2] = (float)v[k];
                amp[((size_t)s * nsz + (size_t)k) * 2 + 1] = (float)(sv[k] - sp[k]);
            }
        }
        rc = sm_gpu_run(a->gpu, m, steps, amp, rec, err, n);
        for (int s = 0; rc == 0 && s < steps; ++s) {
            const float *r = rec + (size_t)s * stride;
            const double *v = av + (size_t)s * 2 * nsz, *sv = v + nsz;
            for (int i = 0; i < a->cfg.nprobe; ++i) {
                const double vel[3] = {r[6 * i], r[6 * i + 1], r[6 * i + 2]};
                const double disp[3] = {r[6 * i + 3], r[6 * i + 4], r[6 * i + 5]};
                append(a, i, vel, disp);
            }
            gpu_work(a, r + 6 * (size_t)a->cfg.nprobe, v, sv);
            memcpy(a->amp_v_prev, v, (size_t)ns * sizeof(double));
            memcpy(a->amp_s_prev, sv, (size_t)ns * sizeof(double));
        }
        a->steps += steps;
        count -= steps;
    }
    a->synced = 0;
    free(amp);
    free(av);
    free(rec);
    return rc;
}

static int sm_advance(void *st, HemWorld *w, double t, double dt, char *err, size_t n) {
    Sm *a = (Sm *)st;
    (void)w;
    if (a->cfg.analysis != SM_DYNAMIC) {
        return a->cfg.analysis == SM_STATIC && a->dirty ? fe_solve(a, err, n) : 0;
    }
    const double end = t + dt;
    const long target = (long)floor(end / a->m.dt * (1.0 + 1e-12) + 1e-9);
    const long count = target - a->steps;
    if (count <= 0) {
        return 0;
    }
    const int rc = a->gpu ? gpu_steps(a, count, err, n) : cpu_steps(a, count);
    if (rc != 0) {
        if (!err[0]) {
            snprintf(err, n, "out of memory");
        }
        return -1;
    }
    if (write_fields(a) != 0) {
        snprintf(err, n, "GPU read failed");
        return -1;
    }
    return 0;
}

static int sm_accept(void *st, HemWorld *w, int field) {
    Sm *a = (Sm *)st;
    (void)w;
    if (a->cfg.analysis == SM_STATIC && (field == a->f_temp || field == a->f_grav)) {
        a->dirty = 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ checkpoints
 * Blob (doubles): a header, the state, the sources' last values, the targets' last records,
 * then each probe's sample count and samples. */

static size_t small_doubles(const Sm *a) {
    return 2 * (size_t)a->cfg.nsrc + 3 * (size_t)a->m.ntarget;
}

static size_t blob_doubles(const Sm *a) {
    size_t total = BLOB_HEAD + sm_state_doubles(&a->m) + small_doubles(a);
    for (int i = 0; i < a->cfg.nprobe; ++i) {
        total += 1 + 6 * a->ser[i].count;
    }
    return total;
}

/* Static / modal blob (doubles): version, analysis, ndof, ncell, solves, w_ext, w_th, dirty,
 * then u, f_ext and the temperature rise of the last solve. A modal module's state is its
 * set-up: the blob holds the header only. */
#define FE_HEAD 8

static size_t fe_blob_doubles(const Sm *a) {
    return FE_HEAD + (a->cfg.analysis == SM_STATIC ? 2 * a->fe.ndof + a->fe.ncell : 0u);
}

static int fe_checkpoint(Sm *a, void **blob, size_t *size) {
    const size_t total = fe_blob_doubles(a);
    double *b = (double *)calloc(total, sizeof(double));
    if (!b) {
        return -1;
    }
    b[0] = BLOB_VERSION;
    b[1] = (double)a->cfg.analysis;
    b[2] = (double)a->fe.ndof;
    b[3] = (double)a->fe.ncell;
    b[4] = (double)a->solves;
    b[5] = a->w_ext;
    b[6] = a->w_th;
    b[7] = (double)a->dirty;
    if (a->cfg.analysis == SM_STATIC) {
        memcpy(b + FE_HEAD, a->u, a->fe.ndof * sizeof(double));
        memcpy(b + FE_HEAD + a->fe.ndof, a->fext_prev, a->fe.ndof * sizeof(double));
        memcpy(b + FE_HEAD + 2 * a->fe.ndof, a->dT_prev, a->fe.ncell * sizeof(double));
    }
    *blob = b;
    *size = total * sizeof(double);
    return 0;
}

static int fe_restore(Sm *a, const void *blob, size_t size) {
    double head[FE_HEAD];
    if (size != fe_blob_doubles(a) * sizeof(double)) {
        return -1;
    }
    memcpy(head, blob, sizeof head);
    if (head[0] != BLOB_VERSION || head[1] != (double)a->cfg.analysis ||
        head[2] != (double)a->fe.ndof || head[3] != (double)a->fe.ncell ||
        !hem_ckpt_count_ok(head[4], (double)LONG_MAX) || (head[7] != 0.0 && head[7] != 1.0)) {
        return -1;
    }
    a->solves = (long)head[4];
    a->w_ext = head[5];
    a->w_th = head[6];
    a->dirty = (int)head[7];
    if (a->cfg.analysis == SM_STATIC) {
        const unsigned char *p = (const unsigned char *)blob + FE_HEAD * sizeof(double);
        memcpy(a->u, p, a->fe.ndof * sizeof(double));
        memcpy(a->u_prev, a->u, a->fe.ndof * sizeof(double));
        memcpy(a->fext_prev, p + a->fe.ndof * sizeof(double), a->fe.ndof * sizeof(double));
        memcpy(a->dT_prev, p + 2 * a->fe.ndof * sizeof(double), a->fe.ncell * sizeof(double));
        memcpy(a->dT, a->dT_prev, a->fe.ncell * sizeof(double));
        fe_fields(a, a->u, a->dT);
    } else {
        modal_fields(a);
    }
    return 0;
}

static int sm_checkpoint(void *st, void **blob, size_t *size) {
    Sm *a = (Sm *)st;
    if (a->cfg.analysis != SM_DYNAMIC) {
        return fe_checkpoint(a, blob, size);
    }
    if (pull_state(a) != 0) {
        return -1;
    }
    const size_t total = blob_doubles(a);
    double *b = (double *)calloc(total, sizeof(double));
    if (!b) {
        return -1;
    }
    b[0] = BLOB_VERSION;
    b[1] = (double)a->m.np;
    b[2] = (double)sm_state_doubles(&a->m);
    b[3] = (double)a->steps;
    b[4] = a->e_in;
    b[5] = a->m.dt;
    b[6] = (double)a->cfg.nprobe;
    b[7] = a->gpu ? 1.0 : 0.0;
    b[8] = (double)a->cfg.nsrc;
    b[9] = (double)a->m.ntarget;
    double *p = b + BLOB_HEAD;
    memcpy(p, a->st.v, sm_state_doubles(&a->m) * sizeof(double));
    p += sm_state_doubles(&a->m);
    memcpy(p, a->amp_v_prev, small_doubles(a) * sizeof(double));
    p += small_doubles(a);
    for (int i = 0; i < a->cfg.nprobe; ++i) {
        const Series *s = &a->ser[i];
        *p++ = (double)s->count;
        memcpy(p, s->x, 6 * s->count * sizeof(double));
        p += 6 * s->count;
    }
    *blob = b;
    *size = total * sizeof(double);
    return 0;
}

static int sm_restore(void *st, const void *blob, size_t size) {
    Sm *a = (Sm *)st;
    if (a->cfg.analysis != SM_DYNAMIC) {
        return fe_restore(a, blob, size);
    }
    const unsigned char *src = (const unsigned char *)blob;
    double head[BLOB_HEAD];
    if (size < BLOB_HEAD * sizeof(double)) {
        return -1;
    }
    memcpy(head, src, sizeof head);
    if (head[0] != BLOB_VERSION || head[1] != (double)a->m.np ||
        head[2] != (double)sm_state_doubles(&a->m) || head[5] != a->m.dt ||
        head[6] != (double)a->cfg.nprobe || head[7] != (a->gpu ? 1.0 : 0.0) ||
        head[8] != (double)a->cfg.nsrc || head[9] != (double)a->m.ntarget ||
        !hem_ckpt_count_ok(head[3], (double)LONG_MAX)) {
        return -1;
    }
    const size_t base = BLOB_HEAD + sm_state_doubles(&a->m) + small_doubles(a);
    size_t at = base;
    for (int i = 0; i < a->cfg.nprobe; ++i) {
        double cnt;
        if ((at + 1) * sizeof(double) > size) {
            return -1;
        }
        memcpy(&cnt, src + at * sizeof(double), sizeof cnt);
        if (!(cnt >= 0.0) || cnt > (double)size || cnt != floor(cnt)) {
            return -1;
        }
        at += 1 + 6 * (size_t)cnt;
    }
    if (at * sizeof(double) != size) {
        return -1;
    }
    a->steps = (long)head[3];
    a->e_in = head[4];
    const unsigned char *p = src + BLOB_HEAD * sizeof(double);
    memcpy(a->st.v, p, sm_state_doubles(&a->m) * sizeof(double));
    p += sm_state_doubles(&a->m) * sizeof(double);
    memcpy(a->amp_v_prev, p, small_doubles(a) * sizeof(double));
    p += small_doubles(a) * sizeof(double);
    for (int i = 0; i < a->cfg.nprobe; ++i) {
        Series *s = &a->ser[i];
        double cnt;
        memcpy(&cnt, p, sizeof cnt);
        p += sizeof(double);
        const size_t c = (size_t)cnt;
        if (c > s->cap) {
            double *nx = (double *)realloc(s->x, 6 * (c ? c : 1) * sizeof(double));
            if (!nx) {
                return -1;
            }
            s->x = nx;
            s->cap = c;
        }
        memcpy(s->x, p, 6 * c * sizeof(double));
        p += 6 * c * sizeof(double);
        s->count = c;
    }
    if (a->gpu) {
        if (sm_gpu_set_state(a->gpu, &a->m, &a->st) != 0) {
            return -1;
        }
        a->synced = 1;
    }
    return write_fields(a);
}

static void sm_stats(void *st, HemModuleStats *o) {
    Sm *a = (Sm *)st;
    if (a->cfg.analysis != SM_DYNAMIC) {
        if (a->cfg.analysis == SM_STATIC && a->have_fe) {
            o->energy_stored = sm_fe_energy(&a->fe, a->u, a->dT_prev);
            o->energy_in = a->w_ext + a->w_th;
            o->energy_lost = o->energy_in - o->energy_stored;
            o->bytes = (double)(5 * a->fe.ndof + 5 * a->fe.ncell) * sizeof(double);
            o->steps = a->solves;
        }
        return;
    }
    if (!a->have_model || pull_state(a) != 0) {
        return;
    }
    o->energy_stored = sm_energy(&a->m, &a->st);
    o->energy_in = a->e_in;
    o->energy_lost = a->e_in - o->energy_stored;
    o->bytes = (double)sm_state_doubles(&a->m) * sizeof(double);
    o->steps = a->steps;
}

/* ------------------------------------------------------------------ reports */

static void fe_report(Sm *a, SmReport *out) {
    const size_t n = a->fe.ncell;
    const float *fu = hem_world_field_data(a->w, a->f_u);
    const float *fm = hem_world_field_data(a->w, a->f_vm);
    for (size_t c = 0; c < n; ++c) {
        const double x = fu ? fu[c] : 0.0, y = fu ? fu[n + c] : 0.0, z = fu ? fu[2 * n + c] : 0.0;
        out->u_max = fmax(out->u_max, sqrt(x * x + y * y + z * z));
        out->vm_max = fmax(out->vm_max, fm ? (double)fm[c] : 0.0);
        out->active += a->fe.emat[c] >= 0;
    }
    /* the nodes: the largest displacement exactly */
    for (size_t p = 0; p < a->fe.np; ++p) {
        const double x = a->u[p], y = a->u[a->fe.np + p], z = a->u[2 * a->fe.np + p];
        out->u_max = fmax(out->u_max, sqrt(x * x + y * y + z * z));
    }
    out->analysis = a->cfg.analysis;
    out->steps = a->solves;
    out->on_gpu = a->gfe != NULL;
    out->iterations = a->last.iterations;
    out->residual = a->last.rel_residual;
    if (a->cfg.analysis == SM_STATIC) {
        out->energy_stored = sm_fe_energy(&a->fe, a->u, a->dT_prev);
        out->energy_in = a->w_ext + a->w_th;
        out->energy_lost = out->energy_in - out->energy_stored;
    }
}

int sm_module_report(void *state, SmReport *out) {
    Sm *a = (Sm *)state;
    memset(out, 0, sizeof *out);
    if (a && a->cfg.analysis != SM_DYNAMIC) {
        if (!a->have_fe) {
            return -1;
        }
        fe_report(a, out);
        return 0;
    }
    if (!a || !a->have_model || pull_state(a) != 0) {
        return -1;
    }
    out->analysis = a->cfg.analysis;
    out->time = (double)a->steps * a->m.dt;
    out->dt = a->m.dt;
    out->steps = a->steps;
    for (size_t q = 0; q < a->m.ncell; ++q) {
        double u[3], v[3], s[6], vm;
        sm_cell_values(&a->m, &a->st, q, u, v, s, &vm);
        out->u_max = fmax(out->u_max, sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]));
        out->v_max = fmax(out->v_max, sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
        out->vm_max = fmax(out->vm_max, vm);
    }
    out->energy_stored = sm_energy(&a->m, &a->st);
    out->energy_in = a->e_in;
    out->energy_lost = a->e_in - out->energy_stored;
    out->cp_max = a->m.cp_max;
    out->cs_min = a->m.cs_min;
    out->on_gpu = a->gpu != NULL;
    out->active = a->m.active;
    out->nprobe = a->cfg.nprobe;
    out->nsrc = a->cfg.nsrc;
    out->samples = a->cfg.nprobe ? a->ser[0].count : 0;
    return 0;
}

int sm_module_probe_find(void *state, const char *name) {
    const Sm *a = (const Sm *)state;
    for (int i = 0; a && name && i < a->cfg.nprobe; ++i) {
        if (strcmp(a->cfg.probe[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

const double *sm_module_probe_series(void *state, int probe, size_t *count, double *dt) {
    const Sm *a = (const Sm *)state;
    if (!a || !a->have_model || probe < 0 || probe >= a->cfg.nprobe) {
        *count = 0;
        return NULL;
    }
    *count = a->ser[probe].count;
    if (dt) {
        *dt = a->m.dt;
    }
    return a->ser[probe].x;
}

double sm_module_face_mean(void *state, int axis, double at, int c) {
    Sm *a = (Sm *)state;
    if (!a || !a->have_fe || axis < 0 || axis > 2 || c < 0 || c > 2) {
        return NAN;
    }
    const SmFe *fe = &a->fe;
    const HemGridSpec *g = &a->setup->grid;
    long k = lround((at - g->origin[axis]) / g->cell[axis]);
    k = k < 0 ? 0 : (k > (long)fe->n[axis] ? (long)fe->n[axis] : k);
    double sum = 0.0;
    long cnt = 0;
    for (uint32_t z = 0; z <= fe->n[2]; ++z) {
        for (uint32_t y = 0; y <= fe->n[1]; ++y) {
            for (uint32_t x = 0; x <= fe->n[0]; ++x) {
                const uint32_t ijk[3] = {x, y, z};
                if ((long)ijk[axis] != k) {
                    continue;
                }
                const size_t p = x + (size_t)fe->s[1] * y + (size_t)fe->s[2] * z;
                if (fe->mass[p] > 0.0) {
                    sum += a->u[(size_t)c * fe->np + p];
                    ++cnt;
                }
            }
        }
    }
    return cnt ? sum / (double)cnt : NAN;
}

double sm_module_mean_stress(void *state, int c) {
    Sm *a = (Sm *)state;
    if (!a || !a->have_fe || c < 0 || c > 5) {
        return NAN;
    }
    double sum = 0.0;
    long cnt = 0;
    for (size_t q = 0; q < a->fe.ncell; ++q) {
        if (a->fe.emat[q] >= 0) {
            double s6[6];
            sm_fe_cell_stress(&a->fe, a->u, q, a->dT_prev[q], s6);
            sum += s6[c];
            ++cnt;
        }
    }
    return cnt ? sum / (double)cnt : NAN;
}

const double *sm_module_frequencies(void *state, int *count) {
    Sm *a = (Sm *)state;
    *count = 0;
    if (!a || !a->have_modes) {
        return NULL;
    }
    *count = a->modes.count;
    return a->modes.freq;
}

const SmModes *sm_module_modes(void *state) {
    Sm *a = (Sm *)state;
    return a && a->have_modes ? &a->modes : NULL;
}

int sm_module_show_mode(void *state, int mode) {
    Sm *a = (Sm *)state;
    if (!a || !a->have_modes || mode < 1 || mode > a->modes.count) {
        return -1;
    }
    if (a->cfg.mode_shown != mode) {
        a->cfg.mode_shown = mode;
        modal_fields(a);
    }
    return 0;
}

const int *sm_module_cell_materials(void *state) {
    const Sm *a = (const Sm *)state;
    return a && a->setup ? a->setup->cell_mat : NULL;
}

void *sm_world_module(HemWorld *w, int module, const char **name) {
    if (!w || module < 0 || module >= w->nmodules || w->module[module].cls.create != sm_create) {
        return NULL;
    }
    if (name) {
        *name = w->module[module].name;
    }
    return w->module[module].state;
}

const SmModel *sm_module_model(void *state) {
    const Sm *a = (const Sm *)state;
    return a && a->have_model ? &a->m : NULL;
}

const SmConfig *sm_module_config(void *state) {
    const Sm *a = (const Sm *)state;
    return a ? &a->cfg : NULL;
}

const HemModuleClass hem_struct_module = {
    HEM_MODULE_CLASS_HEADER, .name = "struct",     .create = sm_create,
    .declare = sm_declare,   .setup = sm_setup_cb, .stable_dt = sm_stable,
    .advance = sm_advance,   .accept = sm_accept,  .checkpoint = sm_checkpoint,
    .restore = sm_restore,   .stats = sm_stats,    .destroy = sm_destroy};
