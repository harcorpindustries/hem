/*
 * The particle module of the world engine ("lagrangian", particles.h): fields deposited from
 * the store, the carrier velocity, density and gravity read from couplings and the environment,
 * the droplets' drag on the carrier published as a force density, sources, recorded frames for
 * replay, checkpoints and the budgets, around the step in particles_core.c (CPU) and
 * particles_gpu.c (GPU).
 *
 * Two-way coupling (a coupling takes force_density): every step each cell's droplets and its
 * fluid relax together exactly (pt_cpu_exchange, the GPU's pt_exchange), the fluid's velocity
 * being the carrier field plus the impulse published and not handed over yet plus this window's,
 * divided by the cell's fluid mass. Each window's impulses on the carrier, summed per cell, are
 * published at its end as force_density = impulse / (cell volume x window length); the coupling
 * hands it to the fluid for the next window, which therefore receives exactly the impulse the
 * droplets lost (with windows of one length). Stable at any mass loading.
 */
#include "particles/particles.h"

#include "hem/hem.h"
#include "world/world_internal.h"

#include <cJSON.h>

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLOB_VERSION                                                                               \
    6.0 /* 2: the published force density after the counts (droplets); 3: and the impulse          \
           published last; 4: mpm side arrays after the store, frames of 7 channels; 5: sph side   \
           arrays (density, pressure) last, frames of 9 channels; 6: the grains (dem) after the    \
           side arrays and the grains' sums after the droplets', frames of PT_FRAME_CHANNELS 11 */
#define BLOB_HEAD    24
#define GPU_AUTO_CAP 65536 /* device "auto": the GPU from this capacity on */
#define STANDARD_G   9.80665

typedef struct Pt {
    PtSetup *setup; /* owned */
    PtConfig cfg;
    HemWorld *w;
    int self;
    int f_nd, f_md, f_vf, f_vel, f_carrier, f_grav, f_force, f_crho;
    int droplets; /* a species is a droplet or a grain with drag: force_density is published */
    int dem;      /* a species is a grain */
    long nsub;    /* sub-steps per time_step (the grains' and SPH's limits; else 1) */
    double dem_tc, dem_tr, dem_vi;
    double dem_acc[4]; /* losses to damping, friction, the drag's work, slots that did not fit */
    double budget_ref; /* the grains' energy budget at the reference */
    long budget_count; /* injected + removed + dropped at the reference (-1: none yet) */
    int force_open;    /* drag impulses summed in the window not published yet */
    double force_win;  /* s: the window they were summed over */
    double carrier_impulse[3], carrier_force[3];
    const HemGridSpec *grid;
    double origin[3];
    size_t ncell;
    double vol;
    PtStep st;
    PtStore store;
    PtWork work;
    int have_store;
    PtGpu *gpu;
    int synced; /* the host store is the GPU's */
    float *dep;
    int dep_fresh;
    long steps;
    uint32_t next_id;
    double carry[PT_MAX_SOURCES];
    long injected[PT_MAX_SPECIES], removed[PT_MAX_SPECIES], dropped;
    PtFrame *frames;
    int nframes, frames_full;
    double last_record;
    int have_gu;
    double gu[3]; /* uniform gravity (potential energy) */
    double dt_sph;
} Pt;

static int is_setup(const void *config) {
    const char *c = (const char *)config;
    return c[0] == 'L' && c[1] == 'A' && c[2] == 'G' && c[3] == 'R';
}

static char *dup_text(const char *s) {
    const size_t n = strlen(s ? s : "");
    char *d = (char *)malloc(n + 1);
    if (d) {
        memcpy(d, s ? s : "", n + 1);
    }
    return d;
}

void hem_lagrangian_release_config(void *config) {
    PtSetup *s = (PtSetup *)config;
    if (s) {
        free(s->json);
        free(s);
    }
}

void *hem_lagrangian_prepare_config(const HemScene *sc, const HemPhysicsSpec *p,
                                    const HemGridSpec *g, char *err, size_t n) {
    (void)g;
    PtSetup *s = (PtSetup *)calloc(1, sizeof *s);
    if (!s || !(s->json = dup_text(p->config))) {
        free(s);
        snprintf(err, n, "out of memory");
        return NULL;
    }
    memcpy(s->magic, PT_MAGIC, 4);
    if (sc && sc->world) {
        char want[HEM_FIELD_NAME_MAX];
        snprintf(want, sizeof want, "%s.carrier_velocity", p->name);
        for (int i = 0; i < sc->world->n_couplings; ++i) {
            s->coupled_carrier |= strcmp(sc->world->couplings[i].to, want) == 0;
        }
        snprintf(want, sizeof want, "%s.carrier_density", p->name);
        for (int i = 0; i < sc->world->n_couplings; ++i) {
            s->coupled_density |= strcmp(sc->world->couplings[i].to, want) == 0;
        }
        snprintf(want, sizeof want, "%s.force_density", p->name);
        for (int i = 0; i < sc->world->n_couplings; ++i) {
            s->coupled_force |= strcmp(sc->world->couplings[i].from, want) == 0;
        }
    }
    return s;
}

static void free_frames(Pt *a) {
    for (int i = 0; i < a->nframes; ++i) {
        free(a->frames[i].data);
        free(a->frames[i].id);
    }
    free(a->frames);
    a->frames = NULL;
    a->nframes = 0;
}

static void pt_destroy(void *state) {
    Pt *a = (Pt *)state;
    if (!a) {
        return;
    }
    pt_gpu_destroy(a->gpu);
    if (a->have_store) {
        pt_store_free(&a->store);
        pt_work_free(&a->work);
    }
    free(a->dep);
    free_frames(a);
    hem_lagrangian_release_config(a->setup);
    free(a);
}

static int pt_create(HemWorld *w, int self, const void *config, void **state, char *err, size_t n) {
    if (!config) {
        snprintf(err, n, "no configuration");
        return -1;
    }
    Pt *a = (Pt *)calloc(1, sizeof *a);
    if (!a) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    a->w = w;
    a->self = self;
    a->setup = (PtSetup *)calloc(1, sizeof *a->setup);
    if (a->setup) {
        memcpy(a->setup->magic, PT_MAGIC, 4);
        const PtSetup *in = is_setup(config) ? (const PtSetup *)config : NULL;
        a->setup->json = dup_text(in ? in->json : (const char *)config);
        a->setup->coupled_carrier = in ? in->coupled_carrier : 0;
        a->setup->coupled_density = in ? in->coupled_density : 0;
        a->setup->coupled_force = in ? in->coupled_force : 0;
    }
    if (!a->setup || !a->setup->json) {
        snprintf(err, n, "out of memory");
        pt_destroy(a);
        return -1;
    }
    if (pt_config_parse(a->setup->json, &a->cfg, err, n) != 0) {
        pt_destroy(a);
        return -1;
    }
    for (int k = 0; k < a->cfg.nspecies; ++k) {
        const PtSpecies *sp = &a->cfg.species[k];
        a->droplets |=
            sp->method == PT_DROPLET || (sp->method == PT_DEM && sp->drag != PT_DRAG_NONE);
        a->dem |= sp->method == PT_DEM;
    }
    a->nsub = 1;
    a->budget_count = -1;
    *state = a;
    return 0;
}

static int pt_declare(void *st, HemWorld *w, int self, char *err, size_t n) {
    Pt *a = (Pt *)st;
    a->f_nd = hem_world_provide(w, self, "number_density", "1/m^3", HEM_LOC_CELL, 1);
    a->f_md = hem_world_provide(w, self, "mass_density", "kg/m^3", HEM_LOC_CELL, 1);
    a->f_vf = hem_world_provide(w, self, "volume_fraction", "1", HEM_LOC_CELL, 1);
    a->f_vel = hem_world_provide(w, self, "velocity", "m/s", HEM_LOC_CELL, 3);
    a->f_carrier = a->f_grav = a->f_force = a->f_crho = -1;
    if (a->droplets) {
        a->f_force = hem_world_provide(w, self, "force_density", "N/m^3", HEM_LOC_CELL, 3);
        if (a->f_force < 0) {
            snprintf(err, n, "cannot declare force_density");
            return -1;
        }
    }
    if (a->setup->coupled_density) {
        a->f_crho = hem_world_require(w, self, "carrier_density", "kg/m^3", HEM_LOC_CELL, 1);
        if (a->f_crho < 0) {
            snprintf(err, n, "cannot require carrier_density");
            return -1;
        }
    }
    if (a->cfg.gravity == PT_GRAVITY_ENVIRONMENT) {
        a->f_grav = hem_world_require(w, self, "gravity", "m/s^2", HEM_LOC_CELL, 3);
        if (a->f_grav < 0) {
            snprintf(err, n, "cannot require gravity");
            return -1;
        }
    }
    if (a->setup->coupled_carrier) {
        a->f_carrier = hem_world_require(w, self, "carrier_velocity", "m/s", HEM_LOC_CELL, 3);
        if (a->f_carrier < 0) {
            snprintf(err, n, "cannot require carrier_velocity");
            return -1;
        }
    }
    return a->f_nd < 0 || a->f_md < 0 || a->f_vf < 0 || a->f_vel < 0 ? -1 : 0;
}

/* ------------------------------------------------------------------ fields */

static void fill_fields(Pt *a) {
    float *nd = hem_world_field_data(a->w, a->f_nd);
    float *md = hem_world_field_data(a->w, a->f_md);
    float *vf = hem_world_field_data(a->w, a->f_vf);
    float *vel = hem_world_field_data(a->w, a->f_vel);
    if (!nd || !md || !vf || !vel) {
        return;
    }
    const size_t nc = a->ncell;
    const double iv = 1.0 / a->vol;
    for (size_t c = 0; c < nc; ++c) {
        const float *d = a->dep + c * PT_DEPOSIT;
        nd[c] = (float)((double)d[0] * iv);
        md[c] = (float)((double)d[1] * iv);
        vf[c] = (float)((double)d[9] * iv);
        for (int k = 0; k < 3; ++k) {
            vel[(size_t)k * nc + c] = d[1] > 0.0f ? (float)((double)d[2 + k] / (double)d[1]) : 0.0f;
        }
    }
}

/* Deposits up to date (on the GPU: computed and read back now). */
static int deposits(Pt *a) {
    if (a->dep_fresh) {
        return 0;
    }
    if (a->gpu) {
        if (pt_gpu_deposit(a->gpu, a->dep) != 0) {
            return -1;
        }
    } else {
        pt_cpu_deposit(&a->store, &a->work, &a->st, a->dep);
    }
    a->dep_fresh = 1;
    fill_fields(a);
    return 0;
}

/* Publish the drag impulses summed over the last window as force_density (on the GPU: read
 * back now) and add them to the carrier's budget. */
static int close_force(Pt *a) {
    if (!a->force_open) {
        return 0;
    }
    a->force_open = 0;
    if (a->gpu && pt_gpu_take_force(a->gpu, a->work.facc) != 0) {
        return -1;
    }
    const size_t nc = a->ncell;
    const double k = a->force_win > 0.0 ? 1.0 / (a->vol * a->force_win) : 0.0;
    double sum[3] = {0.0, 0.0, 0.0};
    float *f = a->f_force >= 0 ? hem_world_field_data(a->w, a->f_force) : NULL;
    for (int c = 0; c < 3; ++c) {
        for (size_t q = 0; q < nc; ++q) {
            const double j = a->work.facc[(size_t)c * nc + q];
            sum[c] += j;
            if (f) {
                f[(size_t)c * nc + q] = (float)(j * k);
            }
            a->work.jpub[(size_t)c * nc + q] = a->work.facc[(size_t)c * nc + q];
            a->work.facc[(size_t)c * nc + q] = 0.0f;
        }
        a->carrier_impulse[c] += sum[c];
        a->carrier_force[c] = a->force_win > 0.0 ? sum[c] / a->force_win : 0.0;
    }
    return 0;
}

/* The host store up to date (on the GPU: read back now). */
static int sync_store(Pt *a) {
    if (!a->gpu || a->synced) {
        return 0;
    }
    if (pt_gpu_get_store(a->gpu, &a->store, a->removed, &a->dropped) != 0) {
        return -1;
    }
    a->synced = 1;
    return 0;
}

/* The grains' losses summed per cell (binary32) added to the module's totals (binary64) and
 * started again; the cells' present sums (elastic energy, contacts) stay in work.dtal. */
static int dem_fold(Pt *a) {
    const size_t nc = a->ncell;
    if (a->gpu && pt_gpu_take_dem(a->gpu, a->work.dtal) != 0) {
        return -1;
    }
    for (int k = 0; k < 4; ++k) {
        double sum = 0.0;
        for (size_t c = 0; c < nc; ++c) {
            sum += a->work.dtal[(size_t)k * nc + c];
            a->work.dtal[(size_t)k * nc + c] = 0.0f;
        }
        a->dem_acc[k] += sum;
    }
    return 0;
}

/* ------------------------------------------------------------------ frames */

/* The report measures of mpm particle i of the host store. */
static void mpm_of(const Pt *a, long i, double *mises, double *pres, double *pl, double *J) {
    const size_t cap = (size_t)a->store.cap;
    float F[9];
    for (int k = 0; k < 9; ++k) {
        F[k] = a->store.aux[(size_t)(PT_AUX_F + k) * cap + (size_t)i];
    }
    const float p = a->store.aux[(size_t)PT_AUX_PL * cap + (size_t)i];
    pt_mpm_measures(a->st.mat[a->store.sp[i]], F, p, mises, pres, pl, J);
}

static void record(Pt *a, double time) {
    if (a->nframes >= a->cfg.max_frames) {
        if (!a->frames_full) {
            HEM_WARN("lagrangian: %d frames recorded (max_frames); later ones are dropped",
                     a->cfg.max_frames);
            a->frames_full = 1;
        }
        return;
    }
    if (sync_store(a) != 0) {
        return;
    }
    PtFrame *nf = (PtFrame *)realloc(a->frames, (size_t)(a->nframes + 1) * sizeof *nf);
    if (!nf) {
        return;
    }
    a->frames = nf;
    PtFrame *f = &a->frames[a->nframes];
    memset(f, 0, sizeof *f);
    const long n = a->store.n,
               k = n > a->cfg.record_max ? (n + a->cfg.record_max - 1) / a->cfg.record_max : 1;
    const long m = n > 0 ? (n + k - 1) / k : 0;
    f->data = (float *)malloc((size_t)(m ? m : 1) * PT_FRAME_CHANNELS * sizeof(float));
    f->id = (uint32_t *)malloc((size_t)(m ? m : 1) * sizeof(uint32_t));
    if (!f->data || !f->id) {
        free(f->data);
        free(f->id);
        return;
    }
    const size_t cap = (size_t)a->store.cap;
    long j = 0;
    for (long i = 0; i < n && j < m; i += k, ++j) {
        float *o = f->data + (size_t)j * PT_FRAME_CHANNELS;
        double s2 = 0.0;
        for (int c = 0; c < 3; ++c) {
            o[c] = (float)(a->origin[c] + (double)a->store.x[(size_t)c * cap + (size_t)i]);
            const double v = a->store.v[(size_t)c * cap + (size_t)i];
            s2 += v * v;
        }
        o[3] = (float)sqrt(s2);
        o[4] = (float)a->store.sp[i];
        o[5] = o[6] = o[7] = o[8] = 0.0f;
        const uint32_t sp = a->store.sp[i];
        if (a->st.method[sp] == PT_MPM && a->store.naux >= PT_MPM_AUX) {
            double mises, pres, pl, J;
            mpm_of(a, i, &mises, &pres, &pl, &J);
            o[5] = (float)pl;
            o[6] = (float)mises;
        }
        if (a->store.rho) {
            o[7] = a->store.rho[i];
            o[8] = a->store.p[i];
        }
        o[9] = o[10] = 0.0f;
        if (a->store.dem) {
            double w2 = 0.0;
            for (int c = 0; c < 3; ++c) {
                const double wc = a->store.dem[(size_t)(1 + c) * cap + (size_t)i];
                w2 += wc * wc;
            }
            int nc = 0;
            for (int k2 = 0; k2 < PT_DEM_SLOTS; ++k2) {
                nc += a->store.cid[(size_t)k2 * cap + (size_t)i] < PT_DEM_WALL0;
            }
            o[9] = (float)sqrt(w2);
            o[10] = (float)nc;
        }
        f->id[j] = a->store.id[i];
    }
    f->n = j;
    f->held = n;
    f->time = time;
    ++a->nframes;
    a->last_record = time;
}

/* ------------------------------------------------------------------ set-up and advance */

static PtInject injection(const Pt *a, int k, uint32_t count) {
    const PtSource *q = &a->cfg.source[k];
    PtInject in;
    memset(&in, 0, sizeof in);
    in.count = count;
    in.first_id = a->next_id;
    in.species = (uint32_t)q->species;
    double box = 1.0, cell = 1.0;
    for (int c = 0; c < 3; ++c) {
        in.lo[c] = (float)(q->lo[c] - a->origin[c]);
        in.ext[c] = (float)(q->hi[c] - q->lo[c]);
        in.vel[c] = (float)q->velocity[c];
        in.spread[c] = (float)q->spread[c];
        in.sites[c] = 1u;
        box *= q->hi[c] - q->lo[c];
        cell *= q->spacing[c];
    }
    /* an mpm particle's volume: its lattice cell, or its share of the box it starts in (the
     * species' particle volume for a point or a source fed only at a rate) */
    in.vol =
        (float)(q->count > 0.0 && box > 0.0 ? box / q->count : a->cfg.species[q->species].volume);
    if (q->fill == PT_FILL_LATTICE) {
        in.lattice = 1u;
        in.vol = (float)cell;
        for (int c = 0; c < 3; ++c) {
            in.sites[c] = pt_lattice_sites(q->hi[c] - q->lo[c], q->spacing[c]);
            in.spacing[c] = (float)q->spacing[c];
        }
    }
    if (a->cfg.species[q->species].method != PT_MPM) {
        in.vol = 0.0f; /* only mpm particles carry a volume */
    }
    const PtMethod m = a->cfg.species[q->species].method;
    in.rho = m == PT_SPH || m == PT_SPH_BOUNDARY ? (float)a->cfg.species[q->species].density : 0.0f;
    in.radius = (float)(0.5 * a->cfg.species[q->species].diameter);
    in.size_spread = (float)q->size_spread;
    return in;
}

static int is_sph_method(PtMethod m) {
    return m == PT_SPH || m == PT_SPH_BOUNDARY;
}

/* SPH set-up: masses from the spacing, the kernel, the sound speed, the bins and the sub-step
 * (gmag: the uniform gravity's magnitude, 0 without). */
static int sph_setup(Pt *a, double gmag, char *err, size_t n) {
    PtStep *s = &a->st;
    const PtSph *q = &a->cfg.sph;
    const HemGridSpec *g = a->grid;
    for (int k = 0; k < a->cfg.nspecies; ++k) {
        s->sph |= is_sph_method(a->cfg.species[k].method);
    }
    if (!s->sph) {
        return 0;
    }
    const double dx = q->spacing, h = q->smoothing * dx;
    const int dims = q->dimensions == 2 ? 2 : 3;
    if (dims == 2 && g->n[1] != 1u) {
        snprintf(err, n,
                 "lagrangian: SPH in two dimensions needs a region one cell deep in y "
                 "(it has %u)",
                 g->n[1]);
        return -1;
    }
    for (int ax = 0; ax < 3; ++ax) {
        if (dims == 2 && ax == 1) {
            continue;
        }
        if (g->cell[ax] < 2.0 * h * (1.0 - 1e-6)) {
            snprintf(err, n,
                     "lagrangian: SPH needs the region's cells (its neighbour bins) at least the "
                     "kernel's reach 2 h = %g m; the cell on %c is %g m (larger cells, a smaller "
                     "sph_smoothing or sph_spacing)",
                     2.0 * h, "xyz"[ax], g -> cell[ax]);
            return -1;
        }
        if (a->cfg.wall[2 * ax] == PT_WALL_PERIODIC && g->n[ax] < 3u) {
            snprintf(err, n,
                     "lagrangian: SPH with periodic faces on %c needs at least 3 cells "
                     "across (it has %u)",
                     "xyz"[ax], g -> n[ax]);
            return -1;
        }
    }
    const double depth = (double)g->n[1] * g->cell[1];
    for (int k = 0; k < a->cfg.nspecies; ++k) {
        PtSpecies *sp = &a->cfg.species[k];
        if (!is_sph_method(sp->method)) {
            continue;
        }
        if (!(sp->density > 0.0)) {
            snprintf(err, n, "lagrangian: SPH species '%s' needs a density above 0", sp->name);
            return -1;
        }
        const double vk = dims == 3 ? dx * dx * dx : dx * dx;
        sp->volume = dims == 3 ? vk : vk * depth;
        sp->mass = sp->density * sp->volume;
        s->mass[k] = (float)sp->mass;
        s->volume[k] = (float)sp->volume;
        s->rho0[k] = (float)sp->density;
        s->kmass[k] = (float)(sp->density * vk);
    }
    double c0 = q->sound_speed;
    if (c0 <= 0.0) {
        /* ten times the fastest speed the liquid's sources can reach: a column of height H
         * collapses at up to 2 sqrt(g H) (the dam break's front), plus the velocities given */
        double vmax = 0.0;
        for (int k = 0; k < a->cfg.nsource; ++k) {
            const PtSource *src = &a->cfg.source[k];
            if (a->cfg.species[src->species].method != PT_SPH) {
                continue;
            }
            double H = 0.0, v2 = 0.0, s2 = 0.0;
            for (int c = 0; c < 3; ++c) {
                const double e = src->hi[c] - src->lo[c];
                H += gmag > 0.0 ? fabs(e * a->gu[c]) / gmag : 0.0;
                v2 += src->velocity[c] * src->velocity[c];
                s2 += src->spread[c] * src->spread[c];
            }
            const double v = 2.0 * sqrt(gmag * H) + sqrt(v2) + sqrt(s2);
            vmax = v > vmax ? v : vmax;
        }
        c0 = 10.0 * vmax;
        if (!(c0 > 0.0)) {
            snprintf(err, n,
                     "lagrangian: SPH cannot estimate the flow's speed (no gravity, no "
                     "source velocity): set sph_sound_speed");
            return -1;
        }
    }
    s->sh = (float)h;
    s->c0 = (float)c0;
    s->alpha = (float)q->viscosity;
    s->delta = (float)q->diffusion;
    s->summation = q->density == PT_SPH_SUMMATION ? 1u : 0u;
    s->dims = (uint32_t)dims;
    const double pi = 3.14159265358979323846;
    s->norm = (float)(dims == 3 ? 21.0 / (16.0 * pi * h * h * h) : 7.0 / (4.0 * pi * h * h));
    for (int k = 0; k < a->cfg.nspecies; ++k) {
        s->bcoef[k] = (float)(a->cfg.species[k].density * c0 * c0 / 7.0);
    }
    /* the acoustic limit C h / c0 and the force limit 0.25 sqrt(h / g) */
    double lim = q->courant * h / c0;
    if (gmag > 0.0 && 0.25 * sqrt(h / gmag) < lim) {
        lim = 0.25 * sqrt(h / gmag);
    }
    long ns = (long)ceil(a->cfg.dt / lim - 1e-9);
    ns = ns < 1 ? 1 : ns;
    a->nsub = ns > a->nsub ? ns : a->nsub; /* the grains' limit may split it finer */
    a->dt_sph = a->cfg.dt / (double)a->nsub;
    s->dt = (float)a->dt_sph;
    return 0;
}

/* A liquid at rest under uniform gravity: the hydrostatic pressure below the top of each
 * lattice source's particles (slots from..to), and the density of the equation of state. */
static void hydrostatic(Pt *a, long from, long to, int k, double gmag) {
    const PtStore *st = &a->store;
    const int sp = a->cfg.source[k].species;
    if (gmag <= 0.0 || a->cfg.species[sp].method != PT_SPH || to <= from) {
        return;
    }
    const size_t cap = (size_t)st->cap;
    double top = -1e300;
    for (long i = from; i < to; ++i) {
        double hgt = 0.0;
        for (int c = 0; c < 3; ++c) {
            hgt -= a->gu[c] / gmag * (double)st->x[(size_t)c * cap + (size_t)i];
        }
        top = hgt > top ? hgt : top;
    }
    for (int c = 0; c < 3; ++c) {
        top += 0.5 * a->cfg.source[k].spacing[c] * fabs(a->gu[c]) / gmag; /* half a layer */
    }
    const double rho0 = a->cfg.species[sp].density, b = a->st.bcoef[sp];
    for (long i = from; i < to; ++i) {
        double hgt = 0.0;
        for (int c = 0; c < 3; ++c) {
            hgt -= a->gu[c] / gmag * (double)st->x[(size_t)c * cap + (size_t)i];
        }
        const double p = rho0 * gmag * (top - hgt);
        st->rho[i] = (float)(rho0 * pow(1.0 + p / b, 1.0 / 7.0));
        st->p[i] = pt_sph_pressure(st->rho[i], (float)rho0, (float)b);
    }
}

static int pt_setup_cb(void *st, HemWorld *w, char *err, size_t n) {
    Pt *a = (Pt *)st;
    HemFieldInfo fi;
    if (hem_world_field_info(w, a->f_nd, &fi) != 0) {
        snprintf(err, n, "no number_density field");
        return -1;
    }
    double sc[3];
    hem_world_get_unit_scales(w, a->self, sc);
    if (sc[0] != 1.0 || sc[1] != 1.0 || sc[2] != 1.0) {
        snprintf(err, n, "particles work in SI units: leave 'units' out");
        return -1;
    }
    a->grid = hem_world_region_grid(w, fi.region);
    const HemGridSpec *g = a->grid;
    a->ncell = (size_t)g->n[0] * g->n[1] * g->n[2];
    if (a->ncell + 3u > 0x3FFFFFF0u) {
        snprintf(err, n, "the particles' region has too many cells (%zu)", a->ncell);
        return -1;
    }
    a->vol = g->cell[0] * g->cell[1] * g->cell[2];
    PtStep *s = &a->st;
    memset(s, 0, sizeof *s);
    for (int c = 0; c < 3; ++c) {
        a->origin[c] = g->origin[c];
        s->n[c] = g->n[c];
        s->h[c] = (float)g->cell[c];
        s->L[c] = (float)((double)g->n[c] * g->cell[c]);
    }
    /* mpm: the step is at most mpm_cfl cells per crossing of the fastest elastic wave */
    if (a->cfg.wave_speed > 0.0) {
        const double hmin = fmin(g->cell[0], fmin(g->cell[1], g->cell[2]));
        a->cfg.dt_wave = a->cfg.mpm_cfl * hmin / a->cfg.wave_speed;
        a->cfg.dt = fmin(a->cfg.dt_option, a->cfg.dt_wave);
        if (g->n[0] < 5 || g->n[1] < 5 || g->n[2] < 5) {
            snprintf(err, n,
                     "mpm species need at least 5 cells along each axis of the region (two "
                     "layers of wall nodes on each side and one inside)");
            return -1;
        }
    }
    s->dt = (float)a->cfg.dt;
    for (int f = 0; f < 6; ++f) {
        s->wall[f] = (uint32_t)a->cfg.wall[f];
        s->mpm_wall[f] = (uint32_t)a->cfg.mpm_wall[f];
        s->friction[f] = (float)a->cfg.friction[f];
    }
    s->nspecies = a->cfg.nspecies;
    s->rho_f = (float)a->cfg.carrier_density;
    s->mu_f = (float)a->cfg.carrier_viscosity;
    for (int k = 0; k < a->cfg.nspecies; ++k) {
        const PtSpecies *sp = &a->cfg.species[k];
        s->method[k] = (uint32_t)sp->method;
        s->mass[k] = (float)sp->mass;
        s->volume[k] = (float)sp->volume;
        s->drag[k] = (uint32_t)sp->drag;
        s->rho_p[k] = (float)sp->density;
        s->diam[k] = (float)sp->diameter;
        s->tau_s[k] =
            (float)(sp->density * sp->diameter * sp->diameter / (18.0 * a->cfg.carrier_viscosity));
        s->has_mpm |= sp->method == PT_MPM;
        pt_material(sp, s->mat[k]);
    }
    s->two_way = a->droplets && a->setup->coupled_force ? 1u : 0u;
    s->vol = (float)a->vol;
    if (a->dem) {
        /* the neighbours of a grain lie in the 27 bins around its own only when a bin is at
         * least the largest diameter wide */
        double dmax = 0.0;
        for (int k = 0; k < a->cfg.nsource; ++k) {
            const PtSource *q = &a->cfg.source[k];
            const PtSpecies *sp = &a->cfg.species[q->species];
            if (sp->method == PT_DEM) {
                dmax = fmax(dmax, sp->diameter * (1.0 + q->size_spread));
            }
        }
        for (int k = 0; k < a->cfg.nspecies; ++k) {
            if (a->cfg.species[k].method == PT_DEM) {
                dmax = fmax(dmax, a->cfg.species[k].diameter);
            }
        }
        for (int c = 0; c < 3; ++c) {
            if (g->cell[c] < dmax) {
                snprintf(err, n,
                         "lagrangian: grains need cells at least as wide as the largest grain "
                         "(%g m); the region's cells are %g x %g x %g m",
                         dmax, g->cell[0], g->cell[1], g->cell[2]);
                return -1;
            }
            if (a->cfg.wall[2 * c] == PT_WALL_PERIODIC && g->n[c] < 3) {
                snprintf(err, n,
                         "lagrangian: grains on a periodic axis need at least 3 cells across it");
                return -1;
            }
        }
        pt_dem_step_setup(s, &a->cfg, a->origin);
        double L[3] = {s->L[0], s->L[1], s->L[2]};
        a->nsub = pt_dem_substeps(&a->cfg, L, &a->dem_tc, &a->dem_tr, &a->dem_vi);
        s->dt = (float)(a->cfg.dt / (double)a->nsub);
    }
    a->have_gu = 1;
    if (a->cfg.gravity == PT_GRAVITY_STANDARD) {
        s->g[2] = (float)-STANDARD_G;
        a->gu[2] = -STANDARD_G;
    } else if (a->cfg.gravity == PT_GRAVITY_ENVIRONMENT) {
        const HemEnvironment *env = hem_world_environment(w);
        a->have_gu = !env || env->gravity_model != HEM_GRAVITY_POINT_MASS;
        for (int c = 0; env && env->gravity_model == HEM_GRAVITY_UNIFORM && c < 3; ++c) {
            a->gu[c] = env->gravity[c];
        }
    }
    double gmag = 0.0;
    if (a->cfg.gravity != PT_GRAVITY_NONE && a->have_gu) {
        gmag = sqrt(a->gu[0] * a->gu[0] + a->gu[1] * a->gu[1] + a->gu[2] * a->gu[2]);
    }
    if (sph_setup(a, gmag, err, n) != 0) {
        return -1;
    }
    const int naux = (s->has_mpm ? PT_MPM_AUX : 0) + (s->sph ? PT_SPH_AUX : 0);
    a->dep = (float *)calloc(a->ncell * PT_DEPOSIT, sizeof(float));
    if (!a->dep || pt_store_init_aux(&a->store, a->cfg.cap, naux, s->sph) != 0 ||
        (a->dem && pt_store_init_dem(&a->store) != 0)) {
        snprintf(err, n, "out of memory for %ld particles", a->cfg.cap);
        return -1;
    }
    if (pt_work_init_aux(&a->work, a->cfg.cap, a->ncell, naux, s->sph) != 0) {
        pt_store_free(&a->store);
        snprintf(err, n, "out of memory for %ld particles", a->cfg.cap);
        return -1;
    }
    if (a->dem && pt_work_init_dem(&a->work) != 0) {
        pt_work_free(&a->work);
        pt_store_free(&a->store);
        snprintf(err, n, "out of memory for %ld particles", a->cfg.cap);
        return -1;
    }
    a->have_store = 1;
    s->grid = a->work.grid;
    /* the sources' particles at the start, binned where they are (outside the region:
     * removed) */
    for (int k = 0; k < a->cfg.nsource; ++k) {
        const double cnt = a->cfg.source[k].count;
        if (cnt <= 0.0) {
            continue;
        }
        const PtInject in = injection(a, k, (uint32_t)cnt);
        const long from = a->store.n;
        const long added = pt_cpu_inject(&a->store, &in, a->cfg.seed);
        if (in.lattice) {
            hydrostatic(a, from, a->store.n, k, gmag);
        }
        a->injected[in.species] += (long)in.count;
        a->dropped += (long)in.count - added;
        a->next_id += in.count;
    }
    PtStep s0 = *s;
    s0.dt = 0.0f;
    s0.carrier = NULL;
    s0.gravity = NULL;
    s0.carrier_rho = NULL;
    s0.two_way = 0;
    s0.g[0] = s0.g[1] = s0.g[2] = 0.0f;
    s0.grid = NULL; /* mpm particles are only kept inside the grid */
    for (int k = 0; k < s0.nspecies; ++k) {
        if (s0.method[k] != PT_MPM) {
            s0.method[k] = PT_TRACER; /* binned where they are: no motion, no drag */
        }
    }
    pt_cpu_push(&a->store, &s0, &a->work, a->removed);
    pt_cpu_sort(&a->store, &a->work);
    const int want = a->cfg.device == PT_DEVICE_GPU ||
                     (a->cfg.device == PT_DEVICE_AUTO && a->cfg.cap >= GPU_AUTO_CAP);
    if (want) {
        char e2[256] = "";
        a->gpu = pt_gpu_create(a->cfg.cap, s, e2, sizeof e2);
        if (!a->gpu && a->cfg.device == PT_DEVICE_GPU) {
            snprintf(err, n, "device gpu: %s", e2);
            return -1;
        }
        if (a->gpu && (pt_gpu_set_store(a->gpu, &a->store) != 0 || pt_gpu_rebin(a->gpu, s) != 0)) {
            snprintf(err, n, "particle GPU upload failed");
            return -1;
        }
    }
    a->synced = 1;
    a->dep_fresh = 0;
    if (deposits(a) != 0) {
        snprintf(err, n, "particle deposits failed");
        return -1;
    }
    record(a, 0.0);
    return 0;
}

static double pt_stable(void *st) {
    (void)st;
    return 0.0; /* the module sub-steps on its own fixed step */
}

static int pt_advance(void *st, HemWorld *w, double t, double dt, char *err, size_t n) {
    Pt *a = (Pt *)st;
    (void)w;
    const double end = t + dt;
    const long target = (long)floor(end / a->cfg.dt * (1.0 + 1e-12) + 1e-9);
    if (a->droplets) {
        /* the last window's drag is published (if nobody read it yet); this window's starts */
        if (close_force(a) != 0) {
            snprintf(err, n, "lagrangian: GPU read failed");
            return -1;
        }
        a->force_open = 1;
        a->force_win = dt;
        if (a->gpu) {
            hem_world_field_pending(a->w, a->f_force);
            if (a->st.two_way && pt_gpu_set_published(a->gpu, a->work.jpub) != 0) {
                snprintf(err, n, "lagrangian: GPU upload failed");
                return -1;
            }
        }
    }
    if (target <= a->steps) {
        return a->droplets && !a->gpu ? close_force(a) : 0;
    }
    a->st.carrier = a->f_carrier >= 0 ? hem_world_field_data(a->w, a->f_carrier) : NULL;
    a->st.gravity = a->f_grav >= 0 ? hem_world_field_data(a->w, a->f_grav) : NULL;
    a->st.carrier_rho = a->f_crho >= 0 ? hem_world_field_data(a->w, a->f_crho) : NULL;
    if (a->gpu && pt_gpu_set_fields(a->gpu, &a->st) != 0) {
        snprintf(err, n, "lagrangian: GPU upload failed");
        return -1;
    }
    PtInject inj[PT_MAX_SOURCES];
    const PtInject *none = NULL;
    while (a->steps < target) {
        const double ts = (double)a->steps * a->cfg.dt;
        int ninj = 0;
        for (int k = 0; k < a->cfg.nsource; ++k) {
            const PtSource *q = &a->cfg.source[k];
            const int on = q->rate > 0.0 && ts >= q->start && (q->stop <= q->start || ts < q->stop);
            if (!on) {
                continue;
            }
            a->carry[k] += q->rate * a->cfg.dt;
            const double m = floor(a->carry[k]);
            a->carry[k] -= m;
            if (m < 1.0) {
                continue;
            }
            const uint32_t cnt = m > (double)PT_ID_LIMIT - (double)a->next_id
                                     ? PT_ID_LIMIT - a->next_id
                                     : (uint32_t)m;
            inj[ninj] = injection(a, k, cnt);
            a->next_id += cnt;
            a->injected[q->species] += (long)cnt;
            ++ninj;
        }
        /* the sources feed the first sub-step; SPH's and the grains' limits split the step */
        for (long sub = 0; sub < a->nsub; ++sub) {
            const int nin = sub == 0 ? ninj : 0;
            if (a->gpu) {
                if (pt_gpu_step(a->gpu, &a->st, nin ? inj : none, nin, a->cfg.seed) != 0) {
                    snprintf(err, n, "lagrangian: GPU step failed");
                    return -1;
                }
                a->synced = 0;
            } else {
                for (int k = 0; k < nin; ++k) {
                    const long added = pt_cpu_inject(&a->store, &inj[k], a->cfg.seed);
                    a->dropped += (long)inj[k].count - added;
                }
                if (a->st.has_mpm) {
                    /* the grid half reads the cell ranges: new particles binned first */
                    if (nin > 0) {
                        pt_cpu_rebin(&a->store, &a->st, &a->work);
                    }
                    pt_cpu_mpm(&a->store, &a->st, &a->work);
                }
                if (a->st.sph) {
                    pt_cpu_sph(&a->store, &a->st, &a->work);
                }
                if (a->st.two_way) {
                    pt_cpu_exchange(&a->store, &a->st, &a->work);
                }
                pt_cpu_push(&a->store, &a->st, &a->work, a->removed);
                pt_cpu_sort(&a->store, &a->work);
                if (a->droplets) {
                    pt_cpu_force(&a->work);
                }
                if (a->dem) {
                    pt_cpu_dem_forces(&a->store, &a->st, &a->work);
                    pt_cpu_dem_kick(&a->store, &a->st, &a->work);
                }
            }
        }
        ++a->steps;
    }
    if (a->dem && !a->gpu) {
        dem_fold(a);
    }
    if (a->droplets && !a->gpu && close_force(a) != 0) {
        return -1;
    }
    a->dep_fresh = 0;
    if (a->gpu) {
        const int f[4] = {a->f_nd, a->f_md, a->f_vf, a->f_vel};
        for (int k = 0; k < 4; ++k) {
            hem_world_field_pending(a->w, f[k]);
        }
    } else {
        deposits(a);
    }
    const double now = (double)a->steps * a->cfg.dt;
    if (a->cfg.record_interval <= 0.0 ||
        now - a->last_record >= a->cfg.record_interval * (1.0 - 1e-9)) {
        record(a, now);
    }
    return 0;
}

static int pt_provide(void *st, HemWorld *w, int field) {
    (void)w;
    Pt *a = (Pt *)st;
    return field == a->f_force ? close_force(a) : deposits(a);
}

/* ------------------------------------------------------------------ checkpoints
 * Blob: BLOB_HEAD doubles, the injected and removed counts and the sources' carries (doubles),
 * the store (positions and velocities as floats, species and ids as u32), then each frame
 * (time, sample count, held as doubles; its data as floats; its ids as u32). */

typedef struct Buf {
    unsigned char *p;
    size_t n, cap;
    int fail;
} Buf;

static void put(Buf *b, const void *src, size_t bytes) {
    if (b->fail || bytes == 0) {
        return;
    }
    if (b->n + bytes > b->cap) {
        size_t c = b->cap ? b->cap : 4096;
        while (c < b->n + bytes) {
            c *= 2;
        }
        unsigned char *q = (unsigned char *)realloc(b->p, c);
        if (!q) {
            b->fail = 1;
            return;
        }
        b->p = q;
        b->cap = c;
    }
    memcpy(b->p + b->n, src, bytes);
    b->n += bytes;
}

static void put_d(Buf *b, double v) {
    put(b, &v, sizeof v);
}

static int pt_checkpoint(void *st, void **blob, size_t *size) {
    Pt *a = (Pt *)st;
    if (sync_store(a) != 0 || close_force(a) != 0 || (a->dem && dem_fold(a) != 0)) {
        return -1;
    }
    Buf b = {0};
    double head[BLOB_HEAD] = {0};
    head[0] = BLOB_VERSION;
    head[1] = (double)a->steps;
    head[2] = (double)a->store.n;
    head[3] = (double)a->next_id;
    head[4] = (double)a->cfg.cap;
    head[5] = (double)a->cfg.nspecies;
    head[6] = (double)a->cfg.nsource;
    head[7] = (double)a->dropped;
    head[8] = (double)a->nframes;
    head[9] = a->cfg.dt;
    head[10] = (double)a->cfg.seed;
    head[11] = (double)a->ncell;
    head[12] = a->last_record;
    head[13] = (double)a->frames_full;
    head[14] = (double)a->nsub;
    put(&b, head, sizeof head);
    for (int k = 0; k < PT_MAX_SPECIES; ++k) {
        put_d(&b, (double)a->injected[k]);
    }
    for (int k = 0; k < PT_MAX_SPECIES; ++k) {
        put_d(&b, (double)a->removed[k]);
    }
    put(&b, a->carry, sizeof a->carry);
    if (a->droplets) {
        put(&b, a->carrier_impulse, sizeof a->carrier_impulse);
        put(&b, a->carrier_force, sizeof a->carrier_force);
        const float *f = hem_world_field_data(a->w, a->f_force);
        if (!f) {
            free(b.p);
            return -1;
        }
        put(&b, f, 3u * a->ncell * sizeof(float));
        put(&b, a->work.jpub, 3u * a->ncell * sizeof(float));
    }
    if (a->dem) {
        put(&b, a->dem_acc, sizeof a->dem_acc);
        put_d(&b, a->budget_ref);
        put_d(&b, (double)a->budget_count);
        /* the cells' present sums (elastic energy, contacts) */
        put(&b, a->work.dtal + 4u * a->ncell, 4u * a->ncell * sizeof(float));
    }
    const size_t cap = (size_t)a->store.cap, sn = (size_t)a->store.n;
    for (int c = 0; c < 3; ++c) {
        put(&b, a->store.x + (size_t)c * cap, sn * sizeof(float));
    }
    for (int c = 0; c < 3; ++c) {
        put(&b, a->store.v + (size_t)c * cap, sn * sizeof(float));
    }
    put(&b, a->store.sp, sn * sizeof(uint32_t));
    put(&b, a->store.id, sn * sizeof(uint32_t));
    for (int k = 0; k < a->store.naux; ++k) {
        put(&b, a->store.aux + (size_t)k * cap, sn * sizeof(float));
    }
    if (a->dem) {
        for (int k = 0; k < PT_DEM_FLOATS; ++k) {
            put(&b, a->store.dem + (size_t)k * cap, sn * sizeof(float));
        }
        for (int k = 0; k < PT_DEM_SLOTS; ++k) {
            put(&b, a->store.cid + (size_t)k * cap, sn * sizeof(uint32_t));
        }
        for (int k = 0; k < PT_DEM_SLOTS * PT_DEM_HIST; ++k) {
            put(&b, a->store.hist + (size_t)k * cap, sn * sizeof(float));
        }
    }
    for (int i = 0; i < a->nframes; ++i) {
        const PtFrame *f = &a->frames[i];
        put_d(&b, f->time);
        put_d(&b, (double)f->n);
        put_d(&b, (double)f->held);
        put(&b, f->data, (size_t)f->n * PT_FRAME_CHANNELS * sizeof(float));
        put(&b, f->id, (size_t)f->n * sizeof(uint32_t));
    }
    if (b.fail) {
        free(b.p);
        return -1;
    }
    *blob = b.p;
    *size = b.n;
    return 0;
}

typedef struct Rd {
    const unsigned char *p;
    size_t n, at;
} Rd;

static int get(Rd *r, void *dst, size_t bytes) {
    if (bytes > r->n - r->at) {
        return -1;
    }
    memcpy(dst, r->p + r->at, bytes);
    r->at += bytes;
    return 0;
}

static int finite_all(const float *x, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (!isfinite(x[i])) {
            return 0;
        }
    }
    return 1;
}

static int pt_restore(void *st, const void *blob, size_t size) {
    Pt *a = (Pt *)st;
    Rd r = {(const unsigned char *)blob, size, 0};
    double head[BLOB_HEAD], inj[PT_MAX_SPECIES], rem[PT_MAX_SPECIES], carry[PT_MAX_SOURCES];
    if (get(&r, head, sizeof head) != 0 || get(&r, inj, sizeof inj) != 0 ||
        get(&r, rem, sizeof rem) != 0 || get(&r, carry, sizeof carry) != 0) {
        return -1;
    }
    /* version 5 is version 6 without grains and with frames of 9 channels; version 4 is version
     * 5 without sph side arrays and with frames of 7 channels; versions 1 and 2 are version 3
     * without droplets; version 3 is version 4 without mpm side arrays and with frames of 5
     * channels (the channels a version lacks read as 0) */
    const double ver = head[0];
    const int version_ok =
        ver == BLOB_VERSION || (ver == 5.0 && !a->dem) || (ver == 4.0 && !a->st.sph && !a->dem) ||
        (ver == 3.0 && a->store.naux == 0 && !a->dem) ||
        ((ver == 1.0 || ver == 2.0) && !a->droplets && a->store.naux == 0 && !a->dem);
    const int fch = ver >= 6.0 ? PT_FRAME_CHANNELS : (ver >= 5.0 ? 9 : (ver >= 4.0 ? 7 : 5));
    double imp[3] = {0.0, 0.0, 0.0}, frc[3] = {0.0, 0.0, 0.0};
    float *fd = NULL;
    const size_t nf3 = 3u * a->ncell;
    if (version_ok && a->droplets) {
        fd = (float *)malloc(2u * nf3 * sizeof(float));
        if (!fd || get(&r, imp, sizeof imp) != 0 || get(&r, frc, sizeof frc) != 0 ||
            get(&r, fd, 2u * nf3 * sizeof(float)) != 0 || !finite_all(fd, 2u * nf3) ||
            !isfinite(imp[0] + imp[1] + imp[2] + frc[0] + frc[1] + frc[2])) {
            free(fd);
            return -1;
        }
    }
    double dacc[4] = {0.0, 0.0, 0.0, 0.0}, dref[2] = {0.0, -1.0};
    float *dnow = NULL;
    if (version_ok && a->dem &&
        (!(dnow = (float *)malloc(4u * a->ncell * sizeof(float))) ||
         get(&r, dacc, sizeof dacc) != 0 || get(&r, dref, sizeof dref) != 0 ||
         get(&r, dnow, 4u * a->ncell * sizeof(float)) != 0 || !finite_all(dnow, 4u * a->ncell) ||
         !isfinite(dacc[0] + dacc[1] + dacc[2] + dacc[3] + dref[0]) ||
         (dref[1] != -1.0 && !hem_ckpt_count_ok(dref[1], (double)LONG_MAX)) ||
         (head[0] == BLOB_VERSION && head[14] != (double)a->nsub))) {
        free(dnow);
        free(fd);
        return -1;
    }
    if (!version_ok || head[4] != (double)a->cfg.cap || head[5] != (double)a->cfg.nspecies ||
        head[6] != (double)a->cfg.nsource || head[9] != a->cfg.dt ||
        head[10] != (double)a->cfg.seed || head[11] != (double)a->ncell ||
        !hem_ckpt_count_ok(head[1], (double)LONG_MAX) ||
        !hem_ckpt_count_ok(head[2], (double)a->cfg.cap + 1.0) ||
        !hem_ckpt_count_ok(head[3], 4294967296.0) ||
        !hem_ckpt_count_ok(head[7], (double)LONG_MAX) ||
        !hem_ckpt_count_ok(head[8], (double)a->cfg.max_frames + 1.0) || !isfinite(head[12]) ||
        (head[13] != 0.0 && head[13] != 1.0)) {
        free(fd);
        free(dnow);
        return -1;
    }
    for (int k = 0; k < PT_MAX_SPECIES; ++k) {
        if (!hem_ckpt_count_ok(inj[k], (double)LONG_MAX) ||
            !hem_ckpt_count_ok(rem[k], (double)LONG_MAX)) {
            free(fd);
            free(dnow);
            return -1;
        }
    }
    for (int k = 0; k < PT_MAX_SOURCES; ++k) {
        if (!(carry[k] >= 0.0 && carry[k] < 1.0)) {
            free(fd);
            free(dnow);
            return -1;
        }
    }
    /* read into a fresh store first: a refused blob changes nothing */
    PtStore s;
    if (pt_store_init_aux(&s, a->cfg.cap, a->store.naux, a->st.sph) != 0 ||
        (a->dem && pt_store_init_dem(&s) != 0)) {
        pt_store_free(&s);
        free(fd);
        free(dnow);
        return -1;
    }
    const size_t cap = (size_t)s.cap, sn = (size_t)head[2];
    int ok = 1;
    for (int c = 0; ok && c < 3; ++c) {
        ok = get(&r, s.x + (size_t)c * cap, sn * sizeof(float)) == 0 &&
             finite_all(s.x + (size_t)c * cap, sn);
        for (size_t i = 0; ok && i < sn; ++i) {
            ok = s.x[(size_t)c * cap + i] >= 0.0f && s.x[(size_t)c * cap + i] <= a->st.L[c];
        }
    }
    for (int c = 0; ok && c < 3; ++c) {
        ok = get(&r, s.v + (size_t)c * cap, sn * sizeof(float)) == 0 &&
             finite_all(s.v + (size_t)c * cap, sn);
    }
    ok = ok && get(&r, s.sp, sn * sizeof(uint32_t)) == 0 &&
         get(&r, s.id, sn * sizeof(uint32_t)) == 0;
    for (size_t i = 0; ok && i < sn; ++i) {
        ok = s.sp[i] < (uint32_t)a->cfg.nspecies;
    }
    for (int k = 0; ok && k < s.naux; ++k) {
        ok = get(&r, s.aux + (size_t)k * cap, sn * sizeof(float)) == 0 &&
             finite_all(s.aux + (size_t)k * cap, sn);
    }
    for (size_t i = 0; ok && s.naux >= PT_MPM_AUX && i < sn; ++i) {
        /* an mpm particle has a volume; any other has its side arrays at zero */
        const float v0 = s.aux[(size_t)PT_AUX_V0 * cap + i];
        ok = a->st.method[s.sp[i]] == PT_MPM ? v0 > 0.0f : v0 == 0.0f;
    }
    for (size_t i = 0; ok && s.rho && i < sn; ++i) {
        /* a liquid's density is positive; other particles carry none */
        ok = is_sph_method(a->cfg.species[s.sp[i]].method) ? s.rho[i] > 0.0f : s.rho[i] == 0.0f;
    }
    for (int k = 0; ok && a->dem && k < PT_DEM_FLOATS; ++k) {
        ok = get(&r, s.dem + (size_t)k * cap, sn * sizeof(float)) == 0 &&
             finite_all(s.dem + (size_t)k * cap, sn);
    }
    for (size_t i = 0; ok && a->dem && i < sn; ++i) {
        ok = a->cfg.species[s.sp[i]].method != PT_DEM || s.dem[i] > 0.0f;
    }
    for (int k = 0; ok && a->dem && k < PT_DEM_SLOTS; ++k) {
        ok = get(&r, s.cid + (size_t)k * cap, sn * sizeof(uint32_t)) == 0;
    }
    for (int k = 0; ok && a->dem && k < PT_DEM_SLOTS * PT_DEM_HIST; ++k) {
        ok = get(&r, s.hist + (size_t)k * cap, sn * sizeof(float)) == 0 &&
             finite_all(s.hist + (size_t)k * cap, sn);
    }
    const int nf = ok ? (int)head[8] : 0;
    PtFrame *frames = nf > 0 ? (PtFrame *)calloc((size_t)nf, sizeof *frames) : NULL;
    ok = ok && (nf == 0 || frames);
    int got = 0;
    for (int i = 0; ok && i < nf; ++i, ++got) {
        double fh[3];
        ok = get(&r, fh, sizeof fh) == 0 && isfinite(fh[0]) &&
             hem_ckpt_count_ok(fh[1], (double)a->cfg.record_max + 1.0) &&
             hem_ckpt_count_ok(fh[2], (double)a->cfg.cap + 1.0);
        if (!ok) {
            break;
        }
        PtFrame *f = &frames[i];
        f->time = fh[0];
        f->n = (long)fh[1];
        f->held = (long)fh[2];
        f->data = (float *)calloc((size_t)(f->n ? f->n : 1) * PT_FRAME_CHANNELS, sizeof(float));
        f->id = (uint32_t *)malloc((size_t)(f->n ? f->n : 1) * sizeof(uint32_t));
        ok = f->data && f->id &&
             get(&r, f->data, (size_t)f->n * (size_t)fch * sizeof(float)) == 0 &&
             get(&r, f->id, (size_t)f->n * sizeof(uint32_t)) == 0 &&
             finite_all(f->data, (size_t)f->n * (size_t)fch);
        /* an older frame: spread its channels out (the new ones stay 0) */
        for (long q = f->n - 1; ok && fch < PT_FRAME_CHANNELS && q >= 0; --q) {
            for (int ch = fch - 1; ch >= 0; --ch) {
                const float val = f->data[(size_t)q * (size_t)fch + (size_t)ch];
                f->data[(size_t)q * (size_t)fch + (size_t)ch] = 0.0f;
                f->data[(size_t)q * PT_FRAME_CHANNELS + (size_t)ch] = val;
            }
        }
    }
    ok = ok && r.at == r.n;
    if (!ok) {
        for (int i = 0; frames && i <= got && i < nf; ++i) {
            free(frames[i].data);
            free(frames[i].id);
        }
        free(frames);
        pt_store_free(&s);
        free(fd);
        free(dnow);
        return -1;
    }
    s.n = (long)sn;
    if (a->droplets) {
        float *f = hem_world_field_data(a->w, a->f_force);
        if (f) {
            memcpy(f, fd, 3u * a->ncell * sizeof(float));
        }
        memcpy(a->carrier_impulse, imp, sizeof imp);
        memcpy(a->carrier_force, frc, sizeof frc);
        a->force_open = 0;
        memcpy(a->work.jpub, fd + nf3, nf3 * sizeof(float));
        free(fd);
        if (a->gpu && pt_gpu_take_force(a->gpu, a->work.facc) != 0) {
            free(dnow);
            return -1; /* (zeroes the GPU's sums) */
        }
        memset(a->work.facc, 0, 3u * a->ncell * sizeof(float));
        if (a->gpu && a->st.two_way && pt_gpu_set_published(a->gpu, a->work.jpub) != 0) {
            free(dnow);
            return -1;
        }
    }
    pt_store_free(&a->store);
    a->store = s;
    free_frames(a);
    a->frames = frames;
    a->nframes = nf;
    a->steps = (long)head[1];
    a->next_id = (uint32_t)head[3];
    a->dropped = (long)head[7];
    a->last_record = head[12];
    a->frames_full = (int)head[13];
    for (int k = 0; k < PT_MAX_SPECIES; ++k) {
        a->injected[k] = (long)inj[k];
        a->removed[k] = (long)rem[k];
    }
    memcpy(a->carry, carry, sizeof carry);
    if (a->dem) {
        memcpy(a->dem_acc, dacc, sizeof dacc);
        a->budget_ref = dref[0];
        a->budget_count = (long)dref[1];
        memset(a->work.dtal, 0, 4u * a->ncell * sizeof(float));
        memcpy(a->work.dtal + 4u * a->ncell, dnow, 4u * a->ncell * sizeof(float));
        free(dnow);
        if (a->gpu && pt_gpu_set_dem(a->gpu, a->work.dtal) != 0) {
            return -1;
        }
    }
    pt_cpu_rebin(&a->store, &a->st, &a->work);
    if (a->gpu && (pt_gpu_set_store(a->gpu, &a->store) != 0 || pt_gpu_rebin(a->gpu, &a->st) != 0)) {
        return -1;
    }
    a->synced = 1;
    a->dep_fresh = 0;
    return deposits(a);
}

/* ------------------------------------------------------------------ budgets and reports */

static void totals(Pt *a, double *ke, double *pe, double *mass, double mom[3]) {
    *ke = *pe = *mass = 0.0;
    mom[0] = mom[1] = mom[2] = 0.0;
    double mx[3] = {0.0, 0.0, 0.0};
    if (deposits(a) != 0) {
        return;
    }
    for (size_t c = 0; c < a->ncell; ++c) {
        const float *d = a->dep + c * PT_DEPOSIT;
        *mass += d[1];
        for (int k = 0; k < 3; ++k) {
            mom[k] += d[2 + k];
            mx[k] += d[6 + k];
        }
        *ke += d[5];
    }
    if (a->have_gu) {
        /* -g . sum m (x_rel + origin) */
        for (int k = 0; k < 3; ++k) {
            *pe -= a->gu[k] * (mx[k] + *mass * a->origin[k]);
        }
    }
}

static void pt_stats(void *st, HemModuleStats *o) {
    Pt *a = (Pt *)st;
    if (!a->have_store) {
        return;
    }
    double ke, pe, mass, mom[3];
    totals(a, &ke, &pe, &mass, mom);
    o->energy_stored = ke + pe;
    o->bytes = (double)a->cfg.cap * (8.0 * 4.0 + 4.0 * 4.0 + 8.0 * 4.0) +
               (double)a->ncell * (PT_DEPOSIT + 3) * 4.0;
    /* side arrays in the store and its gather copy; mpm: the affine matrices and the grid;
     * sph: the rates */
    o->bytes += (double)a->cfg.cap * 2.0 * a->store.naux * 4.0;
    if (a->st.has_mpm) {
        o->bytes += (double)a->cfg.cap * 9.0 * 4.0 + (double)a->ncell * 4.0 * 4.0;
    }
    if (a->st.sph) {
        o->bytes += (double)a->cfg.cap * 4.0 * 4.0;
    }
    if (a->dem) {
        o->bytes +=
            (double)a->cfg.cap *
                (2.0 * 4.0 * (PT_DEM_FLOATS + PT_DEM_SLOTS * (1 + PT_DEM_HIST)) + 4.0 * PT_DEM_PS) +
            (double)a->ncell * PT_DEM_TALLY * 4.0;
    }
    for (int i = 0; i < a->nframes; ++i) {
        o->bytes += (double)a->frames[i].n * (PT_FRAME_CHANNELS + 1) * 4.0;
    }
    o->steps = a->steps;
}

/* The grains' part of the report: contacts and the energy budget (binary64 from the store). */
static int dem_report(Pt *a, PtReport *out) {
    if (dem_fold(a) != 0) {
        return -1;
    }
    const size_t nc = a->ncell, cap = (size_t)a->store.cap;
    out->has_dem = 1;
    out->dem_substeps = a->nsub;
    out->dem_dt = a->cfg.dt / (double)a->nsub;
    out->dem_contact_time = a->dem_tc;
    out->dem_rayleigh_time = a->dem_tr;
    out->dem_impact_speed = a->dem_vi;
    double ke = 0.0, rot = 0.0, pe = 0.0;
    long grains = 0;
    for (long i = 0; i < a->store.n; ++i) {
        const PtSpecies *sp = &a->cfg.species[a->store.sp[i]];
        if (sp->method != PT_DEM) {
            continue;
        }
        ++grains;
        const double r = a->store.dem[i];
        const double m = sp->density * 4.0 / 3.0 * 3.14159265358979323846 * r * r * r;
        double v2 = 0.0, w2 = 0.0;
        for (int c = 0; c < 3; ++c) {
            const double v = a->store.v[(size_t)c * cap + (size_t)i];
            const double w = a->store.dem[(size_t)(1 + c) * cap + (size_t)i];
            v2 += v * v;
            w2 += w * w;
        }
        ke += 0.5 * m * v2;
        rot += 0.2 * m * r * r * w2;
        if (a->have_gu) {
            /* gravity less buoyancy (a uniform carrier density) */
            const double b =
                sp->drag == PT_DRAG_NONE ? 1.0 : 1.0 - a->cfg.carrier_density / sp->density;
            for (int c = 0; c < 3; ++c) {
                const double x = a->origin[c] + (double)a->store.x[(size_t)c * cap + (size_t)i];
                pe -= m * b * a->gu[c] * x;
            }
        }
    }
    double el = 0.0, pairs = 0.0, walls = 0.0, ovm = 0.0;
    for (size_t c = 0; c < nc; ++c) {
        el += a->work.dtal[4 * nc + c];
        pairs += a->work.dtal[5 * nc + c];
        walls += a->work.dtal[6 * nc + c];
        ovm = fmax(ovm, (double)a->work.dtal[7 * nc + c]);
    }
    out->rotational = rot;
    out->elastic = el;
    out->loss_damping = a->dem_acc[0];
    out->loss_friction = a->dem_acc[1];
    out->drag_work = a->dem_acc[2];
    out->dem_overflow = a->dem_acc[3];
    out->dem_contacts = pairs;
    out->dem_wall_contacts = walls;
    out->dem_coordination = grains > 0 ? 2.0 * pairs / (double)grains : 0.0;
    out->dem_max_overlap = ovm;
    const double e = ke + rot + pe + el + a->dem_acc[0] + a->dem_acc[1] - a->dem_acc[2];
    const long count = out->injected + out->removed + out->dropped;
    if (a->budget_count != count) {
        /* particles came or went: the budget starts again from here */
        a->budget_count = count;
        a->budget_ref = e;
    }
    out->budget_reference = a->budget_ref;
    out->budget_residual = e - a->budget_ref;
    return 0;
}

int pt_module_report(void *state, PtReport *out) {
    Pt *a = (Pt *)state;
    memset(out, 0, sizeof *out);
    if (!a || !a->have_store || sync_store(a) != 0) {
        return -1;
    }
    out->dt = a->cfg.dt;
    out->steps = a->steps;
    out->time = (double)a->steps * a->cfg.dt;
    out->held = a->store.n;
    out->dropped = a->dropped;
    out->on_gpu = a->gpu != NULL;
    out->frames = a->nframes;
    for (int k = 0; k < PT_MAX_SPECIES; ++k) {
        out->injected_species[k] = a->injected[k];
        out->removed_species[k] = a->removed[k];
        out->injected += a->injected[k];
        out->removed += a->removed[k];
    }
    for (long i = 0; i < a->store.n; ++i) {
        ++out->held_species[a->store.sp[i] % PT_MAX_SPECIES];
    }
    totals(a, &out->kinetic, &out->potential, &out->mass, out->momentum);
    if (!a->have_gu) {
        out->potential = 0.0;
    }
    if (close_force(a) != 0) {
        return -1;
    }
    out->two_way = a->droplets;
    out->implicit = (int)a->st.two_way;
    memcpy(out->carrier_force, a->carrier_force, sizeof a->carrier_force);
    memcpy(out->carrier_impulse, a->carrier_impulse, sizeof a->carrier_impulse);
    out->carrier_density = a->cfg.carrier_density;
    out->carrier_viscosity = a->cfg.carrier_viscosity;
    out->dt_wave = a->cfg.dt_wave;
    if (a->store.naux >= PT_MPM_AUX) {
        const size_t cap = (size_t)a->store.cap;
        const double hmin = fmin(a->st.h[0], fmin(a->st.h[1], a->st.h[2]));
        out->J_min = INFINITY;
        out->J_max = -INFINITY;
        for (long i = 0; i < a->store.n; ++i) {
            if (a->st.method[a->store.sp[i]] != PT_MPM) {
                continue;
            }
            double mises, pres, pl, J, v2 = 0.0;
            mpm_of(a, i, &mises, &pres, &pl, &J);
            for (int c = 0; c < 3; ++c) {
                const double v = a->store.v[(size_t)c * cap + (size_t)i];
                v2 += v * v;
            }
            ++out->mpm_held;
            out->cfl = fmax(out->cfl, sqrt(v2) * a->cfg.dt / hmin);
            out->plastic_max = fmax(out->plastic_max, pl);
            out->plastic_mean += pl;
            out->mises_max = fmax(out->mises_max, mises);
            out->mises_mean += mises;
            out->pressure_mean += pres;
            out->J_min = fmin(out->J_min, J);
            out->J_max = fmax(out->J_max, J);
        }
        if (out->mpm_held > 0) {
            const double k = 1.0 / (double)out->mpm_held;
            out->plastic_mean *= k;
            out->mises_mean *= k;
            out->pressure_mean *= k;
        } else {
            out->J_min = out->J_max = 0.0;
        }
    }
    out->has_sph = a->st.sph;
    if (a->st.sph) {
        if (!a->st.has_mpm) {
            /* the mass held from the counts (every sph particle of a species weighs the same):
             * exact, whatever order the particles sit in */
            out->mass = 0.0;
            for (int k = 0; k < a->cfg.nspecies; ++k) {
                out->mass += (double)out->held_species[k] * a->cfg.species[k].mass;
            }
        }
        out->sph_h = a->st.sh;
        out->sph_c0 = a->st.c0;
        out->sph_dt = a->dt_sph;
        out->sph_substeps = a->nsub;
        const size_t cap = (size_t)a->store.cap;
        double vmax = 0.0, derr = 0.0, pmin = 0.0, pmax = 0.0;
        int first = 1;
        for (long i = 0; i < a->store.n; ++i) {
            const uint32_t sp = a->store.sp[i];
            if (a->st.method[sp] != PT_SPH) {
                continue;
            }
            double v2 = 0.0;
            for (int c = 0; c < 3; ++c) {
                const double v = a->store.v[(size_t)c * cap + (size_t)i];
                v2 += v * v;
            }
            vmax = sqrt(v2) > vmax ? sqrt(v2) : vmax;
            const double e = fabs((double)a->store.rho[i] / (double)a->st.rho0[sp] - 1.0);
            derr = e > derr ? e : derr;
            const double p = a->store.p[i];
            pmin = first || p < pmin ? p : pmin;
            pmax = first || p > pmax ? p : pmax;
            first = 0;
        }
        out->sph_max_speed = vmax;
        out->sph_mach = vmax / (double)a->st.c0;
        out->sph_density_error = derr;
        out->sph_pressure_min = pmin;
        out->sph_pressure_max = pmax;
    }
    return a->dem ? dem_report(a, out) : 0;
}

void *pt_world_module(HemWorld *w, int module, const char **name) {
    if (!w || module < 0 || module >= w->nmodules || w->module[module].cls.create != pt_create) {
        return NULL;
    }
    if (name) {
        *name = w->module[module].name;
    }
    return w->module[module].state;
}

const PtConfig *pt_module_config(void *state) {
    return state ? &((Pt *)state)->cfg : NULL;
}

const PtStore *pt_module_store(void *state) {
    Pt *a = (Pt *)state;
    if (!a || !a->have_store || sync_store(a) != 0) {
        return NULL;
    }
    return &a->store;
}

int pt_module_frame_count(void *state) {
    return state ? ((Pt *)state)->nframes : 0;
}

const PtFrame *pt_module_frame(void *state, int index) {
    Pt *a = (Pt *)state;
    return a && index >= 0 && index < a->nframes ? &a->frames[index] : NULL;
}

const double *pt_module_origin(void *state) {
    return state ? ((Pt *)state)->origin : NULL;
}

const HemModuleClass hem_lagrangian_module = {
    HEM_MODULE_CLASS_HEADER, .name = "lagrangian",  .create = pt_create,
    .declare = pt_declare,   .setup = pt_setup_cb,  .stable_dt = pt_stable,
    .advance = pt_advance,   .provide = pt_provide, .checkpoint = pt_checkpoint,
    .restore = pt_restore,   .stats = pt_stats,     .destroy = pt_destroy};
