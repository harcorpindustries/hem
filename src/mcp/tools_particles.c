/*
 * Charged-particle results: totals over time, collected charge and current per object,
 * energy histograms, phase space (numbers and a picture), and particle trajectories.
 */
#include "mcp/internal.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io/image_png.h"
#include "io/slice_image.h"

#define READ_MAX     5000000L /* particles analysed by one call (the first ones in the store) */
#define TRACE_STORE  500000L  /* particle_trace reads the whole store every step: at most this */
#define TRACE_MAX_N  64
#define TRACE_POINTS 200000L /* recorded points over all tracks */

/* ------------------------------------------------------------------ history */

static int hist_width(const McpPartHist *ph) {
    return MCP_PH_COLS + ph->nobj;
}

void mcp_particles_hist_free(McpPartHist *ph) {
    if (ph) {
        free(ph->rows);
        free(ph);
    }
}

void mcp_particles_record(McpJob *job, int force) {
    if (!job->sv || !hem_scene_has_particles(&job->scene)) {
        return;
    }
    const double now = hem_clock_seconds();
    McpPartHist *ph = job->ph;
    if (!ph) {
        ph = (McpPartHist *)calloc(1, sizeof *ph);
        if (!ph) {
            return;
        }
        ph->nobj = job->scene.n_shapes < 64 ? job->scene.n_shapes : 64;
        ph->gap = 1;
        ph->rows = (double *)calloc((size_t)MCP_PH_MAX * (size_t)hist_width(ph), sizeof(double));
        if (!ph->rows) {
            free(ph);
            return;
        }
        job->ph = ph;
    }
    const long step = hem_solver_steps_done(job->sv);
    const int w = hist_width(ph);
    if (ph->n > 0) {
        const double prev = ph->rows[(size_t)(ph->n - 1) * (size_t)w + MCP_PH_STEP];
        if ((double)step == prev) {
            return; /* nothing new */
        }
        if (!force && (now - ph->last < 0.25 || (double)step - prev < (double)ph->gap)) {
            return;
        }
    }
    HemParticleStats st;
    if (hem_solver_particle_stats(job->sv, &st) != 0) {
        return;
    }
    if (ph->n == MCP_PH_MAX) {
        /* thin: keep every other row (and the newest), then rows at least twice as far apart */
        int k = 0;
        for (int i = 0; i < ph->n; i += 2) {
            memmove(&ph->rows[(size_t)k * (size_t)w], &ph->rows[(size_t)i * (size_t)w],
                    (size_t)w * sizeof(double));
            ++k;
        }
        ph->n = k;
        ph->gap *= 2;
    }
    double *row = &ph->rows[(size_t)ph->n * (size_t)w];
    row[MCP_PH_STEP] = (double)step;
    row[MCP_PH_TIME] = (double)step * job->info.dt;
    row[MCP_PH_COUNT] = (double)st.count;
    row[MCP_PH_INJECTED] = (double)st.injected;
    row[MCP_PH_REMOVED] = (double)st.removed;
    row[MCP_PH_DROPPED] = (double)st.dropped;
    row[MCP_PH_KINETIC] = st.kinetic_energy;
    row[MCP_PH_FIELD] = st.field_energy;
    row[MCP_PH_ESCAPED] = st.escaped_charge;
    row[MCP_PH_IONISATIONS] = st.ionisations;
    row[MCP_PH_SECONDARY] = st.secondary_electrons;
    for (int o = 0; o < ph->nobj; ++o) {
        double q = 0.0;
        if (hem_solver_collected_charge(job->sv, o, &q) != 0) {
            q = 0.0;
        }
        row[MCP_PH_COLS + o] = q;
    }
    ph->n++;
    ph->last = now;
}

/* ------------------------------------------------------------------ shared helpers */

static const char *const k_axes[] = {"x", "y", "z"};

static int axis_of(char ch) {
    return ch == 'x' ? 0 : (ch == 'y' ? 1 : (ch == 'z' ? 2 : -1));
}

static int axis_index(const char *name) {
    return name && name[0] && !name[1] ? axis_of(name[0]) : -1;
}

/* Kinetic energy in eV of a particle with momentum gamma v = u (m/s) and mass m (kg). */
static double energy_ev(const float *u, double mass) {
    const double u2 = (double)u[0] * u[0] + (double)u[1] * u[1] + (double)u[2] * u[2];
    const double g = sqrt(1.0 + u2 / (HEM_C0 * HEM_C0));
    return (g - 1.0) * mass * HEM_C0 * HEM_C0 / HEM_QE;
}

/* Species filter: -1 for all, -2 (and r failed) for an unknown name. */
static int species_arg(const cJSON *args, const HemScene *s, McpResult *r) {
    const char *name = mcp_arg_str(args, "species");
    if (!name) {
        return -1;
    }
    const int k = hem_scene_find_species(s, name);
    if (k < 0) {
        mcp_fail(r, "no species named '%s'", name);
        return -2;
    }
    return k;
}

typedef struct Region {
    double lo[3], hi[3];
} Region;

static int region_arg(const cJSON *args, Region *g, McpResult *r) {
    for (int a = 0; a < 3; ++a) {
        g->lo[a] = -1e300;
        g->hi[a] = 1e300;
    }
    if (mcp_arg_vec3(args, "region_min", g->lo, r) < 0 ||
        mcp_arg_vec3(args, "region_max", g->hi, r) < 0) {
        return -1;
    }
    return 0;
}

static int in_region(const Region *g, const float *p) {
    for (int a = 0; a < 3; ++a) {
        if (p[a] < g->lo[a] || p[a] > g->hi[a]) {
            return 0;
        }
    }
    return 1;
}

/* A job with a running or finished solver whose scene has particles (locked; release it). */
static McpJob *particle_job(McpCall *c, const cJSON *args, McpResult *r) {
    McpJob *job = mcp_job_acquire(c, args, r);
    if (!job) {
        return NULL;
    }
    if (!job->sv) {
        const int id = job->id;
        mcp_job_release(job);
        mcp_fail(r, "job %d has no solver (queued, failed or an S-parameter sweep)", id);
        return NULL;
    }
    if (!hem_scene_has_particles(&job->scene)) {
        const int id = job->id;
        mcp_job_release(job);
        mcp_fail(r, "the scene of job %d has no particles (add species and particle_sources)", id);
        return NULL;
    }
    return job;
}

/* Secondary emission: the total, then every surface with impacts: per species, the real
 * particles that hit it and the electrons it released, and the effective yield. */
static void add_emission(cJSON *data, McpJob *job, const HemParticleStats *st) {
    static const char *const walls[6] = {"x_min", "x_max", "y_min", "y_max", "z_min", "z_max"};
    const HemScene *s = &job->scene;
    cJSON *eo = cJSON_AddObjectToObject(data, "secondary_emission");
    cJSON_AddNumberToObject(eo, "electrons_released", st->secondary_electrons);
    cJSON *arr = cJSON_AddArrayToObject(eo, "surfaces");
    for (int f = 0; f < s->n_shapes + 6; ++f) {
        cJSON *per = NULL;
        double imp_all = 0.0, emi_all = 0.0;
        for (int k = 0; k < s->particles->n_species; ++k) {
            double imp = 0.0, emi = 0.0;
            if (hem_solver_emission(job->sv, f, k, &imp, &emi) != 0 || (imp == 0.0 && emi == 0.0)) {
                continue;
            }
            if (!per) {
                per = cJSON_CreateArray();
            }
            cJSON *e = cJSON_CreateObject();
            cJSON_AddStringToObject(e, "species", s->particles->species[k].name);
            cJSON_AddNumberToObject(e, "impacts", imp);
            cJSON_AddNumberToObject(e, "released", emi);
            cJSON_AddItemToArray(per, e);
            imp_all += imp;
            emi_all += emi;
        }
        if (!per) {
            continue;
        }
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "surface",
                                f < s->n_shapes ? s->shapes[f].name : walls[f - s->n_shapes]);
        cJSON_AddNumberToObject(o, "impacts", imp_all);
        cJSON_AddNumberToObject(o, "electrons_released", emi_all);
        if (imp_all > 0.0) {
            cJSON_AddNumberToObject(o, "yield", emi_all / imp_all);
        }
        cJSON_AddItemToObject(o, "species", per);
        cJSON_AddItemToArray(arr, o);
    }
}

/* Breakdown from the recorded history: the growth of the particle count and of the rates of
 * ionisation and secondary emission (per interval), and the Townsend multiplication so far. */
static void add_breakdown(cJSON *data, const McpPartHist *ph) {
    static const char *const verdicts[4] = {"unknown", "decaying", "steady", "growing"};
    if (!ph || ph->n < 3) {
        return;
    }
    const int w = MCP_PH_COLS + ph->nobj;
    double *t = (double *)malloc((size_t)ph->n * sizeof(double));
    double *y = (double *)malloc((size_t)ph->n * sizeof(double));
    if (!t || !y) {
        free(t);
        free(y);
        return;
    }
    cJSON *bo = cJSON_AddObjectToObject(data, "breakdown");
    static const struct {
        const char *key;
        int col, rate;
    } series[3] = {{"particles", MCP_PH_COUNT, 0},
                   {"ionisation_rate", MCP_PH_IONISATIONS, 1},
                   {"emission_rate", MCP_PH_SECONDARY, 1}};
    int growing = 0;
    for (int k = 0; k < 3; ++k) {
        int n = 0;
        for (int i = series[k].rate ? 1 : 0; i < ph->n; ++i) {
            const double *row = &ph->rows[(size_t)i * (size_t)w];
            if (series[k].rate) {
                const double *prev = &ph->rows[(size_t)(i - 1) * (size_t)w];
                const double span = row[MCP_PH_TIME] - prev[MCP_PH_TIME];
                if (!(span > 0.0)) {
                    continue;
                }
                y[n] = (row[series[k].col] - prev[series[k].col]) / span;
            } else {
                y[n] = row[series[k].col];
            }
            t[n++] = row[MCP_PH_TIME];
        }
        HemBreakdown b;
        memset(&b, 0, sizeof b);
        if (hem_breakdown_analyse(t, y, n, &b) != 0 || b.samples == 0) {
            continue;
        }
        cJSON *o = cJSON_AddObjectToObject(bo, series[k].key);
        cJSON_AddStringToObject(o, "verdict", verdicts[b.verdict & 3]);
        cJSON_AddNumberToObject(o, "growth_rate_per_s", b.growth_rate);
        if (b.doubling_time > 0.0) {
            cJSON_AddNumberToObject(o, "doubling_time_s", b.doubling_time);
        }
        cJSON_AddNumberToObject(o, "fit_r2", b.r2);
        cJSON_AddNumberToObject(o, "window_start_s", b.t0);
        cJSON_AddNumberToObject(o, "window_end_s", b.t1);
        growing |= b.verdict == HEM_BREAKDOWN_GROWING && k > 0;
    }
    const double *last = &ph->rows[(size_t)(ph->n - 1) * (size_t)w];
    const double *first = &ph->rows[0];
    /* Townsend: each starting electron (the first count's electrons and every secondary) makes
     * M - 1 ionisations on its way; the feedback per generation is gamma (M - 1) */
    const double starts = first[MCP_PH_COUNT] + last[MCP_PH_SECONDARY];
    if (starts > 0.0 && last[MCP_PH_IONISATIONS] > 0.0) {
        cJSON_AddNumberToObject(bo, "ionisations_per_start", last[MCP_PH_IONISATIONS] / starts);
        cJSON_AddNumberToObject(bo, "secondaries_per_start", last[MCP_PH_SECONDARY] / starts);
    }
    cJSON_AddBoolToObject(bo, "breakdown", growing);
    free(t);
    free(y);
}

/* Thinned copy of one history column into obj[key]. */
static void add_column(cJSON *obj, const char *key, const McpPartHist *ph, int col, int stride) {
    cJSON *arr = cJSON_AddArrayToObject(obj, key);
    const int w = hist_width(ph);
    for (int i = 0; i < ph->n; i += stride) {
        cJSON_AddItemToArray(arr, cJSON_CreateNumber(ph->rows[(size_t)i * (size_t)w + col]));
    }
}

/* ------------------------------------------------------------------ particles */

static const char *const k_phase_p[] = {"ux", "uy", "uz", "energy"};

static int t_particles(McpCall *c, const cJSON *args, McpResult *r) {
    double bins_d = 50.0, emin = 0.0, emax = 0.0, pts_d = 2000.0, series_d = 500.0;
    int has_emin = 0, has_emax = 0;
    Region reg;
    if (mcp_arg_num(args, "bins", &bins_d, r) < 0 ||
        (has_emin = mcp_arg_num(args, "e_min_ev", &emin, r)) < 0 ||
        (has_emax = mcp_arg_num(args, "e_max_ev", &emax, r)) < 0 ||
        mcp_arg_num(args, "phase_points", &pts_d, r) < 0 ||
        mcp_arg_num(args, "max_points", &series_d, r) < 0 || region_arg(args, &reg, r) != 0) {
        return -1;
    }
    const int bins = (int)(bins_d < 2.0 ? 2.0 : (bins_d > 1000.0 ? 1000.0 : bins_d));
    const long want_pts = (long)(pts_d < 0.0 ? 0.0 : (pts_d > 20000.0 ? 20000.0 : pts_d));
    const int max_series = (int)(series_d < 2.0 ? 2.0 : (series_d > 10000.0 ? 10000.0 : series_d));
    const char *px = mcp_arg_str(args, "phase_x");
    const char *pp = mcp_arg_str(args, "phase_p");
    const int xa = px ? axis_index(px) : 2;
    int pa = 2;
    if (pp) {
        pa = -1;
        for (int i = 0; i < 4; ++i) {
            if (strcmp(pp, k_phase_p[i]) == 0) {
                pa = i;
            }
        }
    }
    if (xa < 0 || pa < 0) {
        return mcp_fail(r, "phase_x must be x, y or z and phase_p ux, uy, uz or energy");
    }

    McpJob *job = particle_job(c, args, r);
    if (!job) {
        return -1;
    }
    const HemParticles *P = job->scene.particles;
    const int sp_filter = species_arg(args, &job->scene, r);
    if (sp_filter == -2) {
        mcp_job_release(job);
        return -1;
    }
    HemParticleStats st;
    if (hem_solver_particle_stats(job->sv, &st) != 0) {
        mcp_job_release(job);
        return mcp_fail(r, "%s", hem_solver_error(job->sv));
    }
    const long nread = st.count < READ_MAX ? st.count : READ_MAX;
    float *pos = (float *)malloc((size_t)(nread > 0 ? nread : 1) * 3 * sizeof(float));
    float *mom = (float *)malloc((size_t)(nread > 0 ? nread : 1) * 3 * sizeof(float));
    int *spc = (int *)malloc((size_t)(nread > 0 ? nread : 1) * sizeof(int));
    long got = 0;
    if (pos && mom && spc && nread > 0) {
        got = hem_solver_read_particles(job->sv, pos, mom, spc, nread);
    }
    const long step = hem_solver_steps_done(job->sv);
    const double dt = job->info.dt;
    const int job_id = job->id;

    /* totals now, and over time */
    cJSON_AddNumberToObject(r->data, "job", job_id);
    cJSON_AddNumberToObject(r->data, "step", (double)step);
    cJSON_AddNumberToObject(r->data, "time_s", (double)step * dt);
    cJSON *tot = cJSON_AddObjectToObject(r->data, "totals");
    cJSON_AddNumberToObject(tot, "count", (double)st.count);
    cJSON_AddNumberToObject(tot, "injected", (double)st.injected);
    cJSON_AddNumberToObject(tot, "removed", (double)st.removed);
    cJSON_AddNumberToObject(tot, "dropped", (double)st.dropped);
    cJSON_AddNumberToObject(tot, "kinetic_energy_j", st.kinetic_energy);
    cJSON_AddNumberToObject(tot, "field_energy_j", st.field_energy);
    cJSON_AddNumberToObject(tot, "total_energy_j", st.kinetic_energy + st.field_energy);
    cJSON_AddNumberToObject(tot, "escaped_charge_c", st.escaped_charge);
    const HemCollisions *col = job->scene.particles ? job->scene.particles->collisions : NULL;
    if (col && col->enabled) {
        /* collisions with the gas: totals, then each colliding species' processes */
        static const char *const kinds[] = {"elastic", "excitation", "ionisation", "isotropic",
                                            "charge_exchange"};
        cJSON *co = cJSON_AddObjectToObject(r->data, "collisions");
        cJSON_AddStringToObject(co, "gas", col->gas);
        cJSON_AddNumberToObject(co, "gas_density_m3", hem_collisions_density(col));
        cJSON_AddNumberToObject(co, "gas_temperature_k", col->temperature);
        cJSON_AddNumberToObject(co, "collisions", st.collisions);
        cJSON_AddNumberToObject(co, "ionisations", st.ionisations);
        cJSON_AddNumberToObject(co, "gas_heat_j", st.gas_heat);
        cJSON_AddNumberToObject(co, "inelastic_energy_j", st.inelastic_energy);
        cJSON *per = cJSON_AddArrayToObject(co, "species");
        for (int k = 0; k < job->scene.particles->n_species; ++k) {
            double cnt[16];
            int kd[16];
            const int np = hem_solver_collision_counts(job->sv, k, cnt, kd, 16);
            if (np <= 0) {
                continue;
            }
            cJSON *e = cJSON_CreateObject();
            cJSON_AddStringToObject(e, "name", job->scene.particles->species[k].name);
            cJSON *pr = cJSON_AddArrayToObject(e, "processes");
            for (int i = 0; i < np; ++i) {
                cJSON *q = cJSON_CreateObject();
                cJSON_AddStringToObject(q, "kind", kd[i] >= 0 && kd[i] < 5 ? kinds[kd[i]] : "?");
                cJSON_AddNumberToObject(q, "count", cnt[i]);
                cJSON_AddItemToArray(pr, q);
            }
            cJSON_AddItemToArray(per, e);
        }
    }

    const HemEmission *em = job->scene.particles ? job->scene.particles->emission : NULL;
    if (em && em->enabled) {
        add_emission(r->data, job, &st);
    }
    add_breakdown(r->data, job->ph);

    const McpPartHist *ph = job->ph;
    cJSON *objs = cJSON_AddArrayToObject(r->data, "objects");
    for (int o = 0; o < job->scene.n_shapes; ++o) {
        double q = 0.0;
        if (hem_solver_collected_charge(job->sv, o, &q) != 0) {
            continue;
        }
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "name", job->scene.shapes[o].name);
        cJSON_AddNumberToObject(e, "collected_charge_c", q);
        /* current: change of the collected charge over the last recorded interval */
        if (ph && o < ph->nobj && ph->n >= 2) {
            const int w = hist_width(ph);
            const double *a = &ph->rows[(size_t)(ph->n - 2) * (size_t)w];
            const double *b = &ph->rows[(size_t)(ph->n - 1) * (size_t)w];
            const double span = b[MCP_PH_TIME] - a[MCP_PH_TIME];
            if (span > 0.0) {
                cJSON_AddNumberToObject(e, "current_a",
                                        (b[MCP_PH_COLS + o] - a[MCP_PH_COLS + o]) / span);
            }
        }
        cJSON_AddItemToArray(objs, e);
    }
    if (ph && ph->n > 0) {
        const int stride = ph->n > max_series ? (ph->n + max_series - 1) / max_series : 1;
        cJSON *hs = cJSON_AddObjectToObject(r->data, "history");
        add_column(hs, "step", ph, MCP_PH_STEP, stride);
        add_column(hs, "time_s", ph, MCP_PH_TIME, stride);
        add_column(hs, "count", ph, MCP_PH_COUNT, stride);
        add_column(hs, "injected", ph, MCP_PH_INJECTED, stride);
        add_column(hs, "removed", ph, MCP_PH_REMOVED, stride);
        add_column(hs, "kinetic_energy_j", ph, MCP_PH_KINETIC, stride);
        add_column(hs, "field_energy_j", ph, MCP_PH_FIELD, stride);
        add_column(hs, "escaped_charge_c", ph, MCP_PH_ESCAPED, stride);
        add_column(hs, "ionisations", ph, MCP_PH_IONISATIONS, stride);
        add_column(hs, "secondary_electrons", ph, MCP_PH_SECONDARY, stride);
        cJSON *cur = cJSON_AddObjectToObject(hs, "collected_current_a");
        const int w = hist_width(ph);
        for (int o = 0; o < ph->nobj; ++o) {
            cJSON *arr = cJSON_AddArrayToObject(cur, job->scene.shapes[o].name);
            for (int i = 0; i < ph->n; i += stride) {
                const int j = i + stride < ph->n ? i + stride : ph->n - 1;
                const double *a = &ph->rows[(size_t)i * (size_t)w];
                const double *b = &ph->rows[(size_t)j * (size_t)w];
                const double span = b[MCP_PH_TIME] - a[MCP_PH_TIME];
                cJSON_AddItemToArray(
                    arr, cJSON_CreateNumber(
                             span > 0.0 ? (b[MCP_PH_COLS + o] - a[MCP_PH_COLS + o]) / span : 0.0));
            }
        }
        cJSON_AddStringToObject(hs, "note",
                                "recorded while the job ran (about every 0.25 s of computing "
                                "time); currents are changes of collected charge per second");
    }
    const int nsp = P ? P->n_species : 0;
    double mass[HEM_MAX_SPECIES], charge[HEM_MAX_SPECIES];
    memset(mass, 0, sizeof mass);
    memset(charge, 0, sizeof charge);
    cJSON *spec = cJSON_AddArrayToObject(r->data, "species");
    for (int k = 0; k < nsp && k < HEM_MAX_SPECIES; ++k) {
        mass[k] = P->species[k].mass;
        charge[k] = P->species[k].charge;
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "name", P->species[k].name);
        cJSON_AddNumberToObject(e, "charge_c", charge[k]);
        cJSON_AddNumberToObject(e, "mass_kg", mass[k]);
        cJSON_AddNumberToObject(e, "weight", P->species[k].weight);
        cJSON_AddItemToArray(spec, e);
    }
    mcp_job_release(job);
    if (got < 0 || !pos || !mom || !spc) {
        free(pos);
        free(mom);
        free(spc);
        return got < 0 ? mcp_fail(r, "cannot read the particles") : mcp_fail(r, "out of memory");
    }

    /* the selection: species and region */
    long sel = 0;
    double e_hi = 0.0, e_sum = 0.0, umean[3] = {0, 0, 0};
    long per_species[HEM_MAX_SPECIES];
    memset(per_species, 0, sizeof per_species);
    for (long i = 0; i < got; ++i) {
        const int k = spc[i];
        if (k < 0 || k >= nsp || k >= HEM_MAX_SPECIES || (sp_filter >= 0 && k != sp_filter) ||
            !in_region(&reg, &pos[3 * i])) {
            spc[i] = -1;
            continue;
        }
        const double e = energy_ev(&mom[3 * i], mass[k]);
        e_hi = e > e_hi ? e : e_hi;
        e_sum += e;
        for (int a = 0; a < 3; ++a) {
            umean[a] += mom[3 * i + a];
        }
        per_species[k]++;
        ++sel;
    }
    cJSON *selo = cJSON_AddObjectToObject(r->data, "selection");
    cJSON_AddNumberToObject(selo, "analysed", (double)got);
    cJSON_AddNumberToObject(selo, "selected", (double)sel);
    if (got < st.count) {
        cJSON_AddStringToObject(selo, "note", "only the first 5000000 particles were analysed");
    }
    cJSON *cnt = cJSON_AddObjectToObject(selo, "per_species");
    for (int k = 0; k < nsp && k < HEM_MAX_SPECIES; ++k) {
        cJSON_AddNumberToObject(cnt, P->species[k].name, (double)per_species[k]);
    }
    if (sel > 0) {
        cJSON_AddNumberToObject(selo, "mean_energy_ev", e_sum / (double)sel);
        cJSON_AddNumberToObject(selo, "max_energy_ev", e_hi);
        for (int a = 0; a < 3; ++a) {
            umean[a] /= (double)sel;
        }
        cJSON_AddItemToObject(selo, "mean_momentum_gamma_v_m_s", cJSON_CreateDoubleArray(umean, 3));
    }

    /* energy histogram */
    const double lo = has_emin ? emin : 0.0;
    double hi = has_emax ? emax : e_hi * 1.0001;
    if (!(hi > lo)) {
        hi = lo + 1.0;
    }
    double *hcount = (double *)calloc((size_t)bins, sizeof(double));
    if (hcount) {
        for (long i = 0; i < got; ++i) {
            if (spc[i] < 0) {
                continue;
            }
            const double e = energy_ev(&mom[3 * i], mass[spc[i]]);
            const double f = (e - lo) / (hi - lo) * bins;
            if (f >= 0.0 && f < (double)bins) {
                hcount[(int)f] += 1.0;
            }
        }
        cJSON *h = cJSON_AddObjectToObject(r->data, "energy_histogram");
        cJSON_AddNumberToObject(h, "e_min_ev", lo);
        cJSON_AddNumberToObject(h, "e_max_ev", hi);
        cJSON *centres = cJSON_AddArrayToObject(h, "centres_ev");
        cJSON *counts = cJSON_AddArrayToObject(h, "counts");
        for (int b = 0; b < bins; ++b) {
            cJSON_AddItemToArray(centres, cJSON_CreateNumber(lo + (hi - lo) * (b + 0.5) / bins));
            cJSON_AddItemToArray(counts, cJSON_CreateNumber(hcount[b]));
        }
        cJSON_AddStringToObject(h, "note",
                                "macro-particles per bin; multiply by the species "
                                "weight for real particles");
        free(hcount);
    }

    /* phase space: position along phase_x against phase_p */
    double xmin = 1e300, xmax = -1e300, qmin = 1e300, qmax = -1e300;
    for (long i = 0; i < got; ++i) {
        if (spc[i] < 0) {
            continue;
        }
        const double xv = pos[3 * i + xa];
        const double qv = pa < 3 ? (double)mom[3 * i + pa] : energy_ev(&mom[3 * i], mass[spc[i]]);
        xmin = xv < xmin ? xv : xmin;
        xmax = xv > xmax ? xv : xmax;
        qmin = qv < qmin ? qv : qmin;
        qmax = qv > qmax ? qv : qmax;
    }
    cJSON *phs = cJSON_AddObjectToObject(r->data, "phase_space");
    cJSON_AddStringToObject(phs, "x", k_axes[xa]);
    cJSON_AddStringToObject(phs, "p", k_phase_p[pa]);
    cJSON_AddStringToObject(phs, "units", pa < 3 ? "m, gamma v in m/s" : "m, eV");
    cJSON *samples = cJSON_AddArrayToObject(phs, "samples");
    const long every = sel > want_pts && want_pts > 0 ? (sel + want_pts - 1) / want_pts : 1;
    long seen = 0;
    for (long i = 0; i < got && want_pts > 0; ++i) {
        if (spc[i] < 0) {
            continue;
        }
        if (seen++ % every != 0) {
            continue;
        }
        double pair[2];
        pair[0] = pos[3 * i + xa];
        pair[1] = pa < 3 ? (double)mom[3 * i + pa] : energy_ev(&mom[3 * i], mass[spc[i]]);
        cJSON_AddItemToArray(samples, cJSON_CreateDoubleArray(pair, 2));
    }
    if (sel > 0 && mcp_arg_bool(args, "image", 1)) {
        /* density of the selection in the (x, p) plane */
        enum { GW = 256, GH = 160 };
        float *grid = (float *)calloc((size_t)GW * GH, sizeof(float));
        if (grid) {
            const double xs = xmax > xmin ? xmax - xmin : 1.0;
            const double qs = qmax > qmin ? qmax - qmin : 1.0;
            for (long i = 0; i < got; ++i) {
                if (spc[i] < 0) {
                    continue;
                }
                const double xv = pos[3 * i + xa];
                const double qv =
                    pa < 3 ? (double)mom[3 * i + pa] : energy_ev(&mom[3 * i], mass[spc[i]]);
                /* a diverged run can hold inf or NaN: clamp before converting */
                const int u = mcp_clamp_int((xv - xmin) / xs * (GW - 1) + 0.5, 0, GW - 1);
                const int v = mcp_clamp_int((qv - qmin) / qs * (GH - 1) + 0.5, 0, GH - 1);
                grid[u + (size_t)GW * v] += 1.0f;
            }
            HemSliceStyle sty;
            memset(&sty, 0, sizeof sty);
            sty.cmap = HEM_IMAGE_CMAP_VIRIDIS;
            sty.log_db = 30.0f;
            sty.scale = 2;
            uint8_t *rgba = NULL;
            if (hem_slice_to_rgba(grid, GW, GH, &sty, &rgba) >= 0.0f) {
                size_t sz = 0;
                uint8_t *png = hem_encode_png_rgba8(GW * 2, GH * 2, rgba, GW * 2 * 4, &sz);
                if (png) {
                    mcp_add_png(r, png, sz);
                    free(png);
                }
                cJSON *im = cJSON_AddObjectToObject(phs, "image");
                cJSON_AddStringToObject(im, "shows",
                                        "particle density, position to the right, momentum or "
                                        "energy up (logarithmic, 30 dB)");
                const double xr[2] = {xmin, xmax}, qr[2] = {qmin, qmax};
                cJSON_AddItemToObject(im, "x_range", cJSON_CreateDoubleArray(xr, 2));
                cJSON_AddItemToObject(im, "p_range", cJSON_CreateDoubleArray(qr, 2));
            }
            free(rgba);
            free(grid);
        }
    }
    free(pos);
    free(mom);
    free(spc);
    return 0;
}

/* ------------------------------------------------------------------ particle_trace */

typedef struct Track {
    long idx;     /* slot in the store, -1 once lost */
    int species;  /* species index */
    double x[3];  /* last position, m */
    double u[3];  /* last momentum, gamma v */
    long lost_at; /* step at which it was last seen before it was lost, or -1 */
    cJSON *steps, *positions, *energies;
} Track;

/* Does slot j hold the particle that was at (x, u) one step ago? A score below 1 is a match
 * (lower is better), else a large number. */
static double match_score(const Track *t, const float *pos, const float *mom, const int *spc,
                          long j, double dt, const double cell[3]) {
    if (spc[j] != t->species) {
        return 1e300;
    }
    const double u2 = t->u[0] * t->u[0] + t->u[1] * t->u[1] + t->u[2] * t->u[2];
    const double g = sqrt(1.0 + u2 / (HEM_C0 * HEM_C0));
    double d = 0.0, du = 0.0;
    for (int a = 0; a < 3; ++a) {
        const double pred = t->x[a] + t->u[a] / g * dt;
        const double e = ((double)pos[3 * j + a] - pred) / cell[a];
        d += e * e;
        const double m = (double)mom[3 * j + a] - t->u[a];
        du += m * m;
    }
    d = sqrt(d) / 0.6; /* within 0.6 cells of where it should be */
    const double tol = 0.05 * sqrt(u2) + 1e-3 * HEM_C0;
    du = sqrt(du) / tol; /* and with nearly the same momentum */
    const double s = d > du ? d : du;
    return s <= 1.0 ? s : 1e300;
}

static int t_particle_trace(McpCall *c, const cJSON *args, McpResult *r) {
    double n_d = 8.0, start_d = 0.0, steps_d = 200.0, every_d = 1.0;
    Region reg;
    if (mcp_arg_num(args, "n", &n_d, r) < 0 || mcp_arg_num(args, "start_step", &start_d, r) < 0 ||
        mcp_arg_num(args, "steps", &steps_d, r) < 0 ||
        mcp_arg_num(args, "every", &every_d, r) < 0 || region_arg(args, &reg, r) != 0) {
        return -1;
    }
    const int want = (int)(n_d < 1.0 ? 1.0 : (n_d > TRACE_MAX_N ? TRACE_MAX_N : n_d));
    const long start = (long)(start_d < 0.0 ? 0.0 : (start_d > 1e9 ? 1e9 : start_d));
    const long steps = (long)(steps_d < 1.0 ? 1.0 : (steps_d > 100000.0 ? 100000.0 : steps_d));
    const long every = (long)(every_d < 1.0 ? 1.0 : (every_d > 1e6 ? 1e6 : every_d));
    const char *plane = mcp_arg_str(args, "plane");
    int pu = 0, pv = 2;
    if (plane) {
        if (strlen(plane) != 2 || axis_of(plane[0]) < 0 || axis_of(plane[1]) < 0 ||
            plane[0] == plane[1]) {
            return mcp_fail(r, "plane must be two different axes, for example xz");
        }
        pu = axis_of(plane[0]);
        pv = axis_of(plane[1]);
    }
    HemSolverOptions opt;
    if (mcp_solver_options(args, c->srv->backend, &opt, r) != 0) {
        return -1;
    }
    HemScene scene;
    char sid[64];
    if (mcp_scene_read(c->srv, mcp_arg_str(args, "scene"), &scene, sid, r) != 0) {
        return -1;
    }
    if (!hem_scene_has_particles(&scene)) {
        hem_scene_free(&scene);
        return mcp_fail(r, "the scene has no particles (add species and particle_sources)");
    }
    const int sp_filter = species_arg(args, &scene, r);
    if (sp_filter == -2) {
        hem_scene_free(&scene);
        return -1;
    }
    double mass[HEM_MAX_SPECIES];
    memset(mass, 0, sizeof mass);
    const int nsp = scene.particles->n_species;
    for (int k = 0; k < nsp && k < HEM_MAX_SPECIES; ++k) {
        mass[k] = scene.particles->species[k].mass;
    }
    /* the trace runs its own solver: it takes a run slot like a job (--jobs), so parallel
     * calls queue instead of each holding a solver */
    if (mcp_run_slot_take(c, r) != 0) {
        hem_scene_free(&scene);
        return -1;
    }
    char err[1024] = "";
    HemSolver *sv = hem_solver_create(&scene, &opt, err, sizeof err);
    if (!sv) {
        mcp_run_slot_give(c->srv);
        hem_scene_free(&scene);
        return mcp_fail(r, "%s", err[0] ? err : "solver could not be created");
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    int rc = 0;
    const long end = start + steps < info.steps ? start + steps : info.steps;
    if (start >= info.steps) {
        rc = mcp_fail(r, "start_step is past the end of the run (%ld steps)", info.steps);
    }
    /* run up to the start */
    long done = 0;
    long chunk = 16;
    while (rc == 0 && done < start) {
        if (c->cancelled) {
            rc = mcp_fail(r, "cancelled");
            break;
        }
        const long n = chunk < start - done ? chunk : start - done;
        const double t0 = hem_clock_seconds();
        done = hem_solver_step(sv, n);
        if (done < 0) {
            rc = mcp_fail(r, "%s", hem_solver_error(sv));
            break;
        }
        if (hem_clock_seconds() - t0 < 0.05 && chunk < (1L << 20)) {
            chunk *= 2;
        }
        mcp_progress(c, (double)done, (double)end, "running to the start step");
    }
    float *pos = NULL, *mom = NULL;
    int *spc = NULL;
    Track tr[TRACE_MAX_N];
    int nt = 0;
    if (rc == 0) {
        pos = (float *)malloc((size_t)TRACE_STORE * 3 * sizeof(float));
        mom = (float *)malloc((size_t)TRACE_STORE * 3 * sizeof(float));
        spc = (int *)malloc((size_t)TRACE_STORE * sizeof(int));
        if (!pos || !mom || !spc) {
            rc = mcp_fail(r, "out of memory");
        }
    }
    HemParticleStats st;
    long count = 0;
    if (rc == 0) {
        if (hem_solver_particle_stats(sv, &st) != 0) {
            rc = mcp_fail(r, "%s", hem_solver_error(sv));
        } else if (st.count > TRACE_STORE) {
            rc = mcp_fail(r,
                          "%ld particles are alive at step %ld; particle_trace follows "
                          "particles in stores of at most %ld (lower particles.max or the "
                          "plasma density, or pick an earlier start_step)",
                          st.count, start, TRACE_STORE);
        } else {
            count = hem_solver_read_particles(sv, pos, mom, spc, TRACE_STORE);
            if (count < 0) {
                rc = mcp_fail(r, "%s", hem_solver_error(sv));
            }
        }
    }
    /* pick the particles: the first `want` that match the species and the region */
    for (long i = 0; rc == 0 && i < count && nt < want; ++i) {
        if ((sp_filter >= 0 && spc[i] != sp_filter) || spc[i] < 0 || spc[i] >= nsp ||
            spc[i] >= HEM_MAX_SPECIES || !in_region(&reg, &pos[3 * i])) {
            continue;
        }
        Track *t = &tr[nt++];
        memset(t, 0, sizeof *t);
        t->idx = i;
        t->species = spc[i];
        t->lost_at = -1;
        for (int a = 0; a < 3; ++a) {
            t->x[a] = pos[3 * i + a];
            t->u[a] = mom[3 * i + a];
        }
        t->steps = cJSON_CreateArray();
        t->positions = cJSON_CreateArray();
        t->energies = cJSON_CreateArray();
    }
    if (rc == 0 && nt == 0) {
        rc = mcp_fail(r,
                      "no particle matches at step %ld (%ld alive): pick a later start_step, "
                      "another species or a larger region",
                      start, count);
    }
    long points = 0;
    const long max_records = TRACE_POINTS / (nt > 0 ? nt : 1);
    long records = 0;
    for (long s = start; rc == 0 && s <= end; ++s) {
        if (s > start) {
            if (c->cancelled) {
                rc = mcp_fail(r, "cancelled");
                break;
            }
            if (hem_solver_step(sv, 1) < 0) {
                rc = mcp_fail(r, "%s", hem_solver_error(sv));
                break;
            }
            count = hem_solver_read_particles(sv, pos, mom, spc, TRACE_STORE);
            if (count < 0) {
                rc = mcp_fail(r, "%s", hem_solver_error(sv));
                break;
            }
            /* follow each particle to its slot: the same slot unless an absorbed particle's
             * slot was refilled, else the best match anywhere in the store */
            for (int k = 0; k < nt; ++k) {
                Track *t = &tr[k];
                if (t->idx < 0) {
                    continue;
                }
                long best = -1;
                double best_s = 1e300;
                if (t->idx < count) {
                    best_s = match_score(t, pos, mom, spc, t->idx, info.dt, info.cell);
                    best = best_s <= 1.0 ? t->idx : -1;
                }
                if (best < 0) {
                    for (long j = 0; j < count; ++j) {
                        const double sc = match_score(t, pos, mom, spc, j, info.dt, info.cell);
                        if (sc < best_s) {
                            best_s = sc;
                            best = j;
                        }
                    }
                }
                if (best < 0) {
                    t->lost_at = s - 1;
                    t->idx = -1;
                    continue;
                }
                t->idx = best;
                for (int a = 0; a < 3; ++a) {
                    t->x[a] = pos[3 * best + a];
                    t->u[a] = mom[3 * best + a];
                }
            }
        }
        if ((s - start) % every == 0 && records < max_records) {
            for (int k = 0; k < nt; ++k) {
                Track *t = &tr[k];
                if (t->idx < 0) {
                    continue;
                }
                float uf[3] = {(float)t->u[0], (float)t->u[1], (float)t->u[2]};
                cJSON_AddItemToArray(t->steps, cJSON_CreateNumber((double)s));
                cJSON_AddItemToArray(t->positions, cJSON_CreateDoubleArray(t->x, 3));
                cJSON_AddItemToArray(t->energies,
                                     cJSON_CreateNumber(energy_ev(uf, mass[t->species])));
                ++points;
            }
            ++records;
        }
        if ((s - start) % 64 == 0) {
            mcp_progress(c, (double)s, (double)end, "following particles");
        }
    }
    cJSON_AddStringToObject(r->data, "scene", sid);
    cJSON_AddNumberToObject(r->data, "start_step", (double)start);
    cJSON_AddNumberToObject(r->data, "end_step", (double)end);
    cJSON_AddNumberToObject(r->data, "dt_s", info.dt);
    cJSON_AddNumberToObject(r->data, "points", (double)points);
    cJSON_AddStringToObject(r->data, "note",
                            "particles have no permanent identity: each one is followed from "
                            "step to step by where it should be and its momentum; when another "
                            "particle is in the same place with nearly the same momentum the two "
                            "can be exchanged, which hardly changes the tracks");
    cJSON *arr = cJSON_AddArrayToObject(r->data, "tracks");
    double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
    for (int k = 0; k < nt; ++k) {
        Track *t = &tr[k];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "species", scene.particles->species[t->species].name);
        if (t->lost_at >= 0) {
            cJSON_AddNumberToObject(o, "lost_after_step", (double)t->lost_at);
        }
        for (const cJSON *p = t->positions->child; p; p = p->next) {
            const double a = cJSON_GetArrayItem(p, pu)->valuedouble;
            const double b = cJSON_GetArrayItem(p, pv)->valuedouble;
            lo[0] = a < lo[0] ? a : lo[0];
            hi[0] = a > hi[0] ? a : hi[0];
            lo[1] = b < lo[1] ? b : lo[1];
            hi[1] = b > hi[1] ? b : hi[1];
        }
        cJSON_AddItemToObject(o, "steps", t->steps);
        cJSON_AddItemToObject(o, "position_m", t->positions);
        cJSON_AddItemToObject(o, "energy_ev", t->energies);
        cJSON_AddItemToArray(arr, o);
    }
    if (rc == 0 && points > 0 && mcp_arg_bool(args, "image", 1)) {
        /* the tracks projected on `plane`, one colour each, on the app background */
        enum { W = 512, H = 384, PAD = 12 };
        uint8_t *rgba = (uint8_t *)malloc((size_t)W * H * 4);
        if (rgba) {
            for (size_t i = 0; i < (size_t)W * H; ++i) {
                rgba[4 * i] = 0x07;
                rgba[4 * i + 1] = 0x09;
                rgba[4 * i + 2] = 0x0A;
                rgba[4 * i + 3] = 0xFF;
            }
            static const uint8_t pal[6][3] = {{0x5B, 0xFF, 0x8F}, {0xFF, 0xB0, 0x00},
                                              {0x2E, 0xC5, 0xFF}, {0xFF, 0x5C, 0x8A},
                                              {0xC0, 0x8B, 0xFF}, {0xE8, 0xE8, 0xE8}};
            const double su = hi[0] > lo[0] ? hi[0] - lo[0] : 1.0;
            const double svv = hi[1] > lo[1] ? hi[1] - lo[1] : 1.0;
            const double scale = fmin((W - 2 * PAD) / su, (H - 2 * PAD) / svv);
            for (int k = 0; k < nt; ++k) {
                const uint8_t *col = pal[k % 6];
                double pxp = 0.0, pyp = 0.0;
                int first = 1;
                for (const cJSON *p = tr[k].positions->child; p; p = p->next) {
                    const double a = cJSON_GetArrayItem(p, pu)->valuedouble;
                    const double b = cJSON_GetArrayItem(p, pv)->valuedouble;
                    const double px = PAD + (a - lo[0]) * scale;
                    const double py = (H - 1 - PAD) - (b - lo[1]) * scale;
                    /* a line from the previous point, drawn as dense dots */
                    const double len = first ? 0.0 : hypot(px - pxp, py - pyp);
                    const int nstep = mcp_clamp_int(ceil(len), 0, 1 << 20) + 1;
                    for (int q = 0; q < nstep && nstep < 4096; ++q) {
                        const double f = nstep > 1 ? (double)q / (nstep - 1) : 1.0;
                        const int ix =
                            mcp_clamp_int(floor((first ? px : pxp + (px - pxp) * f) + 0.5), -1, W);
                        const int iy =
                            mcp_clamp_int(floor((first ? py : pyp + (py - pyp) * f) + 0.5), -1, H);
                        if (ix >= 0 && ix < W && iy >= 0 && iy < H) {
                            uint8_t *d = &rgba[4 * ((size_t)iy * W + (size_t)ix)];
                            d[0] = col[0];
                            d[1] = col[1];
                            d[2] = col[2];
                        }
                    }
                    pxp = px;
                    pyp = py;
                    first = 0;
                }
            }
            size_t sz = 0;
            uint8_t *png = hem_encode_png_rgba8(W, H, rgba, W * 4, &sz);
            if (png) {
                mcp_add_png(r, png, sz);
                free(png);
            }
            free(rgba);
            cJSON *im = cJSON_AddObjectToObject(r->data, "image");
            char pl[3];
            pl[0] = k_axes[pu][0];
            pl[1] = k_axes[pv][0];
            pl[2] = '\0';
            cJSON_AddStringToObject(im, "plane", pl);
            cJSON_AddStringToObject(im, "shows",
                                    "tracks, first axis to the right, second up, "
                                    "equal scale");
        }
    }
    free(pos);
    free(mom);
    free(spc);
    hem_solver_destroy(sv);
    mcp_run_slot_give(c->srv);
    hem_scene_free(&scene);
    return rc;
}

/* ------------------------------------------------------------------ table */

#define GPU_PROPS                                                                                  \
    "'backend':{'type':'string','enum':['auto','gpu','cpu']},"                                     \
    "'fallback_adapter':{'type':'boolean'},'gpu_validation':{'type':'boolean'},"                   \
    "'gpu_api':{'type':'string','enum':['any','vulkan','metal','dx12','gl']}"
#define FILTER_PROPS                                                                               \
    "'species':{'type':'string','description':'Only this species (by name)'},"                     \
    "'region_min':{'type':'array','items':{'type':'number'},'description':'Only particles "        \
    "inside this box (m)'},"                                                                       \
    "'region_max':{'type':'array','items':{'type':'number'}}"

const McpTool mcp_tools_particles[] = {
    {"particles", "Particle results",
     "Charged particles of a run job (running or finished): totals now and over time (count, "
     "injected, removed, kinetic and field energy, charge escaped through the boundary), the "
     "collisions with the background gas (counts per species and process, ionisations, heat "
     "given to the gas, energy spent on excitation and ionisation), the secondary emission "
     "(impacts and released electrons per surface and species, the effective yield), a "
     "breakdown judgement (exponential growth of the particle count and of the ionisation and "
     "emission rates: verdict, growth rate, doubling time; Townsend ionisations and secondaries "
     "per starting electron), the "
     "charge each object collected and its current, an energy histogram in eV and a phase "
     "space (position along phase_x against momentum gamma v or energy) as numbers and a "
     "density picture. Filter by species and by region.",
     "{'type':'object','properties':{'job':{'type':'integer'}," FILTER_PROPS ","
     "'bins':{'type':'integer','description':'Energy histogram bins (default 50, at most "
     "1000)'},"
     "'e_min_ev':{'type':'number'},'e_max_ev':{'type':'number'},"
     "'phase_x':{'type':'string','enum':['x','y','z'],'description':'Default z'},"
     "'phase_p':{'type':'string','enum':['ux','uy','uz','energy'],'description':'Default uz'},"
     "'phase_points':{'type':'integer','description':'Phase space samples listed (default 2000, "
     "at most 20000)'},"
     "'max_points':{'type':'integer','description':'Most points per time series (default "
     "500)'},"
     "'image':{'type':'boolean','description':'Phase space picture (default true)'}}}",
     MCP_READ_ONLY, t_particles},
    {"particle_trace", "Follow particles",
     "Follow up to 64 particles step by step and return their positions (m) and kinetic "
     "energies (eV), with a picture of the tracks. Runs the scene on its own solver from step "
     "0 to start_step, picks the first n particles that match the species and region, then "
     "records them for steps steps (every few steps with every). For stores of up to 500000 "
     "particles.",
     "{'type':'object','properties':{'scene':{'type':'string'}," FILTER_PROPS ","
     "'n':{'type':'integer','description':'Particles to follow (default 8, at most 64)'},"
     "'start_step':{'type':'integer','description':'Step at which to pick them (default 0)'},"
     "'steps':{'type':'integer','description':'Steps to follow (default 200, at most "
     "100000)'},"
     "'every':{'type':'integer','description':'Record every this many steps (default 1)'},"
     "'plane':{'type':'string','description':'Picture plane, for example xz (default xz)'},"
     "'image':{'type':'boolean'}," GPU_PROPS "}}",
     MCP_READ_ONLY | MCP_IDEMPOTENT, t_particle_trace},
};
const int mcp_tools_particles_count =
    (int)(sizeof mcp_tools_particles / sizeof mcp_tools_particles[0]);
