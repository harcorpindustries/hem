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
    4.0 /* 2: the published force density after the counts (droplets); 3: and the impulse          \
           published last; 4: mpm side arrays after the store, frames of PT_FRAME_CHANNELS 7 */
#define BLOB_HEAD    24
#define GPU_AUTO_CAP 65536 /* device "auto": the GPU from this capacity on */
#define STANDARD_G   9.80665

typedef struct Pt {
    PtSetup *setup; /* owned */
    PtConfig cfg;
    HemWorld *w;
    int self;
    int f_nd, f_md, f_vf, f_vel, f_carrier, f_grav, f_force, f_crho;
    int droplets;     /* a species is a droplet: force_density is published */
    int force_open;   /* drag impulses summed in the window not published yet */
    double force_win; /* s: the window they were summed over */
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
        a->droplets |= a->cfg.species[k].method == PT_DROPLET;
    }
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
        o[5] = o[6] = 0.0f;
        const uint32_t sp = a->store.sp[i];
        if (a->st.method[sp] == PT_MPM && a->store.naux >= PT_MPM_AUX) {
            double mises, pres, pl, J;
            mpm_of(a, i, &mises, &pres, &pl, &J);
            o[5] = (float)pl;
            o[6] = (float)mises;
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
    return in;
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
    const int naux = s->has_mpm ? PT_MPM_AUX : 0;
    s->two_way = a->droplets && a->setup->coupled_force ? 1u : 0u;
    s->vol = (float)a->vol;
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
    a->dep = (float *)calloc(a->ncell * PT_DEPOSIT, sizeof(float));
    if (!a->dep || pt_store_init_aux(&a->store, a->cfg.cap, naux) != 0) {
        snprintf(err, n, "out of memory for %ld particles", a->cfg.cap);
        return -1;
    }
    if (pt_work_init_aux(&a->work, a->cfg.cap, a->ncell, naux) != 0) {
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
        const long added = pt_cpu_inject(&a->store, &in, a->cfg.seed);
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
            const uint32_t cnt =
                m > 4294967295.0 - (double)a->next_id ? 4294967295u - a->next_id : (uint32_t)m;
            inj[ninj] = injection(a, k, cnt);
            a->next_id += cnt;
            a->injected[q->species] += (long)cnt;
            ++ninj;
        }
        if (a->gpu) {
            if (pt_gpu_step(a->gpu, &a->st, inj, ninj, a->cfg.seed) != 0) {
                snprintf(err, n, "lagrangian: GPU step failed");
                return -1;
            }
            a->synced = 0;
        } else {
            for (int k = 0; k < ninj; ++k) {
                const long added = pt_cpu_inject(&a->store, &inj[k], a->cfg.seed);
                a->dropped += (long)inj[k].count - added;
            }
            if (a->st.has_mpm) {
                /* the grid half reads the cell ranges: new particles binned first */
                if (ninj > 0) {
                    pt_cpu_rebin(&a->store, &a->st, &a->work);
                }
                pt_cpu_mpm(&a->store, &a->st, &a->work);
            }
            if (a->st.two_way) {
                pt_cpu_exchange(&a->store, &a->st, &a->work);
            }
            pt_cpu_push(&a->store, &a->st, &a->work, a->removed);
            pt_cpu_sort(&a->store, &a->work);
            if (a->droplets) {
                pt_cpu_force(&a->work);
            }
        }
        ++a->steps;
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
    if (sync_store(a) != 0 || close_force(a) != 0) {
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
    /* versions 1 and 2 are version 3 without droplets; version 3 is version 4 without mpm side
     * arrays and with frames of 5 channels (plastic strain and stress read as 0) */
    const double ver = head[0];
    const int version_ok = ver == BLOB_VERSION || (ver == 3.0 && a->store.naux == 0) ||
                           ((ver == 1.0 || ver == 2.0) && !a->droplets && a->store.naux == 0);
    const int fch = ver >= 4.0 ? PT_FRAME_CHANNELS : 5;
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
        return -1;
    }
    for (int k = 0; k < PT_MAX_SPECIES; ++k) {
        if (!hem_ckpt_count_ok(inj[k], (double)LONG_MAX) ||
            !hem_ckpt_count_ok(rem[k], (double)LONG_MAX)) {
            free(fd);
            return -1;
        }
    }
    for (int k = 0; k < PT_MAX_SOURCES; ++k) {
        if (!(carry[k] >= 0.0 && carry[k] < 1.0)) {
            free(fd);
            return -1;
        }
    }
    /* read into a fresh store first: a refused blob changes nothing */
    PtStore s;
    if (pt_store_init_aux(&s, a->cfg.cap, a->store.naux) != 0) {
        free(fd);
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
            return -1; /* (zeroes the GPU's sums) */
        }
        memset(a->work.facc, 0, 3u * a->ncell * sizeof(float));
        if (a->gpu && a->st.two_way && pt_gpu_set_published(a->gpu, a->work.jpub) != 0) {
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
    if (a->store.naux) {
        /* side arrays in the store and its gather copy, the affine matrices, the grid */
        o->bytes +=
            (double)a->cfg.cap * (2.0 * a->store.naux + 9.0) * 4.0 + (double)a->ncell * 4.0 * 4.0;
    }
    for (int i = 0; i < a->nframes; ++i) {
        o->bytes += (double)a->frames[i].n * (PT_FRAME_CHANNELS + 1) * 4.0;
    }
    o->steps = a->steps;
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
    return 0;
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
